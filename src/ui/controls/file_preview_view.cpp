#include "ui/controls/file_preview_view.h"

#include "browser/location_presentation.h"
#include "browser/time_format.h"
#include "config/keybinds.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "cursor-shape-v1-client-protocol.h"
#include "fs/gio_ptr.h"
#include "i18n/i18n.h"
#include "render/core/texture_manager.h"
#include "render/scene/image_node.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/rect_node.h"
#include "ui/browser/preview_layout.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/card_style.h"
#include "ui/controls/file_metadata_view.h"
#include "ui/controls/folder_totals_view.h"
#include "ui/controls/label.h"
#include "ui/controls/selectable_label.h"
#include "ui/controls/video_seek_bar.h"
#include "ui/dialogs/dialog_chrome.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace {
  // Type icon shown on the stage when the file has neither an image nor a text preview, also while one loads.
  constexpr float kFallbackIconSize = 128.0F;
  constexpr float kStatusPillHeight = 20.0F;
  constexpr float kDetailsToggleSize = 24.0F;

  // One compact contents line for a selected folder; Properties keeps the detailed inspection notes.
  std::string folderContentsLine(const luciole::FolderTotalsSnapshot& totals) {
    const auto line = std::format("{} · {}", folderTotalsSizeText(totals), folderTotalsCountsText(totals));
    return totals.phase == luciole::FolderTotalsPhase::Running ? i18n::tr("preview.panel.calculating") + " · " + line
        : totals.partial()                                     ? i18n::tr("preview.panel.partial") + " · " + line
                                                               : line;
  }
} // namespace

class PreviewVideoImage final : public ImageNode {
public:
  PreviewVideoImage(std::function<void()> togglePlayback, FilePreviewView::VideoMenuCallback videoMenu)
      : m_togglePlayback(togglePlayback), m_videoMenu(videoMenu) {
    auto input = std::make_unique<InputArea>();
    m_input = input.get();
    input->setParticipatesInLayout(false);
    input->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
    input->setFocusable(true);
    input->setRetainsFocusOnPointerRelease(true);
    input->setTabFocusKey("preview-video-playback");
    if (videoMenu) {
      input->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
    }
    input->setOnClick([this](const InputArea::PointerData& pointer) {
      if (pointer.button == BTN_LEFT) {
        constexpr std::uint32_t kDoubleClickMs = 400;
        constexpr float kDoubleClickDistance = 6.0F;
        const bool isDouble = m_hasLastClick
            && m_toggleFullscreen
            && (pointer.time - m_lastClickTime) <= kDoubleClickMs
            && std::abs(pointer.sceneX - m_lastClickX) <= kDoubleClickDistance
            && std::abs(pointer.sceneY - m_lastClickY) <= kDoubleClickDistance;
        if (isDouble) {
          m_hasLastClick = false;
          // Undo the first click's toggle so double-clicking to fullscreen leaves playback state unchanged.
          if (m_togglePlayback) {
            m_togglePlayback();
          }
          m_toggleFullscreen();
        } else {
          m_hasLastClick = true;
          m_lastClickTime = pointer.time;
          m_lastClickX = pointer.sceneX;
          m_lastClickY = pointer.sceneY;
          if (m_togglePlayback) {
            m_togglePlayback();
          }
        }
      } else if (m_videoMenu) {
        m_videoMenu(pointer.sceneX, pointer.sceneY, pointer.serial);
      }
    });
    const auto refresh = [this] { refreshState(); };
    input->setOnFocusGain(refresh);
    input->setOnFocusLoss(refresh);
    input->setOnEnter([this](const InputArea::PointerData&) { refreshState(); });
    input->setOnLeave(refresh);
    input->setOnKeyboardModalityChange(refresh);

    auto bar = std::make_unique<VideoSeekBar>();
    m_bar = bar.get();
    m_bar->setOnTogglePlayback(m_togglePlayback);
    m_bar->setOnMenu(m_videoMenu);
    m_bar->setOnHoverChanged(refresh);
    m_bar->setOnFocusChanged(refresh);
    m_bar->setOnRevealChanged([this](float reveal) { updateScrim(reveal); });

    addChild(std::move(input));
    addChild(std::move(bar));
  }

