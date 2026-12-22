#include "ui/controls/video_seek_bar.h"

#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/animation/animation_manager.h"
#include "render/core/render_styles.h"
#include "render/scene/input_area.h"
#include "render/scene/rect_node.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <linux/input-event-codes.h>
#include <memory>
#include <wayland-client-protocol.h>

namespace {
  constexpr float kOverlayHeight = 40.0F;
  constexpr float kRowHeight = 28.0F;
  constexpr float kBottomInset = 5.0F;
  constexpr float kPaddingH = 8.0F;
  constexpr float kGap = 6.0F;
  constexpr float kButtonSize = 26.0F;
  constexpr float kGlyphSize = 14.0F;
  constexpr float kTrackPadH = 4.0F;
  constexpr float kTrackHeightIdle = 3.0F;
  constexpr float kTrackHeightActive = 5.0F;
  constexpr float kThumbSizeIdle = 9.0F;
  constexpr float kThumbSizeActive = 13.0F;
  constexpr float kRevealInMs = 130.0F;
  constexpr float kRevealOutMs = 200.0F;
  constexpr float kExpandMs = 120.0F;
  constexpr float kMinWidthForButtons = 160.0F;
  constexpr float kMinWidthForTime = 212.0F;
  constexpr float kMinWidthForDuration = 264.0F;

  RoundedRectStyle solid(const Color& fill, float radius) {
    RoundedRectStyle style;
    style.fill = fill;
    style.border = fill;
    style.fillMode = FillMode::Solid;
    style.radius = radius;
    style.softness = 1.0F;
    style.borderWidth = 0.0F;
    return style;
  }

  std::string formatTime(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
      seconds = 0.0;
    }
    const auto total = static_cast<std::int64_t>(std::floor(seconds + 0.001));
    const auto hours = total / 3600;
    const auto minutes = (total % 3600) / 60;
    const auto secs = total % 60;
    if (hours > 0) {
      return std::format("{}:{:02}:{:02}", hours, minutes, secs);
    }
    return std::format("{}:{:02}", minutes, secs);
  }

  std::string reserveKeyForDuration(double duration) {
    if (duration >= 36000.0) {
      return "00:00:00";
    }
    if (duration >= 3600.0) {
      return "0:00:00";
    }
    if (duration >= 600.0) {
      return "00:00";
    }
    return "0:00";
  }

  void configureTimeLabel(Label& label, float alpha) {
    label.setFontSize(Style::fontSizeMini);
    label.setFontWeight(FontWeight::Medium);
    label.setFontFeatures("tnum=1");
    label.setMaxLines(1);
    label.setColor(Color{1.0F, 1.0F, 1.0F, alpha});
    label.setShadow(Color{0.0F, 0.0F, 0.0F, 0.65F}, 0.0F, 1.0F);
    label.setHitTestVisible(false);
  }

  void configureOverlayArea(InputArea& area) {
    area.setParticipatesInLayout(false);
    area.setFocusable(true);
    area.setTabStop(false);
    area.setRetainsFocusOnPointerRelease(true);
    area.setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
  }
} // namespace

