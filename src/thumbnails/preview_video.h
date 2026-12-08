#pragma once

#include "model/directory_options.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace luciole {
  struct DirectoryEntry;

  struct VideoPreviewFrame {
    int width;
    int height;
    std::vector<std::uint8_t> pixels;
  };

  // One selected local video. The worker keeps only the newest frame and stops when the pane clears the source.
  class PreviewVideo {
  public:
    PreviewVideo();
    ~PreviewVideo();
    PreviewVideo(const PreviewVideo&) = delete;
    PreviewVideo& operator=(const PreviewVideo&) = delete;

    static bool available();
    void show(const DirectoryEntry* entry, VideoPreviewOptions options);
    void clear();
    void setChangedCallback(std::function<void()> callback);
    std::shared_ptr<const VideoPreviewFrame> frame() const;
    bool paused() const;
    void togglePause();

  private:
    struct State;
    std::shared_ptr<State> m_state;
  };
} // namespace luciole
