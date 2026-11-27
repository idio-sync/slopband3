#pragma once

#include <cstdint>
#include <span>
#include <vector>

// native_flare_occlusion: the lens flares' visibility tests measured against
// the native renderer's depth, so a flare behind a character or the set dims
// or hides as on a 360, a frame or two late.
//
// DxRnd::DoPointTests (DoWorldEnd, after the world) tests each flare with an
// occlusion query around a point (D3DPT_POINTLIST, one vertex) and an area (a
// 4-vertex strip over its rect), screen-space vertices at the flare's depth
// (DxCam::ProjectZ / 2^24, reversed as TheDxRnd draws), drawn against the
// world's depth with ZFunc GREATER. query_answers.cpp records each test as
// its query ends (TheRnd's screen pixels and that depth) and FinishFrame hands
// the frame's to its FrameCapture. gpu_view.cpp's PSFlareTest (enhance.hlsl)
// samples the frame's depth over each test's pixels, mapped into the native
// picture (the game's 16:9 in its middle, RasterOptions::overlay_edge), and
// reads back the share where nothing nearer drew; SetFlareResults keeps the
// newest. The game's answers (the pixels each draw covers, query_answers.h)
// are scaled by the share the newest results found for the test in the same
// place among its frame's (and roughly where it was), the point's to 0 if none.

namespace band3::render {

struct FlareTest {
    // the pixels the test's draw covers, [x0, x1) x [y0, y1), centres at whole
    // numbers (DoPointTests' half-pixel offset), in screen_w x screen_h
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float screen_w = 0, screen_h = 0;
    // the flare's depth as drawn: reversed ProjectZ, 1 nearest
    float z = 0;
    // its place among the frame's tests
    uint32_t index = 0;
};

// The tests the game drew since the last call (FinishFrame, on the game's
// render thread), each with its place among them; empty with
// native_flare_occlusion off.
std::vector<FlareTest> TakeFlareTests();

// The GPU's measure of `tests` (a frame's, in order): the share of each where
// nothing nearer drew, 0..1. Any thread.
void SetFlareResults(std::span<const FlareTest> tests, std::span<const float> visible);

// The depth the native renderer keeps for a test at `z` (kNearW / w): the
// flare's clip w from ProjectZ's inverse, with the camera's near and far
// planes and z range; 0 if the camera doesn't give one.
float FlareDepth(float z, float cam_near, float cam_far, float zrange0, float zrange1);

}  // namespace band3::render