VideoSeekBar::VideoSeekBar() {
  // Backdrop catches clicks/hover in gaps between controls so moving over the overlay never flickers or pauses.
  auto backdrop = std::make_unique<InputArea>();
  m_backdropArea = backdrop.get();
  configureOverlayArea(*backdrop);
  backdrop->setOnEnter([this](const InputArea::PointerData&) { notifyHover(); });
  backdrop->setOnLeave([this] { notifyHover(); });
  backdrop->setOnFocusGain([this] { notifyFocus(); });
  backdrop->setOnFocusLoss([this] { notifyFocus(); });
  backdrop->setOnKeyboardModalityChange([this] { notifyFocus(); });
  backdrop->setOnClick([this](const InputArea::PointerData& data) {
    if (data.button == BTN_RIGHT && m_onMenu) {
      m_onMenu(data.sceneX, data.sceneY, data.serial);
    }
  });
  addChild(std::move(backdrop));

  auto bar = std::make_unique<Node>();
  bar->setHitTestVisible(false);
  bar->setOpacity(0.0F);
  bar->setVisible(false);
  m_bar = addChild(std::move(bar));

  // Visual layers (all non-hit-testable so hover stays uninterrupted across the interactive areas).
  m_playBg = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_playBg->setHitTestVisible(false);
  auto playGlyph = std::make_unique<Glyph>();
  playGlyph->setGlyph("player-pause-filled");
  playGlyph->setGlyphSize(kGlyphSize);
  playGlyph->setColor(Color{1.0F, 1.0F, 1.0F, 0.95F});
  playGlyph->setShadow(Color{0.0F, 0.0F, 0.0F, 0.5F}, 0.0F, 1.0F);
  playGlyph->setHitTestVisible(false);
  m_playGlyph = static_cast<Glyph*>(m_bar->addChild(std::move(playGlyph)));

  auto timeLabel = std::make_unique<Label>();
  configureTimeLabel(*timeLabel, 0.95F);
  timeLabel->setTextAlign(TextAlign::Start);
  m_timeLabel = static_cast<Label*>(m_bar->addChild(std::move(timeLabel)));

  auto durationLabel = std::make_unique<Label>();
  configureTimeLabel(*durationLabel, 0.72F);
  durationLabel->setTextAlign(TextAlign::End);
  m_durationLabel = static_cast<Label*>(m_bar->addChild(std::move(durationLabel)));

  m_track = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_track->setHitTestVisible(false);
  m_hoverFill = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_hoverFill->setHitTestVisible(false);
  m_hoverFill->setVisible(false);
  m_fill = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_fill->setHitTestVisible(false);
  m_thumb = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_thumb->setHitTestVisible(false);

  m_muteBg = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_muteBg->setHitTestVisible(false);
  auto muteGlyph = std::make_unique<Glyph>();
  muteGlyph->setGlyph("volume-off");
  muteGlyph->setGlyphSize(kGlyphSize);
  muteGlyph->setColor(Color{1.0F, 1.0F, 1.0F, 0.92F});
  muteGlyph->setShadow(Color{0.0F, 0.0F, 0.0F, 0.5F}, 0.0F, 1.0F);
  muteGlyph->setHitTestVisible(false);
  m_muteGlyph = static_cast<Glyph*>(m_bar->addChild(std::move(muteGlyph)));

  m_fullscreenBg = static_cast<RectNode*>(m_bar->addChild(std::make_unique<RectNode>()));
  m_fullscreenBg->setHitTestVisible(false);
  auto fullscreenGlyph = std::make_unique<Glyph>();
  fullscreenGlyph->setGlyph("arrows-maximize");
  fullscreenGlyph->setGlyphSize(kGlyphSize);
  fullscreenGlyph->setColor(Color{1.0F, 1.0F, 1.0F, 0.92F});
  fullscreenGlyph->setShadow(Color{0.0F, 0.0F, 0.0F, 0.5F}, 0.0F, 1.0F);
  fullscreenGlyph->setHitTestVisible(false);
  m_fullscreenGlyph = static_cast<Glyph*>(m_bar->addChild(std::move(fullscreenGlyph)));

  // Interactive areas sit on top of the visual bar so every click/hover hits its control cleanly.
  auto playArea = std::make_unique<InputArea>();
  m_playArea = playArea.get();
  wireButtonArea(m_playArea, ButtonAction::Play);
  m_playArea->setTooltip(i18n::tr("preview.video.pause"));
  addChild(std::move(playArea));

  auto trackArea = std::make_unique<InputArea>();
  m_trackArea = trackArea.get();
  configureOverlayArea(*trackArea);
  trackArea->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
  trackArea->setOnEnter([this](const InputArea::PointerData& data) {
    if (m_trackW > 0.0F) {
      const float raw = std::clamp((data.localX - kTrackPadH) / m_trackW, 0.0F, 1.0F);
      m_hoverProgress = Style::rtl() ? 1.0F - raw : raw;
    }
    setTrackExpanded(true);
    updateTrackGeometry();
    notifyHover();
  });
  trackArea->setOnLeave([this] {
    m_hoverProgress = -1.0F;
    setTrackExpanded(m_trackArea->pressed() || m_keyboardFocused);
    updateTrackGeometry();
    notifyHover();
  });
  trackArea->setOnPress([this](const InputArea::PointerData& data) {
    if (data.button == BTN_RIGHT) {
      if (!data.pressed && m_onMenu) {
        m_onMenu(data.sceneX, data.sceneY, data.serial);
      }
      return;
    }
    if (data.button != BTN_LEFT) {
      return;
    }
    if (data.pressed) {
      setTrackExpanded(true);
      seekFromLocalX(data.localX, false);
    } else {
      seekFromLocalX(data.localX, true);
      setTrackExpanded(m_trackArea->hovered() || m_keyboardFocused);
    }
    updateVisuals();
  });
  trackArea->setOnMotion([this](const InputArea::PointerData& data) {
    if (m_trackW > 0.0F) {
      const float raw = std::clamp((data.localX - kTrackPadH) / m_trackW, 0.0F, 1.0F);
      m_hoverProgress = Style::rtl() ? 1.0F - raw : raw;
    }
    if (m_trackArea->pressed()) {
      seekFromLocalX(data.localX, false);
    } else {
      updateTrackGeometry();
    }
  });
  trackArea->setOnAxisHandler([this](const InputArea::PointerData& data) {
    if (!m_onSeekBy || data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
      return false;
    }
    const float steps = data.scrollSteps();
    if (steps != 0.0F) {
      m_onSeekBy(-static_cast<double>(steps) * 5.0);
    }
    return true;
  });
  trackArea->setOnFocusGain([this] { notifyFocus(); });
  trackArea->setOnFocusLoss([this] { notifyFocus(); });
  trackArea->setOnKeyboardModalityChange([this] { notifyFocus(); });
  addChild(std::move(trackArea));

  auto muteArea = std::make_unique<InputArea>();
  m_muteArea = muteArea.get();
  wireButtonArea(m_muteArea, ButtonAction::Mute);
  m_muteArea->setTooltip(i18n::tr("preview.video.sound"));
  addChild(std::move(muteArea));

  auto fullscreenArea = std::make_unique<InputArea>();
  m_fullscreenArea = fullscreenArea.get();
  wireButtonArea(m_fullscreenArea, ButtonAction::Fullscreen);
  m_fullscreenArea->setTooltip(i18n::tr("shortcuts.command.fullscreen"));
  addChild(std::move(fullscreenArea));

  updateVisuals();
}

