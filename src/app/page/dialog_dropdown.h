#pragma once

#include "ui/controls/context_menu.h"
#include "ui/controls/select_popup_context.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

struct KeyboardEvent;
struct PointerEvent;
struct wl_surface;
class PageContext;
class ContextMenuPopup;
class RenderContext;
class SelectDropdownPopup;
class WaylandConnection;

// Hosts the open dialog's child popup. BrowserPage routes input and closes the child with its parent dialog.
class DialogDropdown final : public SelectPopupContext {
public:
  DialogDropdown(PageContext& page, WaylandConnection& connection, RenderContext& renderer);
  ~DialogDropdown() override;

  // Routes keyboard input while a child popup is open.
  bool key(const KeyboardEvent& event);
  // Routes pointer input. A press outside dismisses the child popup.
  bool pointer(const PointerEvent& event);
  bool owns(const wl_surface* surface) const;
  // Drops the child popup and expires callbacks before the parent dialog closes.
  void reset();
  void closeChild();
  void openContextMenu(
      std::vector<ContextMenuControlEntry> entries, std::function<void(int)> activate, float x, float y,
      std::uint32_t serial
  );

  void openSelectDropdown(const DropdownRequest& request, DropdownCallbacks callbacks) override;
  void closeSelectDropdown() override;
  bool isSelectDropdownOpen() const override;

private:
  PageContext& m_page;
  WaylandConnection& m_connection;
  RenderContext& m_renderer;
  std::unique_ptr<SelectDropdownPopup> m_dropdown;
  std::unique_ptr<ContextMenuPopup> m_contextMenu;
  // Lives until the dialog that opened the dropdown closes; dropdown callbacks check it.
  std::shared_ptr<int> m_dialogLifetime;
};
