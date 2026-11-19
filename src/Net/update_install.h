#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Installing a nightly over this one in place (update_apply.h does the file
// operations), apart from doing it: which zip to download, which of its
// entries may be unpacked, which files move where, and the two files in
// update/ that say what happened. Pure.
//
// Paths here are relative to band3's folder (the executable's), with forward
// slashes: "band3.exe", "licenses/SDL3.txt".

namespace band3::update {

// a nightly's zip for this build, as GitHub's release reply lists it
struct Asset {
    std::string name;    // slopband3-abc1234-win-amd64-release.zip
    std::string url;     // browser_download_url, on github.com
    std::string sha256;  // 64 lowercase hex digits, from the asset's digest
    int64_t size = 0;    // in bytes
};

// the zip for `build` in GitHub's reply for releases/latest, named as
// ParseLatest (update_release.h) names it; nullopt when there's none, when its
// digest is missing or isn't "sha256:" and 64 hex digits (there's nothing to
// check a download against), or when its address isn't github.com's
std::optional<Asset> PickAsset(std::string_view release_json, std::string_view build);

// a zip entry's path relative to band3/, which every file of a nightly's zip
// is under. nullopt for anything that mustn't be unpacked: an absolute path, a
// drive letter or any other colon (a Windows stream), a backslash, a .. or .
// or empty component, a directory (a trailing slash), a NUL or other control
// character, a component Windows takes for a device (CON, PRN, AUX, NUL,
// COM1-9, LPT1-9, with any extension), anything outside band3/, or the
// player's own files beside the executable, in any case: band3.toml (and
// band3.toml.bak, any band3.toml...), band3_config.ini, and anything in logs/,
// assets/, update/, cache/ or screenshots/
std::optional<std::string> SafeEntry(std::string_view zip_path);

// band3/files.txt: one path per line relative to band3/, every file in the zip
// but itself. Blank lines and \r are skipped, repeats dropped. nullopt when a
// line is unsafe by SafeEntry's rules (the whole list is then not trusted).
std::optional<std::vector<std::string>> ParseFileList(std::string_view files_txt);

// the old list of an install with no files.txt (every build before
// files.txt): what tools/package.py zipped then, out of `existing`, the files
// in band3's folder and below it. The executable (band3.exe or band3), the
// libraries beside it (*.dll, or *.so, *.so.* and *.dylib), README.txt, LICENSE.md,
// settings-reference.md and everything in licenses/.
std::vector<std::string> LegacyFileList(const std::vector<std::string>& existing, bool windows);

// the moves of installing a build listed by `new_files` over one listed by
// `old_files`
struct SwapPlan {
    // out of the way, into update/previous/: every file either list has that
    // exists now. That's the old build's files and anything the new build's
    // would replace; a file the old list has but which is gone already isn't
    // moved
    std::vector<std::string> move_out;
    // from update/new/ into place: the new list
    std::vector<std::string> move_in;
};
SwapPlan PlanSwap(const std::vector<std::string>& old_files, const std::vector<std::string>& new_files,
                  const std::function<bool(const std::string&)>& exists);

// the commit README.txt's first line names ("band3 abc1234: Rock Band 3,
// ..."): 7 hex digits or more. nullopt when it names none.
std::optional<std::string> CommitOfReadme(std::string_view readme);

// update/state.toml: what the last update did
struct State {
    std::string previous;  // the commit update/previous/ holds
    std::string current;   // the commit installed
    std::string date;      // when, as the caller writes it
    // update/previous/ holds all of the previous build's files
    bool complete = false;
};
std::string WriteState(const State& state);
// nullopt when it isn't TOML; missing keys are left as State's defaults
std::optional<State> ReadState(std::string_view toml);

// whether going back is offered: update/previous/ holds a whole build and
// state.toml names its commit
bool CanGoBack(const std::optional<State>& state);

// one rename of a swap, recorded in update/swap.toml before it's made
struct Move {
    std::string from;
    std::string to;
    // when not empty, `to` is there and is replaced by `from` in one rename,
    // its old file kept at `keep` first, as a hard link (Linux's executable:
    // its path is never without one)
    std::string keep = {};
};
std::string WriteJournal(const std::vector<Move>& moves);
// nullopt when it isn't TOML, a move lacks either path, or a path (keep's
// too) is unsafe by SafeEntry's rules but for the player's folders: the
// journal's own moves are to and from update/ (it drives renames as band3
// starts)
std::optional<std::vector<Move>> ReadJournal(std::string_view toml);

// whether this build may install a nightly of `build_name` (BAND3_UPDATE_BUILD).
// An x86-64-v2 build (for processors without AVX2) only installs a build
// named for v2: never the regular, AVX2 one.
bool MayInstall(std::string_view build_name, bool built_for_x86_64_v2);

}