void VideoSeekBar::wireButtonArea(InputArea* area, ButtonAction action) {
  configureOverlayArea(*area);
  area->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
  area->setOnEnter([this](const InputArea::PointerData&) {
    updateVisuals();
    notifyHover();
  });
  area->setOnLeave([this] {
    updateVisuals();
    notifyHover();
  });
  area->setOnPress([this](const InputArea::PointerData&) { updateVisuals(); });
  area->setOnClick([this, action](const InputArea::PointerData& data) {
    if (data.button == BTN_RIGHT) {
      if (m_onMenu) {
        m_onMenu(data.sceneX, data.sceneY, data.serial);
      }
      return;
    }
    if (data.button == BTN_LEFT) {
      if (action == ButtonAction::Play && m_onTogglePlayback) {
        m_onTogglePlayback();
      } else if (action == ButtonAction::Mute && m_onToggleSound) {
        m_onToggleSound();
      } else if (action == ButtonAction::Fullscreen && m_onToggleFullscreen) {
        m_onToggleFullscreen();
      }
    }
    updateVisuals();
  });
  area->setOnFocusGain([this] { notifyFocus(); });
  area->setOnFocusLoss([this] { notifyFocus(); });
  area->setOnKeyboardModalityChange([this] { notifyFocus(); });
}

