#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

// The overshell's System Settings (Options > System Settings) without Dolby
// Digital. On the console the switch had the Xbox send Dolby Digital
// (Synth360::UpdateDolby's XAudioOverrideSpeakerConfig); on a PC that call
// does nothing, and the game's 5.1 mix plays on surround speakers whichever
// way the switch is (src/Audio/speaker_output.h), so it only misled.
//
// RB3's script and Rock Band 3 Deluxe's hand options_av_settings.lst the same
// entries (setup_static_lists in ui/overshell/overshell_dir.dta), Dolby
// Digital first. The tick boxes aren't the list's: each is an object of the
// slot's, placed beside its row, so the ones below go up a row with the list.
//
// This is the part kept apart from the game, so it can be unit tested; the
// hook is src/Hooks/overshell_pc_menu.cpp's.

namespace band3::av_settings {

inline constexpr std::string_view kList = "options_av_settings.lst";
inline constexpr std::string_view kDolby = "overshell_dolby";

// Where Dolby Digital is in the list's entries, or none: another list, or one
// it's out of already (the four slots share the script's array)
constexpr std::optional<size_t> DolbyIndex(std::string_view list, std::span<const std::string_view> entries) {
    if (list != kList) return std::nullopt;
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i] == kDolby) return i;
    }
    return std::nullopt;
}

// Hides the slot's Dolby Digital tick box and puts the others beside their
// rows again, run with the list as $this. Safe to run again: Bass Boost's box
// is then where Dolby Digital's was, and nothing moves.
inline constexpr const char* kTickBoxScript =
    "{if {&& {exists dolby.chk} {exists bass_boost.chk}}"
    " {do ($row {- {dolby.chk get_local_pos_index 2} {bass_boost.chk get_local_pos_index 2}})"
    " {dolby.chk set_showing 0}"
    " {if {> $row 1}"
    " {foreach $box (bass_boost.chk overscan.chk autosave_enabled.grp)"
    " {if {exists $box} {$box set_local_pos_index 2 {+ {$box get_local_pos_index 2} $row}}}}}}}";

}  // namespace band3::av_settings