  void setControls(
      std::function<void(double fraction, bool exact)> seek, std::function<void(double seconds)> seekBy,
      std::function<void()> toggleSound, std::function<void()> toggleFullscreen
  ) {
    m_seek = seek;
    m_seekBy = seekBy;
    m_toggleSound = toggleSound;
    m_toggleFullscreen = toggleFullscreen;
    m_bar->setOnSeek(std::move(seek));
    m_bar->setOnSeekBy(std::move(seekBy));
    m_bar->setOnToggleSound(std::move(toggleSound));
    m_bar->setOnToggleFullscreen(std::move(toggleFullscreen));
  }

  void setFullscreen(bool fullscreen) { m_bar->setFullscreen(fullscreen); }
  InputArea* focusArea() const noexcept { return m_input; }

  void setPlaybackState(double position, double duration, bool paused, bool sound) {
    m_paused = paused;
    m_bar->setPlaybackState(position, duration, paused, sound);
  }

  [[nodiscard]] bool focused() const noexcept {
    return (m_input != nullptr && m_input->focused()) || (m_bar != nullptr && m_bar->focused());
  }

  // Handles seeking, play/pause, and mute while the video or its overlay controls have focus.
  bool key(std::uint32_t sym, std::uint32_t modifiers) {
    if (!focused()) {
      return false;
    }
    const bool shiftOnly = modifiers == KeyMod::Shift;
    const bool noMods = modifiers == 0;
    const bool left = luciole::keybindMatches(luciole::KeybindCommand::MoveLeft, sym, modifiers)
        || (shiftOnly && KeySymbol::isLeft(sym));
    const bool right = luciole::keybindMatches(luciole::KeybindCommand::MoveRight, sym, modifiers)
        || (shiftOnly && KeySymbol::isRight(sym));
    if (left && m_seekBy) {
      m_seekBy(shiftOnly ? -1.0 : -5.0);
      return true;
    }
    if (right && m_seekBy) {
      m_seekBy(shiftOnly ? 1.0 : 5.0);
      return true;
    }
    if (noMods && KeySymbol::isPageDown(sym) && m_seekBy) {
      m_seekBy(-10.0);
      return true;
    }
    if (noMods && KeySymbol::isPageUp(sym) && m_seekBy) {
      m_seekBy(10.0);
      return true;
    }
    if (noMods && KeySymbol::isHome(sym) && m_seek) {
      m_seek(0.0, true);
      return true;
    }
    if (noMods && KeySymbol::isEnd(sym) && m_seek) {
      m_seek(1.0, true);
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::Validate, sym, modifiers) && m_togglePlayback) {
      m_togglePlayback();
      return true;
    }
    if (noMods && (sym == XKB_KEY_m || sym == XKB_KEY_M) && m_toggleSound) {
      m_toggleSound();
      return true;
    }
    if (noMods && (sym == XKB_KEY_f || sym == XKB_KEY_F) && m_toggleFullscreen) {
      m_toggleFullscreen();
      return true;
    }
    return false;
  }

  ~PreviewVideoImage() override {
    if (m_texture.valid()) {
      m_textures->unload(m_texture);
    }
  }

  bool setFrame(Renderer& renderer, std::shared_ptr<const luciole::VideoPreviewFrame> frame) {
    if (frame == m_frame && (!frame || m_texture.valid())) {
      return false;
    }
    const bool shown = hasFrame();
    const bool sizeChanged = frame && m_frame && (frame->width != m_frame->width || frame->height != m_frame->height);
    if (!frame && m_bar != nullptr) {
      m_bar->resetHover();
    }
    m_textures = &renderer.textureManager();
    m_frame = std::move(frame);
    upload();
    return shown != hasFrame() || (hasFrame() && sizeChanged);
  }

  bool hasFrame() const { return m_frame && m_texture.valid(); }
  const luciole::VideoPreviewFrame* frame() const { return hasFrame() ? m_frame.get() : nullptr; }

  void fit(float width, float height) {
    const auto scale = std::min(width / m_frame->width, height / m_frame->height);
    const LayoutSize size{m_frame->width * scale, m_frame->height * scale};
    if (size.width != m_size.width || size.height != m_size.height) {
      m_size = size;
      markLayoutDirty();
    }
  }

