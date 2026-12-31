// Checks a finger as the mouse (src/Input/touch_pointer.cpp): a tap clicks as
// the finger lifts, a drag up or down turns the wheel without a click, one
// sideways holds the button, and only the first finger counts.

#include <doctest/doctest.h>
#include <vector>
#include "src/Input/touch_pointer.h"

using namespace band3::input::touch;
using Kind = PointerEvent::Kind;

namespace {

std::vector<Kind> Kinds(const std::vector<PointerEvent>& events) {
    std::vector<Kind> out;
    for (const PointerEvent& e : events) out.push_back(e.kind);
    return out;
}

}

TEST_CASE("a tap clicks where the finger landed, as it lifts") {
    TouchPointer p;
    CHECK(p.Down(1, {100, 200}, 1) == std::vector<PointerEvent>{{Kind::kMove, {100, 200}}});
    // a finger is never quite still
    CHECK(p.Move(1, {106, 195}).empty());
    CHECK(p.Up(1, {106, 195}) == std::vector<PointerEvent>{{Kind::kMove, {100, 200}},
                                                           {Kind::kPress, {100, 200}},
                                                           {Kind::kRelease, {100, 200}}});
    // lifted: nothing more of it
    CHECK(p.Up(1, {106, 195}).empty());
}

TEST_CASE("a drag down scrolls up the list, without a click") {
    TouchPointer p;
    p.Down(1, {100, 200}, 1);
    float wheel = 0;
    for (float y = 210; y <= 420; y += 10) {
        for (const PointerEvent& e : p.Move(1, {100, y})) {
            CHECK(e.kind == Kind::kWheel);
            // over the list it began on
            CHECK(e.at == Point{100, 200});
            wheel += e.wheel;
        }
    }
    CHECK(wheel == int(220 / TouchPointer::kPerNotch));
    CHECK(p.Up(1, {100, 420}).empty());

    // and up, down it
    p.Down(1, {100, 400}, 1);
    const auto up = p.Move(1, {100, 400 - 2.5f * TouchPointer::kPerNotch});
    REQUIRE(up.size() == 1);
    CHECK(up[0].wheel == -2);
}

TEST_CASE("the distances grow with the screen") {
    TouchPointer p;
    p.Down(1, {100, 200}, 3);
    CHECK(p.Move(1, {100, 200 + 2 * TouchPointer::kSlop}).empty());
    const auto moved = p.Move(1, {100, 200 + 3 * TouchPointer::kPerNotch});
    REQUIRE(moved.size() == 1);
    CHECK(moved[0].wheel == 1);
}

TEST_CASE("a drag sideways holds the button from where it began") {
    TouchPointer p;
    p.Down(1, {100, 200}, 1);
    CHECK(p.Move(1, {140, 204}) ==
          std::vector<PointerEvent>{{Kind::kPress, {100, 200}}, {Kind::kMove, {140, 204}}});
    CHECK(Kinds(p.Move(1, {180, 260})) == std::vector<Kind>{Kind::kMove});
    CHECK(p.Up(1, {190, 260}) == std::vector<PointerEvent>{{Kind::kRelease, {190, 260}}});
}

TEST_CASE("only the first finger down is the mouse") {
    TouchPointer p;
    p.Down(1, {100, 200}, 1);
    CHECK(p.Down(2, {500, 200}, 1).empty());
    CHECK(p.Move(2, {500, 400}).empty());
    CHECK(p.Up(2, {500, 400}).empty());
    CHECK(p.Up(1, {100, 200}).size() == 3);
}

TEST_CASE("a finger taken from the mouse lets go of the button, and clicks nothing") {
    TouchPointer p;
    CHECK(p.Cancel().empty());
    p.Down(1, {100, 200}, 1);
    CHECK(p.Cancel().empty());
    CHECK(p.Up(1, {100, 200}).empty());

    p.Down(1, {100, 200}, 1);
    p.Move(1, {160, 200});
    CHECK(p.Cancel() == std::vector<PointerEvent>{{Kind::kRelease, {160, 200}}});
    CHECK(p.Up(1, {160, 200}).empty());
}
