#include "app/page/preview_controller.h"

#include "app/page/active_popup.h"
#include "app/page/application_chooser_controller.h"
#include "app/page/dialog_dropdown.h"
#include "app/page/page_context.h"
#include "browser/browser_controller.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "core/deferred_call.h"
#include "fs/file_metadata.h"
#include "i18n/i18n.h"
#include "platform/desktop_integration.h"
#include "render/render_context.h"
#include "render/scene/input_dispatcher.h"
#include "thumbnails/preview_service.h"
#include "thumbnails/thumbnail_service.h"
#include "ui/browser/action_shortcuts.h"
#include "ui/browser/preview_layout.h"
#include "ui/builders.h"
#include "ui/controls/file_preview_view.h"
#include "wayland/popup_surface.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <array>
#include <utility>

using Action = luciole::BrowserAction;

PreviewController::PreviewController(
    PageContext& page, luciole::PreviewService& preview, luciole::ThumbnailService& thumbnails,
    luciole::FileIconCache& icons, RenderContext& renderer, ApplicationChooserController& applications,
    luciole::ViewPreferenceWriter& preferences
)
    : m_page(page), m_preview(preview), m_thumbnails(thumbnails), m_icons(icons), m_renderer(renderer),
      m_applications(applications), m_preferences(preferences) {
  m_video.setChangedCallback([this] { videoChanged(); });
}

PreviewController::~PreviewController() {
  if (m_fullscreenView != nullptr && m_fullscreenParent != nullptr) {
    (void)m_fullscreenParent->removeChild(m_fullscreenView);
    m_fullscreenView = nullptr;
    m_fullscreenParent = nullptr;
  }
}

void PreviewController::sync() {
  auto* surface = m_page.popupSurface();
  const bool quick = m_quickPreview && surface;
  if ((!m_bounds && !quick) || !m_page.active() || m_page.overlay() || m_page.thumbnailsPaused()) {
    m_video.clear();
    m_preview.clear();
    return;
  }
  auto& model = m_page.browser().model();
  const auto selected = model.selectedIds();
  const auto* item = selected.size() == 1 && model.selectionAvailable() ? model.entry(selected.front()) : nullptr;
  // A Recent item previews the file it stands for.
  const auto file = item && item->recentTarget() ? std::optional(item->atRecentTarget()) : std::nullopt;
  const auto* entry = file ? &*file : item;
  if (entry && (entry->metadataPending || entry->metadataFailed)) {
    m_video.clear();
    m_preview.clear();
    return;
  }
  m_video.show(entry, m_page.settings().videoPreview);
  const auto prepared = entry ? m_thumbnails.prepared(*entry) : nullptr;
  const auto& current = m_preview.snapshot();
  const auto image = entry
          && current.entry
          && entry->id == current.entry->id
          && entry->location() == current.entry->location()
          && current.image
          && current.image->pixels
      ? current.image
      : prepared;
  const auto* pixels = image && image->pixels ? &*image->pixels : nullptr;
  const auto size = quick ? quickPreviewSize() : std::pair{m_bounds->width, m_bounds->height};
  const auto& renderer = quick ? surface->renderTarget().renderer() : m_page.surface().renderTarget().renderer();
  const int pixelSide = luciole::previewImagePixels(
      pixels ? pixels->width : 0, pixels ? pixels->height : 0, size.first, size.second, renderer.renderScale(), quick
  );
  m_preview.show(entry ? std::optional(*entry) : std::nullopt, pixelSide, prepared);
}

void PreviewController::openPreviewed(bool with) {
  const auto entry = m_preview.snapshot().entry;
  if (!entry) {
    return;
  }
  const auto request = m_page.requestFor({*entry});
  const std::weak_ptr<int> lifetime = m_lifetime;
  DeferredCall::callLater([this, lifetime, request, entry, with] {
    if (lifetime.expired() || !m_page.active()) {
      return;
    }
    if (!m_page.actionState(with ? Action::OpenWith : Action::Open, request).enabled) {
      m_page.actionError(i18n::tr("preview.error.source-changed"));
      return;
    }
    if (with) {
      m_applications.show(*entry);
    } else {
      m_page.dismissPopup();
      m_page.dispatchAction(Action::Open, request);
    }
  });
}

