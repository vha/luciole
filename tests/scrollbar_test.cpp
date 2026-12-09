#include "render/scene/input_dispatcher.h"
#include "test_check.h"
#include "ui/controls/scrollbar.h"

#include <linux/input-event-codes.h>
#include <memory>
#include <utility>

namespace {

  void trackDrag(ScrollOrientation orientation) {
    constexpr float viewportExtent = 100.0F;
    constexpr float contentExtent = 500.0F;
    constexpr float maxOffset = contentExtent - viewportExtent;
    constexpr float midpoint = viewportExtent * 0.5F;

    const bool horizontal = orientation == ScrollOrientation::Horizontal;
    float offset = maxOffset * 0.5F;
    Scrollbar bar;
    bar.setOrientation(orientation);
    bar.setFrameSize(
        horizontal ? viewportExtent : bar.reservedThickness(), horizontal ? bar.reservedThickness() : viewportExtent
    );
    bar.setTrackInset(5.0F);
    bar.update(viewportExtent, contentExtent, offset);
    bar.setOnScrollChanged([&](float value) {
      offset = value;
      bar.update(viewportExtent, contentExtent, offset);
    });

    InputDispatcher input;
    input.setSceneRoot(&bar);
    const auto point = [horizontal](float along, float across) {
      return horizontal ? std::pair{along, across} : std::pair{across, along};
    };
    const auto move = [&](float along, float across = 1.0F) {
      const auto [x, y] = point(along, across);
      input.pointerMotion(x, y, 1);
    };
    const auto button = [&](float along, bool pressed, float across = 1.0F) {
      const auto [x, y] = point(along, across);
      TEST_CHECK(input.pointerButton(x, y, BTN_LEFT, pressed, 1, 0, false));
    };

    for (const float start : {10.0F, 90.0F}) {
      const float endOffset = start < midpoint ? 0.0F : maxOffset;
      move(start);
      button(start, true);
      TEST_NEAR(offset, endOffset, 0.01F);
      move(start < midpoint ? start + 1.0F : start - 1.0F);
      TEST_NEAR(offset, endOffset, 0.01F);
      move(midpoint, 25.0F);
      TEST_NEAR(offset, maxOffset * 0.5F, 0.01F);
      button(midpoint, false, 25.0F);
      move(start);
      TEST_NEAR(offset, maxOffset * 0.5F, 0.01F);
    }

    const float grab = midpoint - 8.0F;
    move(grab);
    button(grab, true);
    TEST_NEAR(offset, maxOffset * 0.5F, 0.01F);
    move(grab + 6.0F);
    TEST_NEAR(offset, maxOffset * 0.5F + 6.0F * maxOffset / bar.thumbTravel(), 0.01F);
    button(grab + 6.0F, false);
  }

} // namespace

int main() {
  trackDrag(ScrollOrientation::Vertical);
  trackDrag(ScrollOrientation::Horizontal);
}