private:
  LayoutSize doMeasure(Renderer&, const LayoutConstraints&) override { return m_size; }

  void doLayout(Renderer& renderer) override {
    m_textures = &renderer.textureManager();
    if (m_frame && !m_texture.valid()) {
      upload();
    }
    m_input->arrange(renderer, {0, 0, width(), height()});
    m_bar->place(renderer, width(), height());
    updateScrim(m_bar->reveal());
  }

  void refreshState() {
    const bool kbFocus = focused() && InputDispatcher::keyboardModality();
    const bool hovered = (m_input != nullptr && m_input->hovered()) || (m_bar != nullptr && m_bar->containsPointer());
    const bool dragging = m_bar != nullptr && m_bar->dragging();
    setBorder(resolveColorSpec(focusRingColorSpec()), kbFocus ? Style::focusRingWidth : 0.0F);
    m_bar->setKeyboardFocused(kbFocus);
    m_bar->setRevealed(hovered || dragging || kbFocus);
  }

  void updateScrim(float reveal) {
    if (reveal <= 0.001F || height() <= 0.0F) {
      setScrim(ImageScrim{});
      return;
    }
    const float h = std::max(1.0F, height());
    const float scrimHeight = std::min(h, std::max(56.0F, h * 0.36F));
    const float start = std::clamp(1.0F - scrimHeight / h, 0.0F, 0.9F);
    const float mid = start + (1.0F - start) * 0.52F;
    const float alpha = std::clamp(reveal, 0.0F, 1.0F);
    setScrim(
        ImageScrim{
            .direction = GradientDirection::Vertical,
            .stops =
                {GradientStop{0.0F, Color{0.0F, 0.0F, 0.0F, 0.0F}},
                 GradientStop{start, Color{0.0F, 0.0F, 0.0F, 0.0F}},
                 GradientStop{mid, Color{0.0F, 0.0F, 0.0F, 0.28F * alpha}},
                 GradientStop{1.0F, Color{0.0F, 0.0F, 0.0F, 0.72F * alpha}}},
            .enabled = true,
        }
    );
  }

  void doInvalidateGpuResources(Renderer&) override {
    m_texture = {};
    setTextureId({});
    markLayoutDirty();
  }

  void upload() {
    if (!m_frame) {
      m_textures->unload(m_texture);
      setTextureId({});
      return;
    }
    if (!m_texture.valid()
        || m_texture.width != m_frame->width
        || m_texture.height != m_frame->height
        || !m_textures->updateSubImage(
            m_texture, m_frame->pixels.data(), 0, 0, m_frame->width, m_frame->height, TextureDataFormat::Rgba
        )) {
      (void)m_textures->replace(
          m_texture, m_frame->pixels.data(), m_frame->width, m_frame->height, TextureDataFormat::Rgba
      );
    }
    setTextureId(m_texture.id);
    markPaintDirty();
  }

  TextureManager* m_textures = nullptr;
  InputArea* m_input = nullptr;
  VideoSeekBar* m_bar = nullptr;
  std::function<void()> m_togglePlayback;
  FilePreviewView::VideoMenuCallback m_videoMenu;
  std::function<void(double, bool)> m_seek;
  std::function<void(double)> m_seekBy;
  std::function<void()> m_toggleSound;
  std::function<void()> m_toggleFullscreen;
  bool m_paused = false;
  bool m_hasLastClick = false;
  std::uint32_t m_lastClickTime = 0;
  float m_lastClickX = 0.0F;
  float m_lastClickY = 0.0F;
  TextureHandle m_texture;
  LayoutSize m_size{};
  std::shared_ptr<const luciole::VideoPreviewFrame> m_frame;
};

