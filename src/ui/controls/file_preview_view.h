#pragma once

#include "model/directory_options.h"
#include "thumbnails/preview_service.h"
#include "thumbnails/preview_video.h"
#include "ui/browser/file_icon.h"
#include "ui/controls/flex.h"
#include "ui/signal.h"

class Label;
class Button;
class ScrollView;
class FileMetadataView;
class SelectableLabel;
class PreviewVideoImage;
class RectNode;
class InputArea;

// Full-window black overlay hosting a playing video with the same seek/play/mute/fullscreen controls.
class VideoFullscreenView final : public Node {
public:
  using VideoMenuCallback = std::function<void(float, float, std::uint32_t)>;
  VideoFullscreenView(
      std::function<void()> togglePlayback, std::function<void(double fraction, bool exact)> seek,
      std::function<void(double seconds)> seekBy, std::function<void()> toggleSound,
      std::function<void()> toggleFullscreen, VideoMenuCallback videoMenu
  );
  bool setVideoFrame(
      Renderer& renderer, std::shared_ptr<const luciole::VideoPreviewFrame> frame, bool paused, double position,
      double duration, bool sound
  );
  void arrangeFullscreen(Renderer& renderer, const LayoutRect& rect);
  bool key(std::uint32_t sym, std::uint32_t modifiers);
  InputArea* focusArea() const noexcept;

private:
  RectNode* m_backdrop = nullptr;
  InputArea* m_backdropArea = nullptr;
  PreviewVideoImage* m_video = nullptr;
};

class FilePreviewView final : public Flex {
public:
  using VideoMenuCallback = std::function<void(float, float, std::uint32_t)>;
  // `quick` builds the quick preview dialog (dialog chrome, the file name as title, Open as the primary action);
  // otherwise the flush docked pane. Both show the file facts in a Details card.
  FilePreviewView(
      luciole::FileIconCache& icons, bool quick, std::function<void()> close, std::function<void()> open,
      std::function<void()> openWith, std::function<void()> toggleExpanded, std::function<void()> togglePlayback = {},
      VideoMenuCallback videoMenu = {}
  );
  // Returns whether the video frame changed size or visibility.
  bool setVideoFrame(
      Renderer& renderer, std::shared_ptr<const luciole::VideoPreviewFrame> frame, bool paused, double position = 0.0,
      double duration = 0.0, bool sound = false
  );
  // Controls wired to the video preview overlay and keyboard shortcuts.
  void setOnVideoSeek(
      std::function<void(double fraction, bool exact)> seek, std::function<void(double seconds)> seekBy,
      std::function<void()> toggleSound = {}, std::function<void()> toggleFullscreen = {}
  );
  void sync(
      const luciole::PreviewSnapshot& snapshot, float width, float height, std::string_view typeLabel = {},
      luciole::TimeFormat timeFormat = luciole::TimeFormat::Hour24, bool expanded = false
  );
  // False while the image row is hidden (no selection, or a text preview); only then may its texture be released.
  [[nodiscard]] bool showsImage() const;
  void clear(Renderer& renderer);
  bool selectionKey(std::uint32_t sym, std::uint32_t modifiers);

private:
  void updateTextHighlights();
  std::unique_ptr<Flex> makeDetailsCard();
  void toggleDetails();

  luciole::FileIcon* m_image;
  PreviewVideoImage* m_videoImage = nullptr;
  Label *m_heading, *m_name, *m_status;
  SelectableLabel* m_text;
  FileMetadataView* m_metadata;
  Button* m_expandPreview = nullptr;
  bool m_expanded = false;
  Flex *m_details, *m_detailsBody, *m_stage, *m_page, *m_statusPill;
  Button* m_detailsToggle;
  Button *m_open, *m_openWith;
  ScrollView *m_scroll, *m_textScroll;
  std::string m_location;
  bool m_quick;
  std::shared_ptr<const std::vector<luciole::PreviewHighlightSpan>> m_highlights;
  std::string m_sourceText;
  Signal<>::ScopedConnection m_paletteConn;
};
