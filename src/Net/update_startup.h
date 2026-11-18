#pragma once
#include <filesystem>
#include <string>

// An in-place update's part of band3's start and restart (update_apply.h does
// the file operations). Game build only.

namespace band3::update {

// band3's folder, the executable's, as it was the first time this was asked
// (RecoverAtStart asks first, before anything moves): an update moves the
// running executable into update/previous/, and on Linux the executable's own
// path then follows it there
const std::filesystem::path& InstallFolder();

// the running executable's file name, read the same way, once (Windows:
// GetModuleFileNameW; Linux: /proc/self/exe); "" when it can't be read
const std::string& RunningExecutableName();

// it's ExecutableName() (band3.exe, band3): a renamed copy isn't one of the
// build's files, so it neither updates itself nor goes back
bool NamedRight();

// no other band3 runs from this folder now. Every nightly holds a shared lock
// on update/instance.lock from its start (RecoverAtStart) to its end; this
// tries for it alone for a moment. True when there's no lock to tell by
// (update/ can't be written to: Writable then refuses anyway).
bool OnlyBand3Here();

// For band3's start, right after relaunch::WaitForPrevious and before
// anything opens files: takes the instance lock (a nightly's), then undoes a
// swap that was cut off partway (RecoverIfInterrupted), leaving a notice for
// the launcher's hub, or, with none, clears what the last update left behind
// (CleanUpAfterStart). When undoing it moved the running executable out of
// its place, band3 starts the one now there, the build it had before, and
// this process ends here. When undoing fails, the notice says what to do by
// hand, and the launcher shows with Play refused (SwapUnfinished).
void RecoverAtStart();

// Starts the build now in band3's folder, on the launcher's hub, after an
// update or going back has installed it: relaunch::StartAgain with
// --launcher=true and InstallFolder()'s executable. False when it couldn't
// be started; the caller quits this one when it was.
bool StartInstalled();

}