void VideoSeekBar::setOnSeek(std::function<void(double, bool)> callback) { m_onSeek = std::move(callback); }
void VideoSeekBar::setOnSeekBy(std::function<void(double)> callback) { m_onSeekBy = std::move(callback); }
void VideoSeekBar::setOnTogglePlayback(std::function<void()> callback) { m_onTogglePlayback = std::move(callback); }
void VideoSeekBar::setOnToggleSound(std::function<void()> callback) { m_onToggleSound = std::move(callback); }
void VideoSeekBar::setOnToggleFullscreen(std::function<void()> callback) { m_onToggleFullscreen = std::move(callback); }
void VideoSeekBar::setOnMenu(std::function<void(float, float, std::uint32_t)> callback) {
  m_onMenu = std::move(callback);
}
void VideoSeekBar::setOnHoverChanged(std::function<void()> callback) { m_onHoverChanged = std::move(callback); }
void VideoSeekBar::setOnFocusChanged(std::function<void()> callback) { m_onFocusChanged = std::move(callback); }
void VideoSeekBar::setOnRevealChanged(std::function<void(float)> callback) { m_onRevealChanged = std::move(callback); }

void VideoSeekBar::setPlaybackState(double position, double duration, bool paused, bool sound) {
  bool layoutNeeded = false;
  bool visualNeeded = false;

  if (paused != m_paused) {
    m_paused = paused;
    m_playGlyph->setGlyph(paused ? "player-play-filled" : "player-pause-filled");
    m_playArea->setTooltip(i18n::tr(paused ? "preview.video.play" : "preview.video.pause"));
    visualNeeded = true;
  }
  if (sound != m_sound) {
    m_sound = sound;
    m_muteGlyph->setGlyph(sound ? "volume" : "volume-off");
    visualNeeded = true;
  }

  duration = std::isfinite(duration) && duration > 0.0 ? duration : 0.0;
  position = std::isfinite(position) && position > 0.0 ? position : 0.0;
  if (duration > 0.0) {
    position = std::min(position, duration);
  }

  const bool durChanged = std::abs(duration - m_duration) > 0.05;
  const bool posChanged = std::abs(position - m_position) > 0.01;
  if (durChanged) {
    m_duration = duration;
    const auto key = reserveKeyForDuration(duration);
    if (key != m_timeMeasureKey) {
      m_timeMeasureKey = key;
      m_cachedTimeWidth = 0.0F;
      m_cachedDurationWidth = 0.0F;
      layoutNeeded = true;
    }
    const auto text = duration > 0.0 ? formatTime(duration) : "--:--";
    if (text != m_durationText) {
      m_durationText = text;
      m_durationLabel->setText(m_durationText);
    }
  }
  if (!m_trackArea->pressed() && (posChanged || durChanged)) {
    m_position = position;
    const auto text = duration > 0.0 ? formatTime(position) : formatTime(0.0);
    if (text != m_timeText) {
      m_timeText = text;
      m_timeLabel->setText(m_timeText);
    }
    visualNeeded = true;
  }

  if (layoutNeeded && m_renderer != nullptr && m_width > 0.0F) {
    layoutControls(*m_renderer);
  } else if (visualNeeded) {
    updateTrackGeometry();
  }
}

void VideoSeekBar::setFullscreen(bool fullscreen) {
  if (m_fullscreen == fullscreen) {
    return;
  }
  m_fullscreen = fullscreen;
  m_fullscreenGlyph->setGlyph(fullscreen ? "arrows-minimize" : "arrows-maximize");
  updateVisuals();
}