std::unique_ptr<FilePreviewView> PreviewController::makeView(bool quick) {
  std::function<void()> togglePlayback;
  FilePreviewView::VideoMenuCallback videoMenu;
  if (luciole::PreviewVideo::available()) {
    togglePlayback = [this] { m_video.togglePause(); };
    videoMenu = [this, quick](float x, float y, std::uint32_t serial) {
      const std::weak_ptr<int> lifetime = m_lifetime;
      DeferredCall::callLater([this, lifetime, quick, x, y, serial] {
        if (!lifetime.expired()) {
          showVideoMenu(quick, x, y, serial);
        }
      });
    };
  }
  auto view = std::make_unique<FilePreviewView>(
      m_icons, quick,
      [this, quick] {
        if (quick) {
          m_page.dismissPopup();
        } else {
          m_page.dispatchAction(Action::ShowPreview);
        }
      },
      [this] { openPreviewed(false); }, [this] { openPreviewed(true); }, [this] { toggleQuickPreviewExpanded(); },
      std::move(togglePlayback), std::move(videoMenu)
  );
  view->setOnVideoSeek(
      [this](double fraction, bool exact) { m_video.seek(fraction, exact); },
      [this](double seconds) { m_video.seekBy(seconds); },
      [this] {
        m_preferences.submit({{luciole::BrowserPreference::VideoPreviewSound, !m_page.settings().videoPreview.sound}});
      },
      [this] { requestToggleVideoFullscreen(); }
  );
  return view;
}

void PreviewController::requestToggleVideoFullscreen() {
  const std::weak_ptr<int> lifetime = m_lifetime;
  DeferredCall::callLater([this, lifetime] {
    if (lifetime.expired() || !m_page.active()) {
      return;
    }
    if (m_fullscreenView != nullptr) {
      exitVideoFullscreen();
    } else {
      enterVideoFullscreen();
    }
  });
}

void PreviewController::enterVideoFullscreen() {
  if (m_fullscreenView != nullptr || !m_video.frame() || !luciole::PreviewVideo::available()) {
    return;
  }
  if (m_quickPreview != nullptr) {
    m_page.closePopup();
  }
  auto& surface = m_page.surface();
  m_windowWasFullscreen = surface.fullscreen();
  auto videoMenu = [this](float x, float y, std::uint32_t serial) {
    const std::weak_ptr<int> lifetime = m_lifetime;
    DeferredCall::callLater([this, lifetime, x, y, serial] {
      if (!lifetime.expired()) {
        showVideoMenu(false, x, y, serial);
      }
    });
  };
  auto overlay = std::make_unique<VideoFullscreenView>(
      [this] { m_video.togglePause(); },
      [this](double fraction, bool exact) { m_video.seek(fraction, exact); },
      [this](double seconds) { m_video.seekBy(seconds); },
      [this] {
        m_preferences.submit({{luciole::BrowserPreference::VideoPreviewSound, !m_page.settings().videoPreview.sound}});
      },
      [this] { requestToggleVideoFullscreen(); }, std::move(videoMenu)
  );
  m_fullscreenView = overlay.get();
  m_fullscreenParent = m_page.sceneRoot().parent() != nullptr ? m_page.sceneRoot().parent() : &m_page.sceneRoot();
  overlay->setParticipatesInLayout(false);
  // Above all workspace chrome (tabs 50, toolbar 40, sidebar 30, tab ghost 60), below tooltips/dialog backdrop (100).
  overlay->setZIndex(95);
  m_fullscreenParent->addChild(std::move(overlay));
  if (!m_windowWasFullscreen) {
    surface.toggleFullscreen();
  }
  m_video.setMaxResolution(1920);
  if (m_renderer.makeCurrent(surface.renderTarget())) {
    m_fullscreenView->setVideoFrame(
        surface.renderTarget().renderer(), m_video.frame(), m_video.paused(), m_video.position(), m_video.duration(),
        m_page.settings().videoPreview.sound
    );
  }
  m_page.dispatcher().cancelPointerCapture();
  m_page.dispatcher().setFocus(m_fullscreenView->focusArea());
  surface.requestLayout();
}

