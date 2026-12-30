#include "sdk_theme.h"
#include <utility>
#include "theme.h"

namespace band3::launcher::ui {

namespace {

rex::ui::Color Color(ImU32 color) { return rex::ui::FromImVec4(ImGui::ColorConvertU32ToFloat4(color)); }

rex::ui::Color White(float alpha) { return rex::ui::Color::FromRGBA(1, 1, 1, alpha); }

ImVec2 Size(rex::Vec2 v) { return ImVec2(v.x, v.y); }

// ImGui's slots from the SDK's roles
void Fill(ImGuiStyle& imgui, const rex::ui::Palette& p, const rex::ui::Metrics& m) {
    const rex::ui::ControlPalette& c = p.controls;
    const std::pair<ImGuiCol, rex::ui::Color> slots[] = {
        {ImGuiCol_Text, p.text},
        {ImGuiCol_TextDisabled, p.text_disabled},
        {ImGuiCol_WindowBg, p.panel.WithAlpha(m.window_alpha.overlay)},
        {ImGuiCol_PopupBg, p.panel_popup},
        {ImGuiCol_Border, p.border},
        {ImGuiCol_FrameBg, c.frame},
        {ImGuiCol_FrameBgHovered, c.frame_hovered},
        {ImGuiCol_FrameBgActive, c.frame_active},
        {ImGuiCol_TitleBg, c.title},
        {ImGuiCol_TitleBgActive, c.title_active},
        {ImGuiCol_TitleBgCollapsed, c.title_collapsed},
        {ImGuiCol_MenuBarBg, c.menu_bar},
        {ImGuiCol_ScrollbarBg, c.scrollbar},
        {ImGuiCol_ScrollbarGrab, c.scrollbar_grab},
        {ImGuiCol_ScrollbarGrabHovered, c.scrollbar_grab_hovered},
        {ImGuiCol_ScrollbarGrabActive, c.scrollbar_grab_active},
        {ImGuiCol_CheckMark, c.check_mark},
        {ImGuiCol_SliderGrab, c.slider_grab},
        {ImGuiCol_SliderGrabActive, c.slider_grab_active},
        {ImGuiCol_Button, p.accent.WithAlpha(p.button_alpha)},
        {ImGuiCol_ButtonHovered, p.accent_hovered},
        {ImGuiCol_ButtonActive, p.accent_active},
        {ImGuiCol_Header, c.header},
        {ImGuiCol_HeaderHovered, c.header_hovered},
        {ImGuiCol_HeaderActive, c.header_active},
        {ImGuiCol_Separator, c.separator},
        {ImGuiCol_SeparatorHovered, c.separator_hovered},
        {ImGuiCol_SeparatorActive, c.separator_active},
        {ImGuiCol_ResizeGrip, c.resize_grip},
        {ImGuiCol_ResizeGripHovered, c.resize_grip_hovered},
        {ImGuiCol_ResizeGripActive, c.resize_grip_active},
        {ImGuiCol_Tab, c.tab},
        {ImGuiCol_TabHovered, c.tab_hovered},
        {ImGuiCol_TabSelected, c.tab_active},
        {ImGuiCol_TabDimmed, c.tab_unfocused},
        {ImGuiCol_TabDimmedSelected, c.tab_unfocused_active},
        {ImGuiCol_TextSelectedBg, c.selection},
        {ImGuiCol_TableHeaderBg, c.table_header},
        {ImGuiCol_TableBorderStrong, c.table_border_strong},
        {ImGuiCol_TableBorderLight, c.table_border_light},
        {ImGuiCol_TextLink, c.text_link},
        {ImGuiCol_NavCursor, c.nav_cursor},
        {ImGuiCol_ModalWindowDimBg, p.overlay_dim},
    };
    for (const auto& [slot, color] : slots) imgui.Colors[slot] = rex::ui::ToImVec4(color);

    imgui.WindowRounding = m.window_rounding;
    imgui.ScrollbarRounding = imgui.TabRounding = m.rounding;
    imgui.FrameRounding = m.frame_rounding;
    imgui.ChildRounding = m.child_rounding;
    imgui.PopupRounding = m.popup_rounding;
    imgui.GrabRounding = m.grab_rounding;
    imgui.WindowPadding = Size(m.window_padding);
    imgui.ItemSpacing = Size(m.item_spacing);
    imgui.FramePadding = Size(m.frame_padding);
}

}

void ApplySdkTheme(rex::ui::Style& style, ImGuiStyle& imgui) {
    const bool flat = SimpleLook();
    const rex::ui::Color yellow = Color(color::kYellow);
    const rex::ui::Color level = Color(color::kLevel);
    const rex::ui::Color band = Color(flat ? color::kFlatBand : color::kTeal).WithAlpha(1);
    const rex::ui::Color panel = Color(flat ? color::kFlatPanel : color::kNavy);

    // buttons keep white text, so the accent is the teal, not the yellow
    rex::ui::Palette& p = style.palette;
    p.accent = Color(color::kFlatBand);
    p.button_alpha = 1;
    p.accent_hovered = level;
    p.accent_active = level.Scaled(0.8f);
    p.panel = panel;
    p.panel_popup = panel;
    p.text = Color(color::kText);
    p.text_muted = Color(color::kMuted);
    p.text_disabled = Color(color::kMuted);
    p.border = Color(flat ? color::kFlatPanelEdge : color::kTealEdge);
    p.highlight = yellow;
    p.overlay_dim = rex::ui::Color::FromRGBA(0, 0, 0, 0.62f);

    rex::ui::ControlPalette& c = p.controls;
    c.frame = White(0.12f);
    c.frame_hovered = White(0.18f);
    c.frame_active = White(0.18f);
    c.title = band.Scaled(0.6f);
    c.title_active = band.Scaled(0.75f);
    c.title_collapsed = c.title;
    c.menu_bar = c.title;
    c.scrollbar = White(0);
    c.scrollbar_grab = White(0.3f);
    c.scrollbar_grab_hovered = White(0.45f);
    c.scrollbar_grab_active = yellow;
    c.check_mark = yellow;
    c.slider_grab = Color(color::kLevelKnob);
    c.slider_grab_active = yellow;
    c.header = band.WithAlpha(0.5f);
    c.header_hovered = level.WithAlpha(0.8f);
    c.header_active = level;
    c.separator = White(0.15f);
    c.separator_hovered = level;
    c.separator_active = yellow;
    c.resize_grip = White(0.2f);
    c.resize_grip_hovered = White(0.45f);
    c.resize_grip_active = yellow;
    c.tab = band.Scaled(0.6f);
    c.tab_hovered = level;
    c.tab_active = band;
    c.tab_unfocused = c.tab;
    c.tab_unfocused_active = c.tab_active;
    c.selection = yellow.WithAlpha(0.35f);
    c.table_header = band.Scaled(0.6f);
    c.table_border_strong = White(0.15f);
    c.table_border_light = White(0.08f);
    c.text_link = level;
    c.nav_cursor = yellow;

    rex::ui::Metrics& m = style.metrics;
    m.window_rounding = 4;
    m.rounding = 4;
    m.frame_rounding = 4;
    m.child_rounding = 4;
    m.popup_rounding = 4;
    m.grab_rounding = 3;
    m.window_padding = {14, 12};
    m.item_spacing = {8, 7};
    m.frame_padding = {10, 6};
    Fill(imgui, p, m);
}

}
