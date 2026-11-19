#pragma once
#include <cstdint>
#include <string_view>

#include <rex/settings_registry.h>

// Graphics > Render scale (band3's resolution_scale) on rexglue v0.11. v0.10 had
// one SDK setting for it, resolution_scale, which set the emulated GPU's draw
// scale both ways; v0.11 has only the two (gpu.resolution_scale_x and _y), so
// band3 keeps resolution_scale as its own and sets both from it, at the title
// layer: a value the player gives either on the SDK settings page (band3.toml)
// wins. The emulated GPU reads them as it starts, so a change applies at the
// next start.

namespace band3::render {

inline constexpr std::string_view kDrawScaleSettings[] = {"gpu.resolution_scale_x", "gpu.resolution_scale_y"};

// sets both draw scales to `scale` at the title layer
void ApplyResolutionScale(rex::SettingsRegistry& settings, int32_t scale);

}  // namespace band3::render