void PreviewController::exitVideoFullscreen() {
  if (m_fullscreenView == nullptr) {
    return;
  }
  auto& surface = m_page.surface();
  VideoFullscreenView* view = std::exchange(m_fullscreenView, nullptr);
  Node* parent = std::exchange(m_fullscreenParent, nullptr);
  if (m_renderer.makeCurrent(surface.renderTarget())) {
    view->setVideoFrame(surface.renderTarget().renderer(), {}, false, 0.0, 0.0, false);
  }
  if (parent != nullptr) {
    (void)parent->removeChild(view);
  }
  m_video.setMaxResolution(512);
  if (!m_windowWasFullscreen && surface.fullscreen()) {
    surface.toggleFullscreen();
  }
  m_windowWasFullscreen = false;
  surface.requestLayout();
}

void PreviewController::showVideoMenu(bool quick, float x, float y, std::uint32_t serial) {
  if (!m_page.active() || !m_video.frame() || (quick ? !m_quickPreview : m_page.popupSurface() != nullptr)) {
    return;
  }
  using P = luciole::BrowserPreference;
  static constexpr std::array toggles{
      std::pair{"preview.video.autoplay", P::VideoPreviewAutoplay},
      std::pair{"preview.video.loop", P::VideoPreviewLoop}, std::pair{"preview.video.sound", P::VideoPreviewSound}
  };
  std::vector<ContextMenuControlEntry> entries;
  for (std::size_t i = 0; i < toggles.size(); ++i) {
    const auto& [label, preference] = toggles[i];
    entries.push_back(
        {.id = static_cast<int>(i),
         .label = i18n::tr(label),
         .checkmark = true,
         .toggleState = luciole::preferenceValue(m_page.settings(), preference) ? 1 : 0}
    );
  }
  const std::weak_ptr<int> lifetime = m_lifetime;
  const auto activate = [this, lifetime](int id) {
    if (!lifetime.expired()) {
      const auto preference = toggles[static_cast<std::size_t>(id)].second;
      m_preferences.submit({{preference, !luciole::preferenceValue(m_page.settings(), preference)}});
    }
  };
  if (quick) {
    m_page.dialogDropdown().openContextMenu(std::move(entries), activate, x, y, serial);
  } else {
    m_page.showContextMenu(std::move(entries), activate, {x, y, 1, 1});
  }
}

void PreviewController::videoChanged() {
  if (m_fullscreenView != nullptr) {
    auto& surface = m_page.surface();
    if (m_renderer.makeCurrent(surface.renderTarget())
        && m_fullscreenView->setVideoFrame(
            surface.renderTarget().renderer(), m_video.frame(), m_video.paused(), m_video.position(),
            m_video.duration(), m_page.settings().videoPreview.sound
        )) {
      surface.requestLayout();
    }
    return;
  }
  Surface* surface = &m_page.surface();
  auto* view = m_view;
  if (m_quickPreview) {
    surface = m_page.popupSurface();
    view = m_quickPreview;
  }
  if (view
      && surface
      && view->visible()
      && m_renderer.makeCurrent(surface->renderTarget())
      && view->setVideoFrame(
          surface->renderTarget().renderer(), m_video.frame(), m_video.paused(), m_video.position(), m_video.duration(),
          m_page.settings().videoPreview.sound
      )) {
    surface->requestLayout();
  }
}

bool PreviewController::quickPreviewExpanded() const {
  const auto& view = m_preview.snapshot();
  return m_quickPreview
      && m_expandQuickPreview
      && view.entry
      && (!view.text.empty()
          || (view.status == luciole::PreviewStatus::Loading
              && view.entry->contentType
              && luciole::contentTypeIsText(*view.entry->contentType)));
}

