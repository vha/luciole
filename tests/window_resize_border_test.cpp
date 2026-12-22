#include "app/window_resize_border.h"
#include "test_check.h"

#include <exception>
#include <print>

namespace {
  constexpr float kWidth = 1000.0F;
  constexpr float kHeight = 600.0F;

  std::uint32_t edgesAt(float x, float y) { return windowResizeEdges(x, y, kWidth, kHeight); }

  void testInteriorDoesNotResize() {
    TEST_CHECK(edgesAt(kWidth * 0.5F, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_NONE);
    TEST_CHECK(edgesAt(kResizeBorderWidth, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_NONE);
    TEST_CHECK(edgesAt(kWidth - kResizeBorderWidth - 0.5F, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_NONE);
    TEST_CHECK(edgesAt(kWidth * 0.5F, kResizeBorderWidth) == XDG_TOPLEVEL_RESIZE_EDGE_NONE);
    TEST_CHECK(edgesAt(kWidth * 0.5F, kHeight - kResizeBorderWidth - 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_NONE);
    // Near a corner but inside both borders.
    TEST_CHECK(edgesAt(kResizeBorderWidth + 1.0F, kResizeBorderWidth + 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_NONE);
  }

  void testEdges() {
    TEST_CHECK(edgesAt(0.0F, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_LEFT);
    TEST_CHECK(edgesAt(kResizeBorderWidth - 0.5F, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_LEFT);
    TEST_CHECK(edgesAt(kWidth - 1.0F, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_RIGHT);
    TEST_CHECK(edgesAt(kWidth - kResizeBorderWidth, kHeight * 0.5F) == XDG_TOPLEVEL_RESIZE_EDGE_RIGHT);
    TEST_CHECK(edgesAt(kWidth * 0.5F, 0.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP);
    TEST_CHECK(edgesAt(kWidth * 0.5F, kHeight - 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM);
  }

  void testCornersReachAlongEdges() {
    const float inside = kResizeCornerLength - 0.5F;
    TEST_CHECK(edgesAt(1.0F, 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT);
    TEST_CHECK(edgesAt(1.0F, inside) == XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT);
    TEST_CHECK(edgesAt(inside, 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT);
    TEST_CHECK(edgesAt(1.0F, kResizeCornerLength) == XDG_TOPLEVEL_RESIZE_EDGE_LEFT);
    TEST_CHECK(edgesAt(kResizeCornerLength, 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP);
    TEST_CHECK(edgesAt(kWidth - 1.0F, 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT);
    TEST_CHECK(edgesAt(kWidth - inside, 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT);
    TEST_CHECK(edgesAt(kWidth - kResizeCornerLength - 0.5F, 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_TOP);
    TEST_CHECK(edgesAt(1.0F, kHeight - 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT);
    TEST_CHECK(edgesAt(1.0F, kHeight - inside) == XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT);
    TEST_CHECK(edgesAt(kWidth - 1.0F, kHeight - 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
    TEST_CHECK(edgesAt(kWidth - 1.0F, kHeight - inside) == XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
    TEST_CHECK(edgesAt(kWidth - inside, kHeight - 1.0F) == XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
  }

  void testCursors() {
    constexpr std::uint32_t kOther = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
    TEST_CHECK(windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_NONE, kOther) == kOther);
    TEST_CHECK(windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_TOP, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE);
    TEST_CHECK(
        windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE
    );
    TEST_CHECK(windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_LEFT, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE);
    TEST_CHECK(windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_RIGHT, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE);
    TEST_CHECK(
        windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE
    );
    TEST_CHECK(
        windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE
    );
    TEST_CHECK(
        windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE
    );
    TEST_CHECK(
        windowResizeCursor(XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT, kOther) == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE
    );
  }
} // namespace

int main() {
  try {
    testInteriorDoesNotResize();
    testEdges();
    testCornersReachAlongEdges();
    testCursors();
    std::println("window resize border checks passed");
    return 0;
  } catch (const std::exception& error) {
    std::println(stderr, "window resize border test: {}", error.what());
    return 1;
  }
}