VideoFullscreenView::VideoFullscreenView(
    std::function<void()> togglePlayback, std::function<void(double fraction, bool exact)> seek,
    std::function<void(double seconds)> seekBy, std::function<void()> toggleSound,
    std::function<void()> toggleFullscreen, VideoMenuCallback videoMenu
) {
  auto backdrop = std::make_unique<RectNode>();
  RoundedRectStyle black;
  black.fill = Color{0.0F, 0.0F, 0.0F, 1.0F};
  black.border = black.fill;
  black.fillMode = FillMode::Solid;
  backdrop->setStyle(black);
  m_backdrop = static_cast<RectNode*>(addChild(std::move(backdrop)));

  auto backdropArea = std::make_unique<InputArea>();
  backdropArea->setParticipatesInLayout(false);
  backdropArea->setFocusable(true);
  backdropArea->setTabStop(false);
  backdropArea->setRetainsFocusOnPointerRelease(true);
  backdropArea->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
  backdropArea->setOnClick([videoMenu](const InputArea::PointerData& pointer) {
    if (pointer.button == BTN_RIGHT && videoMenu) {
      videoMenu(pointer.sceneX, pointer.sceneY, pointer.serial);
    }
  });
  m_backdropArea = static_cast<InputArea*>(addChild(std::move(backdropArea)));

  auto video = std::make_unique<PreviewVideoImage>(std::move(togglePlayback), std::move(videoMenu));
  m_video = video.get();
  m_video->setRadius(0.0F);
  m_video->setFullscreen(true);
  m_video->setControls(std::move(seek), std::move(seekBy), std::move(toggleSound), std::move(toggleFullscreen));
  addChild(std::move(video));
}

bool VideoFullscreenView::setVideoFrame(
    Renderer& renderer, std::shared_ptr<const luciole::VideoPreviewFrame> frame, bool paused, double position,
    double duration, bool sound
) {
  m_video->setPlaybackState(position, duration, paused, sound);
  return m_video->setFrame(renderer, std::move(frame));
}

void VideoFullscreenView::arrangeFullscreen(Renderer& renderer, const LayoutRect& rect) {
  setPosition(rect.x, rect.y);
  setFrameSize(rect.width, rect.height);
  m_backdrop->setPosition(0.0F, 0.0F);
  m_backdrop->setFrameSize(rect.width, rect.height);
  m_backdropArea->setPosition(0.0F, 0.0F);
  m_backdropArea->setFrameSize(rect.width, rect.height);
  if (const auto* frame = m_video->frame(); frame != nullptr && rect.width > 0.0F && rect.height > 0.0F) {
    const float scale = std::min(rect.width / frame->width, rect.height / frame->height);
    const float w = frame->width * scale;
    const float h = frame->height * scale;
    m_video->setVisible(true);
    m_video->arrange(renderer, {(rect.width - w) * 0.5F, (rect.height - h) * 0.5F, w, h});
  } else {
    m_video->setVisible(false);
  }
}

bool VideoFullscreenView::key(std::uint32_t sym, std::uint32_t modifiers) { return m_video->key(sym, modifiers); }

InputArea* VideoFullscreenView::focusArea() const noexcept { return m_video->focusArea(); }

