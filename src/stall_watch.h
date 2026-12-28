#pragma once

// Experimental: logs the game's long frames (game_stall_log_ms, 100 ms by
// default; 0 off), for hitches the log otherwise says nothing about. The game
// thread marks where it is in each frame from DxRnd::Present's hook
// (scene_capture.cpp): a few clock reads and stores a frame. A watcher thread,
// started with the first frame, looks every 10 ms; once a frame has run past
// half the threshold it notes what's cheap to know (the game thread's and the
// emulated GPU's command processor's CPU time, the process's file I/O and page
// faults, what the native renderer's worker is doing) and samples the game
// thread's, the command processor's and the worker's stacks every 50 ms
// until the frame ends, then, if it ran past the threshold, logs one
// warning: the frame's length split at the hook's marks, those numbers over
// the part of it watched, and each thread's distinct stacks with how often
// each was seen. Stacks are module+RVA, resolved against
// out/build/<preset>/band3.map as crash_trace.cpp's are, and Windows only. On
// Linux the numbers come from /proc (proc_stats.h): each thread's schedstat,
// the process's io and status, and getrusage's page faults. On macOS a stall
// logs just its times. At most one is logged every two seconds, with the
// number left out.
//
// The same watcher is a paint watchdog for renderer native: while the window
// wants paints (PaintsWanted) and the game's frames go on, a window that
// hasn't been painted for 5 s gets a warning, again each minute it stays so,
// and a note when paints come back. On 2026-11-27 gamescope died under the
// game at 22:34:05 and band3 painted nothing for 85 minutes, its game running
// and logging as ever. On Linux the warning says what the UI thread, which
// paints, is doing: its state, the system call it waits in and its CPU time
// meanwhile (a thread stuck in a driver or a compositor's socket shows no
// CPU). It's off with game_stall_log_ms.

namespace band3::stall_watch {

// the game thread's marks in DxRnd::Present's hook: it began, the game's
// Present returned, capture finished the frame, the frame cap's wait ended,
// and the hook returned (a render check's hold included)
void PresentBegin();
void PresentDone();
void FinishDone();
void PaceDone();
void FrameEnd();

// What the native renderer's worker is doing (native_view.cpp, gpu_view.cpp),
// for a stall's context: one store each.
enum class Worker : int {
    kIdle,       // no worker, or between frames
    kWaiting,    // for a capture, a slot or a frame's due time
    kRecording,  // recording and submitting a frame
    kGpuWait,    // waiting for the GPU to finish a frame
};
void SetWorker(Worker w);
// the worker's thread, whose stack a stall samples too: from the worker as it
// starts (native_view.cpp's Renderer::Run)
void SetWorkerThread();

// The window was painted (native_view.cpp's NotePaint): a clock read and a
// store.
void Painted();
// Whether the window wants paints now (native present's PaintTarget::Seen,
// on the UI thread, each time it decides); also notes that thread, as the one
// that paints. Never called, the watchdog never speaks.
void PaintsWanted(bool wanted);

// at shutdown: stops the watcher
void Stop();

}  // namespace band3::stall_watch
