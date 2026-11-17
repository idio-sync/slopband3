#include "fps_counter_model.h"
#include <cmath>
#include <format>

namespace band3::launcher::ui {

FpsCounterStyle FpsCounterStyleFrom(std::string_view setting) {
    return setting == "detailed" ? FpsCounterStyle::kDetailed : FpsCounterStyle::kSimple;
}

ScreenCorner ScreenCornerFrom(std::string_view setting) {
    if (setting == "top_right") return ScreenCorner::kTopRight;
    if (setting == "bottom_left") return ScreenCorner::kBottomLeft;
    if (setting == "bottom_right") return ScreenCorner::kBottomRight;
    return ScreenCorner::kTopLeft;
}

BoxOrigin CornerBoxOrigin(ScreenCorner corner, float display_w, float display_h, float box_w,
                          float box_h, float margin) {
    const bool right = corner == ScreenCorner::kTopRight || corner == ScreenCorner::kBottomRight;
    const bool bottom = corner == ScreenCorner::kBottomLeft || corner == ScreenCorner::kBottomRight;
    return {right ? display_w - margin - box_w : margin, bottom ? display_h - margin - box_h : margin};
}

FpsHealth HealthFor(double fps, double target) {
    if (fps <= 0 || target <= 0) return FpsHealth::kHolding;
    if (fps >= target * 0.95) return FpsHealth::kHolding;
    if (fps >= target * 0.80) return FpsHealth::kShort;
    return FpsHealth::kWellShort;
}

std::string SimpleFpsText(double fps) {
    if (fps <= 0) return "--";
    return std::format("{}", static_cast<long>(std::lround(fps)));
}

std::vector<FpsLine> DetailedFpsLines(const FpsReading& r) {
    const auto rate = [](double fps) { return fps > 0 ? std::format("{:.1f} fps", fps) : std::string("--"); };
    std::vector<FpsLine> lines;
    lines.push_back({"Game", rate(r.game_fps)});
    lines.push_back({"Frame time", r.game_fps > 0 ? std::format("{:.2f} ms", 1000.0 / r.game_fps) : "--"});
    // whole when it is (120), else as the display has it (119.88)
    std::string target = "--";
    if (r.target_fps > 0) {
        target = std::abs(r.target_fps - std::round(r.target_fps)) < 0.005
                     ? std::format("{:.0f} fps", r.target_fps)
                     : std::format("{:.2f} fps", r.target_fps);
    }
    lines.push_back({"Target", target});
    lines.push_back({"Window", rate(r.window_fps)});
    if (r.latency_ms > 0) lines.push_back({"To screen", std::format("{:.1f} ms", r.latency_ms)});
    if (!r.resources) return lines;
    const auto percent = [](double p) { return p >= 0 ? std::format("{:.0f}%", p) : std::string("--"); };
    // in GB as Task Manager has them (2^30 bytes)
    const auto size = [](uint64_t bytes) {
        return bytes > 0 ? std::format("{:.2f} GB", double(bytes) / double(1ull << 30)) : std::string("--");
    };
    lines.push_back({"CPU", percent(r.cpu_percent), true});
    lines.push_back({"RAM", size(r.ram_bytes)});
    if (r.gpu_percent >= 0) lines.push_back({"GPU", percent(r.gpu_percent)});
    if (r.gpu_memory_bytes > 0) lines.push_back({"GPU memory", size(r.gpu_memory_bytes)});
    return lines;
}

}  // namespace band3::launcher::ui
