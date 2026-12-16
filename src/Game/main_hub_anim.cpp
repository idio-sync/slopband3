#include "main_hub_anim.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

namespace band3::main_hub_anim {

namespace {

// PropKeys::AnimKeysType (RndPropAnim::AddKeys): kPropFloat = 0, kPropQuat = 4.
// PropKeys::ct defaults interpolation to kLinear (1) and SetProp automatically
// sets kTransQuat for (rotation).
constexpr int kPropFloat = 0;
constexpr int kPropQuat = 4;
constexpr float kEndFrame = 80.0f;

// The damped X-axis swing-down curve shared by every built-in main hub button
// in ui/main/gen/main_hub.milo_xbox (mb_career..mb_musicstore, pn_quickplay,
// pn_tour): starts tilted -90 deg around X, swings down past 0 to +24 deg,
// rebounds to -18.5 deg, and settles to 0. Stored with positive w so adjacent
// quaternions always have positive dot product.
struct SwingKey {
    float dt;  // frames after swing start t0
    float x;
    float w;
};

constexpr SwingKey kSwingKeys[] = {
    {0.0f, -0.7071f, 0.7071f},
    {0.6f, -0.62f, 0.78f},
    {1.2f, -0.58f, 0.81f},
    {1.8f, -0.52f, 0.86f},
    {3.0f, -0.33f, 0.94f},
    {4.8f, 0.00f, 1.00f},
    {5.4f, 0.10f, 0.995f},
    {6.0f, 0.17f, 0.985f},
    {6.6f, 0.21f, 0.978f},
    {7.2f, 0.21f, 0.978f},
    {8.4f, 0.16f, 0.987f},
    {11.4f, -0.10f, 0.995f},
    {12.6f, -0.16f, 0.987f},
    {13.8f, -0.16f, 0.987f},
    {16.2f, -0.09f, 0.996f},
    {18.6f, -0.01f, 1.000f},
    {20.4f, 0.01f, 1.000f},
    {27.6f, -0.08f, 0.997f},
    {33.0f, -0.05f, 0.999f},
    {39.0f, -0.01f, 1.000f},
};

std::string Fmt(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4g", static_cast<double>(v));
    return buf;
}

void AppendAlphaKey(std::string& out, std::string_view anim, std::string_view btn, float frame, float alpha) {
    out += " {";
    out += anim;
    out += " set_key_val ";
    out += btn;
    out += " (alpha) ";
    out += Fmt(frame);
    out += ' ';
    out += Fmt(alpha);
    out += '}';
}

void AppendQuatKey(std::string& out, std::string_view anim, std::string_view btn, float frame, float x, float w) {
    out += " {";
    out += anim;
    out += " set_key_val ";
    out += btn;
    out += " (rotation) ";
    out += Fmt(frame);
    out += " (";
    out += Fmt(x);
    out += " 0 0 ";
    out += Fmt(w);
    out += ")}";
}

void AppendAddTrack(std::string& out, std::string_view anim, std::string_view btn, std::string_view prop, int type) {
    out += " {";
    out += anim;
    out += " add_keys ";
    out += btn;
    out += " (";
    out += prop;
    out += ") ";
    out += std::to_string(type);
    out += '}';
}

// Button swings downward starting at `rot_start`, fading alpha from 0 -> 1.
// If `alpha_jump` > 0 (as Play Now's enter anim does, starting at 0.30 right
// as the swing begins), alpha stays 0 until `alpha_start - 1` then jumps to
// `alpha_jump` at `alpha_start` before reaching 1 at `alpha_end`.
void AppendSwingIn(std::string& out, std::string_view anim, std::string_view btn, float rot_start, float alpha_start,
                   float alpha_end, float alpha_jump = 0.0f) {
    out += " {if {&& {exists ";
    out += anim;
    out += "} {! {";
    out += anim;
    out += " has_keys ";
    out += btn;
    out += " (alpha)}}}";

    AppendAddTrack(out, anim, btn, "alpha", kPropFloat);
    AppendAlphaKey(out, anim, btn, 0.0f, 0.0f);
    if (alpha_jump > 0.0f && alpha_start > 1.0f) {
        AppendAlphaKey(out, anim, btn, alpha_start - 1.0f, 0.0f);
        AppendAlphaKey(out, anim, btn, alpha_start, alpha_jump);
    } else if (alpha_start > 0.0f) {
        AppendAlphaKey(out, anim, btn, alpha_start, 0.0f);
    }
    AppendAlphaKey(out, anim, btn, alpha_end, 1.0f);
    if (alpha_end < kEndFrame) {
        AppendAlphaKey(out, anim, btn, kEndFrame, 1.0f);
    }

    AppendAddTrack(out, anim, btn, "rotation", kPropQuat);
    if (rot_start > 0.0f) {
        AppendQuatKey(out, anim, btn, 0.0f, kSwingKeys[0].x, kSwingKeys[0].w);
    }
    for (const SwingKey& k : kSwingKeys) {
        AppendQuatKey(out, anim, btn, rot_start + k.dt, k.x, k.w);
    }
    const float settle = std::min(rot_start + 60.0f, kEndFrame);
    AppendQuatKey(out, anim, btn, settle, 0.0f, 1.0f);
    if (settle < kEndFrame) {
        AppendQuatKey(out, anim, btn, kEndFrame, 0.0f, 1.0f);
    }
    out += '}';
}

// Button fades out over frames 0..5 with flat rotation, matching the built-in
// unselected buttons on every leaving-menu transition.
void AppendFadeOut(std::string& out, std::string_view anim, std::string_view btn) {
    out += " {if {&& {exists ";
    out += anim;
    out += "} {! {";
    out += anim;
    out += " has_keys ";
    out += btn;
    out += " (alpha)}}}";

    AppendAddTrack(out, anim, btn, "alpha", kPropFloat);
    AppendAlphaKey(out, anim, btn, 0.0f, 1.0f);
    AppendAlphaKey(out, anim, btn, 5.0f, 0.0f);
    AppendAlphaKey(out, anim, btn, kEndFrame, 0.0f);

    AppendAddTrack(out, anim, btn, "rotation", kPropQuat);
    AppendQuatKey(out, anim, btn, 0.0f, 0.0f, 1.0f);
    AppendQuatKey(out, anim, btn, kEndFrame, 0.0f, 1.0f);
    out += '}';
}

// Button stays invisible throughout transitions between unrelated menu levels.
void AppendHidden(std::string& out, std::string_view anim, std::string_view btn) {
    out += " {if {&& {exists ";
    out += anim;
    out += "} {! {";
    out += anim;
    out += " has_keys ";
    out += btn;
    out += " (alpha)}}}";

    AppendAddTrack(out, anim, btn, "alpha", kPropFloat);
    AppendAlphaKey(out, anim, btn, 0.0f, 0.0f);
    AppendAlphaKey(out, anim, btn, kEndFrame, 0.0f);
    out += '}';
}

}  // namespace

std::string ExitButtonScript() {
    constexpr std::string_view btn = "mb_exit.btn";
    std::string out =
        "{with main_hub_panel {if {&& {exists mb_exit.btn} {exists 01_main_button_reveal.anim} "
        "{! {01_main_button_reveal.anim has_keys mb_exit.btn (alpha)}}}";

    // Enter / return to top menu: 5 frames after mb_musicstore.btn (which
    // starts at 19 on reveal/playnow/career/training and 14 on customize; on
    // store_to_main mb_shop.btn is the last swinging button at 14).
    for (std::string_view anim : {
             "01_main_button_reveal.anim",
             "01_playnow_to_main.anim",
             "01_career_to_main.anim",
             "01_training_to_main.anim",
         }) {
        AppendSwingIn(out, anim, btn, 24.0f, 24.0f, 43.0f);
    }
    for (std::string_view anim : {
             "01_customize_to_main.anim",
             "01_store_to_main.anim",
         }) {
        AppendSwingIn(out, anim, btn, 19.0f, 19.0f, 38.0f);
    }

    // Leaving top menu for any submenu: 5-frame alpha fade-out.
    for (std::string_view anim : {
             "01_main_to_playnow.anim",
             "01_main_to_career.anim",
             "01_main_to_training.anim",
             "01_main_to_customize.anim",
             "01_main_to_store.anim",
         }) {
        AppendFadeOut(out, anim, btn);
    }

    // Play Now sub-transitions: stay invisible.
    for (std::string_view anim : {
             "01_playnow_to_quickplay.anim",
             "01_quickplay_to_playnow.anim",
             "01_playnow_to_tour.anim",
             "01_tour_to_playnow.anim",
         }) {
        AppendHidden(out, anim, btn);
    }

    out += "}}";
    return out;
}

std::string HeadToHeadScript(float delay) {
    constexpr std::string_view btn = "pn_h2h.btn";
    std::string out =
        "{with main_hub_panel {if {&& {exists pn_h2h.btn} {exists 01_main_to_playnow.anim} "
        "{! {01_main_to_playnow.anim has_keys pn_h2h.btn (alpha)}}}";

    // Enter / return to Play Now: 5 frames after pn_tour.btn (which swings at
    // 6 on main_to_playnow and quickplay_to_playnow). On tour_to_playnow,
    // pn_quickplay swings at 1 while pn_tour slides down, so pn_h2h swings at 6.
    // `delay` puts it a row later still, under Deluxe's Brutal Mode.
    AppendSwingIn(out, "01_main_to_playnow.anim", btn, 11.0f + delay, 11.0f + delay, 21.0f + delay, 0.3f);
    AppendSwingIn(out, "01_quickplay_to_playnow.anim", btn, 11.0f + delay, 5.0f + delay, 21.0f + delay);
    AppendSwingIn(out, "01_tour_to_playnow.anim", btn, 6.0f + delay, 5.0f + delay, 16.0f + delay);

    // Leaving Play Now: 5-frame alpha fade-out.
    for (std::string_view anim : {
             "01_playnow_to_main.anim",
             "01_playnow_to_quickplay.anim",
             "01_playnow_to_tour.anim",
         }) {
        AppendFadeOut(out, anim, btn);
    }

    // All other transitions: stay invisible.
    for (std::string_view anim : {
             "01_main_button_reveal.anim",
             "01_main_to_career.anim",
             "01_career_to_main.anim",
             "01_main_to_training.anim",
             "01_training_to_main.anim",
             "01_main_to_customize.anim",
             "01_customize_to_main.anim",
             "01_main_to_store.anim",
             "01_store_to_main.anim",
         }) {
        AppendHidden(out, anim, btn);
    }

    out += "}}";
    return out;
}

}  // namespace band3::main_hub_anim