void VideoSeekBar::setRevealed(bool revealed) {
  if (revealed == m_targetRevealed && (m_revealAnim != 0 || m_reveal == (revealed ? 1.0F : 0.0F))) {
    return;
  }
  m_targetRevealed = revealed;
  const float target = revealed ? 1.0F : 0.0F;
  if (revealed) {
    m_bar->setVisible(true);
  }
  AnimationManager* animations = animationManager();
  if (m_revealAnim != 0 && animations != nullptr) {
    animations->cancel(m_revealAnim);
    m_revealAnim = 0;
  }
  if (std::abs(m_reveal - target) < 0.001F || animations == nullptr) {
    applyReveal(target);
    return;
  }
  const float duration = revealed ? kRevealInMs : kRevealOutMs;
  m_revealAnim = animations->animate(
      m_reveal, target, duration, Easing::EaseOutCubic, [this](float value) { applyReveal(value); },
      [this] { m_revealAnim = 0; }, this
  );
  markPaintDirty();
}

void VideoSeekBar::setKeyboardFocused(bool keyboardFocused) {
  if (m_keyboardFocused == keyboardFocused) {
    return;
  }
  m_keyboardFocused = keyboardFocused;
  setTrackExpanded(keyboardFocused || m_trackArea->hovered() || m_trackArea->pressed());
  updateTrackGeometry();
}

void VideoSeekBar::resetHover() {
  m_hoverProgress = -1.0F;
  setTrackExpanded(m_keyboardFocused);
  updateVisuals();
}

void VideoSeekBar::setTrackExpanded(bool expanded) {
  if (expanded == m_targetExpanded && (m_expandAnim != 0 || m_trackExpansion == (expanded ? 1.0F : 0.0F))) {
    return;
  }
  m_targetExpanded = expanded;
  const float target = expanded ? 1.0F : 0.0F;
  AnimationManager* animations = animationManager();
  if (m_expandAnim != 0 && animations != nullptr) {
    animations->cancel(m_expandAnim);
    m_expandAnim = 0;
  }
  if (std::abs(m_trackExpansion - target) < 0.001F || animations == nullptr) {
    applyTrackExpansion(target);
    return;
  }
  m_expandAnim = animations->animate(
      m_trackExpansion, target, kExpandMs, Easing::EaseOutCubic, [this](float value) { applyTrackExpansion(value); },
      [this] { m_expandAnim = 0; }, this
  );
  markPaintDirty();
}

void VideoSeekBar::applyReveal(float value) {
  m_reveal = std::clamp(value, 0.0F, 1.0F);
  m_bar->setOpacity(m_reveal);
  const bool shown = m_reveal > 0.001F || m_targetRevealed;
  if (m_bar->visible() != shown) {
    m_bar->setVisible(shown);
  }
  if (m_onRevealChanged) {
    m_onRevealChanged(m_reveal);
  }
  markPaintDirty();
}

void VideoSeekBar::applyTrackExpansion(float value) {
  m_trackExpansion = std::clamp(value, 0.0F, 1.0F);
  updateTrackGeometry();
}

bool VideoSeekBar::containsPointer() const noexcept {
  return (m_backdropArea != nullptr && m_backdropArea->hovered())
      || (m_playArea != nullptr && m_playArea->hovered())
      || (m_trackArea != nullptr && m_trackArea->hovered())
      || (m_muteArea != nullptr && m_muteArea->hovered())
      || (m_fullscreenArea != nullptr && m_fullscreenArea->hovered());
}

bool VideoSeekBar::dragging() const noexcept { return m_trackArea != nullptr && m_trackArea->pressed(); }

bool VideoSeekBar::focused() const noexcept {
  return (m_backdropArea != nullptr && m_backdropArea->focused())
      || (m_playArea != nullptr && m_playArea->focused())
      || (m_trackArea != nullptr && m_trackArea->focused())
      || (m_muteArea != nullptr && m_muteArea->focused())
      || (m_fullscreenArea != nullptr && m_fullscreenArea->focused());
}

