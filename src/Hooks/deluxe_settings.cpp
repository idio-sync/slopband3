#include "deluxe_settings.h"

#include "src/sdk_compat/cvar.h"
#include "src/sdk_compat/filesystem.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <bit>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/DataArray.h"
#include "src/Game/Script.h"
#include "src/Game/Symbol.h"
#include "src/Game/deluxe_settings.h"
#include "src/Input/joypad_lag_status.h"
#include "src/Launcher/config_file.h"
#include "src/Launcher/launcher_settings.h"
#include "src/settings.h"

// Rock Band 3 Deluxe's settings that band3's take the place of
// (src/Game/deluxe_settings.h). Deluxe reads what it saved in the UI's init
// handler (ui/ui.dta's init, by its init.dta's dx_ui_init.dta), which then
// sets up the panels ({ui init_panels}) and goes to the intro movie. Once the
// panels are set up, Deluxe's values are all read and its menu not yet shown:
// the settings carried over (the first time), the pages' entries taken out,
// and Deluxe's values set to band3's.

extern "C" void __imp__BandUI__InitPanels(PPCContext& ctx, uint8_t* base);
REX_EXTERN(DataVariable);
// DataArray::Remove(this, int index), as overshell_pc_menu.cpp's
REX_EXTERN(DataArray__Remove_8274C368);

namespace {

namespace ds = band3::deluxe_settings;

std::mutex g_mutex;
std::filesystem::path g_config_path;

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    return call;
}

// a script variable's DataNode (value +0, type +4), made if it's new
uint32_t VariableNode(PPCContext& ctx, uint8_t* base, const char* name) {
    PPCContext call = CallContext(ctx);
    const uint32_t symbol = band3::Symbol(call, base, name).value(base);
    call = CallContext(ctx);
    call.r3.u64 = symbol;
    DataVariable(call, base);
    return call.r3.u32;
}

uint32_t NodeType(uint8_t* base, uint32_t node) { return node ? REX_LOAD_U32(node + 4) : ~0u; }

std::optional<int> IntVariable(PPCContext& ctx, uint8_t* base, const char* name) {
    const uint32_t node = VariableNode(ctx, base, name);
    switch (NodeType(base, node)) {
    case band3::kDataInt: return static_cast<int32_t>(REX_LOAD_U32(node));
    case band3::kDataFloat: return static_cast<int>(std::bit_cast<float>(REX_LOAD_U32(node)) + 0.5f);
    default: return std::nullopt;
    }
}

std::string_view GuestString(uint8_t* base, uint32_t address) {
    if (!address) return {};
    const char* s = reinterpret_cast<const char*>(REX_RAW_ADDR(address));
    return {s, strnlen(s, 256)};
}

std::string SymbolVariable(PPCContext& ctx, uint8_t* base, const char* name) {
    const uint32_t node = VariableNode(ctx, base, name);
    return NodeType(base, node) == band3::kDataSymbol ? std::string(GuestString(base, REX_LOAD_U32(node)))
                                                      : std::string();
}

// The array `{find $syscfg dx_settings <page> <part>}` gives, or 0 where
// there's none, through a variable (RunScript gives nothing back). The
// variable keeps a reference while it's set; it's cleared after.
uint32_t PagePart(PPCContext& ctx, uint8_t* base, std::string_view page, std::string_view part) {
    const std::string keys = std::string(page) + " " + std::string(part);
    band3::RunScript(ctx, base,
                     "{set $band3_dx_part {if_else {find_exists $syscfg dx_settings " + keys +
                         "} {find $syscfg dx_settings " + keys + "} 0}}");
    const uint32_t node = VariableNode(ctx, base, "band3_dx_part");
    return NodeType(base, node) == band3::kDataArray ? REX_LOAD_U32(node) : 0;
}

void ClearPagePart(PPCContext& ctx, uint8_t* base) { band3::RunScript(ctx, base, "{set $band3_dx_part 0}"); }

const band3::DataNode* Nodes(uint8_t* base, uint32_t array) {
    auto* a = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(array));
    return reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(a->mNodes));
}

int Size(uint8_t* base, uint32_t array) {
    return static_cast<short>(reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(array))->mSize);
}

