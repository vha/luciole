#include "thumbnails/preview_video.h"

#include "fs/background_job.h"
#include "fs/directory_entries.h"
#include "fs/gio_interop.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <utility>

#if LUCIOLE_HAVE_MPV
#include "fs/posix_fd.h"

#include <chrono>
#include <fcntl.h>
#include <format>
#include <mpv/client.h>
#include <mpv/render.h>
#endif

namespace {
  struct SeekRequest {
    std::optional<double> absoluteSeconds;
    std::optional<double> absoluteFraction;
    double relativeSeconds = 0.0;
    bool exact = true;

    [[nodiscard]] bool empty() const noexcept {
      return !absoluteSeconds.has_value() && !absoluteFraction.has_value() && relativeSeconds == 0.0;
    }
  };

  struct Playback {
    Playback(
        luciole::DirectoryEntry source, luciole::VideoPreviewOptions options, double startAt = 0.0, int resolution = 512
    )
        : entry(std::move(source)), paused(!options.autoplay), loop(options.loop), sound(options.sound),
          startPosition(std::max(0.0, startAt)), position(std::max(0.0, startAt)), maxSide(resolution) {}

    luciole::DirectoryEntry entry;
    luciole::CancelToken cancel;
    std::atomic<bool> paused;
    std::atomic<bool> loop;
    std::atomic<bool> sound;
    std::atomic<bool> frameQueued{false};
    std::atomic<bool> stateQueued{false};
    double startPosition = 0.0;
    std::atomic<double> position;
    std::atomic<double> duration{0.0};
    std::atomic<bool> seekInFlight{false};
    std::atomic<int> maxSide{512};
    std::atomic<bool> rerender{false};
    std::atomic<std::shared_ptr<const luciole::VideoPreviewFrame>> frame;

    std::mutex mutex;
    SeekRequest pendingSeek;
#if LUCIOLE_HAVE_MPV
    mpv_handle* handle = nullptr;
#endif

    void wake() {
#if LUCIOLE_HAVE_MPV
      std::lock_guard lock(mutex);
      if (handle != nullptr) {
        mpv_wakeup(handle);
      }
#endif
    }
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

