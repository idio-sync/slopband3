#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include "update_install.h"

// Installing a nightly over this one in place: the file operations, on band3's
// folder (`root`, the executable's), which every function takes, so nothing
// here reads global state. update_install.h decides what moves where; this
// makes the moves. Downloading is update_download.h's.
//
// Everything band3 writes for an update is in root/update/:
//   new/                  the downloaded build, unpacked
//   previous/             the build before the last update (or before going back)
//   previous.tmp/         going back, while it moves the current build away
//   download.zip(.part)   the download
//   state.toml            what the last update did (update_install.h's State)
//   state.toml.next       the state a swap writes when it's done, until then
//   state.toml.before     the state it replaces, until the swap is done
//   swap.toml             the moves of a swap under way (update_install.h's
//                         journal), so one cut off can be undone
//   swap.done             a byte for each of them made so far
//   .probe                Writable's
//
// Paths in the journal and in lists are relative to root, with forward slashes.

namespace band3::update {

// one rename, from and to full paths: the error when it couldn't be made
using Mover = std::function<std::error_code(const std::filesystem::path& from, const std::filesystem::path& to)>;

// std::filesystem::rename. Only renames, never a copy and a delete: on Windows
// a running .exe or a loaded .dll can be renamed, but not deleted or
// overwritten. A swap never renames onto a file that exists, but for Linux's
// executable (MoveOptions::replace_executable).
std::error_code Rename(const std::filesystem::path& from, const std::filesystem::path& to);

// `mover`, tried again after short sleeps for up to `how_long` while it fails
// (antivirus can hold a fresh executable for a moment)
Mover Retrying(Mover mover, std::chrono::milliseconds how_long);

// band3's executable, as it's named in its folder: band3.exe on Windows,
// band3 elsewhere
std::string_view ExecutableName();

// how Swap, GoBack and RecoverIfInterrupted move files
struct MoveOptions {
    // one rename, made once
    Mover rename = Rename;
    // how long a move is tried again while it fails (undoing too), but for
    // the executable's own moves, made once each, back to back, so the
    // folder is without one as briefly as can be
    std::chrono::milliseconds retry_for{2000};
    // band3's executable, relative to root
    std::string executable = std::string(ExecutableName());
    // the executable replaced in one rename, the old one hard-linked into
    // update/ first, so its path always holds one: Linux's way (Windows can't
    // rename onto a running executable). Two renames when the folder can't
    // hard-link.
#ifdef _WIN32
    bool replace_executable = false;
#else
    bool replace_executable = true;
#endif
};

// root/<relative>, a path with forward slashes, read as UTF-8
std::filesystem::path PathIn(const std::filesystem::path& root, std::string_view relative);

// whether band3 can write to root/update/: makes the folder if it's missing,
// then creates and deletes update/.probe. False, with `why` saying what
// failed, when it can't.
bool Writable(const std::filesystem::path& root, std::string* why = nullptr);

// the files of the build installed in root: root/files.txt's list and
// files.txt itself, or, for a build from before files.txt, LegacyFileList of
// root's own files and those in licenses/ (nothing else is walked, so a big
// assets/ folder isn't). Empty when files.txt is there but isn't a safe list.
std::vector<std::string> InstalledFiles(const std::filesystem::path& root);

// PlanSwap of InstalledFiles(root) against `new_files`, as files in root are now
SwapPlan PlanInstall(const std::filesystem::path& root, const std::vector<std::string>& new_files);

// a build unpacked into update/new/
struct Unpacked {
    // its files, relative to update/new/ (and to root, once moved in):
    // band3/files.txt's list plus files.txt itself, or every file in the zip
    // when it has no files.txt
    std::vector<std::string> files;
    std::string commit;  // the one its README.txt names
    std::string error;   // why it couldn't be unpacked; "" when it was
};

// `zip`, a nightly's zip held in memory, unpacked into root/update/new/,
// which is emptied first. The whole zip is refused, and update/new/ left
// empty, for any entry SafeEntry rejects (a directory entry is checked
// without its trailing slash; "band3/" itself is skipped), an entry that
// doesn't extract, a files.txt that isn't a safe list or names a file the zip
// lacks, or a README.txt whose commit isn't `expected_commit` (either may be
// the shorter, of at least 7 hex digits). Off Windows, each file gets the
// permissions its Unix mode gives (always readable and writable by its
// owner), and the executable is made executable.
Unpacked Unpack(const std::filesystem::path& root, std::string_view zip, std::string_view expected_commit);

// Unpack of root/update/download.zip
Unpacked UnpackDownload(const std::filesystem::path& root, std::string_view expected_commit);

// Installs the build in update/new/ by `plan`, then writes `state` to
// update/state.toml. "" when it's done, or why not, with the folder as it was.
//  0. The incoming executable (update/new/<executable>) is read whole, so an
//     antivirus scan of it is over before anything moves; refused, nothing
//     changed, when it can't be.
//  1. update/previous/ is deleted (state.toml first marked incomplete, since
//     the build it names is going).
//  2. Every move is written to update/swap.toml before the first is made.
//  3. Each move_out file goes to update/previous/<path>, then each move_in
//     file from update/new/<path> into place, creating folders. The
//     executable's moves come last, made once each without retrying: out to
//     previous/ then in, back to back, or (replace_executable) the old one
//     hard-linked to previous/ and the new one renamed over it, so its path
//     never lacks one. Then state.toml is replaced, as two moves of the
//     journal's own.
//  4. swap.toml is deleted.
// A move onto a file that exists fails. When a move fails, the moves made so
// far are undone, newest first, and swap.toml deleted. When undoing fails as
// well, the error lists every file of the swap and where it is now, and
// swap.toml stays, for RecoverIfInterrupted to try again.
// Refused before anything moves: a plan that moves the executable out without
// moving one in.
std::string Swap(const std::filesystem::path& root, const SwapPlan& plan, const State& state,
                 const MoveOptions& options = {});

// Going back to the build in update/previous/, as a swap: the current build
// (InstalledFiles) to update/previous.tmp/, previous/'s files into place, then
// previous.tmp/'s into previous/, the executable last of the first two steps
// and read whole first, as Swap. state.toml then has current and previous the
// other way round, and `date`. "" when it's done, or why not, with the folder
// as it was. Refused when CanGoBack doesn't hold for state.toml.
std::string GoBack(const std::filesystem::path& root, std::string_view date, const MoveOptions& options = {});

// what RecoverIfInterrupted did
struct Recovery {
    // there was a swap cut off partway (swap.toml): its moves were undone
    // when `error` is empty
    bool recovered = false;
    // a move of the executable into place was undone: the running one, if it
    // started from root, isn't the one there now, so band3 starts again
    bool restart_needed = false;
    // the commit README.txt in place names afterwards: the build band3 is back on
    std::string commit;
    // why undoing failed: every file of the swap and where it is now.
    // swap.toml then stays, to be tried again.
    std::string error;
};

// For band3's start, before anything opens files: when update/swap.toml is
// there, the moves it lists that were made are undone, newest first, and
// swap.toml deleted. Made means counted in update/swap.done, plus the next
// one when the file system shows it made (its `to` exists and its `from`
// doesn't, or a replacing move's kept copy exists: cut off between the rename
// and its count); each is undone only when the file system shows it made, so
// undoing twice is harmless.
// A half-done swap is never finished, only undone. Nothing to do (recovered
// false) without swap.toml; a swap.toml that can't be read is an error, and
// stays.
Recovery RecoverIfInterrupted(const std::filesystem::path& root, const MoveOptions& options = {});

// For the new build, once the old one has exited: deletes update/new/,
// update/download.zip(.part), update/.probe and a swap's leftovers
// (previous.tmp/, state.toml.next and .before), keeping previous/ and
// state.toml. Does nothing while swap.toml is there. "" or the first thing
// it couldn't delete.
std::string CleanUpAfterStart(const std::filesystem::path& root);

// For a download: root/update/download.zip.part checked against `asset`
// (its size, then its SHA-256, read in pieces) and renamed to
// update/download.zip. "" when it matches; otherwise the .part is deleted and
// it says why.
std::string FinishDownload(const std::filesystem::path& root, const Asset& asset);
// the same for any file: `part` checked against `asset`, then renamed to `file`
std::string FinishFile(const std::filesystem::path& part, const std::filesystem::path& file, const Asset& asset);

// the SHA-256 of a file as 64 lowercase hex digits, read in pieces; "" when
// it can't be read
std::string Sha256OfFile(const std::filesystem::path& path);

}
