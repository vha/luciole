#pragma once

#include "render/scene/node.h"

#include <cstdint>
#include <functional>

class Glyph;
class InputArea;
class Label;
class RectNode;
class Renderer;

// Bottom overlay controls for a playing video preview: play/pause, tabular time readout, scrubbable seek track,
// and mute toggle. Visual children are non-hit-testable so hover stays continuous with zero flicker.
class VideoSeekBar final : public Node {
public:
  VideoSeekBar();

  void setOnSeek(std::function<void(double fraction, bool exact)> callback);
  void setOnSeekBy(std::function<void(double seconds)> callback);
  void setOnTogglePlayback(std::function<void()> callback);
  void setOnToggleSound(std::function<void()> callback);
  void setOnToggleFullscreen(std::function<void()> callback);
  void setOnMenu(std::function<void(float sceneX, float sceneY, std::uint32_t serial)> callback);
  void setOnHoverChanged(std::function<void()> callback);
  void setOnFocusChanged(std::function<void()> callback);
  // Called whenever the smooth fade-in/out opacity changes (0-1), so the host can sync its bottom image scrim.
  void setOnRevealChanged(std::function<void(float reveal)> callback);

  void setPlaybackState(double position, double duration, bool paused, bool sound);
  void setFullscreen(bool fullscreen);
  void setRevealed(bool revealed);
  void setKeyboardFocused(bool keyboardFocused);
  void resetHover();

  // Positions the overlay along the bottom of a video of this size.
  void place(Renderer& renderer, float width, float height);

  [[nodiscard]] bool containsPointer() const noexcept;
  [[nodiscard]] bool dragging() const noexcept;
  [[nodiscard]] bool focused() const noexcept;
  [[nodiscard]] float reveal() const noexcept { return m_reveal; }

private:
  void doLayout(Renderer& renderer) override;
  void updateVisuals();
  void updateTrackGeometry();
  void layoutControls(Renderer& renderer);
  void setTrackExpanded(bool expanded);
  void seekFromLocalX(float localX, bool exact);
  void notifyHover();
  void notifyFocus();
  void applyReveal(float value);
  void applyTrackExpansion(float value);
  enum class ButtonAction : std::uint8_t { Play, Mute, Fullscreen };
  void wireButtonArea(InputArea* area, ButtonAction action);

  InputArea* m_backdropArea = nullptr;
  Node* m_bar = nullptr;

  InputArea* m_playArea = nullptr;
  RectNode* m_playBg = nullptr;
  Glyph* m_playGlyph = nullptr;

  Label* m_timeLabel = nullptr;
  Label* m_durationLabel = nullptr;

  InputArea* m_trackArea = nullptr;
  RectNode* m_track = nullptr;
  RectNode* m_hoverFill = nullptr;
  RectNode* m_fill = nullptr;
  RectNode* m_thumb = nullptr;

  InputArea* m_muteArea = nullptr;
  RectNode* m_muteBg = nullptr;
  Glyph* m_muteGlyph = nullptr;

  InputArea* m_fullscreenArea = nullptr;
  RectNode* m_fullscreenBg = nullptr;
  Glyph* m_fullscreenGlyph = nullptr;

  std::function<void(double, bool)> m_onSeek;
  std::function<void(double)> m_onSeekBy;
  std::function<void()> m_onTogglePlayback;
  std::function<void()> m_onToggleSound;
  std::function<void()> m_onToggleFullscreen;
  std::function<void(float, float, std::uint32_t)> m_onMenu;
  std::function<void()> m_onHoverChanged;
  std::function<void()> m_onFocusChanged;
  std::function<void(float)> m_onRevealChanged;

  double m_position = 0.0;
  double m_duration = 0.0;
  float m_hoverProgress = -1.0F;
  float m_width = 0.0F;
  float m_height = 0.0F;
  float m_trackX = 0.0F;
  float m_trackY = 0.0F;
  float m_trackW = 0.0F;
  float m_reveal = 0.0F;
  float m_trackExpansion = 0.0F;
  std::uint32_t m_revealAnim = 0;
  std::uint32_t m_expandAnim = 0;
  bool m_targetRevealed = false;
  bool m_targetExpanded = false;
  bool m_keyboardFocused = false;
  bool m_paused = false;
  bool m_sound = false;
  bool m_fullscreen = false;
  bool m_showPlay = false;
  bool m_showMute = false;
  bool m_showFullscreen = false;
  bool m_showTime = false;
  bool m_showDuration = false;
  std::string m_timeText;
  std::string m_durationText;
  std::string m_timeMeasureKey;
  float m_cachedTimeWidth = 0.0F;
  float m_cachedDurationWidth = 0.0F;
  Renderer* m_renderer = nullptr;
};