  std::shared_ptr<const VideoPreviewFrame>
  renderFrame(mpv_render_context* context, int width, int height, int longestSide) {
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

  bool playVideo(
      Playback& playback, const std::function<void()>& frameReady, const std::function<void()>& stateReady
  ) {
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
        {"demuxer-max-back-bytes", "4MiB"}
    };
    for (const auto& [key, value] : options) {
      if (mpv_set_option_string(player.get(), key, value) < 0) {
        return false;
      }
    }
    std::string startOption;
    if (playback.startPosition > 0.0) {
      startOption = std::format("{:.3f}", playback.startPosition);
      if (mpv_set_option_string(player.get(), "start", startOption.c_str()) < 0) {
        return false;
      }
    }
    if (mpv_initialize(player.get()) < 0) {
      return false;
    }
    struct HandleGuard {
      Playback& playback;
      explicit HandleGuard(Playback& p, mpv_handle* h) : playback(p) {
        std::lock_guard lock(playback.mutex);
        playback.handle = h;
      }
      ~HandleGuard() {
        std::lock_guard lock(playback.mutex);
        playback.handle = nullptr;
      }
    } handleGuard(playback, player.get());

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
    constexpr std::uint64_t positionProperty = 3, durationProperty = 4;
    mpv_observe_property(player.get(), widthProperty, "dwidth", MPV_FORMAT_INT64);
    mpv_observe_property(player.get(), heightProperty, "dheight", MPV_FORMAT_INT64);
    mpv_observe_property(player.get(), positionProperty, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(player.get(), durationProperty, "duration", MPV_FORMAT_DOUBLE);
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
    auto nextStateNotify = nextFrame;
    auto seekHoldUntil = Clock::time_point{};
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
      SeekRequest seekRequest;
      {
        std::lock_guard lock(playback.mutex);
        seekRequest = std::exchange(playback.pendingSeek, {});
      }
      if (!seekRequest.empty()) {
        playback.seekInFlight = true;
        seekHoldUntil = Clock::now() + 300ms;
        if (seekRequest.absoluteSeconds.has_value()) {
          const auto amount = std::format("{:.3f}", *seekRequest.absoluteSeconds);
          const char* mode = seekRequest.exact ? "absolute+exact" : "absolute+keyframes";
          const char* seek[]{"seek", amount.c_str(), mode, nullptr};
          mpv_command_async(player.get(), 0, seek);
        } else if (seekRequest.absoluteFraction.has_value()) {
          const auto percent = std::format("{:.3f}", std::clamp(*seekRequest.absoluteFraction, 0.0, 1.0) * 100.0);
          const char* mode = seekRequest.exact ? "absolute-percent+exact" : "absolute-percent+keyframes";
          const char* seek[]{"seek", percent.c_str(), mode, nullptr};
          mpv_command_async(player.get(), 0, seek);
        } else if (seekRequest.relativeSeconds != 0.0) {
          const auto amount = std::format("{:.3f}", seekRequest.relativeSeconds);
          const char* seek[]{"seek", amount.c_str(), "relative+exact", nullptr};
          mpv_command_async(player.get(), 0, seek);
        }
      }
      const auto* event = mpv_wait_event(player.get(), paused ? 0.08 : 0.02);
      if (event->event_id == MPV_EVENT_END_FILE) {
        const bool eof = static_cast<mpv_event_end_file*>(event->data)->reason == MPV_END_FILE_REASON_EOF;
        if (eof) {
          if (const double dur = playback.duration.load(); dur > 0.0) {
            playback.position = dur;
          }
        }
        return eof;
      }
      if (event->event_id == MPV_EVENT_SHUTDOWN) {
        return false;
      }
      if (event->event_id == MPV_EVENT_PLAYBACK_RESTART) {
        std::lock_guard lock(playback.mutex);
        if (playback.pendingSeek.empty()) {
          playback.seekInFlight = false;
          seekHoldUntil = {};
        }
      }
      if (event->event_id == MPV_EVENT_PROPERTY_CHANGE) {
        const auto* property = static_cast<mpv_event_property*>(event->data);
        if (property->format == MPV_FORMAT_DOUBLE && property->data) {
          const double value = *static_cast<double*>(property->data);
          if (std::isfinite(value) && value >= 0.0) {
            if (event->reply_userdata == durationProperty) {
              playback.duration = value;
              stateReady();
            } else if (event->reply_userdata == positionProperty) {
              const auto now = Clock::now();
              bool hasPending = false;
              {
                std::lock_guard lock(playback.mutex);
                hasPending = !playback.pendingSeek.empty();
              }
              if (!hasPending && (!playback.seekInFlight.load() || now >= seekHoldUntil)) {
                playback.seekInFlight = false;
                playback.position = value;
                if (paused || now >= nextStateNotify) {
                  nextStateNotify = now + 150ms;
                  stateReady();
                }
              }
            }
          }
        } else if (property->format == MPV_FORMAT_INT64 && property->data) {
          const auto dimension =
              static_cast<int>(std::clamp<std::int64_t>(*static_cast<std::int64_t*>(property->data), 0, 32768));
          (event->reply_userdata == widthProperty ? width : height) = dimension;
        }
      }
      const auto now = Clock::now();
      if (now > startupDeadline && !playback.frame.load()) {
        return false;
      }
      const bool forceRender = playback.rerender.exchange(false);
      if (width > 0
          && height > 0
          && (forceRender
              || (now >= nextFrame
                  && redraw.exchange(false)
                  && (mpv_render_context_update(context.get()) & MPV_RENDER_UPDATE_FRAME)))) {
        if (auto frame = renderFrame(context.get(), width, height, playback.maxSide.load())) {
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
  double lastDuration = 0.0;
  int maxSide = 512;

  void notify() const {
    if (changed) {
      changed();
    }
  }

  void queueStateNotify(const std::shared_ptr<Playback>& job) {
    if (job->stateQueued.exchange(true)) {
      return;
    }
    using Reply = std::pair<std::weak_ptr<State>, std::shared_ptr<Playback>>;
    g_idle_add_full(
        G_PRIORITY_DEFAULT_IDLE,
        [](gpointer data) -> gboolean {
          const auto& [weak, job] = *static_cast<Reply*>(data);
          job->stateQueued = false;
          if (const auto state = weak.lock(); state && state->playback == job && state->running) {
            state->lastDuration = job->duration.load();
            state->notify();
          }
          return G_SOURCE_REMOVE;
        },
        new Reply(weak_from_this(), job), [](gpointer data) { delete static_cast<Reply*>(data); }
    );
  }

  void start() {
#if LUCIOLE_HAVE_MPV
    if (running || !playback) {
      return;
    }
    running = true;
    runJob<bool>(
        [weak = weak_from_this(), job = playback] {
          return playVideo(
              *job,
              [&] {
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
                        state->lastDuration = job->duration.load();
                        state->notify();
                      }
                      return G_SOURCE_REMOVE;
                    },
                    new Reply(weak, job), [](gpointer data) { delete static_cast<Reply*>(data); }
                );
              },
              [&] {
                if (const auto state = weak.lock()) {
                  state->queueStateNotify(job);
                }
              }
          );
        },
        [weak = weak_from_this(), job = playback](JobResult<bool> finished) {
          if (const auto state = weak.lock()) {
            state->running = false;
            if (state->playback == job) {
              state->lastDuration = job->duration.load();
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

  void restartAt(const std::shared_ptr<Playback>& job, double targetSeconds, bool autoplay) {
    auto optionsCopy = options;
    optionsCopy.autoplay = autoplay;
    const double dur = lastDuration;
    auto next = std::make_shared<Playback>(job->entry, optionsCopy, targetSeconds, maxSide);
    next->duration = dur;
    next->frame.store(frame);
    playback = next;
    ended = false;
    start();
    notify();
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
      bool wake = false;
      if (m_state->options.autoplay != options.autoplay) {
        m_state->playback->paused = !options.autoplay;
        wake = true;
      }
      if (m_state->playback->loop != options.loop) {
        m_state->playback->loop = options.loop;
        wake = true;
      }
      if (m_state->playback->sound != options.sound) {
        m_state->playback->sound = options.sound;
        wake = true;
      }
      m_state->options = options;
      if (wake) {
        m_state->playback->wake();
      }
      return;
    }
  }
  clear();
  m_state->options = options;
  m_state->playback = std::make_shared<Playback>(*entry, options, 0.0, m_state->maxSide);
  m_state->start();
#else
  (void)entry;
  (void)options;
#endif
}

void luciole::PreviewVideo::clear() {
  m_state->ended = false;
  m_state->lastDuration = 0.0;
  if (const auto job = std::exchange(m_state->playback, {})) {
    job->cancel.cancel();
    job->wake();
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
      m_state->restartAt(job, 0.0, true);
    } else {
      job->paused = !job->paused;
      job->wake();
      m_state->notify();
    }
  }
}

double luciole::PreviewVideo::position() const {
  if (const auto& job = m_state->playback) {
    return std::max(0.0, job->position.load());
  }
  return 0.0;
}

double luciole::PreviewVideo::duration() const {
  if (const auto& job = m_state->playback) {
    return std::max(0.0, job->duration.load());
  }
  return 0.0;
}

double luciole::PreviewVideo::progress() const {
  const double dur = duration();
  return dur > 0.0 ? std::clamp(position() / dur, 0.0, 1.0) : 0.0;
}

void luciole::PreviewVideo::seek(double fraction, bool exact) {
#if LUCIOLE_HAVE_MPV
  if (const auto& job = m_state->playback) {
    fraction = std::clamp(std::isfinite(fraction) ? fraction : 0.0, 0.0, 1.0);
    const double dur = job->duration.load();
    const double targetSeconds = dur > 0.0 ? fraction * std::max(0.0, dur - 0.05) : 0.0;
    if (m_state->ended) {
      m_state->restartAt(job, targetSeconds, false);
      return;
    }
    if (dur > 0.0) {
      job->position = fraction * dur;
    }
    job->seekInFlight = true;
    {
      std::lock_guard lock(job->mutex);
      job->pendingSeek.relativeSeconds = 0.0;
      job->pendingSeek.exact = exact;
      if (dur > 0.0) {
        job->pendingSeek.absoluteSeconds = targetSeconds;
        job->pendingSeek.absoluteFraction.reset();
      } else {
        job->pendingSeek.absoluteFraction = fraction;
        job->pendingSeek.absoluteSeconds.reset();
      }
    }
    job->wake();
    m_state->notify();
  }
#else
  (void)fraction;
  (void)exact;
#endif
}

void luciole::PreviewVideo::seekBy(double seconds) {
#if LUCIOLE_HAVE_MPV
  if (const auto& job = m_state->playback; job && std::isfinite(seconds) && seconds != 0.0) {
    const double dur = job->duration.load();
    if (m_state->ended) {
      if (dur > 0.0) {
        const double target = std::clamp(dur + seconds, 0.0, std::max(0.0, dur - 0.05));
        m_state->restartAt(job, target, false);
      } else {
        m_state->restartAt(job, 0.0, false);
      }
      return;
    }
    if (dur > 0.0) {
      const double target = std::clamp(job->position.load() + seconds, 0.0, std::max(0.0, dur - 0.05));
      job->position = target;
      job->seekInFlight = true;
      {
        std::lock_guard lock(job->mutex);
        job->pendingSeek.absoluteSeconds = target;
        job->pendingSeek.absoluteFraction.reset();
        job->pendingSeek.relativeSeconds = 0.0;
        job->pendingSeek.exact = true;
      }
    } else {
      job->seekInFlight = true;
      {
        std::lock_guard lock(job->mutex);
        job->pendingSeek.relativeSeconds += seconds;
        job->pendingSeek.absoluteSeconds.reset();
        job->pendingSeek.absoluteFraction.reset();
        job->pendingSeek.exact = true;
      }
    }
    job->wake();
    m_state->notify();
  }
#else
  (void)seconds;
#endif
}

void luciole::PreviewVideo::setMaxResolution(int longestSide) {
  longestSide = std::clamp(longestSide, 64, 1920);
  if (m_state->maxSide == longestSide) {
    return;
  }
  m_state->maxSide = longestSide;
#if LUCIOLE_HAVE_MPV
  if (const auto& job = m_state->playback) {
    job->maxSide = longestSide;
    job->rerender = true;
    job->wake();
  }
#endif
}
