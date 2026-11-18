#pragma once
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include "update_install.h"

// What an update tells the player at the next start, and the facts the
// launcher reads from band3's update folder (update_apply.h lists it): a
// one-line notice in update/notice.txt, written before band3 restarts (or
// when a start undoes an update that was cut off) and shown once by the
// launcher's hub, which then deletes it; and update/state.toml, for Settings'
// Go back. Standard library only, so the tests cover it.

namespace band3::update {

// a commit as the player sees it: its first 7 hex digits, as the nightlies'
// tags and zips name it
std::string ShortCommit(std::string_view commit);

// after an update: "Updated to abc1234"
std::string UpdatedNotice(std::string_view commit);
// after going back: "Back on abc1234"
std::string BackNotice(std::string_view commit);
// after a start undid an update cut off partway: "The last update didn't
// finish; band3 is back on abc1234", or "on the build it had before" when the
// commit is unknown
std::string RecoveredNotice(std::string_view commit);

// when a start couldn't undo an update that was cut off (RecoverIfInterrupted
// failed): what to do by hand
std::string UnrecoveredNotice();

// writes `line` to root/update/notice.txt (making update/), replacing any
// notice not shown yet; false when it couldn't
bool WriteNotice(const std::filesystem::path& root, std::string_view line);
// root/update/notice.txt's first line, and the file deleted, so it's shown
// once; nullopt when there's none (or it's blank)
std::optional<std::string> TakeNotice(const std::filesystem::path& root);

// root/update/state.toml read, as ReadState has it; nullopt when it's missing
// or isn't TOML
std::optional<State> ReadInstalledState(const std::filesystem::path& root);

// a day as state.toml's date has it: "2026-11-17", in UTC
std::string DateOf(std::chrono::system_clock::time_point when);

// whether the running executable's file name is `expected` (ExecutableName):
// ignoring case on Windows, whose file names do. A renamed executable isn't
// one of the build's files, so it doesn't update itself.
bool IsExecutableName(std::string_view running, std::string_view expected, bool windows);

// deletes root/update/download.zip and its .part, after an update that failed
// or was cancelled; nothing else in update/
void DeleteDownload(const std::filesystem::path& root);

// update/swap.toml is there: a swap is under way, or one was cut off and
// band3 couldn't undo it as it started
bool SwapUnfinished(const std::filesystem::path& root);

}
