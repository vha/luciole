#pragma once

#include "cursor-shape-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include <cstdint>

// When Luciole draws its own window frame, a press this close to the window's edge resizes the window. Within
// kResizeCornerLength of a corner it resizes both edges, so corners are easier to hit than the thin border.
constexpr float kResizeBorderWidth = 6.0F;
constexpr float kResizeCornerLength = 16.0F;

// The xdg_toplevel resize edges under the pointer at (x, y) in a window of the given size; none away from the border.
constexpr std::uint32_t windowResizeEdges(float x, float y, float width, float height) {
  if (x >= kResizeBorderWidth
      && y >= kResizeBorderWidth
      && x < width - kResizeBorderWidth
      && y < height - kResizeBorderWidth) {
    return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
  }
  const bool left = x < kResizeCornerLength;
  const bool right = !left && x >= width - kResizeCornerLength;
  if (y < kResizeCornerLength) {
    return left ? XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT
        : right ? XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT
                : XDG_TOPLEVEL_RESIZE_EDGE_TOP;
  }
  if (y >= height - kResizeCornerLength) {
    return left ? XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT
        : right ? XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT
                : XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
  }
  return left ? XDG_TOPLEVEL_RESIZE_EDGE_LEFT : XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
}

// The cursor shown over the border for `edges`; `shape` when the pointer is not on the border.
constexpr std::uint32_t windowResizeCursor(std::uint32_t edges, std::uint32_t shape) {
  switch (edges) {
  case XDG_TOPLEVEL_RESIZE_EDGE_TOP:
  case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
  case XDG_TOPLEVEL_RESIZE_EDGE_LEFT:
  case XDG_TOPLEVEL_RESIZE_EDGE_RIGHT:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
  case XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT:
  case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE;
  case XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT:
  case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE;
  default:
    return shape;
  }
}