FilePreviewView::FilePreviewView(
    luciole::FileIconCache& icons, bool quick, std::function<void()> close, std::function<void()> open,
    std::function<void()> openWith, std::function<void()> toggleExpanded, std::function<void()> togglePlayback,
    VideoMenuCallback videoMenu
)
    : m_quick(quick) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  if (quick) {
    // The quick preview is a dialog: same chrome, header, and footer as the others.
    luciole::applyDialogStyle(*this);
    auto expand = ui::button(
        {.out = &m_expandPreview,
         .glyph = "arrows-maximize",
         .variant = ButtonVariant::Ghost,
         .tooltip = i18n::tr("preview.panel.expand-text-preview"),
         .visible = false,
         .participatesInLayout = false,
         .onClick = std::move(toggleExpanded)}
    );
    addChild(
        luciole::dialogHeader(i18n::tr("preview.panel.title"), "eye", std::move(close), &m_heading, std::move(expand))
    );
  } else {
    // Docked, the preview is part of the flush content plane.
    setPadding(Style::spaceMd);
    setGap(Style::spaceMd);
    setFill(colorSpecFromRole(ColorRole::Surface));
    addChild(
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceSm, .minHeight = 24.0F},
            ui::glyph({.glyph = "eye", .color = colorSpecFromRole(ColorRole::Primary)}),
            ui::label(
                {.out = &m_heading,
                 .text = i18n::tr("preview.panel.title"),
                 .fontWeight = FontWeight::SemiBold,
                 .maxLines = 1,
                 .flexGrow = 1}
            ),
            ui::button(
                {.glyph = "x",
                 .glyphSize = Style::baseGlyphSize,
                 .controlHeight = 24.0F,
                 .variant = ButtonVariant::Ghost,
                 .tooltip = i18n::tr("preview.panel.close"),
                 .followsCloseButtons = true,
                 .padding = Style::spaceXs,
                 .width = 24.0F,
                 .onClick = std::move(close)}
            )
        )
    );
  }
  auto body = ui::scrollView({.viewportPaddingH = 0, .viewportPaddingV = 0, .fillWidth = true, .flexGrow = 1});
  m_scroll = body.get();
  body->content()->setAlign(FlexAlign::Stretch);
  body->content()->setGap(Style::spaceMd);
  auto image = std::make_unique<luciole::FileIcon>(icons, 192);
  m_image = image.get();
  const auto literal = [](Label& label) { label.setUseMarkup(false); };
  // Text previews read as a page on the stage, scrolling inside it so the facts below stay put.
  auto text = ui::scrollView(
      {.out = &m_textScroll,
       .viewportPaddingH = Style::spaceSm,
       .viewportPaddingV = 0.0F,
       .fillWidth = true,
       .flexGrow = 1}
  );
  // Caption size, like the Details values: more lines fit on the page.
  text->content()->addChild(
      ui::selectableLabel(
          {.out = &m_text, .label = {.fontSize = Style::fontSizeCaption, .fontFamily = "monospace", .maxLines = 400}}
      )
  );
  text->content()->setAlign(FlexAlign::Stretch);
  m_paletteConn = paletteChanged().connect([this] {
    if (m_highlights) {
      updateTextHighlights();
    }
  });
  // Full content width, styled like the Details card below so their edges line up.
  auto page = ui::column(
      {.out = &m_page,
       .align = FlexAlign::Stretch,
       .fillWidth = true,
       .clipChildren = true,
       .configure =
           [](Flex& page) {
             page.setCardStyle();
             page.setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
             // The page holds the vertical inset; the viewport clips at its own edge, so lines stop short of the
             // border.
             page.setPadding(Style::spaceSm, 0.0F);
           }},
      std::move(text)
  );
  body->content()->addChild(
      ui::column(
          {.out = &m_stage, .align = FlexAlign::Center, .justify = FlexJustify::Center}, std::move(image),
          std::move(page)
      )
  );
  if (togglePlayback) {
    auto video = std::make_unique<PreviewVideoImage>(std::move(togglePlayback), std::move(videoMenu));
    m_videoImage = video.get();
    m_videoImage->setRadius(Style::radiusMd);
    m_videoImage->setVisible(false);
    m_videoImage->setParticipatesInLayout(false);
    m_stage->addChild(std::move(video));
  }
  body->content()->addChild(
      ui::label({.out = &m_name, .fontWeight = FontWeight::SemiBold, .maxLines = 3, .configure = literal})
  );
  body->content()->addChild(makeDetailsCard());
  addChild(std::move(body));
  if (quick) {
    addChild(
        ui::row(
            {.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm},
            ui::button(
                {.out = &m_openWith,
                 .text = i18n::tr("preview.panel.open-with"),
                 .variant = ButtonVariant::Default,
                 .onClick = std::move(openWith)}
            ),
            ui::button(
                {.out = &m_open,
                 .text = i18n::tr("common.open"),
                 .variant = ButtonVariant::Primary,
                 .minWidth = 88.0F,
                 .onClick = std::move(open)}
            )
        )
    );
    return;
  }
  // The pane is narrow: both actions share its width rather than huddling at one edge.
  addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm},
          ui::button(
              {.out = &m_open,
               .text = i18n::tr("common.open"),
               .controlHeight = Style::controlHeightSm,
               .variant = ButtonVariant::Default,
               .paddingH = Style::spaceSm,
               .flexGrow = 1.0F,
               .onClick = std::move(open)}
          ),
          ui::button(
              {.out = &m_openWith,
               .text = i18n::tr("preview.panel.open-with"),
               .controlHeight = Style::controlHeightSm,
               .variant = ButtonVariant::Outline,
               .tooltip = i18n::tr("preview.panel.open-with"),
               .paddingH = Style::spaceSm,
               .flexGrow = 1.0F,
               .onClick = std::move(openWith)}
          )
      )
  );
}
std::unique_ptr<Flex> FilePreviewView::makeDetailsCard() {
  auto card = luciole::card(
      i18n::tr("common.details"), &m_detailsBody,
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs},
          ui::row(
              {.out = &m_statusPill,
               .align = FlexAlign::Center,
               .paddingH = Style::spaceSm,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
               .radius = kStatusPillHeight / 2.0F,
               .height = kStatusPillHeight},
              ui::label(
                  {.out = &m_status,
                   .fontSize = Style::fontSizeCaption,
                   .maxLines = 1,
                   .configure = [](Label& label) { label.setUseMarkup(false); }}
              )
          ),
          ui::button(
              {.out = &m_detailsToggle,
               .glyph = "chevron-up",
               .glyphSize = Style::baseGlyphSize,
               .controlHeight = kDetailsToggleSize,
               .variant = ButtonVariant::Ghost,
               .tooltip = i18n::tr("preview.panel.collapse-details"),
               .padding = Style::spaceXs,
               .width = kDetailsToggleSize,
               .onClick = [this] { toggleDetails(); }}
          )
      )
  );
  auto details = std::make_unique<FileMetadataView>();
  m_metadata = details.get();
  m_detailsBody->addChild(std::move(details));
  m_details = card.get();
  return card;
}