void VideoSeekBar::notifyHover() {
  if (m_onHoverChanged) {
    m_onHoverChanged();
  }
}

void VideoSeekBar::notifyFocus() {
  if (m_onFocusChanged) {
    m_onFocusChanged();
  }
}

void VideoSeekBar::seekFromLocalX(float localX, bool exact) {
  if (m_trackW <= 0.0F) {
    return;
  }
  const double raw = std::clamp((localX - kTrackPadH) / m_trackW, 0.0F, 1.0F);
  const double fraction = Style::rtl() ? 1.0 - raw : raw;
  if (m_duration > 0.0) {
    m_position = fraction * m_duration;
    const auto text = formatTime(m_position);
    if (text != m_timeText) {
      m_timeText = text;
      m_timeLabel->setText(m_timeText);
    }
  }
  updateTrackGeometry();
  if (m_onSeek) {
    m_onSeek(fraction, exact);
  }
}

void VideoSeekBar::place(Renderer& renderer, float width, float height) {
  m_renderer = &renderer;
  const bool changed = std::abs(width - m_width) > 0.25F || std::abs(height - m_height) > 0.25F;
  m_width = width;
  m_height = height;
  const float strip = std::min(kOverlayHeight, height);
  setPosition(0.0F, height - strip);
  setFrameSize(width, strip);
  m_backdropArea->setPosition(0.0F, 0.0F);
  m_backdropArea->setFrameSize(width, strip);
  if (changed || m_cachedTimeWidth <= 0.0F) {
    layoutControls(renderer);
  } else {
    updateVisuals();
  }
}

void VideoSeekBar::doLayout(Renderer& renderer) {
  m_renderer = &renderer;
  if (m_width > 0.0F && m_height > 0.0F) {
    layoutControls(renderer);
  }
}