// a config array as a deluxe_settings::Node, its arrays, commands and
// properties within it too
ds::Node Read(uint8_t* base, uint32_t array, int depth = 0) {
    std::vector<ds::Node> nodes;
    const int size = Size(base, array);
    const band3::DataNode* n = Nodes(base, array);
    for (int i = 0; i < size; i++) {
        const uint32_t type = n[i].type;
        const uint32_t value = n[i].value;
        if (type == band3::kDataInt) {
            nodes.push_back(ds::Node::Int(static_cast<int32_t>(value)));
        } else if (type == band3::kDataSymbol) {
            nodes.push_back(ds::Node::Sym(std::string(GuestString(base, value))));
        } else if ((type == band3::kDataArray || type == band3::kDataCommand || type == band3::kDataProperty) &&
                   value && depth < 32) {
            nodes.push_back(Read(base, value, depth + 1));
        } else {
            nodes.push_back({});
        }
    }
    return ds::Node::Array(std::move(nodes));
}

void Remove(PPCContext& ctx, uint8_t* base, uint32_t array, size_t index) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = array;
    call.r4.u64 = index;
    DataArray__Remove_8274C368(call, base);
}

// the address of the int node at `path` from `array` (its value, +0), 0 when
// the path doesn't lead to one
uint32_t IntAt(uint8_t* base, uint32_t array, const std::vector<size_t>& path) {
    uint32_t at = array;
    for (size_t i = 0; i < path.size(); i++) {
        if (!at || path[i] >= static_cast<size_t>(Size(base, at))) return 0;
        const band3::DataNode& node = Nodes(base, at)[path[i]];
        const uint32_t type = node.type;
        if (i + 1 == path.size()) {
            // DataArray::mNodes, then 8 bytes a node
            return type == band3::kDataInt ? REX_LOAD_U32(at) + static_cast<uint32_t>(path[i]) * 8 : 0;
        }
        if (type != band3::kDataArray && type != band3::kDataCommand && type != band3::kDataProperty) return 0;
        at = node.value;
    }
    return 0;
}

// Takes the entries out of Deluxe's pages, and Set Speeds' tests for row 2
// down to row 1 with them; Set Speeds keeps Song speed when its tests aren't
// all where they should be
void TakeOutEntries(PPCContext& ctx, uint8_t* base) {
    for (const ds::Hidden& hidden : ds::HiddenEntries()) {
        uint32_t view = PagePart(ctx, base, hidden.page, "view");
        if (!view) {
            REXLOG_WARN("Deluxe settings: no {} page to take entries out of", hidden.page);
            continue;
        }
        const std::vector<size_t> removals = ds::Removals(Read(base, view), hidden.symbols);
        if (removals.empty()) {
            REXLOG_WARN("Deluxe settings: {} has none of the entries band3 takes out", hidden.page);
            ClearPagePart(ctx, base);
            continue;
        }
        if (hidden.page == ds::kSpeedsPage) {
            // the button handlers next (one variable holds one part at a time);
            // the view is found again before its entry comes out
            ClearPagePart(ctx, base);
            const uint32_t button = PagePart(ctx, base, hidden.page, "button");
            const auto tests = button ? ds::SpeedRowTests(Read(base, button)) : std::vector<std::vector<size_t>>{};
            std::vector<uint32_t> ints;
            for (const auto& path : tests) {
                if (const uint32_t at = IntAt(base, button, path)) ints.push_back(at);
            }
            // Confirm's test, and the four arrows' (LIST_SONG_SPEED_DIREC each)
            if (tests.size() < 2 || ints.size() != tests.size() || removals.size() != 1 || removals[0] != 2) {
                REXLOG_WARN("Deluxe settings: Set Speeds isn't laid out as expected ({} row tests, entry {}); "
                            "its Song speed stays",
                            tests.size(), removals.empty() ? 0 : removals[0]);
                ClearPagePart(ctx, base);
                continue;
            }
            for (const uint32_t at : ints) REX_STORE_U32(at, 1u);
            ClearPagePart(ctx, base);
            view = PagePart(ctx, base, hidden.page, "view");
            REXLOG_INFO("Deluxe settings: Set Speeds' {} tests for Acceleration mode moved to row 1", ints.size());
        }
        for (const size_t index : removals) Remove(ctx, base, view, index);
        ClearPagePart(ctx, base);
        REXLOG_INFO("Deluxe settings: took {} entr{} out of {}", removals.size(), removals.size() == 1 ? "y" : "ies",
                    hidden.page);
    }
}