void PreviewController::toggleQuickPreviewExpanded() {
  if (m_quickPreview && m_page.popupSurface() && !m_preview.snapshot().text.empty()) {
    m_expandQuickPreview = !m_expandQuickPreview;
    m_page.popupSurface()->requestLayout();
  }
}

std::pair<float, float> PreviewController::quickPreviewSize() const {
  const auto windowHeight = static_cast<float>(m_page.surface().height());
  if (quickPreviewExpanded()) {
    return {m_page.dialogWidth(DialogWidth::Large), std::max(1.0F, windowHeight - 64.0F)};
  }
  return {m_page.dialogWidth(DialogWidth::Medium), std::max(1.0F, std::min(620.0F, windowHeight - 48.0F))};
}

void PreviewController::showQuickPreview() {
  m_expandQuickPreview = false;
  const auto height = quickPreviewSize().second;
  auto view = makeView(true);
  auto* control = view.get();
  view->setFlexGrow(1);
  m_page.showDialog(
      ui::column({.align = FlexAlign::Stretch, .minHeight = height, .maxHeight = height}, std::move(view)),
      DialogWidth::Medium, PopupDismiss::OutsideClick
  );
  if (m_page.popupSurface()) {
    m_page.activePopup().bind(ActivePopup::Kind::QuickPreview, [this] { m_quickPreview = nullptr; });
    m_quickPreview = control;
    sync();
  }
}

bool PreviewController::selectionKey(const KeyboardEvent& event) {
  if (m_fullscreenView != nullptr && m_page.popupSurface() == nullptr) {
    if (!event.pressed || event.preedit) {
      return false;
    }
    using K = luciole::KeybindCommand;
    if (!event.repeat
        && (luciole::keybindMatches(K::Cancel, event.sym, event.modifiers)
            || luciole::keybindMatches(K::Fullscreen, event.sym, event.modifiers))) {
      exitVideoFullscreen();
      return true;
    }
    if (m_fullscreenView->key(event.sym, event.modifiers)) {
      return true;
    }
    return false;
  }
  auto* view = m_page.popupSurface() ? m_quickPreview : m_view;
  return view && event.pressed && !event.preedit && view->selectionKey(event.sym, event.modifiers);
}

bool PreviewController::quickPreviewKey(const KeyboardEvent& event) {
  if (!m_quickPreview || !event.pressed || event.preedit) {
    return false;
  }
  using K = luciole::KeybindCommand;
  const bool cancel = luciole::keybindMatches(K::Cancel, event.sym, event.modifiers);
  const bool up = luciole::keybindMatches(K::MoveUp, event.sym, event.modifiers);
  const bool down = luciole::keybindMatches(K::MoveDown, event.sym, event.modifiers);
  const bool left = luciole::keybindMatches(K::MoveLeft, event.sym, event.modifiers);
  const bool right = luciole::keybindMatches(K::MoveRight, event.sym, event.modifiers);
  const bool navigation = up || down || left || right;
  const bool quickPreview = luciole::shortcutMatches(Action::QuickPreview, event.sym, event.modifiers);
  if (!cancel && !navigation && !quickPreview && event.modifiers != 0) {
    return false;
  }
  if (cancel || quickPreview) {
    m_page.dismissPopup();
    return true;
  }
  // Navigation walks the files as in the view behind: one item left/right, one list row or grid row up/down.
  const bool vertical = up || down;
  const bool previous = left || up;
  if (navigation) {
    auto& model = m_page.browser().model();
    const auto& rows = model.rows();
    const auto selected = model.selectedIds();
    if (selected.size() == 1) {
      const auto found = std::ranges::find(rows, selected.front());
      if (found != rows.end()) {
        const auto stride = vertical && m_page.viewMode() == luciole::ViewMode::Grid && m_page.fileList()
            ? static_cast<std::ptrdiff_t>(std::max<std::size_t>(1, m_page.fileList()->layoutColumnCount()))
            : 1;
        // Clamped like the grid: Down from the last full row lands on the last item.
        const auto index = std::clamp(
            static_cast<std::ptrdiff_t>(found - rows.begin()) + (previous ? -stride : stride), std::ptrdiff_t{0},
            static_cast<std::ptrdiff_t>(rows.size()) - 1
        );
        model.select(rows[static_cast<std::size_t>(index)]);
      }
    }
    sync();
    m_page.popupSurface()->requestLayout();
    return true;
  }
  return false;
}