void VideoSeekBar::layoutControls(Renderer& renderer) {
  const float strip = std::min(kOverlayHeight, m_height);
  const float rowY = std::max(0.0F, strip - kBottomInset - kRowHeight);
  const float buttonY = rowY + (kRowHeight - kButtonSize) * 0.5F;

  if (m_timeText.empty()) {
    m_timeText = formatTime(m_position);
    m_timeLabel->setText(m_timeText);
  }
  if (m_durationText.empty()) {
    m_durationText = m_duration > 0.0 ? formatTime(m_duration) : "--:--";
    m_durationLabel->setText(m_durationText);
  }

  if (m_cachedTimeWidth <= 0.0F || m_cachedDurationWidth <= 0.0F) {
    const auto savedTime = m_timeText;
    const auto savedDur = m_durationText;
    const auto key = m_timeMeasureKey.empty() ? "0:00" : m_timeMeasureKey;
    m_timeLabel->setMaxWidth(0.0F);
    m_durationLabel->setMaxWidth(0.0F);
    m_timeLabel->setText(key);
    m_durationLabel->setText(key);
    m_timeLabel->measure(renderer);
    m_durationLabel->measure(renderer);
    m_cachedTimeWidth = std::ceil(std::max(26.0F, m_timeLabel->width()));
    m_cachedDurationWidth = std::ceil(std::max(26.0F, m_durationLabel->width()));
    m_timeLabel->setText(savedTime);
    m_durationLabel->setText(savedDur);
  }

  m_showPlay = m_width >= kMinWidthForButtons;
  m_showFullscreen = m_width >= kMinWidthForButtons && m_onToggleFullscreen != nullptr;
  m_showMute = m_width >= kMinWidthForButtons && m_onToggleSound != nullptr;
  m_showTime = m_width >= kMinWidthForTime;
  m_showDuration = m_width >= kMinWidthForDuration && m_duration > 0.0;

  m_playBg->setVisible(m_showPlay);
  m_playGlyph->setVisible(m_showPlay);
  m_playArea->setVisible(m_showPlay);
  m_fullscreenBg->setVisible(m_showFullscreen);
  m_fullscreenGlyph->setVisible(m_showFullscreen);
  m_fullscreenArea->setVisible(m_showFullscreen);
  m_muteBg->setVisible(m_showMute);
  m_muteGlyph->setVisible(m_showMute);
  m_muteArea->setVisible(m_showMute);
  m_timeLabel->setVisible(m_showTime);
  m_durationLabel->setVisible(m_showDuration);

  float left = kPaddingH;
  float right = m_width - kPaddingH;
  const bool rtl = Style::rtl();

  const auto placeLeft = [&](float w) -> float {
    const float x = rtl ? right - w : left;
    if (rtl) {
      right -= w + kGap;
    } else {
      left += w + kGap;
    }
    return x;
  };
  const auto placeRight = [&](float w) -> float {
    const float x = rtl ? left : right - w;
    if (rtl) {
      left += w + kGap;
    } else {
      right -= w + kGap;
    }
    return x;
  };

  if (m_showPlay) {
    const float x = placeLeft(kButtonSize);
    m_playBg->setPosition(x, buttonY);
    m_playBg->setFrameSize(kButtonSize, kButtonSize);
    m_playGlyph->arrange(renderer, {x, buttonY, kButtonSize, kButtonSize});
    m_playArea->setPosition(x, buttonY);
    m_playArea->setFrameSize(kButtonSize, kButtonSize);
  }
  if (m_showTime) {
    const float x = placeLeft(m_cachedTimeWidth);
    m_timeLabel->setMaxWidth(m_cachedTimeWidth);
    m_timeLabel->measure(renderer);
    const float h = m_timeLabel->height();
    const float y = rowY + (kRowHeight - h) * 0.5F;
    m_timeLabel->arrange(renderer, {x, y, m_cachedTimeWidth, h});
  }
  if (m_showFullscreen) {
    const float x = placeRight(kButtonSize);
    m_fullscreenBg->setPosition(x, buttonY);
    m_fullscreenBg->setFrameSize(kButtonSize, kButtonSize);
    m_fullscreenGlyph->arrange(renderer, {x, buttonY, kButtonSize, kButtonSize});
    m_fullscreenArea->setPosition(x, buttonY);
    m_fullscreenArea->setFrameSize(kButtonSize, kButtonSize);
  }
  if (m_showMute) {
    const float x = placeRight(kButtonSize);
    m_muteBg->setPosition(x, buttonY);
    m_muteBg->setFrameSize(kButtonSize, kButtonSize);
    m_muteGlyph->arrange(renderer, {x, buttonY, kButtonSize, kButtonSize});
    m_muteArea->setPosition(x, buttonY);
    m_muteArea->setFrameSize(kButtonSize, kButtonSize);
  }
  if (m_showDuration) {
    const float x = placeRight(m_cachedDurationWidth);
    m_durationLabel->setMaxWidth(m_cachedDurationWidth);
    m_durationLabel->measure(renderer);
    const float h = m_durationLabel->height();
    const float y = rowY + (kRowHeight - h) * 0.5F;
    m_durationLabel->arrange(renderer, {x, y, m_cachedDurationWidth, h});
  }

  const float trackAreaX = std::max(0.0F, left - kTrackPadH);
  const float trackAreaW = std::max(0.0F, (right - left) + kTrackPadH * 2.0F);
  m_trackArea->setPosition(trackAreaX, rowY);
  m_trackArea->setFrameSize(trackAreaW, kRowHeight);
  m_trackX = left;
  m_trackY = rowY + kRowHeight * 0.5F;
  m_trackW = std::max(0.0F, right - left);

  updateVisuals();
}