void FilePreviewView::toggleDetails() {
  const bool show = !m_detailsBody->visible();
  m_detailsBody->setVisible(show);
  m_detailsBody->setParticipatesInLayout(show);
  m_detailsToggle->setGlyph(show ? "chevron-up" : "chevron-down");
  m_detailsToggle->setTooltip(i18n::tr(show ? "preview.panel.collapse-details" : "preview.panel.expand-details"));
}

void FilePreviewView::sync(
    const luciole::PreviewSnapshot& snapshot, float width, float height, std::string_view typeLabel,
    luciole::TimeFormat timeFormat, bool expanded
) {
  const float budget = std::max(40.0F, width - Style::spaceMd * 2 - Style::scrollbarWidth - Style::scrollbarGap);
  // Both headers hold a glyph ahead of the title.
  m_heading->setMaxWidth(
      std::max(1.0F, width - Style::spaceMd * 2 - Style::controlHeightSm - Style::spaceSm * 2 - Style::baseGlyphSize)
  );
  for (auto* button : {m_open, m_openWith}) {
    button->setMaxWidth(std::max(40.0F, width - Style::spaceMd * 2));
  }
  m_name->setMaxWidth(budget);
  // Half the card: the "Details" heading keeps its room beside the badge.
  m_status->setMaxWidth(std::max(40.0F, budget / 2.0F - Style::spaceSm * 2 - kDetailsToggleSize));
  const auto& entry = snapshot.entry;
  const auto* pixels = snapshot.image && snapshot.image->pixels ? &*snapshot.image->pixels : nullptr;
  const auto* videoFrame = entry && m_videoImage ? m_videoImage->frame() : nullptr;
  auto mediaSize = pixels ? std::pair{pixels->width, pixels->height} : std::pair{0, 0};
  if (videoFrame) {
    mediaSize = {videoFrame->width, videoFrame->height};
  }
  const auto stage = luciole::previewStage(width, height, m_quick, expanded, mediaSize.first, mediaSize.second);
  // The stage holds the image box plus room for its shadow; the text page fills all of it.
  const float stageHeight = stage.height + luciole::kPreviewImageInset * 2;
  m_stage->setMinHeight(stageHeight);
  m_stage->setMaxHeight(stageHeight);
  m_page->setMinHeight(stageHeight);
  m_page->setMaxHeight(stageHeight);
  m_text->label().setMaxWidth(
      std::max(40.0F, budget - Style::spaceSm * 2 - Style::scrollbarWidth - Style::scrollbarGap)
  );
  const std::string location = entry ? entry->location().uri() : "";
  if (location != m_location) {
    m_location = location;
    m_text->clearSelection();
    m_scroll->requestScrollToOffset(0);
    m_textScroll->requestScrollToOffset(0);
  }
  // The quick preview titles itself with the file name; the docked pane names it in the body. The empty-state hint
  // reads as plain secondary text.
  if (m_quick) {
    m_heading->setText(entry ? entry->displayName() : i18n::tr("preview.panel.title"));
  }
  const bool showName = !m_quick || !entry;
  m_name->setVisible(showName);
  m_name->setParticipatesInLayout(showName);
  m_name->setText(entry ? entry->displayName() : i18n::tr("preview.panel.empty"));
  m_name->setFontWeight(entry ? FontWeight::SemiBold : FontWeight::Normal);
  m_name->setColor(colorSpecFromRole(entry ? ColorRole::OnSurface : ColorRole::OnSurfaceVariant));
  luciole::MetadataFields metadata;
  luciole::MetadataFields fileFacts;
  if (entry) {
    const auto type = !typeLabel.empty()
        ? std::string(typeLabel)
        : luciole::fileTypeDescription(entry->type, entry->symlink, entry->contentType);
    metadata.push_back({i18n::tr("common.type"), type});
    if (entry->size && entry->type != luciole::FileType::Directory) {
      const luciole::GString size(g_format_size_full(*entry->size, G_FORMAT_SIZE_IEC_UNITS));
      metadata.push_back({i18n::tr("preview.panel.file-size"), size.get()});
    }
    if (snapshot.totals.phase != luciole::FolderTotalsPhase::Idle) {
      metadata.push_back({i18n::tr("preview.panel.contents"), folderContentsLine(snapshot.totals)});
    }
    if (entry->modifiedSeconds && *entry->modifiedSeconds <= G_MAXINT64) {
      fileFacts.push_back(
          {i18n::tr("common.modified"), luciole::formatExactTimestamp(entry->modifiedSeconds, timeFormat)}
      );
    }
    fileFacts.push_back(
        {.label = i18n::tr("common.location"),
         .value = luciole::locationEditText(entry->location()),
         .singleLine = true}
    );
    m_image->bind(luciole::iconSource(entry->icon), colorSpecFromRole(ColorRole::OnSurface));
  }
  if (pixels) {
    // The image box is the whole stage; FileIcon contains the picture in it and rounds the fitted rect.
    m_image->setIconSize(stage.width);
    m_image->setPreviewHeight(stage.height);
    m_image->setPreparedImage(snapshot.image);
  } else {
    // Shrinks with a short stage, like the image and text page, instead of overflowing it.
    m_image->setIconSize(std::min(kFallbackIconSize, std::max(16.0F, stage.height)));
    m_image->setPreviewHeight(0);
    m_image->setPreparedImage(nullptr);
  }
  const bool page = !pixels && !snapshot.text.empty();
  const bool playingVideo = videoFrame != nullptr;
  if (m_videoImage) {
    if (playingVideo) {
      m_videoImage->fit(stage.width, stage.height);
    }
    m_videoImage->setVisible(playingVideo);
    m_videoImage->setParticipatesInLayout(playingVideo);
  }
  if (m_expandPreview) {
    m_expandPreview->setVisible(page);
    m_expandPreview->setParticipatesInLayout(page);
    if (m_expanded != expanded) {
      m_expanded = expanded;
      m_expandPreview->setGlyph(expanded ? "arrows-minimize" : "arrows-maximize");
      m_expandPreview->setTooltip(
          expanded ? i18n::tr("preview.panel.collapse-text-preview") : i18n::tr("preview.panel.expand-text-preview")
      );
    }
  }
  m_stage->setVisible(entry.has_value());
  m_stage->setParticipatesInLayout(entry.has_value());
  m_image->setVisible(!page && !playingVideo);
  m_image->setParticipatesInLayout(!page && !playingVideo);
  m_page->setVisible(page);
  m_page->setParticipatesInLayout(page);
  m_details->setVisible(entry.has_value());
  m_details->setParticipatesInLayout(entry.has_value());
  metadata.insert(metadata.end(), snapshot.metadata.begin(), snapshot.metadata.end());
  metadata.insert(metadata.end(), fileFacts.begin(), fileFacts.end());
  // The table sits inside the Details card, which pads it on both sides.
  m_metadata->sync(metadata, std::max(40.0F, budget - Style::spaceMd * 2), true);
  m_status->setText(snapshot.message);
  m_status->setColor(colorSpecFromRole(
      snapshot.status == luciole::PreviewStatus::Error ? ColorRole::Error : ColorRole::OnSurfaceVariant
  ));
  const bool status = entry.has_value() && !snapshot.message.empty();
  m_statusPill->setVisible(status);
  m_statusPill->setParticipatesInLayout(status);
  if (m_sourceText != snapshot.text || m_highlights != snapshot.highlights) {
    m_sourceText = snapshot.text;
    m_highlights = snapshot.highlights;
    updateTextHighlights();
  }
  m_open->setEnabled(entry.has_value());
  m_openWith->setEnabled(
      entry
      && (entry->type == luciole::FileType::Regular || entry->type == luciole::FileType::Directory)
      && !entry->symlink
  );
}