void PreviewController::layoutPane(bool show) {
  auto& surface = m_page.surface();
  if (m_bounds && show) {
    if (!m_view) {
      auto view = makeView(false);
      m_view = view.get();
      view->setParticipatesInLayout(false);
      view->setZIndex(20);
      m_page.sceneRoot().addChild(std::move(view));
    }
    const auto& snapshot = m_preview.snapshot();
    m_view->setVisible(true);
    m_view->setFill(colorSpecFromRole(ColorRole::Surface, static_cast<float>(m_page.settings().backgroundOpacity)));
    m_view->setVideoFrame(
        surface.renderTarget().renderer(), m_quickPreview ? nullptr : m_video.frame(), m_video.paused(),
        m_video.position(), m_video.duration(), m_page.settings().videoPreview.sound
    );
    m_view->sync(
        snapshot, m_bounds->width, m_bounds->height,
        snapshot.entry ? m_page.browser().model().typeLabel(snapshot.entry->id) : "",
        m_page.settings().presentation.timeFormat
    );
    // Releasing a shown fallback icon every layout would drop its texture before the async upload lands.
    if (!m_view->showsImage()) {
      m_view->clear(surface.renderTarget().renderer());
    }
    m_view->arrange(surface.renderTarget().renderer(), *m_bounds);
  } else if (m_view) {
    m_view->setVisible(false);
    m_view->setVideoFrame(surface.renderTarget().renderer(), {}, false);
    m_view->clear(surface.renderTarget().renderer());
  }
  if (!show && !m_quickPreview && m_fullscreenView == nullptr) {
    m_video.clear();
  }
  if (m_fullscreenView != nullptr) {
    m_fullscreenView->setVideoFrame(
        surface.renderTarget().renderer(), m_video.frame(), m_video.paused(), m_video.position(), m_video.duration(),
        m_page.settings().videoPreview.sound
    );
    m_fullscreenView->arrangeFullscreen(
        surface.renderTarget().renderer(),
        {0.0F, 0.0F, static_cast<float>(surface.width()), static_cast<float>(surface.height())}
    );
  }
}

void PreviewController::hidePane() {
  exitVideoFullscreen();
  m_video.clear();
  m_preview.clear();
  if (m_view) {
    m_view->setVisible(false);
  }
  if (m_view && m_renderer.makeCurrent(m_page.surface().renderTarget())) {
    m_view->setVideoFrame(m_page.surface().renderTarget().renderer(), {}, false);
    m_view->clear(m_page.surface().renderTarget().renderer());
  }
}

void PreviewController::layoutQuickPreview() {
  if (!m_quickPreview) {
    return;
  }
  // Before the dialog measures itself: the preview has a fixed height that follows the window.
  const auto [width, height] = quickPreviewSize();
  auto* root = m_page.activePopup().root();
  root->setMinHeight(height);
  root->setMaxHeight(height);
  const auto& snapshot = m_preview.snapshot();
  m_quickPreview->setVideoFrame(
      m_page.popupSurface()->renderTarget().renderer(), m_video.frame(), m_video.paused(), m_video.position(),
      m_video.duration(), m_page.settings().videoPreview.sound
  );
  m_quickPreview->sync(
      snapshot, width, height, snapshot.entry ? m_page.browser().model().typeLabel(snapshot.entry->id) : "",
      m_page.settings().presentation.timeFormat, quickPreviewExpanded()
  );
  if (!m_quickPreview->showsImage()) {
    m_quickPreview->clear(m_page.popupSurface()->renderTarget().renderer());
  }
}
