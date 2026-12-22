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
    // Playback position and duration in seconds; 0 while unknown.
    double position() const;
    double duration() const;
    // Playback position as a fraction (0-1) of the duration; 0 while unknown.
    double progress() const;
    // Jumps to a fraction (0-1) of the duration, or by a number of seconds (negative goes back).
    // When `exact` is false, mpv may snap to a nearby keyframe for smoother scrubbing during drag.
    void seek(double fraction, bool exact = true);
    void seekBy(double seconds);
    // Longest side (in pixels) used when rendering frames; clamped to [64, 1920].
    void setMaxResolution(int longestSide);

  private:
    struct State;
    std::shared_ptr<State> m_state;
  };
} // namespace luciole
