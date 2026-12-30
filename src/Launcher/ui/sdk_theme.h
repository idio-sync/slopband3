#pragma once
#include <rex/ui/style.h>

// What the SDK draws itself (a message box the game asks for, its console and
// overlays) in the theme's colours rather than its green ones.

namespace band3::launcher::ui {

// For the look set (theme.h's SetLook): the SDK's style, and ImGui's from it,
// which the SDK made from its own as it started (its ApplyDefaultStyle isn't in
// a library band3 links).
void ApplySdkTheme(rex::ui::Style& style, ImGuiStyle& imgui);

}