// The first start with this: Deluxe's values the player changed, into band3's
// settings, and band3.toml
void CarryOver(PPCContext& ctx, uint8_t* base) {
    ds::DeluxeValues deluxe{
        .venue_fps = IntVariable(ctx, base, "emulatefps"),
        .fps_counter = {},
        .intro = SymbolVariable(ctx, base, "dx_current_intro_movie"),
        .lags = band3::input::ScriptMovedGameLags(base),
    };
    if (const auto counter = IntVariable(ctx, base, "dx_fps_counter")) deluxe.fps_counter = *counter != 0;
    const ds::Band3Values band3{
        .background_fps = REXCVAR_GET(background_fps),
        .debug_overlay = REXCVAR_GET(debug_overlay),
        .intro_movie = REXCVAR_GET(intro_movie),
        .joypad_lag = REXCVAR_GET(joypad_lag),
    };
    const ds::LagText lag{
        .lag_for = [](std::string_view text, uint32_t type) { return band3::launcher::LagFor(text, type); },
        .with_lag = [](std::string_view text, uint32_t type,
                       float ms) { return band3::launcher::WithLag(text, type, ms); },
    };
    std::vector<ds::Change> changes = ds::Carry(deluxe, band3, lag);
    changes.push_back({"deluxe_settings_taken", "true"});

    std::vector<band3::launcher::ConfigEdit> edits;
    for (const ds::Change& change : changes) {
        rex::cvar::SetFlagByName(change.cvar, change.value);
        if (change.cvar != "deluxe_settings_taken") {
            REXLOG_INFO("Deluxe settings: {} = {}, from Deluxe's own", change.cvar, change.value);
        }
        // as band3.toml has them: bools and numbers bare
        band3::launcher::ConfigValue value = change.value;
        if (change.value == "true" || change.value == "false") {
            value = change.value == "true";
        } else if (change.cvar == "background_fps") {
            value = static_cast<int64_t>(std::stoll(change.value));
        }
        edits.push_back({change.cvar, value});
    }
    std::filesystem::path path;
    {
        std::lock_guard lock(g_mutex);
        path = g_config_path;
    }
    if (path.empty()) return;
    const band3::launcher::SaveResult result = band3::launcher::SaveConfigFile(path, edits);
    if (!result.ok) {
        REXLOG_WARN("Deluxe settings: couldn't save what was carried over to {}: {}", rex::string::PathToUTF8(path),
                    result.error);
    }
}

}  // namespace

void band3::deluxe_settings::SetConfigPath(const std::filesystem::path& path) {
    std::lock_guard lock(g_mutex);
    g_config_path = path;
}

// BandUI::InitPanels(): {ui init_panels} in the UI's init handler, after
// Deluxe has read what it saved and before the intro movie
extern "C" REX_FUNC(BandUI__InitPanels) {
    __imp__BandUI__InitPanels(ctx, base);
    static bool done = false;
    if (done) return;
    done = true;

    // find_exists gives the array it found (or kDataUnhandled), not an int
    band3::RunScript(ctx, base, "{set $band3_dx_on {if_else {find_exists $syscfg dx_settings} 1 0}}");
    if (!IntVariable(ctx, base, "band3_dx_on").value_or(0)) {
        REXLOG_INFO("Deluxe settings: no Rock Band 3 Deluxe, nothing to take out");
        return;
    }
    if (!REXCVAR_GET(deluxe_settings_taken)) CarryOver(ctx, base);
    TakeOutEntries(ctx, base);
    band3::RunScript(ctx, base, ds::DeluxeScript(REXCVAR_GET(intro_movie)));
    REXLOG_INFO("Deluxe settings: Venue FPS, FPS counter, Controller Input Offsets, intro movie and song speed "
                "are band3's (intro {})",
                ds::IntroFor(REXCVAR_GET(intro_movie)));
}
