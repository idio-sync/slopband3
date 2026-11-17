// Checks the FPS counter's model (src/Launcher/ui/fps_counter_model.h): its
// settings' values, where its box goes in each corner, the colour its game
// rate takes against the target, and its lines' text.

#include <doctest/doctest.h>
#include <string>
#include <vector>
#include "src/Launcher/ui/fps_counter_model.h"

using namespace band3::launcher::ui;

TEST_CASE("the FPS counter's settings read as their styles and corners") {
    CHECK(FpsCounterStyleFrom("simple") == FpsCounterStyle::kSimple);
    CHECK(FpsCounterStyleFrom("detailed") == FpsCounterStyle::kDetailed);
    CHECK(FpsCounterStyleFrom("") == FpsCounterStyle::kSimple);
    CHECK(ScreenCornerFrom("top_left") == ScreenCorner::kTopLeft);
    CHECK(ScreenCornerFrom("top_right") == ScreenCorner::kTopRight);
    CHECK(ScreenCornerFrom("bottom_left") == ScreenCorner::kBottomLeft);
    CHECK(ScreenCornerFrom("bottom_right") == ScreenCorner::kBottomRight);
    CHECK(ScreenCornerFrom("middle") == ScreenCorner::kTopLeft);
}

TEST_CASE("the FPS counter's box sits the margin in from its corner's edges") {
    // a 100x40 box in a 1920x1080 window, 12 in
    const auto at = [](ScreenCorner c) { return CornerBoxOrigin(c, 1920, 1080, 100, 40, 12); };
    CHECK(at(ScreenCorner::kTopLeft).x == 12);
    CHECK(at(ScreenCorner::kTopLeft).y == 12);
    CHECK(at(ScreenCorner::kTopRight).x == 1920 - 12 - 100);
    CHECK(at(ScreenCorner::kTopRight).y == 12);
    CHECK(at(ScreenCorner::kBottomLeft).x == 12);
    CHECK(at(ScreenCorner::kBottomLeft).y == 1080 - 12 - 40);
    CHECK(at(ScreenCorner::kBottomRight).x == 1920 - 12 - 100);
    CHECK(at(ScreenCorner::kBottomRight).y == 1080 - 12 - 40);
}

TEST_CASE("the game's rate holds, falls short or falls well short of its target") {
    CHECK(HealthFor(119.6, 120) == FpsHealth::kHolding);
    CHECK(HealthFor(114, 120) == FpsHealth::kHolding);
    CHECK(HealthFor(113, 120) == FpsHealth::kShort);
    CHECK(HealthFor(96, 120) == FpsHealth::kShort);
    CHECK(HealthFor(95, 120) == FpsHealth::kWellShort);
    // unknown either way: no colour
    CHECK(HealthFor(0, 120) == FpsHealth::kHolding);
    CHECK(HealthFor(50, 0) == FpsHealth::kHolding);
}

TEST_CASE("Simple shows the game's rate whole") {
    CHECK(SimpleFpsText(119.6) == "120");
    CHECK(SimpleFpsText(59.94) == "60");
    CHECK(SimpleFpsText(0) == "--");
}

TEST_CASE("Detailed lists the game's rate first, and the wait to the screen only once known") {
    const auto labels = [](const std::vector<FpsLine>& lines) {
        std::vector<std::string> out;
        for (const FpsLine& line : lines) out.push_back(line.label);
        return out;
    };
    const std::vector<FpsLine> lines =
        DetailedFpsLines({.game_fps = 120, .target_fps = 120, .window_fps = 60, .latency_ms = 4.25});
    CHECK(labels(lines) == std::vector<std::string>{"Game", "Frame time", "Target", "Window", "To screen"});
    CHECK(lines[0].value == "120.0 fps");
    CHECK(lines[1].value == "8.33 ms");
    CHECK(lines[2].value == "120 fps");
    CHECK(lines[3].value == "60.0 fps");
    CHECK(lines[4].value == "4.2 ms");

    const std::vector<FpsLine> emulated = DetailedFpsLines({.game_fps = 0, .target_fps = 119.88, .window_fps = 0});
    CHECK(labels(emulated) == std::vector<std::string>{"Game", "Frame time", "Target", "Window"});
    CHECK(emulated[0].value == "--");
    CHECK(emulated[1].value == "--");
    CHECK(emulated[2].value == "119.88 fps");
}

TEST_CASE("Detailed's computer lines follow the game's, CPU and RAM first and the GPU's once known") {
    FpsReading r{.game_fps = 120, .target_fps = 120, .window_fps = 120};
    CHECK(DetailedFpsLines(r).size() == 4);  // no computer lines unless asked

    r.resources = true;
    std::vector<FpsLine> lines = DetailedFpsLines(r);
    REQUIRE(lines.size() == 6);
    CHECK(lines[4].label == "CPU");
    CHECK(lines[4].value == "--");
    CHECK(lines[4].group_start);
    CHECK(lines[5].label == "RAM");
    CHECK(lines[5].value == "--");
    CHECK_FALSE(lines[5].group_start);

    r.cpu_percent = 23.4;
    r.ram_bytes = 3ull << 29;  // 1.5 GB
    r.gpu_percent = 45.6;
    r.gpu_memory_bytes = 1ull << 31;  // 2 GB
    lines = DetailedFpsLines(r);
    REQUIRE(lines.size() == 8);
    CHECK(lines[4].value == "23%");
    CHECK(lines[5].value == "1.50 GB");
    CHECK(lines[6].label == "GPU");
    CHECK(lines[6].value == "46%");
    CHECK(lines[7].label == "GPU memory");
    CHECK(lines[7].value == "2.00 GB");
}