bool FilePreviewView::selectionKey(std::uint32_t sym, std::uint32_t modifiers) {
  return visible()
      && ((m_page->visible() && m_text->selectionKey(sym, modifiers))
          || (m_videoImage && m_videoImage->visible() && m_videoImage->key(sym, modifiers)));
}

void FilePreviewView::updateTextHighlights() {
  if (!m_highlights) {
    m_text->setText(m_sourceText);
    return;
  }

  constexpr std::array roles{
      ColorRole::OnSurfaceVariant, ColorRole::Error,   ColorRole::Tertiary, ColorRole::Secondary,
      ColorRole::Primary,          ColorRole::Primary, ColorRole::Tertiary, ColorRole::OnSurface,
  };
  std::array<std::string, roles.size()> colors;
  std::ranges::transform(roles, colors.begin(), [](ColorRole role) { return formatRgbHex(colorForRole(role)); });

  const std::string_view text = m_sourceText;
  std::string markup;
  const auto appendEscaped = [&markup](std::string_view part) {
    const luciole::GString escaped(g_markup_escape_text(part.data(), static_cast<gssize>(part.size())));
    markup += escaped.get();
  };
  std::size_t offset = 0;
  for (const auto& span : *m_highlights) {
    appendEscaped(text.substr(offset, span.begin - offset));
    markup += "<span foreground=\"";
    markup += colors[span.color];
    markup += "\">";
    appendEscaped(text.substr(span.begin, span.end - span.begin));
    markup += "</span>";
    offset = span.end;
  }
  appendEscaped(text.substr(offset));
  m_text->setText(markup, true);
}

bool FilePreviewView::showsImage() const { return m_stage->visible() && m_image->visible(); }
void FilePreviewView::clear(Renderer& renderer) { m_image->releaseFile(renderer); }

void FilePreviewView::setOnVideoSeek(
    std::function<void(double fraction, bool exact)> seek, std::function<void(double seconds)> seekBy,
    std::function<void()> toggleSound, std::function<void()> toggleFullscreen
) {
  if (m_videoImage) {
    m_videoImage->setControls(
        std::move(seek), std::move(seekBy), std::move(toggleSound), std::move(toggleFullscreen)
    );
  }
}
bool FilePreviewView::setVideoFrame(
    Renderer& renderer, std::shared_ptr<const luciole::VideoPreviewFrame> frame, bool paused, double position,
    double duration, bool sound
) {
  if (!m_videoImage) {
    return false;
  }
  m_videoImage->setPlaybackState(position, duration, paused, sound);
  return m_videoImage->setFrame(renderer, std::move(frame));
}