void VideoSeekBar::updateVisuals() {
  const auto buttonFill = [](const InputArea* area) -> Color {
    if (area != nullptr && area->pressed()) {
      return Color{1.0F, 1.0F, 1.0F, 0.28F};
    }
    if (area != nullptr && area->hovered()) {
      return Color{1.0F, 1.0F, 1.0F, 0.16F};
    }
    return Color{1.0F, 1.0F, 1.0F, 0.0F};
  };
  m_playBg->setStyle(solid(buttonFill(m_playArea), kButtonSize * 0.5F));
  m_muteBg->setStyle(solid(buttonFill(m_muteArea), kButtonSize * 0.5F));
  m_fullscreenBg->setStyle(solid(buttonFill(m_fullscreenArea), kButtonSize * 0.5F));
  m_muteGlyph->setColor(Color{1.0F, 1.0F, 1.0F, m_sound ? 0.95F : 0.72F});
  updateTrackGeometry();
}

void VideoSeekBar::updateTrackGeometry() {
  const float t = m_trackExpansion;
  const float trackH = kTrackHeightIdle + (kTrackHeightActive - kTrackHeightIdle) * t;
  const float thumbSize = kThumbSizeIdle + (kThumbSizeActive - kThumbSizeIdle) * t;
  const float trackTop = m_trackY - trackH * 0.5F;
  const bool rtl = Style::rtl();

  const double fraction = m_duration > 0.0 ? std::clamp(m_position / m_duration, 0.0, 1.0) : 0.0;
  const float filledRaw = m_trackW * static_cast<float>(fraction);
  const float filled = filledRaw < 0.5F ? 0.0F : std::min(m_trackW, std::max(trackH, filledRaw));
  const float fillX = rtl ? m_trackX + m_trackW - filled : m_trackX;

  m_track->setPosition(m_trackX, trackTop);
  m_track->setFrameSize(m_trackW, trackH);
  m_track->setStyle(solid(Color{1.0F, 1.0F, 1.0F, 0.28F}, trackH * 0.5F));

  const bool showHover = m_hoverProgress >= 0.0F && !dragging() && m_trackW > 0.0F;
  m_hoverFill->setVisible(showHover);
  if (showHover) {
    const float hoverW = std::min(m_trackW, std::max(trackH, m_trackW * m_hoverProgress));
    const float hoverX = rtl ? m_trackX + m_trackW - hoverW : m_trackX;
    m_hoverFill->setPosition(hoverX, trackTop);
    m_hoverFill->setFrameSize(hoverW, trackH);
    m_hoverFill->setStyle(solid(Color{1.0F, 1.0F, 1.0F, 0.22F}, trackH * 0.5F));
  }

  m_fill->setPosition(fillX, trackTop);
  m_fill->setFrameSize(filled, trackH);
  m_fill->setVisible(filled > 0.0F);
  m_fill->setStyle(solid(colorForRole(ColorRole::Primary), trackH * 0.5F));

  const float centre = rtl ? m_trackX + m_trackW - filledRaw : m_trackX + filledRaw;
  const float minThumbX = m_trackX - thumbSize * 0.25F;
  const float maxThumbX = std::max(minThumbX, m_trackX + m_trackW - thumbSize * 0.75F);
  const float thumbX = std::clamp(centre - thumbSize * 0.5F, minThumbX, maxThumbX);
  m_thumb->setVisible(m_trackW > 0.0F);
  RoundedRectStyle thumbStyle = solid(Color{1.0F, 1.0F, 1.0F, 1.0F}, thumbSize * 0.5F);
  if (m_keyboardFocused) {
    thumbStyle.border = resolveColorSpec(focusRingColorSpec());
    thumbStyle.borderWidth = Style::focusRingWidth;
  } else {
    thumbStyle.border = Color{0.0F, 0.0F, 0.0F, 0.30F};
    thumbStyle.borderWidth = 1.0F;
  }
  m_thumb->setPosition(thumbX, m_trackY - thumbSize * 0.5F);
  m_thumb->setFrameSize(thumbSize, thumbSize);
  m_thumb->setStyle(thumbStyle);
  markPaintDirty();
}
