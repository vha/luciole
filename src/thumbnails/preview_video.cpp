#include "thumbnails/preview_video.h"

#include "fs/background_job.h"
#include "fs/directory_entries.h"
#include "fs/gio_interop.h"

#include <atomic>
#include <utility>

#if LUCIOLE_HAVE_MPV
#include "fs/posix_fd.h"

#include <algorithm>
#include <chrono>
#include <fcntl.h>
#include <format>
#include <mpv/client.h>
#include <mpv/render.h>
#endif

namespace {
  struct Playback {
    Playback(luciole::DirectoryEntry source, luciole::VideoPreviewOptions options)
        : entry(std::move(source)), paused(!options.autoplay), loop(options.loop), sound(options.sound) {}

    luciole::DirectoryEntry entry;
    luciole::CancelToken cancel;
    std::atomic<bool> paused;
    std::atomic<bool> loop;
    std::atomic<bool> sound;
    std::atomic<bool> frameQueued{false};
    std::atomic<std::shared_ptr<const luciole::VideoPreviewFrame>> frame;
  };

#if LUCIOLE_HAVE_MPV
  using luciole::VideoPreviewFrame;
  using Clock = std::chrono::steady_clock;
  using namespace std::chrono_literals;

  luciole::Fd openVideo(const Playback& playback) {
    const auto location = playback.entry.location();
    const auto path = location.nativePath();
    if (!path) {
      return {};
    }
    const auto file = luciole::gioFile(location);
    const luciole::GioPtr<GFileInfo> filesystem(g_file_query_filesystem_info(
        file.get(), G_FILE_ATTRIBUTE_FILESYSTEM_REMOTE, luciole::gioCancellable(playback.cancel), nullptr
    ));
    if (!filesystem
        || luciole::infoBoolean(filesystem.get(), G_FILE_ATTRIBUTE_FILESYSTEM_REMOTE).value_or(true)
        || playback.cancel.cancelled()) {
      return {};
    }
    luciole::Fd input(::open(path->c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat status{};
    if (!input.valid() || ::fstat(input.get(), &status) < 0 || !S_ISREG(status.st_mode) || status.st_size == 0) {
      return {};
    }
    if (const auto identity = playback.entry.identity();
        identity && *identity != luciole::localFileIdentity(status.st_dev, status.st_ino)) {
      return {};
    }
    const luciole::ChangeRevision revision{
        .seconds = static_cast<std::uint64_t>(status.st_ctim.tv_sec),
        .nanoseconds = static_cast<std::uint32_t>(status.st_ctim.tv_nsec)
    };
    if (playback.entry.contentRevision && *playback.entry.contentRevision != revision) {
      return {};
    }
    return input;
  }

  std::shared_ptr<const VideoPreviewFrame> renderFrame(mpv_render_context* context, int width, int height) {
    constexpr int longestSide = 512;
    const double scale = std::min(1.0, static_cast<double>(longestSide) / std::max(width, height));
    int size[]{std::max(1, static_cast<int>(width * scale)), std::max(1, static_cast<int>(height * scale))};
    std::size_t stride = static_cast<std::size_t>(size[0]) * 4;
    auto frame =
        std::make_shared<VideoPreviewFrame>(VideoPreviewFrame{.width = size[0], .height = size[1], .pixels = {}});
    frame->pixels.resize(stride * static_cast<std::size_t>(size[1]));
    char format[] = "rgb0";
    int block = 0;
    mpv_render_param parameters[]{
        {MPV_RENDER_PARAM_SW_SIZE, size},
        {MPV_RENDER_PARAM_SW_FORMAT, format},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, frame->pixels.data()},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    if (mpv_render_context_render(context, parameters) < 0) {
      return {};
    }
    for (std::size_t alpha = 3; alpha < frame->pixels.size(); alpha += 4) {
      frame->pixels[alpha] = 255;
    }
    return frame;
  }

  bool playVideo(Playback& playback, const std::function<void()>& frameReady) {
    const auto input = openVideo(playback);
    if (!input.valid() || playback.cancel.cancelled()) {
      return false;
    }
    const std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)> player(mpv_create(), mpv_terminate_destroy);
    if (!player) {
      return false;
    }
    bool paused = playback.paused, looping = playback.loop, sound = playback.sound;
    const std::pair<const char*, const char*> options[]{
        {"config", "no"},
        {"load-scripts", "no"},
        {"terminal", "no"},
        {"osc", "no"},
        {"ytdl", "no"},
        {"autoload-files", "no"},
        {"access-references", "no"},
        {"audio-display", "no"},
        {"osd-level", "0"},
        {"sid", "no"},
        {"vo", "libmpv"},
        {"pause", paused ? "yes" : "no"},
        {"loop-file", looping ? "inf" : "no"},
        {"aid", sound ? "auto" : "no"},
        {"vd-lavc-threads", "2"},
        {"demuxer-max-bytes", "8MiB"},
        {"demuxer-max-back-bytes", "0"}
    };
    for (const auto& [key, value] : options) {
      if (mpv_set_option_string(player.get(), key, value) < 0) {
        return false;
      }
    }
    if (mpv_initialize(player.get()) < 0) {
      return false;
    }
    std::atomic<bool> redraw{false};
    char api[] = MPV_RENDER_API_TYPE_SW;
    mpv_render_param parameters[]{{MPV_RENDER_PARAM_API_TYPE, api}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    mpv_render_context* raw = nullptr;
    if (mpv_render_context_create(&raw, player.get(), parameters) < 0) {
      return false;
    }
    const std::unique_ptr<mpv_render_context, decltype(&mpv_render_context_free)> context(raw, mpv_render_context_free);
    mpv_render_context_set_update_callback(
        context.get(), [](void* data) { *static_cast<std::atomic<bool>*>(data) = true; }, &redraw
    );
    constexpr std::uint64_t widthProperty = 1, heightProperty = 2;
    mpv_observe_property(player.get(), widthProperty, "dwidth", MPV_FORMAT_INT64);
    mpv_observe_property(player.get(), heightProperty, "dheight", MPV_FORMAT_INT64);
    const auto source = std::format("fd://{}", input.get());
    const char* load[]{"loadfile", source.c_str(), "replace", nullptr};
    if (mpv_command_async(player.get(), 0, load) < 0) {
      return false;
    }

    const auto set = [&](const char* property, const char* value) {
      mpv_set_property_async(player.get(), 0, property, MPV_FORMAT_STRING, &value);
    };
    int width = 0, height = 0;
    auto nextFrame = Clock::now();
    const auto startupDeadline = nextFrame + 8s;
    while (!playback.cancel.cancelled()) {
      if (const bool value = playback.paused; value != paused) {
        paused = value;
        int flag = value;
        mpv_set_property_async(player.get(), 0, "pause", MPV_FORMAT_FLAG, &flag);
      }
      if (const bool value = playback.loop; value != looping) {
        looping = value;
        set("loop-file", looping ? "inf" : "no");
      }
      if (const bool value = playback.sound; value != sound) {
        sound = value;
        set("aid", sound ? "auto" : "no");
      }
      const auto* event = mpv_wait_event(player.get(), paused ? 0.08 : 0.02);
      if (event->event_id == MPV_EVENT_END_FILE) {
        return static_cast<mpv_event_end_file*>(event->data)->reason == MPV_END_FILE_REASON_EOF;
      }
      if (event->event_id == MPV_EVENT_SHUTDOWN) {
        return false;
      }
      if (event->event_id == MPV_EVENT_PROPERTY_CHANGE) {
        const auto* property = static_cast<mpv_event_property*>(event->data);
        if (property->format == MPV_FORMAT_INT64 && property->data) {
          const auto dimension =
              static_cast<int>(std::clamp<std::int64_t>(*static_cast<std::int64_t*>(property->data), 0, 32768));
          (event->reply_userdata == widthProperty ? width : height) = dimension;
        }
      }
      const auto now = Clock::now();
      if (now > startupDeadline && !playback.frame.load()) {
        return false;
      }
      if (width > 0
          && height > 0
          && now >= nextFrame
          && redraw.exchange(false)
          && (mpv_render_context_update(context.get()) & MPV_RENDER_UPDATE_FRAME)) {
        if (auto frame = renderFrame(context.get(), width, height)) {
          playback.frame.store(std::move(frame));
          frameReady();
        }
        nextFrame = now + 40ms;
      }
    }
    return false;
  }
#endif
} // namespace

struct luciole::PreviewVideo::State : std::enable_shared_from_this<State> {
  std::shared_ptr<Playback> playback;
  std::shared_ptr<const VideoPreviewFrame> frame;
  std::function<void()> changed;
  VideoPreviewOptions options;
  bool running = false;
  bool ended = false;

  void notify() const {
    if (changed) {
      changed();
    }
  }

  void start() {
#if LUCIOLE_HAVE_MPV
    if (running || !playback) {
      return;
    }
    running = true;
    runJob<bool>(
        [weak = weak_from_this(), job = playback] {
          return playVideo(*job, [&] {
            if (job->frameQueued.exchange(true)) {
              return;
            }
            using Reply = std::pair<std::weak_ptr<State>, std::shared_ptr<Playback>>;
            g_idle_add_full(
                G_PRIORITY_DEFAULT_IDLE,
                [](gpointer data) -> gboolean {
                  const auto& [weak, job] = *static_cast<Reply*>(data);
                  job->frameQueued = false;
                  if (const auto state = weak.lock(); state && state->playback == job && state->running) {
                    state->frame = job->frame.load();
                    state->notify();
                  }
                  return G_SOURCE_REMOVE;
                },
                new Reply(weak, job), [](gpointer data) { delete static_cast<Reply*>(data); }
            );
          });
        },
        [weak = weak_from_this(), job = playback](JobResult<bool> finished) {
          if (const auto state = weak.lock()) {
            state->running = false;
            if (state->playback == job) {
              state->ended = finished.value_or(false) && job->frame.load() != nullptr;
              auto last = state->ended ? job->frame.load() : nullptr;
              if (std::exchange(state->frame, std::move(last)) || state->frame) {
                state->notify();
              }
            } else {
              state->start();
            }
          }
        }
    );
#endif
  }
};

luciole::PreviewVideo::PreviewVideo() : m_state(std::make_shared<State>()) {}

luciole::PreviewVideo::~PreviewVideo() {
  m_state->changed = {};
  clear();
}

bool luciole::PreviewVideo::available() { return LUCIOLE_HAVE_MPV != 0; }

void luciole::PreviewVideo::show(const DirectoryEntry* entry, VideoPreviewOptions options) {
#if LUCIOLE_HAVE_MPV
  if (!entry
      || entry->type != FileType::Regular
      || entry->symlink
      || entry->access.read == false
      || !entry->contentType
      || !entry->contentType->starts_with("video/")
      || !entry->location().isNative()) {
    clear();
    return;
  }
  if (m_state->playback) {
    const auto& previous = m_state->playback->entry;
    if (previous.location() == entry->location()
        && previous.contentRevision == entry->contentRevision
        && previous.etag() == entry->etag()) {
      if (m_state->options.autoplay != options.autoplay) {
        m_state->playback->paused = !options.autoplay;
      }
      m_state->playback->loop = options.loop;
      m_state->playback->sound = options.sound;
      m_state->options = options;
      return;
    }
  }
  clear();
  m_state->options = options;
  m_state->playback = std::make_shared<Playback>(*entry, options);
  m_state->start();
#else
  (void)entry;
  (void)options;
#endif
}

void luciole::PreviewVideo::clear() {
  m_state->ended = false;
  if (const auto job = std::exchange(m_state->playback, {})) {
    job->cancel.cancel();
  }
  m_state->frame.reset();
}

void luciole::PreviewVideo::setChangedCallback(std::function<void()> callback) {
  m_state->changed = std::move(callback);
}
std::shared_ptr<const luciole::VideoPreviewFrame> luciole::PreviewVideo::frame() const { return m_state->frame; }
bool luciole::PreviewVideo::paused() const {
  return m_state->ended || (m_state->playback && m_state->playback->paused);
}
void luciole::PreviewVideo::togglePause() {
  if (const auto& job = m_state->playback) {
    if (m_state->ended) {
      auto replay = m_state->options;
      replay.autoplay = true;
      m_state->playback = std::make_shared<Playback>(job->entry, replay);
      m_state->ended = false;
      m_state->start();
    } else {
      job->paused = !job->paused;
    }
    m_state->notify();
  }
}
