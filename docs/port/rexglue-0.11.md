# rexglue v0.11.0 port (on v0.16.1 since 2026-12-28; see the last section)

## Resume here (any session, after compaction or a restart)

**Merged into main on 2026-12-29**, with SDK v0.16.1. What follows is the port's working log, kept
for its reasons and rulings; where it says the branch waits or isn't pushed, that was then. Not yet
tried by a person: real instruments and a microphone on Windows, and a song on a real Linux PC or
Steam Deck.

State: Milestones A, B and F done (A: boots on the emulated GPU; B: band3's instruments as
v0.11 hid drivers, songs play; F: game:\ writes, content hooks, online sockets). Next: D, then
C. D's plan: `docs/superpowers/plans/2026-11-18-rexglue-0-11-milestone-d.md`; done tasks
are the ones with a "Milestone D ledger" line below and a commit in git log. D is done
(2026-11-18 02:30): in-game UI, binds, harness input, mouse in menus, keyboard search; the
launcher is wired but off (nothing draws pre-title on v0.11.0) and band3's player assignment
waits on a decision (both in D's ledger). Next: C, the native renderer, with a renderer-advisor
consult first (its design note is below); C's plan goes to
`docs/superpowers/plans/2026-11-18-rexglue-0-11-milestone-c.md`. Window capture works on v0.11
(`band3ctl window shot`), an answer to C's screenshot question.
C so far (2026-11-18 03:00): Tasks 1-4 done — harness screenshots by window capture; band3's
graphics driver "band3" (--gpu.driver=band3) runs the game's GPU (sync CP) and presents with its
own D3D12 swap chain plus the overlays. Task 5 done (03:20): the native picture draws on it
(zero-copy, upload fallback), native_view + scene_capture back in. Task 6 done (03:58): F9 and
F8 bound, the picture follows the started driver (renderer_mode.h PlanRunningGpu), D's texture
leak fixed. Task 7 done (04:20): renderer picks gpu.driver, native is the default again, soak
passes. Task 8 done (04:45): fresh review, fix pass committed.
**ALL FOUR MILESTONES (B, F, D, C) ARE DONE (2026-11-18 ~04:45); the overnight loop stopped
here.** Then Milestone E (2026-11-18, the user's choice "band3 owns every pad"): band3's player
assignment is back (seat driver; see "Milestone E result"). Nothing is merged or pushed: the
branch waits for the user. After E the launcher works and CI targets v0.11 (see "After E").
Open items for them: a Linux build (CI, needs the branch pushed), F8 A/B on one
window, the deferred minors in each milestone's ledger, and the untested items (live packages,
two-instance online, NAT punch, fullscreen toggle under band3's driver, 1440p bench). Emulated stays the default until Task 7. D's starting point
(read before planning): v0.11's REX_TITLE_APP_MAIN lets band3 call Init, then RunFrame while
its launcher is open, then LaunchTitle (the title's mounts happen in LaunchTitle, so the
launcher's folder choices apply); band3's dialogs derive from the v0.10 ImGuiDialog stand-in
(src/sdk_compat/v010/rex/ui/imgui_dialog.h), which can sit on IUISystem::AddDialog. Port-only harness scripts (no
screenshots, Deluxe's settings error dismissed while game:\ is read-only):
`out/port/{boot,song,multi,midikeys}_noshot.b3t` (git-ignored; copies of tests/game ones).
Read, in order: this section, "Milestone A result", the Milestone A ledger at the end,
`src/port_stubs/README.md` (what each milestone restores), then `git log --oneline e60bed8..`.

Standing decisions from the user (2026-11-17, for the overnight run and after):
- Milestones in order **B → F → D → C** (B: band3 input as v0.11 hid drivers; F: game:\ overlay,
  live content, online sockets; D: launcher and in-game UI; C: native renderer as an
  IXenosGraphicsDriver, see the renderer-advisor note below).
- Each milestone: write its plan (superpowers:writing-plans) to
  `docs/superpowers/plans/2026-11-xx-rexglue-0-11-milestone-<X>.md`, execute it inline
  (superpowers:executing-plans), one fresh reviewer at the end (opus), fix pass, then the
  next milestone. Record rulings in this file under the milestone's own ledger section.
- Launching is allowed without asking for this port's work: only `python -I
  tools/band3ctl.py --port 21093 ...` (minimized, muted), after checking `query user` shows
  the console session Active and no other band3/ninja/cmake/MSBuild runs; stop band3 by its
  own PID only, never by image name.
- **Don't touch main**: no merging main in, no push, no merge to main.
- Commit locally on `worktree-rexglue-0.11` only, identity `idio-sync` (as in git log), with
  the Co-Authored-By line.
- Stop and leave a note here (don't guess) on anything destructive, outside the worktree, or
  a plan so broken every path is a guess.

Build helpers (worktree root): `cmd /c out\port\configure.cmd` (reconfigure; needed after new
.cpp files), `.\out\port\compile_band3_objs.ps1` (band3's sources only, -k 0),
`C:\ninja.exe -C out\build\win-amd64-release band3` inside the b3env environment (full
build), `.\out\port\relink_all.ps1` (every undefined symbol), SDK tests: build target
`band3_sdk_tests`, run `out\build\win-amd64-release\tests\sdk\band3_sdk_tests.exe`; unit
tests: `cmake --build out/tests` then `ctest --test-dir out/tests` (inside out\b3env.cmd).

Open questions for C (decide then, as rulings): keep a way to screenshot the emulated
picture (the advisor's "both via upload" path, or window capture) — the harness needs one;
Linux Vulkan present: rewrite in C or leave Linux on emulated for now.

# Inventory (2026-11-17)

Worktree `.claude/worktrees/rexglue-0.11`, branch `worktree-rexglue-0.11`, from main d43a072.
`.rexglue-sdk` here is the v0.11.0 win-amd64 release (sha256 11ab67a3…6611, matches GitHub);
`assets` is a junction to main's (rmdir it before removing the worktree).
Build env: `out\b3env.cmd` (copy of main's). Logs: `out\port\`.

## Done so far (uncommitted)

- `band3_functions.toml`: `[rexcrt]` → `[shim]`; dropped the 0x82BBBD20 / 0x82BBBFB8 entries
  (v0.11 detects them as millicode and refuses config entries for them).
- `band3_manifest.toml`: sdk_version 0.11.0; removed `d3d12_readback_resolve` (unknown key now).
- `band3_midasm_hooks.toml`: dropped `r1` from the 5 hooks that took it (v0.11 refuses r1;
  the hook call moves r1 under the red zone). Their C++ still takes r1 → see stage 2.
- `CMakeLists.txt`: `find_package(rexglue 0.11.0 REQUIRED CONFIG)` + `rexglue_project(band3)`
  in place of `include(generated/rexglue.cmake)`; `GPU_PLUGINS xenos` gone (GPU module picked at
  run time); `band3_recomp` → `band3_recompiled`; Linux copy of `rex::runtime` removed (the SDK
  stages its libraries on Linux now).
- `cmake/band3_compile_setup.cmake`: `BAND3_REXRUNTIME_DLL` points at `rex::kernel` (placeholder).

Codegen: succeeds, 334 files, ~102 s. Warnings to look at: `Unimplemented: bcl at 0x82272E90`
(check whether v0.10.1 said the same), and CRT functions split at newly discovered entry points
(0x8282D370, 0x82837088, … all in the CRT range).

Configure: succeeds.

## Compile of band3's own sources (352 files, recompiled code not built)

172 files fail; each stops at its first missing header, so these counts are a floor.

| Area | Files | Old → v0.11 |
|---|---|---|
| logging | 127 | `rex/logging.h` → `rex/logging/logger.h` (+ log_category.h); spdlog-backed again |
| hook / func | 72 | `rex/hook.h` → `rex/ppc/hook.h`; `rex/ppc/func.h` gone (check REX_FUNC / PPC_FUNC spelling) |
| guest memory | 42 | `rex/system/xmemory.h` → `rex/kernel/guest_memory.h`, `memory_view.h`, `rex/memory/*` |
| kernel state + X objects | 35 | `kernel_state.h`, `xobject/xthread/xevent/xenumerator/xsocket` → `rex/kernel/title_runtime.h`, `kernel/object/*`, `thread_state.h` |
| filesystem | 31 | `rex/filesystem.h`, `vfs/entry/devices/*` → `rex/filesystem/{file_system,mount,stfs,file,directory}.h` |
| cvar | 29 | `rex/cvar.h` (REXCVAR_*) → `rex/setting.h`, `settings_registry.h` (old flat names still accepted, 6e31745f) |
| input | 18 | `rex/input/*`, `interfaces/input.h` → `rex/hid/{input_driver,input_system,pad,binding}.h`, `rex/xam/input.h` |
| ReXApp / runtime | 12 | `rex/rex_app.h`, `rex/runtime.h` → `rex/app/{app,title_app}.h`, `REX_TITLE_APP` |
| ImGui dialogs + SDK overlays | 12 | `imgui_dialog`, `overlay/*`, `keybinds`, `window_sdl`, `windowed_app_context` → `rex/ui/{dialog,ui_system,ui_driver,window}.h`; overlays no longer public |
| UI drawing / presenter / providers | 11 | `immediate_drawer`, `presenter`, `d3d12_*`, `vulkan/provider`, `graphics_provider`, `renderdoc_api` → **not public**; `rex/overlay_renderer.h`, `rex/ui/imgui_config.h` |
| GPU internals | 6 | `command_processor.h`, `gpu_plugin.h`, `interfaces/graphics.h` → **not public**; `rex/gpu/graphics_driver.h` (`IGraphicsDriver`), `xenos_graphics_driver.h` |
| fmt | 5 | removed from the SDK → `std::format` |
| toml++ | 2 | no longer shipped with the SDK → vendor it (Launcher, Content) |
| `rex::be<T>` | (Game/*.h) | gone → `rex/memory/endian.h` (be_ aliases, b2363014) |

`src/sdk_export.cpp` looks up 6+ SDK exports by name in one runtime DLL
(`__imp__XAudioSubmitRenderDriverFrame`, `NetDll_*`, `ObDereferenceObject`,
`VdInitializeRingBuffer`); in v0.11 they live in separate module DLLs (kernel/xam/apu), and v0.11
has `rex/ppc/kernel_hook.h` and REX_DETOUR, which may replace the by-name lookup entirely.

`src/Hooks/bitmap_readback.cpp` flips the `d3d12_readback_resolve` setting at run time; only
`readback_resolve` (string: fast/some/full) exists now.

## The hard part: renderer and launcher UI

- `src/Render/sync_gpu/sync_graphics_system.*` (the native-only GPU) plugs into the SDK's graphics
  interface, presenter and D3D12/Vulkan providers. v0.11 has a driver model instead:
  `IGraphicsDriver : IDriver, IOverlayRenderer` with SetSurface / AttachTitle / WaitForFrame /
  ResizeSurface / BeginPresent / EndPresent, registered through `driver_registration.h`. The
  likely shape is band3's renderer becoming its own graphics driver that owns its device and
  swap chain. That's a design task: ask renderer-advisor before starting.
- `native_view.cpp` uses `D3D12Presenter`; `scene_capture.cpp` and `Hooks/ring_buffer.cpp` use
  the command processor.
- Launcher/in-game UI (7 files) draws through `rex::ui::ImmediateDrawer`, which isn't public;
  it needs another path (ImGui draw lists through the overlay renderer, or band3's own D3D12).

## Revised scope (later the same day, after reading the v0.11 app/settings/UI/input headers)

Stage 3 is not mechanical. v0.11 replaces the app model band3 is built on:

- **Settings.** `rex::cvar` (flat global registry, `REXCVAR_*`, ~230 band3 cvars, 486 GETs,
  ~150 `rex::cvar::` calls: SetFlagByName, sources, change callbacks, pending restart) is gone.
  v0.11 has typed `rex::Setting<T>` members of a scoped `SettingOwner` (full names
  `scope.name`), a registry with an old-name alias table, and `App::Init` itself loads the
  config file, environment and command line after `OnConfigure`, reporting names no owner
  registered. Workable plan: a band3 compat layer (`src/sdk_compat/cvar.h`) that keeps the
  REXCVAR/rex::cvar surface, backs each cvar with a `rex::Setting<T>` under a band3 owner
  registered in OnConfigure, aliases each flat name to it (so `--renderer=both` and the
  config keys still work), keeps category/lifecycle/constraints in a side table for the
  launcher and settings dialog, and resolves SDK names (vsync, present_letterbox, username,
  video_mode_refresh_rate, input_backend, readback_resolve) by suffix. Old `Lifecycle`
  can't be applied after construction (traits are ctor-only; Setting is final), so all
  band3 settings would be kLive in the SDK, with band3's own UI keeping the old semantics.
- **App shell.** `src/band3_app.h` (900 lines) is a `rex::ReXApp` using OnConfigurePaths,
  OnPostInitLogging, OnFinalizePaths (launcher holds the runtime back via `resume`),
  OnPreSetup (swaps in band3's graphics system and input factory via RuntimeConfig),
  OnPostSetup, OnCreateDialogs (ImGuiDrawer/ImGuiDialog), the SDK SettingsDialog,
  AchievementNotificationDialog/AchievementIconCache, rex::ui::RegisterBind and key events,
  `app_context().CallInUIThreadDeferred`, `window()`, `runtime()`. v0.11: `rex::app::TitleApp`
  with Init/LaunchTitle/Run/Shutdown, `REX_TITLE_APP_MAIN` for a launcher (RunFrame until
  ready), hooks OnConfigure / OnModules / OnRegisterModules / OnInit / OnTitleLaunch /
  OnTitleExit, `IUISystem::PostTask`, `ui::IDialog`/`DialogBase` (Draw(ImGuiIO&)), no
  RuntimeConfig. The whole file is a rewrite onto the new lifecycle.
- **Input.** band3 replaces the SDK input system (`config.input_factory`, its own drivers,
  virtual/PS3/Wii/WinUSB/GameInput instruments). v0.11 has `IInputSystem` v2 + `IInputDriver`
  plugins (rexhid-sdl3, rexhid-xinput); band3's input would become drivers/modules
  registered through OnRegisterModules.
- **Graphics.** see the renderer section; band3's GPU becomes an `IGraphicsDriver` (also via
  OnRegisterModules), and the launcher/in-game UI's ImmediateDrawer use needs a new path.

So the port is a re-architecture of settings, app shell, input, renderer and UI onto v0.11's
module/driver model, plus the mechanical renames. Estimate: weeks, not days. And the SDK API
is still moving (renames landed 2026-11-16).

## Milestone A result (2026-11-17, boot check through band3ctl on port 21093)

- band3.exe (52 MB) builds and links against v0.11.0; the SDK's DLLs stage beside it.
- Boots Rock Band 3 Deluxe on the emulated GPU: intro movie, then splash_screen ("press
  start"), frames advancing (9400+ in ~2.5 min). Past the splash needs a Start press, which
  needs band3's input (Milestone B), so main menu and a song weren't reached.
- Settings: old flat names work on the command line (test_port source command_line) and
  resolve through v0.11's aliases with a notice each ("audio_mute is now apu.mute");
  renderer reads emulated (locked); vsync found by suffix. band3_config.ini's [audio]
  max_queued_frames and [debug] log_level have no matching setting (ini map needs the
  v0.11 names).
- Bug found and fixed: by-name reads of renamed SDK settings (audio_mute, fullscreen,
  window_width/height, audio_maxqframes) found nothing; cvar.cpp keeps a rename table
  (tests/sdk RenamedSdkSetting). The rest of band3's by-name SDK reads (input_backend,
  render_target_path_vulkan, vulkan_allow_present_mode_immediate, readback_resolve, username,
  ...) still need an audit against v0.11's names.
- Heap: main heap overridden to 134,000,000 bytes (band3's kMaxHeapSize cap, unchanged);
  shim heap heap_size_mb = 256 (TLSF). Raising kMaxHeapSize past 134 MB is now worth a test.
- Ring buffer: no "INDIRECT RINGBUFFER" during boot or the intro; one "indirect buffer
  failed to execute a packet" at shutdown, after title terminate (watch for it in B's songs).
- game:\ read-only as expected (no overlay): Deluxe's dx_*.dta writes fail with
  ACCESS_DENIED/NOT_FOUND. "no mount covers gd:\dev_hdd0\..." (Deluxe probing a PS3 path).
- Quit through the harness shuts down cleanly (guest main thread logged as still running
  after 2 s, then exit).
- Test harness lesson: an executable using SDK containers must link the SDK's host
  allocator (rexglue_link_host_allocator) or freeing an SDK-made vector corrupts the heap.

## Kernel API map (Milestone A, Task 4)

The table is in `src/sdk_compat/kernel.h`'s header comment. Beyond it:
- `rex::arch::Exception` → `rex::platform::Exception` (`GetCode`, `GetFaultAddress`,
  `GetAccessViolationOperation`, `GetThreadContext`, `GetPC`); `ExceptionHandler::Install` same.
- `rex::GetLogger()->flush()` → `rex::GetLogger().Flush()`.
- `PPCFuncMappings[i].guest` → `kPPCFuncMappings[i].address`.
- `rex::memory::BaseHeap` → `rex::kernel::BaseHeap`; `page_size()`/`reserved_page_count()` → `GetPageSize()`/`GetReservedPageCount()`.
- `rex::kernel::crt::GetHeap().GetDiagnostics()` → no public equivalent (shim heap is internal); heap_report logs `heap_size_mb`.
- `object_table()->LookupObject<XObject>` → `IObjectTable::GetByAddress` / `Get(handle)` + `Pinned<T>`; events via `band3::sdk::SetGuestEvent`.
- `XSocket` / `native_handle()` → none public (inside rexxam); `band3::sdk::NativeSocket` returns ~0 until the content/online milestone.
- `KernelState::BroadcastNotification` → `TitleRuntime::GetNotificationBroadcaster().BroadcastNotification`.
- `rex::CallFrame` → a copy of the `PPCContext`.
- `rex/dbg.h` `SCOPE_profile_cpu_f` → `rex/platform/perf.h` `REX_PROFILE_SCOPE`.
- Every `__imp__` name band3 hands calls on to is exported by `rexkernel.dll` (`BAND3_SDK_KERNEL_DLL`).

## renderer-advisor's design note (2026-11-17, read-only, nothing built)

- Sync GPU → in-process `rex::gpu::IXenosGraphicsDriver` (InitializeRingBuffer,
  EnableReadPointerWriteBack, Read/WriteRegister: near match for Band3GraphicsSystem), an
  `IDriverModule` registered in `App::OnRegisterModules` with `DriverRegistration{kGraphics,
  "band3", kXenos, create}`, selected by `gpu.driver=band3` set in OnConfigure from `renderer`
  (selection by name inferred). `AttachTitle(TitleInfo, IPhysicalMemory&, IPhysicalWriteWatch&,
  IGuestInterrupts&)` replaces SetupGuestGpu; IGuestInterrupts replaces XHostThread/interrupts.
- band3 must own the D3D12 device/queue/swap chain (SetSurface/ResizeSurface/BeginPresent/
  EndPresent, device loss), an ImGui D3D12 backend for RenderOverlays (1.92 ImTextureData),
  harness capture, and Linux Vulkan if kept. NativePresentDrawer folds into the driver.
  All driver calls are on GraphicsSystem's present thread: frame pacing must be re-fitted.
- emulated: `gpu.driver=any`, SDK Xenos runs untouched, but band3 loses emulated screenshots,
  the gamma-ramp read and the ring-buffer write-index fix (CommandProcessor unreachable;
  `__imp__VdInitializeRingBuffer` still exported from rexkernel.dll). Check first whether v0.11
  still has the Deluxe ring bug ("INDIRECT RINGBUFFER: Failed to execute packet"/black intro).
- both: native on band3's device, read back, shown as an ImGui user texture over the SDK's
  picture (slow, fine for A/B); a decorator wrapping the SDK driver is optional.
- ImmediateDrawer → small band3::ui::Texture over ImTextureData + RegisterUserTexture
  (imgui_internal.h 1.92.5, experimental); ~7 headers, type swap only.
- Order: (1) ~100-line stub driver spike to confirm selection/MMIO/ring routing/AttachTitle
  order/present cadence; (2) sync_cp onto it, headless boot; (3) own D3D12 + blit; (4) ImGui
  backend + texture helper, launcher; (5) pacing re-fit + 1440p A/B; (6) emulated/both.

## Proposed stages (original, before the revised scope above)

1. **Build system + codegen** (done above, uncommitted), plus the 5 r1 hooks taking the bound
   context (`rex::ppc::GetBoundThread()`), and `CallContext` reworked onto it.
2. **Mechanical renames**: logging, hook, cvar, be<T>, fmt, toml++ vendoring, filesystem,
   input. Expected to be the bulk of the files but mostly search-and-replace plus small API fixes.
3. **Kernel/memory/app**: KernelState → TitleRuntime/object table, xmemory → guest_memory,
   ReXApp → TitleApp, sdk_export → kernel hooks/REX_DETOUR, readback_resolve.
4. **Renderer + UI**: sync GPU as an `IGraphicsDriver`, presenter/D3D12 ownership, ImmediateDrawer
   replacement for the launcher. Biggest risk; may need its own plan.
5. **Verify**: unit tests, compile check (tools/compile_check), CI SDK tag bump, game boot under
   band3ctl (minimized, muted), harness checks of hooks (milo scene, duplicate parts), the heap
   limit (shim heap is TLSF now; check `heap_size_mb` and raise kMaxHeapSize), Linux patch
   (v0.11's PosixCondition dtor joins/detaches, so tools/linux/rexglue-sdk-thread-release.patch
   may go), then the 1440p benchmark A/B.

## Milestone B ledger

- Task 1: complete — band3's input module registers driver "band3" through
  App::OnRegisterModules; hid.drivers = "band3,sdl3" at the title layer; boot log shows
  "band3's driver is up" next to "SDL input driver initialized" (boot 2026-11-17 23:41).
- Task 2: complete (ad7ad8e) — pad_convert + LegacyAdapter; tests/sdk 19/19 (5 new cases RED→GREEN;
  EmptyDriver passed against the placeholder, as an empty adapter must).
  Ruling: PadDevice.info/identity left default (band3's DeviceInfo has no vendor/product) —
  cost if wrong: v0.11 can't tell band3's pads apart from SDL's by USB ids (duplicates check in Task 4).
- Task 3: complete (0d9cd37) — the band3 driver is the adapter filled with band3's drivers
  (virtual instrument, 360 wireless, HID, MIDI drums/keys/guitar) under their settings.
  Bug found in boot: band3's driver ids carry a tag in the top 32 bits ("B3VI"...), which the
  48-bit id layout cut off, so no state was found; now an id table (TaggedIdsRoute RED→GREEN).
  Ruling: no live driver restarts on settings changes and no band3 player assignment (v0.11
  assigns users) until D — cost if wrong: settings changes need a restart; player order is v0.11's.
- Task 4: complete — devices: the boot log lists band3's driver beside SDL's; the virtual
  instrument's tagged id routes (TaggedIdsRoute); the harness's presses move every screen.
- Task 5: complete (2026-11-18 00:20) — on a fresh profile boot_noshot.b3t passes (19.4 s), then
  song_noshot.b3t (25 commands, 49.6 s): Quickplay → 20th Century Boy, Guitar Expert, arena_04,
  autoplay; in game, score 6966 and rising; quit clean. Log: only the known boot Winsock AVs, the
  PS3 `gd:` path, and the shutdown "indirect buffer failed" line.
  Ruling: between boot and the song, Deluxe shows dx_settings_error_screen because game:\ is the
  SDK's read-only mount (dx_settings.dta etc. → 0xc0000022); one green press dismisses it and the
  script was run from there. The overlay is Milestone F's (game_writes.cpp) — cost if wrong: none
  for B; F's check must show the screen gone and Deluxe's settings saved.
  The temporary "input DEBUG" log is removed.
- Task 6: final review by a fresh opus reviewer (5c33866..9ddc438, checked against v0.11.0's
  public source). Findings and the fix pass:
  - Final: fixed (Critical) the adapter's revision changed only inside EnumerateDevices, which
    v0.11 calls only after a revision change, so devices found later (HID dongles, MIDI ports,
    replugs, a harness `p2 instrument`) never reached the game — GetDeviceRevision now asks the
    drivers itself, every 250 ms — RevisionSeesDevicesWithoutEnumerate RED→GREEN, sdk 23/23.
    In game: multi_noshot.b3t (player 2 plugs in on the main menu, both play) and the MIDI
    keyboard joining after boot both pass.
  - Final: fixed (Important) SDL's copy of an instrument band3's HID driver reads would be a
    second player (v0.11 merges pads only by XInput slot or serial) — with the HID driver up,
    band3 adds the known HID/Xbox One instrument ids to SDL_GAMECONTROLLER_IGNORE_DEVICES before
    the SDL driver starts (the log shows band3's driver first) — "SDL ignore list…" RED→GREEN,
    unit 1908/1908. Not seen in game: no dongle here.
  - Final: fixed (Important) input_stubs.cpp still answered "none" for GameInputSystem,
    PlayerDevices, GameGuitarSubtype and GameDrumCaps, so Pro Keys/Guitar, guitar_type, 360 drum
    caps over SDL, pro-extra bytes and the overshell power-off were off — src/Input/v011/
    game_input.cpp serves them over rex::hid::IInputSystem (GetState/GetCapabilities/GetPadInfo);
    band3's devices carry PadInfo vendor 0xB3B3 and a per-device product so band3 finds its
    device behind a player — PadInfoFindsDevice and XCapsFromPad RED→GREEN, sdk 23/23. In game:
    midikeys_noshot.b3t (tests/game/midi_keys.b3t to its first score) scores on Easy Pro Keys,
    and the log names "band3 virtual Guitar" behind players 1 and 2.
  - Final: Ruling: v0.11's SDL pads come without a GUID, so GameGuitarSubtype's "native" subtype
    is band3's devices' only, and GameDrumCaps matches Windows' kits by the PadInfo's USB ids and
    the reported subtype — cost if wrong: a 360 guitar on SDL whose subtype SDL misreports keeps
    it; a kit SDL reports as a gamepad gets no Windows caps.
  - Final: Ruling: Stage Kits are SDL gamepads on v0.11 and take a player (v0.10 skipped them);
    left until D's player assignment — cost if wrong: a Stage Kit user's kit is a player until D
    (the kits are untested on hardware anyway).
  - Final: Ruling (reviewer declined to judge): XamAlloc flags other than 0x04000000 go to the
    system heap, as v0.10's XAM served them; the SDK never frees a title's XamAlloc block itself
    (it reaches title blocks only through the export) — cost if wrong: a stale g_ours entry.
  - Final: minor (deferred): the adapter's id tables keep an entry per device ever seen (a few
    dozen bytes per reconnect).
  - Final: minor (deferred): xam_alloc.cpp leaves r3 and *out untouched if the SDK's
    XamAlloc/XamFree export didn't resolve (logged at startup).
- Milestone B: done.

## Milestone F ledger

Plan: docs/superpowers/plans/2026-11-18-rexglue-0-11-milestone-f.md (untracked, as the others).
- Pre-flight: Task 1 produces GameRelativePath/RouteOpen/PresenceIn/HostPathIn → Task 2 consumes them
  in the hooks and game_writes.cpp: consistent. Tasks 3 and 4 share nothing with 1-2.
- Ruling (design): v0.11 has no custom file-system providers and the first matching mount owns a
  path, so game:\ is routed per open at the kernel exports (NtCreateFile, NtOpenFile,
  NtQueryFullAttributesFile, NtSetInformationFile's rename) into a writable mount of the writes
  folder (\Device\Band3Writes); a directory both folders have is band3's own IFile listing both,
  added with IObjectTable::AddFile — cost if wrong: a game file call band3 doesn't hook sees the
  game data alone.
- Ruling (sockets, from the online-advisor, who read v0.11.0's src/xam/xam_net.cpp): keep the
  SDK's sockets; v0.11 now does Quazal's overlapped UDP and getsockname itself, so band3's own
  receive path goes and band3 filters around the SDK's exports (GuestPort on getsockname, Rooms
  probe filter and stats on completed receives, NAT punch through the SDK's sendto from a guest
  thread, XNetDnsLookup kept) — cost if wrong: Liveless/Rooms extras degrade, not plain online.
- Task 1: complete (c2c9a40, tests: band3_tests → 1910/1910; two new cases RED→GREEN).
- Task 2: Ruling: the console's CreateFile passes the DOS-devices root (-3) with game:\ names; the
  first game run saw no redirects until RootDirectory -3 was taken as "no root" — cost if wrong:
  none, seen in game.
- Task 2: Ruling: deleting a game data file through game:\ fails (read-only mount); v0.10 hid it
  until the next launch — cost if wrong: a Deluxe "delete" of a shipped file reports failure.
- Task 2: complete — MergedDirectoryListsWritesThenData RED→GREEN (sdk 24/24); "game:\'s files on
  the host" RED→GREEN (unit 1911/1911). In game, fresh profile: boot_noshot + song_noshot pass
  with no settings-error dismissal; Deluxe's dx_settings/dx_modifiers/dx_values/dx_track_theme/
  dx_version/dx_playlist land in <user_data>/game (dx_values copied up from the game data); a
  relaunch on that profile reads them (no dx_settings failures, file unchanged, main menu).
  The merged-directory path wasn't seen in those runs (one-time log line added to catch it).
- Task 3: Ruling: v0.11's EnumeratorObject/StaticItemList/CreateEnumerator aren't in the
  installed headers (src/xam/enumerator_object.h, read from v0.11.0's source), and the
  cross-title (aggregate) enumerator carries a guest block the game may read, so band3 doesn't
  make enumerators: the SDK makes the one asked for, band3 reads its items out through the
  SDK's XamEnumerate, adds its own, and serves that list from its XamEnumerate override (sync
  and overlapped, as v0.11's EnumerateItems); a served handle is checked against its object's
  guest block so a reused handle isn't served — cost if wrong: a game enumerate on a served
  handle that the SDK would answer differently (flags, buffer sizes) gets StaticItemList's rules.
- Task 3: Ruling: no test packages exist on this machine (content_folders = songs, absent), and
  per-profile content needs band3's sign-in screen (Milestone D), so in game only the SDK
  pass-through is seen (fresh boot + song with saves and globaloptions); the live-package and
  other-profile paths are compile- and unit-checked only — cost if wrong: customs or a second
  profile's saves misbehave until checked with content (ask the user for a test package folder).
- Task 3: complete — "enumerated items…" and "an enumerator with nothing…" RED→GREEN (unit
  1913/1913); in game: fresh boot + song pass, score rises, no content errors in the log.
- Task 4: Ruling: the socket filters are guest-memory glue around the SDK's exports with no
  pure logic worth a unit test of its own (TakeProbe and GuestPort already have theirs), so
  Task 4 is checked in game only — cost if wrong: a regression there shows only in a run.
- Task 4: Ruling: the NAT punch is queued and sent by the SDK's sendto at Quazal's next
  WSARecvFrom/WSAGetOverlappedResult (a game thread), not from the Rooms thread — the SDK's
  error paths use the current guest thread — cost if wrong: a punch about a frame late.
- Task 4: complete — in game, fresh profile, one instance:
  - liveless.b3t (host half, no screenshots) with --liveless=true --log_net_calls=true: the host
    finds itself (WSASendTo, then "received 17 bytes from 127.0.0.1:9103" through the SDK's
    overlapped receive), Quazal polling about once a frame;
  - the same with --liveless_port=9203: getsockname reports 9103/9100 for sockets on 9203/9200
    (GuestPort); alone on 9203 the host gets no answers, which needs the two-instance pair
    (joiner on 9203) to judge — not run (one harness port);
  - liveless_rooms.b3t against tools/liveless_rooms_mock.py: logs in, goes online,
    rooms_status game_socket=true (GameSocket/GameOnline are the guest handle again), bad
    code denied. This mock doesn't check ports and nobody joins, so the probe filter's
    re-post (PostAgain) and the NAT punch aren't exercised.
- Task 5: final review by a fresh opus reviewer (5b26969..85d05ac, checked against v0.11.0's
  object_table.cpp, xam_net.cpp, xboxkrnl_io.cpp, enumerator_object.cpp, xam_content*.cpp).
  - Final: fixed (Important) a served enumerator's handle, closed and given to the next
    enumerator (v0.11's slot allocator hands the last slot out again, likely with the same
    guest block), was served the old list: player 1's saves listed as empty after player 2's,
    or player 2's — band3 now forgets a served handle in an NtClose hook (ServedEnumerators) —
    "a served enumerator's handle closed and made again isn't served" RED→GREEN, unit
    1915/1915.
  - Final: fixed (Important) a probe re-post from WSAGetOverlappedResult passed the original
    WSARecvFrom's bytes/flags pointers, likely locals of a frame long gone; a datagram waiting
    at the re-post would have the SDK write 8 bytes into live stack — a poll's re-post now
    writes slots of its own in band3's lowered frame. Ruling: no unit test (guest-call glue
    around the SDK's export; the path needs a port-checking server) — verified by build and
    the Liveless host run (sends and receives as before) — cost if wrong: the fix is unproven
    until a port check runs.
  - Regression after the fixes: fresh boot + song (score rising), Liveless host finds itself.
  - Final: minor (deferred): ResultOf passes any SDK error's code as an X_RESULT; the SDK uses
    the code only for TitleRuntime errors (a filesystem errno could reach the game).
  - Final: minor (deferred): OpenMerged doesn't initialize the guest file object's event header
    and ignores FILE_CREATE / FILE_NON_DIRECTORY_FILE on a directory both folders have.
  - Final: minor (deferred): copy-up copies in place; a concurrent read could see a half-copied
    file (copy to a temp name, then rename).
  - Final: minor (deferred): deleting a copied-up file brings the shipped game data file back
    at the next open (v0.10 hid it until the next launch).
  - Final: minor (deferred): Linux only — PresenceIn is case-sensitive (v0.10 matched any case).
  - Final: minor (deferred): net stats record ephemeral sockets under port 0 (v0.10 asked the OS).
  - Final: minor (deferred): a probe re-post that fails with a real error is reported as
    incomplete; the next poll recovers.
  - Final: Ruling (reviewer declined to judge): "\??\game:\" names, opens relative to a real
    directory handle, and a rename target on \Device\Band3Writes weren't seen in game; left as
    they are — cost if wrong: such an open sees the game data alone.
- Milestone F: done.

## Milestone D ledger

Plan: docs/superpowers/plans/2026-11-18-rexglue-0-11-milestone-d.md (untracked, as the others).
- Pre-flight: Task 1 produces the dialog host and textures (ui_host.h, the real ImGuiDialog
  stand-in, rex::ui::TextureRef) → Tasks 2-3 consume them for the launcher and in-game dialogs;
  Task 4 (harness) and 5 (input) share nothing with 1.
- Task 1: Ruling: textures are ImGui 1.92 user textures (ImGui::RegisterUserTexture, marked
  experimental in imgui_internal.h) that the SDK's IOverlayRenderer uploads; a texture freed by
  band3 is marked WantDestroy and deleted once the renderer reports it Destroyed
  (CollectTextures, run by each dialog's draw); ImGui has no per-texture sampler, so the QR code's
  "nearest" filter becomes the renderer's own — cost if wrong: a texture never drawn, or a
  softer QR code (it still scans at the sizes drawn).
- Task 1: Ruling: Close() removes the dialog at once through its guard (v0.11: "taking effect
  at once even inside the dialog's own Draw") and calls OnClose itself, and Draw never returns
  false for an open dialog, so the SDK never closes it a second time — cost if wrong: none seen
  in tests; a crash on Close inside Draw shows in the first game check of Task 3.
- Task 1: complete — ImGuiDialogIsAHostDialog, ImGuiDialogClosedInItsDraw,
  ImGuiTexturesCarryTheirPixels RED→GREEN (sdk 27/27); band3 builds with the host set in OnInit
  and cleared in OnShutdown (no dialog is made yet, so no game check).
- Ruling: Task 4 (harness input) before Tasks 2-3 — their game checks drive the UI with harness
  keys — cost if wrong: none, order only.
- Task 4: Ruling: the harness's keys, text and mouse are SDL events pushed onto SDL's queue
  for band3's window (src/Test/harness_input.h), which the SDK's SDL UI driver delivers like a
  player's, focused or not; pushed text comes from a 1024-slot ring since SDL copies the event,
  not necessarily its text — cost if wrong: the SDK drops input for an unfocused window, seen at
  Task 3's check.
- Task 4: Ruling: harness screenshots of the emulated picture stay off until Milestone C (its
  open question: the advisor's capture path or window capture) — cost if wrong: render_* and
  other screenshot scripts can't run until C; the *_noshot copies cover gameplay meanwhile.
- Task 4: input part done (band3 builds; checked in game with Task 3's dialogs).
- Task 3: Ruling: v0.11 has no RegisterBind, so band3 keeps its own binds (src/Launcher/
  binds.h over bind_table.h) and defines the bind_* settings itself with v0.10's names and
  keys; a bind's press, from a key event or the harness, is queued and run at the start of a
  band3 dialog's draw — found in game: run outside ImGui's frame, the pause menu's SetView
  (ImGui::GetFrameCount) faulted on the UI thread and the harness hung — cost if wrong: a press
  waits up to one frame.
- Task 3: Ruling: "Every SDK setting" in the pause menu opens nothing on v0.11 (the SDK's
  settings are its own overlays on their own keys; their names aren't public); achievement
  banners are off (v0.11 gives no public achievement registry to hear unlocks from, and has no
  icon cache) — cost if wrong: those two features are missing until revisited. (Both are back
  since: see "After E", plan items 2 and 3.)
- Task 3: complete — BindKeysRunTheirActions, BindKeyChangesAndRemoval, BindActionRemovingBinds
  RED→GREEN (sdk 30/30). In game (fresh profile, a song on autoplay): `bind bind_pause_menu`
  opens band3's pause menu (log "Pause menu: opened", the song pauses), a typed Escape (Task 4's
  SDL events) closes it and the song resumes, score rising; bind_instrument_lab toggles twice and
  debug_overlay (the FPS counter) on, with no errors.
- Task 4: complete (input) — verified by the typed Escape above.
- Task 4: Ruling (found during Task 2): `band3ctl window shot` (window capture of the client area,
  restored off-screen) captures the game's picture on v0.11 (a real frame of the main menu,
  2026-11-18) — so harness screenshots can come from window capture; wiring the harness's
  `screenshot` command to it is left to C's open question.
- Task 2: fixed on the way — OnConfigure wrote band3_config.ini's user_data_root/cache_root to
  `paths.user_root`/`paths.cache_root`, which don't exist (v0.11's are `app.user_root`/
  `app.cache_root`), so those ini folders were ignored (SetText's result was dropped); now the
  `app.*` names. The folder settings' v0.10 names (game_data_root, user_data_root, cache_root,
  which the launcher and settings use) map to title.game_root/app.user_root/app.cache_root —
  RenamedFolderSettings RED→GREEN (sdk 31/31).
- Task 2: Ruling: main.cpp is REX_TITLE_APP_MAIN (Init, frames while the launcher is open,
  LaunchTitle) and band3_app.h has the launcher phase (DecideLauncher, LauncherDialog, Play →
  title.game_root then LaunchTitle; a new user data/cache folder or input setting restarts
  band3). BUT on v0.11.0 nothing of band3's draws before a title: with --launcher the window
  stays black (pure black capture) and no dialog's Draw is ever called, though the SDK source
  says the present thread runs pre-title and BeginPresent needs only a window size. So the
  launcher is switched off (kLauncherDraws = false): a launch that would show it logs why and
  starts the game; a missing game folder gets a message box. Verified: `--launcher` → game
  starts, harness answers; plain boot passes — cost if wrong: no launcher on v0.11 until the
  pre-title draw is understood (next: debug the SDK's present path pre-title — GraphicsModule::
  Init's SetSurface may run before the window exists — or ask upstream).
- Task 5: Ruling: mouse in menus and keyboard search are listeners on v0.11's UI events
  (IUIEventListener), started in OnInit (keyboard search before the binds, which skip a key it
  handled); the harness's "as focused" now lasts 2 s past its last event, since its events reach
  the window a frame later through SDL's queue — found in game: the first run's clicks did
  nothing — cost if wrong: for 2 s after harness input an unfocused window takes the mouse.
- Task 5: Ruling: band3's player assignment (left_out_controllers, leave_out_deck_controls,
  Swap to User's XamDeviceRemap, Stage Kits kept off players) stays off: v0.11 assigns users to
  pads itself and has no public way to reorder them; band3 would have to own every pad (SDL's
  too) in its own driver and drop sdl3 from hid.drivers — a design choice for the user — cost if
  wrong: those settings do nothing on the port until decided.
- Task 5: complete — band3 builds with mouse_menus_driver.cpp and keyboard_search_driver.cpp back
  in (out of the stubs regex). In game: mouse_menus.b3t (no screenshots) passes — hover, click,
  wheel and right-click through the main menu, Training and the music library. Keyboard search
  has no harness script and isn't run in game.
- Task 6: final review by a fresh opus reviewer (73fdc39..b90e5c1, checked against v0.11.0's
  imgui_host.cpp, ui_event.cpp, sdl3_ui_driver.cpp, imgui_overlay.cpp).
  - Final: fixed (Important) band3's dialogs didn't take the controllers: Add/RemoveGameInputBlocker
    were stubs, so the pause menu's presses reached RB3 underneath, and band3's own menus read
    nothing (GetStateForUI answered "not connected") — the blockers now count
    (src/Input/v011/game_input_block.cpp), the game's XInputGetState read is blanked while any is
    held (BlockGameRead in Hooks/input_lock.cpp; v0.11's AcquireUIBlock would blank band3's reads
    too), and GetStateForUI reads v0.11 — GameInputBlockersNest, BlockedReadIsNeutral RED→GREEN
    (sdk 33/33). In game: pause menu opened by bind, a pad's green picked Resume ("Pause menu:
    closed", song resumed).
  - Final: fixed (Important, latent while the launcher is off) the launcher dialog outlived the
    UI system at shutdown (its guard reaches the SDK's freed state) — OnShutdown resets it first.
    Ruling: no unit test (app lifetime glue; the launcher can't show on v0.11 yet) — cost if
    wrong: a crash at exit once the launcher is switched on.
  - Final: minor (deferred): bind keys aren't marked handled, so Escape/F6/F10/[ ] also reach the
    SDK's own key handling (its keyboard map's keys unchecked).
  - Final: minor (deferred): a bind's key is read once at Register; rebinding in the settings
    applies at the next start (v0.10 re-read it each key).
  - Final: minor (deferred): mouse menus' focus-lost Clear never runs (v0.11 sends focus to
    listeners as UIEvent::kFocus, not InputEvent kFocusLost); a held click whose release is
    lost stays held until the next click.
  - Final: minor (deferred): harness `type abc` into keyboard search loses characters after the
    first (text input turns on only when the first key is handled, after all were pushed).
  - Final: minor (deferred): a texture freed outside a dialog draw has its status written while
    the present thread may upload it; at worst it leaks.
- Milestone D: done (launcher wired but off; player assignment a decision for the user).

## Milestone C ledger

Plan: docs/superpowers/plans/2026-11-18-rexglue-0-11-milestone-c.md (untracked), from the
renderer-advisor's outline (2026-11-18), summarized:
- band3's GPU is a v0.11 graphics driver "band3" (IXenosGraphicsDriver via an IDriverModule,
  picked by gpu.driver; renderer native → gpu.driver=band3), driven by the SDK's present thread
  (WaitForFrame 100 ms, BeginPresent, RenderOverlays, EndPresent); band3 owns its D3D12 swap
  chain (imgui_impl_dx12 for the overlays). Emulated stays the default until Task 7.
- Tasks: 1 harness screenshots from in-process window capture (S); 2 stub driver, selectable
  (S); 3 sync_cp on the driver, headless (M); 4 band3's D3D12 present + overlays (M); 5 the
  native picture (L); 6 renderer both, F9, capture under emulated (M); 7 pacing, native default,
  ring-buffer ruling (M-L). 1-4 fit one session; 5 one; 6-7 a third.
- Needs upstream (rulings when met): the ring-buffer fix (InitializeRingBuffer doesn't reset
  write_ptr_index_; not seen on v0.11 so far — keep the log watch), a guest-output readback for
  emulated screenshots (window capture meanwhile), register/gamma reads, live renderer switch
  (gpu.driver is startup-only), and the pre-title present if Task 4 shows it's the SDK's.
- Risks: presentation threading (pacing logic re-expressed in WaitForFrame; 120 Hz numbers will
  move), same-D3D12-device for SDL_GPU zero-copy, device loss now band3's to detect (DRED).
- Task 1: complete — "window capture's BGRA rows as RGBA" RED→GREEN (unit 1915/1915); the
  harness's emulated (and plain, under emulated) screenshot is an in-process window capture
  (src/Test/window_capture.h, PrintWindow PW_CLIENTONLY|PW_RENDERFULLCONTENT). In game, window
  off-screen: tests/game/boot.b3t passes with its screenshots, real game frames (1280x720).
  Ruling: the capture is the window's (overlays included, window-sized, minimized refused) —
  cost if wrong: emulated pictures differ in size from v0.10's guest-sized ones for pairs.py.
- Task 2: Ruling: `renderer native` can't pick gpu.driver from OnConfigure (gpu.driver is read
  as the modules start, after the config layers apply, which OnConfigure precedes), so the
  driver is chosen with `--gpu.driver=band3` until Task 7 maps the renderer setting — cost if
  wrong: none yet, emulated is the default anyway.
- Task 2: Ruling: no sdk unit test for the registration (it needs the SDK's module/driver
  selection to run, which only the app has) — verified in game instead — cost if wrong: none.
- Task 2: complete — src/Render/v011/band3_gpu_driver.* (IXenosGraphicsDriver stub "band3" in
  its own driver module, registered in OnRegisterModules). In game with --gpu.driver=band3, v0.11's
  order: Initialize and SetSurface on the UI thread before any title, then the present thread's
  WaitForFrame / ResizeSurface / BeginPresent, then AttachTitle, then the guest's
  InitializeRingBuffer (2^12 bytes) / EnableReadPointerWriteBack / WriteRegister; the game stalls
  at frame 0 (no GPU behind the stub), as expected. SetSurface before the title means the
  launcher's pre-title draw will be band3's own under its driver (Task 4). Default boot passes.
- Task 3: Ruling: scene_capture.cpp stays out until Task 5 (it's the native picture's, and leans
  on the native view); Task 3 is the CP and vblank alone — cost if wrong: none, order only.
- Task 3: Ruling: no new unit tests (sync_cp/sync_monitor are unchanged and keep theirs in
  tests/; the rest is SDK glue: IPhysicalMemory spans for TranslatePhysical, RaiseGraphicsInterrupt
  for v0.10's ExecuteInterrupt, StartHostThread guards for XHostThreads, TitleInfo's refresh for
  VdQueryVideoMode, register index × 4 for the MMIO address, rex/xenos/register_table.inc with
  REXGPU_REGISTER) — cost if wrong: caught only in game, as it was.
- Task 3: complete — Render/sync_gpu back in the build (stubs trimmed); band3's driver attaches
  the sync GPU in AttachTitle. In game with --gpu.driver=band3 (black window, no present yet):
  boot_noshot + song_noshot pass, 20th Century Boy on autoplay with the score rising; log:
  3435 known registers, CP and vblank threads at 60 Hz, ring 32768 bytes, first XE_SWAP; quit
  clean.
- Task 4: fixed on the way (a D gap) — band3's fonts were never loaded on v0.11 (v0.10's
  OnConfigureFonts is gone), so every band3 dialog drew without text under either GPU; OnInit now
  adds them to IUISystem::GetFonts().
- Task 4: Ruling: Dear ImGui's DX12 backend is vendored at v1.92.5 (src/ThirdParty/
  imgui_backends, MIT) with one marked band3 change (Alpha8 textures uploaded as RGBA); it runs
  under the SDK's ImGui context, made current on the present thread only while it draws (the SDK
  builds the frame on the UI thread and waits), started at SetSurface (before any frame, so the
  fonts are textures it uploads) with CreateDeviceObjects (the SDK's frames never call its
  NewFrame); the draw data's FramebufferScale is set to the back buffer over ImGui's logical size
  (1024x576 at 125%) — cost if wrong: a race on ImGui's current context if the SDK ever builds a
  frame while the present thread draws.
- Task 4: Ruling: the swap chain follows the window's client size itself each Begin (a window
  made minimized, as the harness's, is restored without a resize reaching the driver) — cost if
  wrong: none seen.
- Task 4: Ruling: the launcher stays off under band3's driver too: before a title BeginPresent
  succeeds but the SDK's overlay hook (UISystem::DrawOverlays) never returns, so the pre-title
  block is the SDK's frame build, not the driver's — needs upstream — cost if wrong: no launcher.
- Task 4: complete — src/Render/v011/present_d3d12.* (flip-model swap chain, 3 buffers, fence per
  buffer, DRED abort on device loss). In game with --gpu.driver=band3, window off-screen: band3's
  pause menu (RB3 skin, fonts) and FPS counter draw on band3's own present, full window; the
  harness's screenshot (window capture) shows it. Default boot passes.
- Task 5 (in progress): scene_capture.cpp now compiles on v0.11 (emulated gamma read gone:
  under renderer emulated/both captures have no ramp — the advisor's identity ruling; protect
  flag from rex::kernel), but stays excluded with native_view.cpp until both come back together
  (render_stubs.cpp stands in for both; bringing one alone duplicates symbols). native_view.cpp's
  v0.10-only part is its present (about lines 2870-3440): `D3D12Present` (Init on the SDK
  provider's device, Draw into a D3D12UIDrawContext's command list and target, swap-chain
  format), `NativePresentDrawer` (a v0.10 UIDrawer the SDK presenter painted, with
  WindowedAppContext calls and an upload fallback through ImmediateDrawer batches) and
  `StartNativePresent`. Plan: PresentD3D12 exposes its device, queue, command list, back-buffer
  RTV/size and fence to a "picture" hook run in Begin before the overlays; D3D12Present draws
  there; the upload fallback becomes a full-window quad drawn the same way (or an ImGui
  background image); WaitForFrame waits on the native renderer's new-frame signal;
  NativeViewDialog already sits on D's textures. gpu_view's SDL_GPU device must be the same
  adapter as PresentD3D12's (zero-copy identity check).
- Task 5: Ruling: the native present starts at the driver's SetSurface (UI thread, before any
  title: GpuRenderer::Init needs SDL's main thread) and draws from PresentD3D12's picture hook on
  the SDK's present thread; a mutex covers Follow/Draw (the picture listener is the UI thread's);
  native_view_backend turned gpu later posts Init to the UI thread — cost if wrong: a backend
  switch cpu→gpu takes a present or two longer.
- Task 5: Ruling: band3's driver sets sync_gpu::SetNativeOnly(true) (there's no emulated GPU
  under it), so the picture is always native there and the renderer setting's emulated/both
  don't apply until Task 6/7 — cost if wrong: none, renderer native is what it runs.
- Task 5: Ruling: the upload path (native_view_backend cpu, native_present_zero_copy off) uploads
  into three textures of its own on the present's command list, each reused once the GPU has
  finished the last present that read it (submission fence values), in place of v0.10's
  ImmediateDrawer batch; the clear gives the black bars — cost if wrong: an upload skipped when the
  GPU is 3 presents behind (the newest stays shown).
- Task 5: Ruling: WaitForFrame returns on a published native frame (Renderer::SetPublished) or
  after 50 ms, so overlays still draw before a title, while minimized and in holds; minimized is
  IsIconic at BeginPresent (NativePresentMinimized on changes) — cost if wrong: pacing to be
  re-measured in Task 7.
- Task 5: Ruling: PresentD3D12 holds a timed mutex from Begin to End so Idle (StopNativePresent)
  waits for a recorded present to be submitted before releasing what it sampled; ImGui's DX12
  renderer shuts down in the driver's Shutdown under the SDK's context (its destructor crashed
  with no context current) — cost if wrong: a 2 s wait at quit if a present never ends.
- Task 5: complete — native_view.cpp and scene_capture.cpp back in the build, render_stubs.cpp
  gone (BAND3_PORT_STUBS now leaves out only ring_buffer.cpp and input_system.cpp). In game with
  --gpu.driver=band3, window off-screen: boot_noshot + song_noshot pass, the window shows 20th
  Century Boy zero-copy (present_stats: path zero-copy, paints p50 16.6 ms, 2 repeats in 3920);
  `screenshot native` works; native_present_zero_copy off switches to the upload path, drawn
  with band3's pause menu over it; quit clean. Default driver: boot + song pass, quit clean.
  ctest 1/1, band3_sdk_tests 33/33.
- Task 5: fixed on the way — two exit crashes: (1) cvar.cpp's watch map ran its OnChange guards
  in static destruction, after the SDK's settings were gone (seen after `capture`); the map is
  never destroyed now; (2) OnShutdown (which v0.11 runs before the drivers' Shutdown) now stops
  the frame cap, the CRT output, the native present, the native view and GpuRenderer, as main's
  did. render_song on native then quits clean.
- Task 5: Ruling: the plan's render check ran as render_song on native (N, band3's driver) and on
  the emulated reference (R, SDK driver, --native_view_record_targets): `pairs.py --cross` fails
  3 of 4, but on moment, not renderer — R's own shot and its -again shot differ in 97% of blocks
  (camera cuts and venue lights differ run to run at the same song time); within R, the native
  renderer's drawing of each capture against the emulated picture (`rel`) is Tier A/A/B/A,
  means 1.3-3.0, and N's pictures look right. --async_shader_compilation is no v0.11 setting (an
  unknown flag stops band3 before it logs). native_view_replay isn't a target in this build; the
  in-game `capture` drew every capture with the GPU renderer in both runs — cost if wrong: a
  native-only rendering difference that only a same-moment pair would show.
- Task 5: Ruling: ctest's one failure on a rerun (package_scan "folders that overlap…") was a
  collision in a shared temp folder (passes alone and on the next full run); not this change —
  cost if wrong: none for C.
- Task 6: Ruling: on v0.11 the window's picture is the startup driver's (gpu.driver is
  startup-only): band3's driver is renderer native whatever `renderer` says; under the SDK's
  emulated GPU, renderer both shows the emulated picture and the native renderer is the native
  view's (F9), captures' and `screenshot native`'s; F8 says so instead of switching
  (renderer_mode.h PlanRunningGpu / can_show_native, renderer_mode_test RED→GREEN) — cost if
  wrong: v0.10's F8 A/B on one window is gone until band3 can draw on the SDK's present.
- Task 6: fixed on the way (D gaps) — (1) the native view and the settings' Videos box drew D's
  textures as a raw ImTextureID (v0.10's way), which the SDK's overlay renderer dereferenced
  and crashed on (first F9 under emulated); both use rex::ui::TextureRef now; (2) D's texture
  graveyard never freed: ImGui 1.92's SetStatus(Destroyed) turns into WantCreate without
  WantDestroyNextFrame, so each released texture was made again (F9's one a frame ran band3's
  overlay heap out in ~18 s); ~ImGuiTexture sets it (sdk test
  ImGuiTexturesLetGoStayDestroyedWhenARendererDestroysThem RED→GREEN). band3's present also
  ages released user textures itself (UnusedFrames after 3 presents) and its DX12 backend
  skips a texture with no descriptor rather than crash; the heap is 1024.
- Task 6: Ruling: StartRendererSwitch runs in OnInit from the driver actually started; the dump
  (BAND3_NATIVE_VIEW_DUMP) and the CRT output start in OnTitleLaunch, as main's OnPostSetup did
  — cost if wrong: none seen.
- Task 6: complete — F9 (NativeViewDialog in the in-game UI on D's textures) and F8 bound; in
  game, default driver: song, F9 live view on the GPU 45 s beside the emulated picture, F8's
  message, quit clean; band3's driver: song, F9 60 s with the overlay textures steady (6 listed,
  1019 descriptors free), quit clean. Capture under emulated was Task 5's R run. ctest 1/1,
  band3_sdk_tests 34/34.
- Task 7: Ruling: renderer picks gpu.driver at the title layer (renderer_mode.h GpuDriverFor:
  native → "band3" where it presents, else the SDK's "any"), set in OnConfigure for the default
  and again by a change watch as band3.toml/env/CLI set renderer; an explicit gpu.driver in a
  higher layer wins; Milestone A's lock on band3.renderer is gone, so native is the Windows
  default again. renderer set later (in-game settings) applies at the next start; the setting's
  and the launcher's descriptions say so (docs/settings-reference.md's row edited by hand: its
  tool runs band3.exe directly) — cost if wrong: the retired emulated_gpu alias (migrated in
  OnInit) no longer picks the driver for that start.
- Task 7: Ruling: gpu.vsync maps to band3's Present sync interval (1/0, flip model, no tearing
  flag); gpu.frame_limit doesn't apply under band3's driver — presents follow the native
  renderer's published frames and band3's frame_cap paces the game — cost if wrong: a player's
  frame_limit is ignored on native.
- Task 7: Ruling: Hooks/ring_buffer.cpp stays out (emulated-only, v0.10 CommandProcessor
  internals; every emulated run on this port boots Deluxe without it) — README says so — cost
  if wrong: the stale-ring hang on the emulated GPU, for upstream.
- Task 7: Ruling: the 1440p bench kit isn't run: it needs an idle machine and a main baseline to
  compare against (other sessions share this one); the soak's present_stats stand for pacing —
  cost if wrong: an unmeasured perf difference vs main at 1440p.
- Task 7: complete — default launch is band3's driver (log "graphics driver band3"),
  --renderer=emulated the SDK's ("any"), --renderer=native band3's. Native default, 60 Hz/cap
  60: boot + soak_native_only_setup + one soak_native_only round pass (689 s); present_stats
  paints 59.9 fps p50 16.6 ms, 3 repeats in 12961, worker p95 2.6 ms, skipped_busy 0; quit
  clean. ctest 1/1, band3_sdk_tests 34/34.
- Final review (fresh opus, c15a29b..b9ba1e3): no Critical; "with fixes". Important, all fixed
  in one pass:
  - Final: fixed DRED off for band3's own device (EnableDred ran in OnInit, after SetSurface
    made it) — EnableDred now in PresentD3D12::Create before D3D12CreateDevice; verified in
    game: "DRED: on" logs before "presenting with its own" (no unit test: D3D device order).
  - Final: fixed fence waits racing on one auto-reset event and next_fence bumped on two
    threads — Begin takes present_mutex before its resize/buffer waits, so every signal and
    wait is serialized; waits re-check the fence after waking (WaitFor) — verified by quits
    under native with no timeout warnings (no deterministic unit test for the race).
  - Final: fixed Idle's timeout releasing what a recorded present uses (challenges the Task 5
    ruling's "2 s wait" cost) — Idle returns false on a timeout (12 s for the lock, 5 s for the
    GPU); Stop then leaks D3D12Present and OnShutdown skips GpuRenderer::Shutdown, with a warning.
    WatchD3D12Device(nullptr) moved to the driver's Shutdown (reviewer's Minor 8, same lines).
  - Final: fixed window capture writing a silent black PNG — an all-black capture is refused
    with a "disconnected session? / not presented yet" error (window_capture_test "a window
    capture with nothing composed is all black" RED→GREEN, ctest 1/1).
  - Final: verification gap closed — resize 1600x900 and back, minimize (worker paused, shot
    refused clearly), restore (worker resumes, swap chain follows), F9 open throughout, quit
    clean; then boot + song on the native default, quit clean. band3_sdk_tests 34/34.
- Final: Ruling: an all-black window is now an error even when the game's picture really is
  black (a fade between screens) — a harness script shooting mid-fade fails rather than
  saving black — cost if wrong: a flaky screenshot step at a fade; retry it a moment later.
- Final: Ruling: the reviewer's Task 4 challenge stands corrected in fact — ImGui's context is
  process-global (GImGui exported by rexbase), so the present thread's SetCurrentContext is a
  global swap, safe only because the UI thread waits while RenderOverlays runs — cost if wrong:
  a race if the SDK ever builds a frame during RenderOverlays.
- Final: minor (deferred): imgui_impl_dx12's skip patch misses an empty ImTextureRef (TexID 0,
  no _TexData) — would bind a null descriptor; no band3 call site makes one.
- Final: minor (deferred): a ResizeBuffers failure that isn't device loss is retried every
  present, unlogged.
- Final: minor (deferred): Lost() omits DXGI_ERROR_DRIVER_INTERNAL_ERROR; allocator/list
  Reset and Close HRESULTs unchecked on the present path.
- Final: minor (deferred): stale comments — renderer_mode.h's header (OnPreSetup, F8),
  band3_app.h's "renderer locked to emulated", present_d3d12.h's "joins it in Task 5"; the
  startup log names the gpu.driver setting ("any"), not the driver started.
- Final: minor (deferred): the OnConfigure renderer→gpu.driver watch stays live after startup
  (its writes are refused then; harmless, could be unregistered after OnInit).
- Final: minor (deferred): Band3GraphicsSystem's destructor UnregisterChangeCallbacks(name)
  drops every callback on those names (pre-existing).
- Final: minor (deferred): EnableDred under the SDK's emulated driver still runs in OnInit, after
  the SDK makes its device (Milestone A's order; the emulated driver's DRED is its own).
- Final: declined to judge (reviewer), ruled: whether the SDK ever calls SetSurface again
  (Create would remake the device under a live native present) — not seen in any run (single
  window, no fullscreen toggle tested) — cost if wrong: a crash on a fullscreen toggle under
  band3's driver; left for a test with ui.fullscreen.

## Milestone C result

Done 2026-11-18 ~04:45. band3's GPU is v0.11's "band3" graphics driver and the Windows
default (renderer native): sync-only GPU, band3's own D3D12 present with the overlays, the
native picture zero-copy (upload fallback), F9 and captures; renderer emulated/both run the
SDK's emulated GPU with the native renderer in F9, captures and `screenshot native`. Not on
v0.11: F8's one-window A/B (the window shows the startup driver's picture), the launcher
(nothing draws pre-title), gamma reads of the emulated GPU, the 1440p bench (not run). (All since
back: the launcher after E, F8 and gamma in "The last two Windows gaps closed".)

## Milestone E ledger

Plan: docs/superpowers/plans/2026-11-18-rexglue-0-11-milestone-e.md (untracked). The user chose
option 1 of D's player-assignment ruling on 2026-11-18 ("band3 owns every pad") and asked for the
plan to be implemented in the worktree directly. Design: v0.11 gives a new device the user its
PadIdentity::xinput_slot names and keeps a device's user while its id stays (rexglue-sdk v0.11.0
src/hid/assignment.cpp, AssignOrdinals); band3's driver, alone in hid.drivers, lists one seat
device per player over band3's devices and the SDK's own SDL driver (SelectDrivers "sdl3").
- Pre-flight: Task 2 consumes Task 1's SeatTable (Assign/Remap/Forget/Player/Devices) and Task 3
  Task 2's SeatDriver (Remap/FollowSettings/Devices/ReadSource/SourceCaps); no conflicts.
- Task 1: Ruling: InputDevice moved to src/Input/input_device.h (input_system.h includes it) so the
  seat table and its tests build without the SDK — cost if wrong: none, same struct.
- Task 1: complete — src/Input/v011/seat_table.{h,cpp}; tests/seat_table_test.cpp 8 cases RED
  (no seat_table.cpp) → GREEN 35 assertions; ctest 1/1.
- Task 2: Ruling: the app opens a driver module only for drivers hid.drivers names
  (driver_module.h), so band3 adds "rexhid-sdl3" in App::OnModules and its seat driver starts the
  SDK's SDL driver with SelectDrivers itself — cost if wrong: no SDL pads (logged), band3's own
  devices still play.
- Task 2: Ruling: SDL's pads are classified from what v0.11 gives (name, PadInfo vendor/product,
  caps subtype): Stage Kit by subtype, Deck by name/ids; a Steam Input pad that copies another
  controller can't be told (no SDL GUID on v0.11), so v0.10's steam_copy rule is gone — cost if
  wrong: under Steam Input a controller and its Steam copy both take players.
- Task 2: Ruling: a seat backed by several controllers merges them (buttons OR, higher trigger,
  first off-centre stick; MergePadStates); caps are the first controller's — cost if wrong: an
  odd mix when two pads share a player (v0.10 let the SDK merge them the same way).
- Task 2: Ruling: out/port/multi_noshot.b3t predates F (waits for a settings error that's gone);
  the multiplayer check is tests/game/multiplayer.b3t after out/port/hub_from_boot.b3t (welcome
  hint → main menu) — cost if wrong: none.
- Task 2: complete — src/Input/v011/seat_driver.{h,cpp} registered as "band3", hid.drivers =
  "band3". In game: "band3 reads every other pad through the SDK's SDL driver", "band3 virtual
  Guitar is player 1" + v0.11's "New controller connected to user 0"; boot_noshot, song_noshot
  pass; multiplayer.b3t passes (player 2's instrument plugged mid-run lands on user 1); quit clean.
- Task 3: Ruling: ApplyInputSettings follows the player settings only (band3's HID/MIDI drivers
  still start once, with band3); InputBackendChanged is false (SDL is the only backend) — cost if
  wrong: an instrument setting change needs a restart, as since B. (Reversed for the drivers after
  E: the launcher restarts them again, see "Instrument drivers follow the launcher".)
- Task 3: Ruling: ReadInputCaps/ReadInputState read one controller straight from its source (no
  v0.10 probe player needed) and work in game too (the Instrument Lab) — cost if wrong: none.
- Task 3: Ruling: left_out_controllers can't change a player on this machine (its only devices are
  virtual instruments, which v0.10's rules never leave out); the rules are seat_table_test's, and
  in game a live change reaches the seat driver ("assigning the players again"), with both players
  keeping their seats and no disconnect — cost if wrong: a real pad left out mid-game untested.
- Task 3: complete — src/Input/v011/seat_players.cpp (RemapPlayers, FollowPlayerSettings,
  ApplyInputSettings, InputBackendChanged, PlayerDevices, ReadInputCaps/State); input_stubs.cpp
  gone (port_stubs now holds only README.md). In game, on a two-profile user data folder
  (out/port/test_profiles): boot, hub_from_boot, tests/game/profiles_swap.b3t pass; log "the game
  moved controllers between players: each takes player 3, 2, 1, 4's", drums player 1, guitar
  player 3, no disconnect; the screenshot shows Jake's slot with the drum kit and its menu. Quit
  clean. ctest 1/1, band3_sdk_tests 34/34.
- Final review (fresh opus, 50b3464..0ae5d60, read the SDK's v0.11.0 hid source): "with fixes";
  it confirmed the seat design against assignment.cpp (fixed ids keep users; a refilled seat's
  xinput_slot always wins; PadInfo re-read on each revision). One pass:
  - Final: fixed (Critical) the Stage Kit rule was dead for SDL pads — the SDK's SDL driver never
    reports subtype 9, so a kit took a player and the game's rumble; SDL pads on an XInput slot
    now ask Windows' XInput for their subtype (WindowsXInputSubtype) — seat_table_test "an SDL
    pad is a Stage Kit by Windows' subtype for its XInput slot, or its own" RED→GREEN. The Task 2
    ruling "Stage Kit by subtype" is corrected by this.
  - Final: fixed left_out_controllers keys of SDL pads: they were "name|" (no GUID on v0.11), so
    v0.10's saved entries stopped matching and two pads of a model collided; SDL pads get
    "usb:vvvv:pppp[:serial]" as their GUID part, and a v0.10 "name|<SDL GUID>" entry still matches
    by name + the USB ids in that GUID — tests "an SDL pad's identity…" and "a controller left
    out on v0.10 (name and SDL GUID) stays out" RED→GREEN (seat_table_test 11/11).
  - Final: fixed Shutdown dereferencing a null SDL driver for SDL sources and holding the seat
    lock across SDL's Shutdown (which waits on the UI thread): Shutdown detaches under the lock
    (sources and seats cleared, shut_down set) and shuts the drivers down outside it; every read
    answers "not found" once a source's driver is gone — verified by build and clean quits (no
    deterministic test for the race).
  - Final: fixed RunningSeatDriver's raw pointer outliving the driver: WithSeatDriver runs each
    call under the registry lock, which Shutdown takes first — build and clean quits.
  - Final: in game after the fixes: boot + song, boot + hub + multiplayer, two-profile Swap to
    User all pass, quits clean; ctest 1/1, band3_sdk_tests 34/34.
- Final: Ruling: two pads of one model without serials still share a left-out key (v0.11 gives
  nothing else to tell them apart) — cost if wrong: leaving one out leaves out its twin.
- Final: Ruling: a Santroller Stage Kit in HID mode (1209:2882) can't be told from what v0.11
  gives (no release number), so it can still take a player — cost if wrong: that kit is a player.
- Final: minor (deferred): MergePadStates takes the first off-centre stick, the SDK's merge the
  larger per axis; a seat has two controllers only when two virtual instruments name one player,
  so it doesn't run in practice (the Task 2 ruling's "the SDK merges the same way" is wrong).
- Final: minor (deferred): v0.10's "before the game the others close up over one left out"
  (SeatTable::Forget) isn't called: FollowSettings lost its in_game argument; harmless while the
  launcher is off.
- Final: minor (deferred): stale comments in input_system.h (ApplyInputSettings starting
  drivers, ReadInputCaps refusing in game, the launcher-only notes) and band3_app.h (OnModules'
  heading, "band3's input driver ahead of the SDK's").
- Final: minor (deferred): hid.drivers is set at the title layer only; a band3.toml naming
  "band3,sdl3" would read each non-XInput SDL pad twice — lock it or warn.
- Final: minor (deferred): ShownChanged ignores PadInfo::type; a startup log line "assigning the
  players again" whenever left_out_controllers is set.
- Final: declined to judge (reviewer), ruled: on v0.11 the SDK's keyboard device always sits on
  user 0, so player 1 never shows a disconnect and a virtual instrument's type change on player
  1 isn't re-read by RB3 (v0.10 gave that VI the slot alone) — cost if wrong: the Instrument
  Lab's type switch on player 1 needs the player to rejoin.

## After E: CI and the launcher (2026-11-18, user-requested)

- CI: ci.yml and nightly.yml download v0.11.0; the nightly's patched Linux runtime steps are gone
  (v0.11 has no single runtime library; its PosixCondition joins or detaches). tools/compile_check
  links rex::sdk, leaves out the port's two files, and its stand-in header is v0.11's codegen
  macros (band3_pch.h); it passes locally on Windows. Ruling: Linux wasn't built — no WSL here and
  the user chose not to push the branch for CI — cost if wrong: a Linux compile error found only
  when the branch reaches CI.
- Launcher: fixed. The "nothing draws pre-title" of D and C was band3's own crash: the launcher
  touched ImGui as it was built in OnInit (ScreenInput::Show → ImGui::GetFrameCount) with no
  context current (v0.11 makes it current only while it builds a frame), so the main thread sat in
  the crash handler's message box and the present thread waited forever for its overlay frame.
  band3::ui::ImGuiContextScope makes the UI system's context current for out-of-frame work (the
  launcher's creation, OnShutdown's dialog resets) — sdk test
  ImGuiContextScopeMakesTheContextCurrentAndPutsThePreviousBack RED→GREEN.
- Launcher: fixed a race at Play: v0.11 builds a frame on the UI thread and lets it go while the
  present thread renders it (C's ruling "the UI thread waits while this draws" was wrong past the
  build), so closing the launcher in a posted task freed textures under the render (crash in
  ImGui_ImplDX12_UpdateTexture). The launcher now closes inside the next frame's build
  (binds::RunInFrame, another dialog's draw; v0.11 allows removing a dialog during its loop), and
  band3's present holds OverlayRenderMutex while it renders, which ImGuiContextScope takes —
  sdk test ImGuiContextScopeHoldsOffTheOverlayRender RED→GREEN (band3_sdk_tests 190).
  This also closes D's deferred "texture freed outside a dialog draw" minor for band3's present.
- In game: --launcher under band3's driver: the launcher draws (main menu, Settings, Controllers
  by mouse), Play starts the game, boot + song pass, quit clean; under the emulated GPU the launcher
  draws and Play starts the game, boot passes, quit clean; Quit from the launcher exits clean.
- minor (deferred): the harness's first window click on the launcher is taken as the cursor's
  arrival (a second one presses); real mice move first.
- minor (deferred): "settings: launcher can't change after startup" — ShowLauncher's clearing of
  --launcher is refused on v0.11 (startup-only); a CLI value isn't saved to band3.toml anyway.

## After E: the untested items (2026-11-18, user-requested)

- Two-instance online (`python tools/liveless_rooms_play.py`, mock Rooms server, host 21181 and
  joiner 21182): **failed 3 of 3 — the joiner crashed joining** (bad free "BaseHeap::Release ...
  not a region start" then MemHeap::LastFit; or a null read under Net::Poll; or MemStream::Resize
  copying from garbage). Main's exe (787dda1) passed the same test, and a main host with a v0.11
  joiner still crashed, so the bug was the joiner's. Cause (F's Task 4 ruling to leave Quazal's
  overlapped UDP to the SDK): Quazal posts a WSARecvFrom every poll while its last one still waits
  (trace: the first returns WSA_IO_PENDING, the next 199 WSAEWOULDBLOCK); v0.11's SDK keeps one
  receive in flight per socket, filled when its datagram lands, and refuses the rest after marking
  their overlapped incomplete, so datagrams went to buffers Quazal had let go of and arrived ones
  were wiped before Quazal read them. Fix: band3 takes overlapped receives on the game's
  non-blocking sockets again, as on v0.10 (net_calls.cpp TakeOverlappedReceive /
  FinishWaitingReceive): a datagram is looked for when the game posts or polls, through the SDK's
  receive without an overlapped, into the buffers the latest post named; closesocket cancels the
  socket's waiting receives. Ruling: checked in game only (the test that failed is the RED; as F's
  Task 4, guest-memory glue with no pure logic) — cost if wrong: a regression shows only in a run.
  After: liveless_rooms_play.py PASS (band score 255291 on both), `--offline-join` PASS (255292).
  This also exercises the NAT punch (the host's "band3 sent 4 bytes ... from the game's socket").
  **Superseded 2026-12-30:** Quazal posts one receive and waits for it. It posted every poll only
  because its `WSAGetLastError` was linked to Windows', so it never saw WSA_IO_PENDING. With that
  and the SDK's WSAWaitForMultipleEvents put right, the SDK's overlapped receive is used again and
  band3's is gone ("The game's network thread" in `docs/dev/integrations-internals.md`).
- Fullscreen toggle under band3's driver (C's declined-to-judge item): pass. In game, pause menu >
  Settings > Display > Window mode Windowed → Borderless → Windowed (keyboard through the harness's
  `type`): the window went to 1536x807 (the RDP desktop) and back to 1280x720, the native picture
  drew at both sizes, no errors, no device trouble, quit clean (nothing logs SetSurface, so
  whether the SDK sent it again isn't known, only that the toggle came to no harm).
  Exclusive not tried (meaningless over Remote Desktop). The harness's `mouse click` didn't pick
  the pause menu's Settings (the keyboard did) — minor (deferred), same as the launcher's
  first-click note.
- Live packages (the user's folder of customs, its Customs and RB3 RBN
  subfolders, 50 packages): **songs missing** — the scan found 50 and band3 listed them to the
  game, but the library showed 83 songs where main (787dda1, same folders) shows 133, and no
  package was ever opened. Cause (F's Task 3, unit-checked only): RB3 reads its cross-title lists
  not through XamEnumerate but from a XAM task through XMsgInProcessCall(0xFE, 0x2000E) —
  XamAppEnumerateContentAggregate, one item a call — which read the SDK's own (empty) list. Fix:
  band3's XMsgInProcessCall answers that message for an enumerator it serves
  (EnumeratedItems::TakeAggregate, as v0.11's XAMApp: buffer cleared, one item, X_E_NO_MORE_FILES
  at the end) — unit tests "an aggregate read hands out one item a call, then no more files" and
  "... buffer too small ..." RED→GREEN (band3_tests pass). In game after: 50 packages opened, 133
  songs as on main, a custom (UD_AintNoSunshine) played on autoplay with art, chart, lyrics and
  score. Debug-level content lines added for enumerators and the aggregate read.
- Big packages (the same share's DLC Combo packs, 38 files, 87 GB; 2 boots each, alternating,
  main first; scratch script dlc_timing.py): main opens all 37 packages in 9.3 s cold and 7.5 s
  warm, and boot + song list passes; **v0.11 opened only 7 and 10 of them in about 75 s** (each open
  1 s for the first, growing to ~21 s each for the larger packs), and the song list didn't come up
  within the script's 60 s, both runs. This is A's Task 5 ruling's cost ("live content mounts
  through the SDK's kSTFS provider ... rare-case regression") come due, and much worse than the
  43 s → 13 s measured on v0.10: with a folder of big packs the game sits for minutes before the
  library. Not fixed: v0.11's file system takes only its own provider types (mount.h: host folder,
  STFS, disc image, null), so band3's StfsReader can't be plugged in without an SDK change
  (upstream, or a patched SDK) or another way round (e.g. band3 serving the package's files some
  other way). The user chose a patched SDK (2026-11-18).
  - Why it's slow: ParseSTFS (src/filesystem/stfs.cpp) follows every file's block chain at
    mount, reading each hash table on the way, ~5,600 scattered 4 KB reads for a 3.7 GB pack;
    a probe (scratch stfs_prefetch_probe.py) read those tables in 17.8-24.3 s cold per pack
    whether one at a time or 32 in flight, so it's the share's disk seeking, and prefetching
    can't help. Most packages don't set the directory entry's contiguous flag (0 of 1,184 files
    in a DLC pack; most customs), so main's StfsReader won by being lazy, not by that flag.
  - Fix: tools/sdk/patches/rexglue-sdk-0.11.0-lazy-stfs.patch (PR text for upstream beside it):
    ParseSTFS records each file's first block in an STFSChains, which follows the chain on the
    file's first Read or View (once, under a mutex; a broken chain stays an error for that file
    only); the public ContainerNode is unchanged, so the patched rexfilesystem.dll is a drop-in
    (same three C exports, same imports). SDK test "Container follows an STFS file's block chain
    when the file is read" RED (Open fails on a damaged chain) → GREEN; [container],
    [filesystem], [content], [files], [xcontent] pass as on the unpatched build ([xam] has 2-3
    failures on this machine either way, as has the whole suite, which also crashes, unpatched
    too: clang 23 here against the SDK CI's).
  - tools/sdk/build_patched_sdk.py clones v0.11.0 into out/sdk-src, applies the patch,
    configures with the SDK's preset (fetching vk_mem_alloc.h into out/sdk-deps when the Vulkan
    SDK lacks it; -Wno-error=unused-but-set-global for clang 23), builds rexfilesystem (Release)
    and copies it into .rexglue-sdk/bin, keeping rexfilesystem.dll.v0.11.0-release; the patch
    applies to a fresh v0.11.0 clone. docs/building.md says so.
  - In game after: all 37 big packs opened in 10.1-10.2 s (main 7.5-9.3 s; before 7-10 packs in
    75 s), the song list came up both boots; with them the library shows 3,533 songs and a DLC
    song (¡Olé!, from a 3.7 GB pack) plays; time from picking the difficulty to the first score
    29.4/31.1 s against main's 27.0/27.0 s (the song's intro included).
  - Open: the nightly and packages ship whatever .rexglue-sdk holds, so CI needs the patched
    module too (a full SDK configure there needs a Vulkan SDK 1.4.313+, newer than Ubuntu
    24.04's packages); Linux's librexfilesystem.so isn't patched or built yet; the upstream PR
    is the user's to send.
- The native renderer's ~30 fps, explained and fixed (4462768). The bench's own numbers: the
  window painted ~32 times a second over RDP on both builds (1,927 vs 1,928 paints), but v0.11's
  renderer drew one frame per paint (1,928 of 7,241 captures, 5,308 skipped busy) where main drew
  all of them, and its pictures were 46 ms old against 6. The slow-frame lines put the time in
  SDL's submit (~29 ms of a 31 ms frame, GPU idle ~27 ms), and paints ran 3 behind (paint_lag_max
  3 vs main's 1): band3's present_d3d12 used DXGI's default frame latency of 3, so Present
  blocked inside the driver and the renderer's submits on its own queue with it. Fix: the swap
  chain's frame-latency waitable object at 1, waited for at Begin (as the v0.10 SDK presenter,
  Xenia's, did); ResizeBuffers passes the same flag. After: all 7,282 captures drawn, 1.43 ms a
  frame (main 1.33), latency p50/p95 6.2/12 ms (main 6.0/9.5).
- The frame cap never ran on v0.11 (4462768): Band3App::StartFrameCap was dropped in A's smaller
  app and not put back, so frame_cap did nothing (no "Frame cap" line) and the vblank paced the
  game: game thread 8.3 ms CPU a frame vs main's 1.6, 1.09 cores vs 0.37. It starts again where
  main's did (OnInit without the launcher, the launcher's Play). The sync GPU attaches after it on
  v0.11, so Attach reads pacing::CapOn() and starts the vblank free-running ("vblank at 120 Hz,
  free-running (1 ms) while the frame cap paces the game", as main), and SetVsyncForCap gives back
  a vsync it held once the cap goes off. After: game thread 2.1 ms a frame, 0.47 cores, the cap
  waiting 6.2 ms a frame as main (that run contended by another session's build). Clean rerun on
  the merged build (cd61a17, b1440final_r1, not contended): game thread 1.62 ms a frame (main
  1.63), cap wait 6.32 (6.23), process 0.43 cores (0.37), render 1.53 ms (1.38; one run), latency
  p50 1.5 ms, no hang signs. From the launcher's Play the cap, the free-running vblank and a boot all pass.
  Note: frame_cap's default follows the display, which over RDP reads 32 Hz, so a launcher start
  over Remote Desktop runs the game at 32 fps, as main does.
- Left-out controllers close up again before the game: E's deferred minor ("SeatTable::Forget
  isn't called ... harmless while the launcher is off") mattered once the launcher came back.
  SeatTable::Assign now Forgets when the left-out options change before GameStarted (called at
  OnTitleLaunch through band3::input::GameStarted); in game the others keep their players, as on
  v0.10. Unit tests "before the game, the others close up over a controller left out" RED→GREEN
  and "in game, the others keep their players ..." (the older "a controller left out feeds no
  player" now says GameStarted for its in-game half); band3_tests 1935/1935. In game: boot + song
  pass; no controllers here to leave out (E's ruling), so the close-up itself is unit-checked only.
- Steam Input copies and the Santroller Stage Kit in HID mode (E's rulings: "no SDL GUID on
  v0.11", "no release number"): v0.11's PadDevice ids are the SDK's own counter, so band3 lists
  SDL's gamepads itself (SDL_GetGamepads and the ...ForID queries; the SDK's driver has each open,
  so SDL_GetGamepadFromID gives the serial) and matches each of the SDK's pads by name, USB ids,
  serial and, on an XInput slot, player index (MatchSdlGamepad; none when two fit). From the match:
  the release number (SDL_GetGamepadProductVersionForID) into ClassifySdlPad, which now also calls
  a Santroller whose release's high byte is 9 a Stage Kit (lights::IsSantrollerStageKit); the GUID
  into SteamPadFor, a copy feeding no player (SeatSource::steam_copy, skipped as if never
  connected, InputDevice::steam_copy shown). The seat driver now runs PrepareSteamInput before the
  SDK's SDL driver starts and StartSteamPadWatch after, whose callback rescans
  (SeatDriver::SourcesChanged): both lived in v0.10's input_system.cpp, left out on v0.11, so the
  Steam rule was inert. Unit tests "a Santroller Stage Kit in HID mode is told by its release
  number", "a Steam pad that copies a controller feeds no player ...", "SDL's gamepad for one the
  SDK lists ..." RED (stubs) → GREEN; band3_tests 2008/2008. In game: boot + song pass (no SDL pads
  here). Hardware-untested: a Santroller in HID mode, Steam Input on Linux (Linux unbuilt).
- Main merged in (2026-11-18, the user's "proceed" to the suggested order): main's 8 commits
  since the fork (b127f1c: casual timing, Deluxe counts per shared-part player, PipeWire audio
  and mic watchdog, USB mic reopen, VR settings in Graphics, nightly updates in place from the
  launcher). Only src/band3_app.h conflicted: the branch's v0.11 app kept, main's changes put
  in by hand (update::RecoverAtStart in OnInit, the launcher decision's update_unfinished).
  Ported to v0.11 headers: casual_timing.cpp (rex/ppc/hook.h, rex/logging/logger.h),
  usb_mic.cpp (std::format), update_startup.cpp (rex::platform::GetExecutableFolder,
  rex::string::PathToUTF8, rex::log::Flush). Not ported, gaps: PipeWire playback
  (pw_audio_driver.cpp is a v0.10 IAudioSystem; left out like the port stubs, so
  pipewire_audio does nothing on v0.11 and mics record through SDL; main's nightly asks for
  PipeWire with BAND3_REQUIRE_PIPEWIRE, which on v0.11 guards nothing until a v0.11 audio
  driver exists), and main's "don't close the window while an update installs"
  (OnWindowCloseRequested; v0.11's TitleApp has no close hook — since closed: "The window's close
  is band3's to answer again" below — an update cut off is undone at
  the next start by RecoverAtStart). Checked: band3 builds, band3_tests 2001/2001, boot + song
  pass, a song with casual_timing on logs "casual timing: on for this song" and plays, the
  launcher draws.
- Unknown command-line options: v0.11 stops at startup with a modal "command line failed: unknown
  option" box (the bench passed v0.10's --async_shader_compilation). A shortcut or script with a
  v0.10-only SDK option no longer started the game. Fixed in band3 (sdk_compat/legacy_options.h):
  main.cpp holds back the 123 rexglue v0.10.1 SDK option names v0.11 doesn't take on the command
  line (v0.10.1's REXCVAR_DEFINEs, less the codegen tool's and samples', v0.11's alias table,
  band3's own and the folder options; generated from both SDKs' sources) and Band3App::OnConfigure
  sets them at the command-line layer once the modules have registered their settings, else logs
  them as not a setting in this run; any other unknown name is still the SDK's to refuse. Unit
  tests (4, legacy_options_test.cpp) RED (stub) → GREEN; band3_tests 2005/2005. In game:
  `--async_shader_compilation=false --vulkan_device=1 --no-vsync` starts with no box, gpu.vsync
  false from the command line, the other two logged and ignored, boot passes. The emulated GPU's
  settings (async_shader_compilation among them) register after the command line applies, so
  those are logged as ignored even under --renderer=emulated.
- 1440p bench (out/perf/bench_kit's perf_driver, repointed to this worktree; REMOTE=cpu as the
  session was RDP, so pacing numbers mean nothing; 2 runs each, 2560x1440, 120 Hz cap, 20th
  Century Boy on autoplay, main 787dda1 vs this branch): game fps 120 on both, but the native
  renderer's frame takes 27 ms on v0.11 against 1.4 ms on main (world 21 vs 1.3, post 29 vs 2.2),
  nearly all of it waiting ("slow frame ... 30 of it waiting for the GPU") while the GPU work
  itself is 0.6/2.0 ms (main 0.4/1.1); the game thread's CPU per frame 8.3 ms vs 1.6, the
  process 1.07 cores vs 0.37. So the native picture updates at about 30 fps on v0.11 here. Not
  investigated yet: likely band3's own v0.11 present (C) stalling the queue the renderer waits
  on, and the game thread's extra CPU is its own question; seen at 1280x720 too (the fullscreen
  check). Needs a run on the console session to rule out an RDP-only effect.
- Deferred minors triaged (2026-11-18, plan item 5). Closed:
  - D's "bind keys aren't marked handled": band3's key listener marks a bound key handled, its
    repeats too (BindTable::HasKey), so Escape/F6/F10/[ ] no longer also reach the game's keyboard
    or the SDK's binds.
  - D's "a bind's key is read once at Register": the bind runner follows each bind's setting every
    frame and parses it again only when its text changes (BindTable::FollowKeyName).
  - D's "mouse menus' focus-lost Clear never runs": the listener clears on UIEvent::kFocus.
  - F's "copy-up copies in place": CopyUp copies to `<name>.band3-copying` and renames, so a copy
    cut short (crash, full disk) is never taken as the copied file; the mutex already kept
    band3's own threads apart.
  - Task-list "FindSdk misses aren't cached": a miss is searched for again at most once a second
    (an SDK owner may still register after startup), the ambiguous-name WARN is once per name,
    the caches have their own mutex (SetAt reaches FindSdk without Mutex() held). The rename
    table already had user_data_root/game_data_root/cache_root.
  - C's ResizeBuffers failure is logged once per size wanted; Lost() counts
    DXGI_ERROR_DRIVER_INTERNAL_ERROR as device loss.
  - Stale comments: renderer_mode.h (OnPreSetup), present_d3d12.h ("joins it in Task 5"),
    band3_app.h (OnModules, hid.drivers), input_system.h (v0.10 block, ApplyInputSettings,
    InputBackendChanged, ReadInputCaps notes). "renderer locked to emulated" was already gone.
  - E's "SeatTable::Forget isn't called": closed by 5fea04d above.
  - The "mount trailing separator" check with 10+ packages: 37 packs (50 with DLC) list and a DLC
    song plays (the big-packages run above).
  Tests: BindTableTellsItsKeys and BindKeyFollowsItsSetting RED → GREEN, band3_sdk_tests 38/38,
  ctest 1/1. In game: Escape opens and closes the pause menu; `set bind_pause_menu Tab` then
  Escape opens nothing and Tab opens it (window shots), bind set back. Still open: the copy-up's
  delete-brings-back-shipped-file, Linux PresenceIn case, the net-stats/probe minors, D's harness
  `type` dropping characters in keyboard search, GetFlagInfo's shared entry, the allocator/list
  HRESULTs on the present path, the renderer→gpu.driver watch, the destructor's callbacks, DRED
  order, the hid.drivers layer, ShownChanged's type.
- (Replaced 2026-11-19 by main's SDK settings page: see "Main merged in again (2026-11-19, the
  user's "all of it")" below.) "Every SDK setting" is back (plan item 2), reversing D's Task 3 ruling: the SDK's settings menu
  is its standard "settings" overlay (its F4), and IUISystem::ShowOverlay/IsAnyOverlayVisible are
  public; the name isn't in a header but is fixed by the overlay's hotkey setting,
  ui.bind.settings. band3's pause menu shows and hides it by name (posted, as the dialog asks
  mid-draw), and since v0.11 only says whether any overlay shows, OverlayWatch
  (src/Launcher/overlay_watch.h) counts the one band3 asked for from the ask until it has shown
  and gone, so F3's debug overlay opened later isn't taken for it. Coming back to the pause menu
  from it (Escape, Close, F4, never opening) now Shows the pause screen again: without that, the
  Escape that came back also closed the pause menu (seen in game). Its "Save to config" still
  writes every non-default setting and drops the rest of band3.toml (v0.11's
  SettingsRegistry::Save, as v0.10's did), which band3's note under it says. Unit tests (4,
  overlay_watch_test.cpp) RED → GREEN; band3_tests 2012/2012. In game: Settings > search "sdk set"
  > Every SDK setting opens the SDK's menu (every scope, band3's settings included) with band3's
  note under it.
- Achievement banners are back (plan item 3), reversing the rest of D's Task 3 ruling: v0.11 does
  have public achievement APIs, TitleRuntime::GetAchievementManager (IAchievementManager:
  ListAchievements, UnlockAchievement, RegisterNotificationCallback) and GetTitleXDBF (the game's
  XDBF, whose image section holds the pictures). The SDK's toast can't be turned off (UISystem
  attaches it to every title's unlocks), so band3 keeps it from firing: RB3 writes achievements
  with XGIUserWriteAchievements (XAM app 0xFB, message 0xB0008: count, {user, id} entries), and
  band3's overrides of XMsgStartIORequest[Ex] and XMsgInProcessCall see it first
  (Hooks/achievement_hooks.cpp), unlock each id quietly (kSuppress: saved, no callbacks), post
  main's banner for each newly unlocked (Game/achievement_banners.h: "Achievement unlocked",
  its name, its description, highlighted), and pass the message on unchanged; the SDK's own
  handler then finds them already unlocked, which returns before its toast callback. No guest
  memory is touched. The banner's picture is the achievement's icon_path when an
  achievements.toml names one, else its XDBF image (as v0.10's icon cache read), decoded with a
  PNG-only stb in ingame_ui.cpp and kept per id. Unit tests (3, achievement_banners_test.cpp)
  RED → GREEN; band3_tests 2015/2015. In game: `banner achievement 1` shows "Tune Up" with its
  description and picture; a fresh profile's 20th Century Boy on autoplay, played to the end,
  unlocks 25 ("Achievement unlocked: 00000019" from the SDK, "Achievement unlocked: Guitar
  Perfectionist (25)" from band3), saved to achievements/45410914.toml. Not seen: the banner
  of that real unlock on screen (it had gone by the end of the script; the harness banner draws
  the same way), and the SDK's toast's absence on screen (it can't fire: no callback runs for a
  kSuppress unlock, nor for one already unlocked).
- Instrument drivers follow the launcher again (2026-11-18, the user's "proceed" after the parity
  list): on v0.10 the launcher's hid_instruments, midi_drums*, midi_keys* and midi_guitar*
  restarted band3's drivers as they changed (input_system.cpp's DriverSlot and Follow); on v0.11
  they started only with band3. The seat driver now puts the HID and MIDI drivers in DriverSlots
  (src/Input/driver_slot.h, moved out of input_system.cpp) inside its LegacyAdapter, and
  ApplyInputSettings (the launcher, every frame) runs SeatDriver::FollowDriverSettings: the
  pure DriverFollower (src/Input/driver_follow.h) restarts the HID driver at once and a MIDI one
  once its settings have settled 300 ms, hands a running drums driver its live settings
  (UpdateMidiDrumsSettings, also not wired on v0.11 before), and the players are assigned again
  after a restart. GameStarted takes the settings a last time without the settle (v0.10's
  ApplySettings(false) at Play), then nothing follows, as on v0.10 (in game they apply at the next
  start). SDL's copies: turning HID on adds the instruments to SDL's ignore hint, and the seat
  driver leaves out an SDL pad already open with a known instrument's ids
  (IsSdlCopyOfHidInstrument(vendor, product), over the pure ReadByBand3); turning it off puts
  the hint back, so SDL takes them as gamepads again only from their next plug-in (v0.10 never
  hid them, so there they reappeared at once). Unit tests: driver_follow_test (6) and
  "an SDL pad is a copy of an instrument only for the sources band3 reads" RED (stubs) → GREEN;
  band3_tests 2022/2022, band3_sdk_tests 38/38. In game (--launcher, clicks): Controllers >
  Other consoles' instruments on logs "band3's HID instruments is on" and "SDL leaves the
  instruments ...", off logs "is off" and "SDL takes the instruments as gamepads again ...";
  MIDI > MIDI drum kit on/off logs "MIDI drums: looking for a MIDI input", "is on", "is off";
  Play then boot_noshot passes, quit clean, band3.toml left as it was. Hardware-untested: a real
  dongle or kit through a live restart.
- The window's close is band3's to answer again (2026-11-18, "proceed"): main's
  OnWindowCloseRequested refused the close while an update installs and had the launcher ask
  first about unsaved settings; v0.11's app turns the close into RequestShutdown after telling
  the UI listeners, who can't refuse (src/ui/ui_event.cpp: kClose → RequestClose →
  the app's close handler, internal ui_control.h). Neither guard was on the port. band3 now
  answers in SDL's event filter, which nothing else sets (the SDK uses an event watch, not the
  filter): src/close_guard.cpp drops SDL_EVENT_WINDOW_CLOSE_REQUESTED, and the SDL_EVENT_QUIT SDL
  sends after it for the last window, when launcher::AnswerClose (pure, launcher_start.h) says
  kRefuse (installing) or kAsk (the launcher editing with unsaved settings: it posts
  LauncherDialog::RequestQuit, once per close). band3's own quits (RequestShutdown) push no SDL
  event, so they never come here. Online/lights/CRT stop in OnShutdown already. Unit test "the
  window closes unless an update installs or the launcher has unsaved settings" RED (stub) →
  GREEN; band3_tests 2023/2023. In game: WM_CLOSE on the launcher with nothing unsaved closes;
  WM_CLOSE in game closes; with the answer forced to refuse (a temporary local switch, not
  committed) WM_CLOSE leaves the window open and logs "not closing while an update installs" once;
  boot_noshot and the harness's quit pass; band3.toml unchanged. Not seen: the "Quit without
  saving?" box from a close (window-message clicks and keys stopped reaching the launcher in this
  session, with the guard switched off as well, so no setting could be changed; it's the
  launcher's own RequestQuit, as on main).
- The last two Windows gaps closed (2026-11-18, "proceed with the two windows gaps"):
  - Gamma in captures under the emulated GPU: v0.11's emulated GPU keeps its registers to itself,
    so captures there had no ramp. The game's D3D__SetRawGammaRamp(device, raw) (0x82868848)
    writes DC_LUT_RW_MODE 0 and then each table entry as DC_LUT_30_COLOR = red << 20 | green << 10
    | blue, each the top 10 bits of the raw ramp's big-endian 16-bit red[256], green[256],
    blue[256] (read from the generated code). band3 now overrides it (Hooks/gamma_hook.cpp),
    turns the raw ramp into a GammaRamp (Render/raw_gamma.h, pure) before the call, and
    ReadDisplayGamma uses it when the sync GPU isn't there (Render/guest_gamma.h). Under band3's
    driver it's compared once with the sync GPU's table: "the game's gamma ramp call matches the
    GPU's ramp" in game, and the curve logged equals tests/golden's (0:0 … 128:130 … 255:254).
    Under the emulated GPU the same curve is logged, with no warning. The PWL ramp isn't read
    (RB3's front buffer is 8-bit, which uses the table). Unit tests raw_gamma_test (2) RED (stub)
    → GREEN.
  - F8's A/B on one window: PlanRunningGpu takes `draws_over`; under the SDK's GPU, renderer both
    plans as both again (can_show_native, starting on the native picture as v0.10 did), and F8
    switches. band3 draws the native picture with DrawNativeOverlayPicture (native_view.cpp's
    OverlayPicture, from the FPS counter dialog each overlay frame): the worker draws for the
    window on the upload path (StartPresent, no device shared with the SDK's GPU) at the window's
    letterboxed size, each new picture replaces one ImGui texture's pixels
    (ui::ReplaceTexturePixels, ImTextureStatus_WantUpdates, which the SDK's overlay renderer
    uploads again), drawn on the background draw list over black bars: over the emulated
    picture, under band3's dialogs. Turning back to emulated waits for whole emulated frames
    (gpu_skip skips the emulated GPU's draws while the native picture shows, as on v0.10), as
    NativePresentDrawer does. Unit tests (renderer_mode_test: 2 new, the old ones given the
    argument) RED (stub) → GREEN; band3_tests 2027/2027, band3_sdk_tests 38/38. In game with
    --renderer=both: "renderer both: band3 draws the native renderer's picture over the emulated
    GPU's", "native picture: on"; with native_view_render_scale 0.25 the window shot is the
    blurry native picture; bind_renderer set to Tab (binds follow live) and Tab: "F8: the
    emulated GPU's picture", "drawing on until the emulated GPU has drawn whole frames again",
    "off" 110 ms later, the shot sharp (emulated); Tab again: native, blurry. boot + song pass,
    quit clean, band3.toml unchanged. Cost: a frame's upload and a texture made again per new
    picture (the SDK's overlay renderer has no partial update), as v0.10's upload fallback did;
    it's the debug A/B.
- Main merged in again (2026-11-19, LAN Play: main's 19 commits fab8913..e8cef6e, the user's
  "yes" to merging them). Conflicts: groovy_audio.cpp and discord.cpp (main's LAN lines over
  v0.10 includes; kept with v0.11's rex/logging/logger.h, rex/ppc/hook.h), band3_app.h (the
  branch's v0.11 app kept whole; main's side only touched v0.10's CreateSettings and includes).
  Ported by hand: ingame_ui.cpp's OnlineHost gets main's lan_on/lan_status/lan_join/join_wait
  (main put them in band3_app.h's v0.10 host, which the port doesn't use); deluxe_own_player.cpp,
  Hooks/lan_play.cpp and Net/lan_play.cpp to v0.11 headers and rex::BE. main's
  src/Content/stfs_device.* stay deleted (the port reads packages its own way). Checked: band3
  builds, band3_tests 2121/2121 (LAN Play's protocol/clock/own-player tests among them),
  band3_sdk_tests 38/38. In game, tools/lan_play_song.py (two games on this PC, ports 21291/21292):
  `--clock` passes (band score 255290 on both, guest muted with its mix peak 0.0, the song's worst
  clock error 0.62 ms, rtt 100..124 us, start skew -22.1 ms corrected); `--host-quits` passes
  (the guest stops listening 5.3 s after the host quits, unmuted, peak 0.42, still running 30 s
  on). One `--host-quits` run (port2) failed before the song: right after the guest's join
  (XSessionJoinRemote, 01:54:37) the host's game thread logged nothing and drew nothing for 84 s
  ("game stall: frame 4487 took 83727.8 ms ... not watched"), while its network thread went on
  answering the guest until the guest gave up (01:55:39); the guest's hub presses went nowhere
  and its 60 s wait for song select ran out. Not seen in the two runs around it; cause unknown,
  not known to be the port's (the join path is main's). Another session's band3 (no LAN) ran
  alongside that run and the clock run both. Next time: scratchpad hang_watch.py dumps the
  host's threads when it draws nothing after a join, hang_stack.py reads the game thread's stack.
- Main merged in again (2026-11-19, the user's "all of it": main's 12 commits e8cef6e..1d30a8f:
  the SDK's settings as band3 rows, LAN Play in the overshell, ARM Linux cross-compiling, Head to
  Head's design, a menu's held button). Conflicts: CMakeLists.txt (main's cross-compile block kept,
  before rexglue_project, as v0.11's SDK has rex::rexglue too), ingame_settings_dialog.cpp (main's:
  the SDK window's view gone), band3_app.h (the port's kept; main's KeyCaptureGuard and the SDK
  window's plumbing are v0.10 app code). Ported by hand:
  - The SDK settings page (main's design, docs/superpowers/specs/2026-11-18-sdk-settings-rows-
    design.md) replaces the port's "Every SDK setting" overlay (ShowOverlay("settings") and
    OverlayWatch, removed with its test). v0.11's registry keeps the SDK's settings apart from
    band3's, so the page had none: rex::cvar::SdkRegistry (sdk_compat) lists them as v0.10 did,
    each under the name band3.toml keeps (band3's v0.10 name for it, audio_mute, else its full
    name, gpu.vsync, which band3's save writes quoted and v0.11's loader reads back: test
    QuotedFullNameLoads), its scope as category, key settings (constraints.key_chord) as v0.10's
    bind categories: hid.keybind_* Input/Keybinds/Controller (chord lists), any other
    Input/Keybinds/System. ReadRegistry adds them less any a hand-made row reaches by another
    name (rex::cvar::FullName); SnapshotStartupValues takes them too. band3's own binds move from
    Band3/Keys to Input/Keybinds/System, so they're the page's Keys rows, as on main.
  - Key names: main's table is v0.10's; key_names_sdk_test checks every key ImGui can report
    names the same key to v0.11's ParseVirtualKey/VirtualKeyToString, and chords to
    ParseKeyChord (234 checks, all equal).
  - Key capture: main's guard sat between ImGui and v0.10's binds on the window; on v0.11 band3's
    key listener (binds.cpp) runs main's BindGuard and marks a waited-for key handled (ImGui is fed
    regardless), so no band3 bind, SDK bind or game keyboard takes it, nor its repeats.
  - The page's GPU note: main's said the emulated GPU's settings show in game (v0.10 added its
    plugin's late). v0.11 has them (gpu.xenos) only while that driver is loaded, chosen at
    startup, so the note is in the gpu section, launcher and game alike, whenever no gpu.xenos
    section is listed. Sections sort without regard to case (v0.11's scopes are lower case).
  - The overshell's LAN Play fields (lan_play_requested, game_online, go_online) in
    ingame_ui.cpp's OnlineHost.
  Not ported: the SDK's own overlays (F3 debug, F4 settings, F7 achievements, the console) still
  open on v0.11 (main unregisters their binds; their ui.bind.* settings are rows on the page), a
  gap from before this merge. Tests: band3_tests 2161/2161, band3_sdk_tests 46/46 (new:
  SdkRegistry ×3, FullName, QuotedFullNameLoads, key names ×3, the note ×3 RED → GREEN).
  In game (port 21093, window shots out/sdk_*.png): pause menu > Settings > search "every sdk"
  > Open > the warning box > Show them: the page lists app, apu, clock, Controller keys (25
  hid.keybind_*), gpu (with the note: renderer native here), hid, hid.sdl, kernel, Keys (band3's 7
  and the ui.bind 4), log, log.categories, perf, runtime; read-only rows skipped by the cursor.
  hid.guide_button On and bind_instrument_lab captured as K ("is also hid.keybind_rstick_press's
  key") saved exactly `"hid.guide_button" = true` and `bind_instrument_lab = "K"`; K then opened
  the Instrument Lab. Escape captured on bind_liveless_rooms stayed the row's (the page stayed
  open: no pause, no Back). R reset both binds and their keys left band3.toml. Restarted:
  `cvar hid.guide_button` true from config. band3.toml put back after. Not seen in game: the
  overshell's LAN Play entry (unit-tested on main), the launcher's page.
- And main's d05f2bf (made during that merge): the SDK settings a band3 row sets are left off the
  page. Its list is v0.10's names; the port adds v0.11's as SdkRegistry names them:
  ui.video_mode_width/height (Window size is v0.11's ui.resolution; window_width/height keep their
  names), gpu.driver (Renderer picks it), gpu.xenos.query_occlusion_fake_sample_count (test "the
  SDK's settings a band3 row sets aren't on the SDK page, by v0.11's names" RED → GREEN).
  band3_binds.h's table: binds.cpp defines the 7 binds from it (defaults and descriptions), so
  there's one table on the port too; AddBand3Binds finds them registered already. Found: v0.11
  has no resolution_scale (`cvar resolution_scale`: no setting), so Graphics > Render scale sets
  nothing on the port and gpu.resolution_scale_x/y stay on the SDK page; a gap from before this
  merge, open (closed below). band3_tests 2165/2165, band3_sdk_tests 46/46; in game Escape opens
  the pause menu from the table's default, band3.toml unchanged.
- The two gaps closed (2026-11-19, the user's "both"):
  - Render scale: resolution_scale is band3's own setting again (Band3/Graphics, 1 to 8,
    applies at the next start; off the held-back v0.10 options). OnConfigure sets
    gpu.resolution_scale_x and _y from it at the title layer, and again as band3.toml, the
    environment and the command line set it (Render/v011/resolution_scale.h), so a value the
    player gives either on the SDK page wins; both are now off the SDK page, as main hides
    draw_resolution_scale_x/y. The Steam Deck warning reads them too. SDK tests "Render scale sets
    both of the emulated GPU's draw scales" and "a draw scale set for the SDK's own setting wins"
    RED (stub) → GREEN. In game: --resolution_scale=2 gives gpu.resolution_scale_x and _y 2.
  - The SDK's overlays: OnConfigure locks ui.bind.settings, .debug, .console and .achievements
    to the unbound chord (Launcher/sdk_overlays.h), as main unregisters v0.10's binds for them;
    they're off the SDK page too. SDK test "the SDK's overlays have no hotkey, whatever
    band3.toml says" RED → GREEN. In game: all four read "" (runtime, i.e. locked); a typed
    backtick opens nothing. F3/F4/F7 not pressed in game: the harness types no F-keys, and keys
    posted to the window don't reach v0.11's input (a posted F6 didn't open the Instrument Lab
    either), so they rest on the locked settings and the SDK's "empty is unbound".
  band3_tests 2166/2166 (and twice more; one run failed package_scan's "folders that overlap",
  which uses fixed folder names in the shared temp folder and passed 5 of 5 alone: another
  session's tests at the same moment), band3_sdk_tests 49/49.
- Main merged in again (2026-11-19, the user's "merge main's new commits in first": main's 6
  commits d05f2bf..9ea3473: Rock Band 1/2 venues, movies, in-game sounds and characters, the
  settings' line on them, a harness command that records the game's mix, macOS code paths).
  Conflicts:
  - src/game_writes.cpp: main gave v0.10's game:\ device GameFolderDirs and ReadGameFile for the
    imports. The port's game:\ is the writes folder over the game data, read on the host
    (Content/game_overlay_paths.h), so both are GameFolderDirsIn and ReadGameFileIn there,
    taking a file from the folder GameFileExistsIn does (a folder in the writes folder hides the
    game data's file of that name). Test "game:\'s folders and a file's bytes on the host, the
    writes folder's first" RED (stubs) → GREEN.
  - src/sdk_export.cpp: main's macOS lookup by the loaded image's full path, pointed at the
    port's kernel library (BAND3_SDK_KERNEL_DLL) rather than v0.10's runtime.
  Ported by hand to v0.11 headers: Hooks/theater_venues.cpp, Hooks/imported_movies.cpp,
  Hooks/sound_cues.cpp, Game/imported_venues.cpp (rex/ppc/hook.h, recompiled_code.h,
  sdk_compat/kernel.h, rex::BE, sdk_compat/cvar.h), and test_server.cpp's mix recording
  (rex::platform::GetExecutableFolder). The hooked functions were already in the recompiled code.
  Tests: band3_tests 2192/2192 (2 skipped, as before), band3_sdk_tests 49/49. In game (port
  21093, fresh profile): boot_noshot and out/port/merge_mix.b3t pass (20th Century Boy on
  autoplay, score rising); main's `record_audio 5s` wrote a 48 kHz stereo 5.0 s WAV, peak 0.92;
  quit clean, band3.toml unchanged; nothing new in the log (the two boot-time Winsock faults
  and Deluxe's "no mount covers 'gd:...'" pair, both in earlier runs). Not checked in game: the
  imports themselves; this worktree's game data (assets) has no Rock Band 1/2 content.
- Main merged in again (2026-11-27, the user's "update this branch with the commits we have on
  main": main's 213 commits 9ea3473..b346e7f: Content Import (RB1/RB2 disc songs and game
  assets, Guitar Hero characters), character sections and physics, Head to Head's gauge, party
  mode, harmony fallback, open and tap notes, music visualizers (projectM), Deluxe's settings
  taken over, native renderer effects). Conflicts: band3_app.h (the port's app kept; main's
  pending content imports applied at OnInit and before game:\ mounts, deluxe_settings'
  config path), launcher_settings.cpp (main's: Emulated GPU's work under Advanced),
  http_server.cpp and live_content.cpp (main's import layers and imported song folders with the
  port's user root and mount header), song_audio_package.cpp (main's ReadPackageMogg, with the
  package's songs/songs.dta read through PackageFiles), autoplay.cpp and duplicate_parts.cpp
  (v0.11 headers and r1 from the context, main's SharingOn), the settings reference (main's,
  with the port's resolution_scale row; renderer's description now main's, since F8's A/B is
  back on the port).
  - game:\'s import layers: main gave v0.10's game:\ device read-only layers between the writes
    folder and the game data (managed <user data>\imports\<game>\game, then a legacy
    assets\imports beside band3.exe), the first that has a file winning, an imports folder kept
    inside the game data not shown. The port's overlay does the same: MountGameWrites mounts
    each layer read-only at \Device\Band3ImportN; game_overlay_paths' GameLayers (HiddenIn,
    FindReadOnly, PresenceInLayer, HiddenChildren) routes an open to the layer that has it,
    copies up from it, and lists a directory several have through MergedDirectory over any
    number of folders (the game data's hidden names left out). Tests: "an imports layer kept
    inside the game data is hidden there", "game:\ with content imports: the first layer that
    has a file wins", "... lists every layer's folder, each name once" (band3_tests) and
    MergedDirectoryListsEveryLayerLeavingOutTheHiddenNames (band3_sdk_tests), RED → GREEN.
  - The in-game dialogs on the port's ingame_ui.cpp: Head to Head's gauge, the visualizer's
    two binds (binds.cpp defines them from band3_binds.h); LAN Play's overshell request gone
    as on main.
  - v0.10 headers and names moved in main's new files (port_includes.py's map: rex/hook.h,
    logging, func.h, xmemory/kernel_state, cvar, filesystem, dbg.h, rex::be, path_to_utf8,
    to_path, GetExecutableFolder; head_to_head.cpp's kernel_memory → band3::sdk::Membase).
  Tests: band3_tests 2347/2348 (2 skipped): the one failure is main's own, settings_categories'
  "each category says in a line what it's for" (Content Import's line, fd69992, 131 > 110
  characters); band3_sdk_tests 50/50. In game (port 21093, console session): boot and
  merge_mix.b3t pass (20th Century Boy, record_audio peak 0.69); with a test assets\imports
  beside band3.exe the log has "game:\ also reads ...\assets\imports"; band3.toml unchanged.
  Found, not from this merge: with a microphone connected (the console session has one; the
  earlier runs were over Remote Desktop, with none) quit hangs: RB3's two ExternalMic sample
  threads (ExternalMicThreadEntry 82B677C0) sleep-poll for the game's ExternalMic::Terminate,
  which a RequestShutdown never runs, and v0.11's shutdown waits for them ("Guest thread ...
  still running after 2000 ms" forever, 0 CPU, NtDelayExecution). --usb_mics=false quits in
  0.5 s. Fixed 2026-12-28 (last section). Also seen, as on main's own logs: main's Deluxe settings hook logs "no Rock
  Band 3 Deluxe, nothing to take out" with Deluxe running.

## Milestone E result

Done 2026-11-18. band3 owns every pad again: its driver, alone in hid.drivers, lists a seat per
player over its own devices and the SDK's SDL driver; v0.10's player rules, left-out controllers
(v0.10 entries still match), Deck controls, Stage Kits off players and Swap to User work.
Hardware-untested: a real pad left out, a real Stage Kit, a Steam Deck.
- UPDATE (bbacdfe): the blocker below is fixed. v0.11's XamAlloc crashed on its title
  workspace (src/xam/xam_info.cpp AllocHeapBlock → CurrentTitle().workspace); band3 now
  overrides __imp__XamAlloc/XamFree (src/Hooks/xam_alloc.cpp) to serve workspace flags from the
  system heap, as v0.10 did. tests/game/boot.b3t (without screenshots: out/port/boot_noshot.b3t)
  passes on a fresh profile. Next: play a song on autoplay with out/port/song_noshot.b3t
  (pacing_song.b3t minus native_view/present_stats; the run was interrupted when the user
  paused the loop), then Task 6 (review). A band3 may still be running from that run: its
  pid is in out/port/b4_pid.txt (quit with `band3ctl.py --port 21093 quit`). Worth an
  upstream report: XamAlloc's workspace crash on RB3.
- (earlier) Task 4/5 BLOCKER: the harness's Start press now works (splash →
  first_time_calibration; the adapter sees buttons 0x0010), but ~30 s after Start the game
  thread crashes: AV read of 0x8 in rexxam.dll+0x6989A / +0x6B353, called from guest
  InitAsyncMessage 0x8283F040 ← ScheduleSystemRequest 0x8283F0C0 ← rex_sub_8283F340 ←
  XboxContentMgr::StartRefresh 0x82520FD0 ← ContentMgr::Handle (the game's content refresh,
  never reached in Milestone A). Same crash with profile_xam::Start skipped, so not band3's
  profile overrides. Crash dumps in out/build/win-amd64-release/logs/crash-*.{txt,dmp}.
  Next steps: (1) read v0.11's XAM system-request / content-enumerator code in the public
  rexglue-sdk source (tag v0.11.0, src/xam) for a null at +8; (2) or build against the SDK's
  RelWithDebInfo DLLs (rexxamrd.dll has a PDB) to symbolize the crash; (3) check whether
  band3's live_content mounts or the fresh test profile (--user_data_root) matter. Also: with
  the press Down/Green on first_time_calibration not moving before the crash, recheck after.
  A temporary "input DEBUG" log in legacy_adapter.cpp prints button changes (remove before
  the milestone's review).

## Milestone A ledger (copied from the plan workspace before it was removed)

- # SDD ledger — plan: docs/superpowers/plans/2026-11-17-rexglue-0-11-milestone-a.md
- Spec: out/rexglue_0_11_port.md (git-ignored, in this worktree)
- Pre-flight: Task 3 produces sdk_compat::RegisterSettings / cvar surface -> Task 7 consumes RegisterSettings in OnConfigure: consistent.
- Pre-flight: Task 2 creates a declarations-only src/sdk_compat/cvar.h -> Task 3 implements it: consistent (Task 3 replaces the header body, same API).
- Pre-flight: Task 6 Step 1 "until band3.exe links" needs Task 7's rewritten band3_app.h.
- Ruling: Task 6 compiles out and stubs, but its link check is done at the end of Task 7 — the exe can't link while band3_app.h is on the v0.10 API — cost if wrong: none, only the check moves.
- Setup: user asked to pull main into the worktree first; done after Task 1's commit so the merge sees a clean tree.
- Ruling: ledger lines are written by hand, not by task-done — the isolation guard refuses the scripts' cmd/loop forms over Git paths — cost if wrong: none, same line format.
- Ruling: the plan file stays untracked on the branch — main keeps docs/superpowers/plans/ untracked — cost if wrong: the plan isn't in git history (it's in the worktree).
- Task 1: complete (commits d43a072..8fe5c5b, tests: rexglue codegen → exit 0, "0 written, 334 unchanged"; out\port\configure.cmd → exit 0, "Build files have been written")
- Merge: main e60bed8 merged into the branch (3 commits, clean).
- Task 2: Ruling: added a second rename pass (mapped_* → Mapped*, FPSCR Disable/EnableFlushMode, crN.Compare, HostToGuestFunction → GuestToHostThunk) — same mechanical class as the plan's map, found by the Step 2 build — cost if wrong: none, compile-checked.
- Task 3: Ruling: RED was a compile failure (band3::sdk_compat undeclared), not an assertion failure — the API didn't exist; the 8 cases then passed on first full build — cost if wrong: a test that can't fail; each asserts a value only the implementation produces.
- Task 3: Ruling: REXCVAR_GET returns T by value (v0.10 returned T&) — rex::Setting stores atomically, no reference to hand out; no band3 code writes through REXCVAR_GET — cost if wrong: a compile error at such a site.
- Task 3: Ruling: old flat names in band3.toml/CLI resolve through registry aliases, which add one notice per use — cost if wrong: log noise only.
- Task 3: complete (commits 09f9d76..HEAD, tests: band3_sdk_tests → 8/8 cases, 40/40 assertions; ctest out/tests → band3_tests passed)
- Task 4: Ruling: the kernel API map lives in src/sdk_compat/kernel.h's header comment plus a "Kernel API map" section in the port notes, not a separate table — same content, next to the code — cost if wrong: none.
- Task 4: Ruling: GuestMemory::GetAddressSpace is private in v0.11; band3::sdk::AddressSpace() goes through the bound guest thread's ThreadState and is null elsewhere (heap_report guards it; scene_capture is renderer code for Milestone C) — cost if wrong: heap report loses its page tally off guest threads.
- Task 4: Ruling: v0.11 has no public socket objects; band3::sdk::NativeSocket returns ~0, so Liveless native-socket receives and the Rooms NAT punch are off; a content/online milestone (call it F) restores them — cost if wrong: online play degraded on this branch until F (not part of A's boot check).
- Task 4: Ruling: SdkExport stays single-DLL (rexkernel) instead of the plan's kernel/xam/apu search — every name band3 uses is exported by rexkernel.dll (checked against the binaries) — cost if wrong: a later name missing from rexkernel logs "has no" at startup.
- Task 4: Ruling: heap_report can't read the shim heap's stats (internal in v0.11); it logs heap_size_mb instead — cost if wrong: less detail in OOM reports.
- Task 4: Ruling: rex/dbg.h's SCOPE_profile_cpu_f → REX_PROFILE_SCOPE folded into Task 4 (not in any task's list) — cost if wrong: none.
- Task 4: complete (commits 54375d0..2d21e00, tests: out/port/compile_band3_objs.ps1 → 74 failed files, all fatal "file not found" for filesystem/ui/input/graphics/app headers (Tasks 5-7); no other errors)
- Task 5: Ruling: v0.11 mounts only its own providers, so band3's StfsReader-backed VFS device goes; live content mounts through the SDK's kSTFS provider (the slower path band3's reader replaced: 43 s → 13 s on big packs over a share, rare-case regression) and host-side package reads use the new PackageFiles over StfsReader — cost if wrong: slower live-content mounts until a band3 file-system decorator (content milestone F) restores the fast reader.
- Task 5: Ruling: game_writes.cpp (game:\ copy-on-write overlay device) and content_hooks.cpp (XAM content enumerators over SDK objects) can't be expressed in v0.11's public API without a file-system/XAM decorator; both move to milestone F and are compiled out in Task 6 — cost if wrong: in A, game:\ is the SDK's read-only game mount (Deluxe's writes fail) and band3's live content isn't offered to the game.
- Task 5: complete (commits 2d21e00..HEAD, tests: ctest out/tests → band3_tests passed incl. 4 new PackageFiles cases; compile_band3_objs → 57 failed files, all fatal ui/input/graphics/app headers + game_writes/content_hooks)
- Task 6: Ruling: stubs are mostly at the type level (src/sdk_compat/v010: compile-only stand-ins for removed v0.10 headers) rather than per-symbol .cpp stubs — the failures came from a few shared headers that Hooks and others include, so leaving .cpp files out couldn't fix them — cost if wrong: stand-in types could mask a real use; each is documented and removed by its milestone.
- Task 6: Ruling: added milestone F (content & online on v0.11) for game_writes, content_hooks and native sockets — not in the plan's B-E list — cost if wrong: none, bookkeeping.
- Task 6: Ruling: test_server.cpp (harness) is ported in Task 7, not stubbed — Task 8's boot check runs through the harness — cost if wrong: Task 8 can't run.
- Task 6: complete (commits 8ec841c..27a80c8, tests: compile_band3_objs → 2 failed files, both Task 7's (band3_app.h via main.cpp, Test/test_server.cpp); link check moved to Task 7 per pre-flight ruling)
- Task 7: Ruling: band3_app.h for A is a new, smaller TitleApp (launcher, dialogs, binds, achievement banners, frame cap, CRT output, native present omitted until B-D); old app in git history — cost if wrong: those features off on the branch until their milestone.
- Task 7: Ruling: renderer locked (SettingLayer::kLock) to emulated in OnConfigure — native GPU not built — cost if wrong: a user's renderer=native is ignored on this branch.
- Task 7: Ruling: harness keys/mouse/screenshots unavailable in A (no window object/presenter on v0.11); Task 8 Step 4 (play a song via harness presses) can't run in A — presses go through band3's input (Milestone B) — so Task 8 checks boot to menu, settings and log only; the song check moves to B — cost if wrong: gameplay under v0.11 unverified until B.
- Task 7: Ruling: midasm hooks read r1 from rex::ppc::GetBoundThread().ctx (lowered under the red zone); every use is scratch below r1, so the lower value is safe — cost if wrong: a hook writing guest scratch into live stack (checked: none reads caller frames).
- Task 7: Ruling: band3 links SDL3::SDL3-shared from the SDK package (SDK stopped propagating SDL) — cost if wrong: none.
- Task 7: complete (commits 27a80c8..HEAD, tests: ninja band3 → exit 0, band3.exe 52 MB linked, SDK DLLs staged; band3_sdk_tests 8/8; ctest out/tests passed)
- Task 8: Ruling: boot check stops at splash_screen ("press start") — passing it needs a Start press through band3's input (Milestone B); song play moved to B — cost if wrong: menu/gameplay under v0.11 unverified until B.
- Task 8: Ruling: by-name reads of SDK settings v0.11 renamed get a band3 rename table (5 entries seen in v0.11's notices), not a general resolver — the registry has no public alias lookup — cost if wrong: other renamed SDK names band3 reads return "" until audited (follow-up listed in port notes).
- Task 8: Ruling: tests/sdk links rexglue_link_host_allocator — the SDK allocates through its own operator new; freeing SDK-made vectors via the default delete corrupted the heap — cost if wrong: none (band3.exe already links it via rexglue_setup_target).
- Task 8: complete (commits ed06cc6..HEAD, tests: band3ctl boot → harness up in 1 s, intro → splash_screen, frames advancing, cvar checks (renderer emulated, test_port command_line, vsync found), quit clean; band3_sdk_tests 9/9 incl. RenamedSdkSetting RED→GREEN; ctest out/tests passed)
- Final review: fresh reviewer (opus), 7 Important + 3 Minor. Fix pass:
- Final: fixed #2 title-layer source blocks ini/Steam Deck — TitleLayerIsDefaultSource RED→GREEN, suite 13/13
- Final: fixed #5 constraints skipped for file/env/CLI — ConstraintsEnforcedAfterLoad RED→GREEN, suite 13/13
- Final: fixed #6 unknown-name writes parked as Ok — UnknownNameWriteFails RED→GREEN, suite 13/13
- Final: fixed #3 hook r1 from the bound (possibly band3's) context — ContextOfRegister (RED by compile) → GREEN; hooks use ContextOf(r13).r1
- Final: Ruling: #1 socket overrides forward to the SDK export when band3 has no native socket — verified by build only (hook needs a running game) — cost if wrong: online UDP still broken until a socket test in F; the Task 4 NativeSocket ruling is revised accordingly.
- Final: Ruling: #4 CallInUIThreadSynchronous uses IUISystem::RunSynchronous — verified by build only (needs a shutdown race) — cost if wrong: a harness command during shutdown could still hang.
- Final: Ruling: #7 readback restored via title-layer gpu.xenos.readback_resolve=fast and the window switch on the same setting — verified by build only — cost if wrong: Art Library noise on emulated until checked in game.
- Final: Ruling: (reviewer declined) old REX_<NAME> environment variables likely don't resolve in v0.11 (it reads REX_<SCOPE>_<NAME>) — not tested — cost if wrong: env overrides of band3 settings silently ignored; check in B.
- Final: minor (deferred): live-content mount paths lost their trailing separator; check prefix matching with 10+ packages in F.
- Final: minor (deferred): FindSdk misses aren't cached (registry enumerated per miss, per frame for some names), ambiguous names WARN every call, and user_data_root/game_data_root/cache_root aren't in the rename table (harness cvar and tools/test_config_file.py).
- Final: minor (deferred): GetFlagInfo rewrites the shared SDK FlagEntry while callers read it unlocked.
- Task 2: complete (commits <merge>..09f9d76, tests: out/port/compile_band3_objs.ps1 → 114 failed files, all fatal "file not found" for headers in the plan's expected subset; no other errors)

# Moved to rexglue v0.16.1 (2026-12-28)

The port now builds against v0.16.1 (the file and branch keep the 0.11 name). v0.11.0's SDK
folder is kept in `out/sdk-0.11.0`. What changed in band3:

- `sdk_compat/cvar.cpp`: `SettingLife` is `SettingMode` (kNormal, kRequiresRestart, kInitOnly,
  kLockedInGame; the last two read as v0.10's kInitOnly).
- The input and GPU modules derive from `rex::Module` (`REX_MODULE_NAME`, `REX_SERVES`).
- `game_overlay.cpp`: `IObjectTable::AddFile` takes `unbuffered`; false for a merged folder listing.
- `Band3GpuDriver::SetSurface` can be called again (v0.16): the same window is a no-op, another one
  an error, which the SDK logs before going on.
- `band3_app.h`'s `Band3Code()`: v0.15's `TitleRuntime::Load` refuses a `default.xex` whose section
  digest isn't the recompiled one's. band3's code is made from Deluxe's (cabb017f…) and also runs
  TU5's (86277230…), so the module's image is given an all-zero digest, which skips the check.
- `tools/sdk/patches`: the lazy-stfs patch regenerated for v0.16.1 (it applied unchanged, offsets
  only); `build_patched_sdk.py` clones each tag into its own `out/sdk-src-<tag>`. Building the SDK
  on Windows needs clang 22 or newer; building band3 against the release doesn't.
- CI and the nightly fetch v0.16.1; neither has been run with it.

Settings: v0.16 keeps a list of retired names, and a config file or `SetText` that uses one succeeds
and drops the value. `game_data_root`, `user_data_root` and `cache_root` are on it, so an existing
band3.toml (and the launcher's folder choice) would have lost its folders without a word.
`RegisterSettings` now makes every `kSdkRenames` pair an alias, and `SetAt` reports a retired name as
a failure (`OldFolderNamesInConfigFile`, `RetiredNameWriteFails`). Of the names v0.11 resolved, only
`xenos.allow_invalid_fetch_constants` and `xenos.vulkan_cube_map_edge_filtering_off` (emulated GPU)
are gone.

Pads: since v0.13 they read neutral while the window has no focus. band3 sets
`hid.background_input` on as its default, as v0.11 behaved; without it the harness's presses don't
reach the game either.

Checked on Windows (2026-12-28, port 21093):

- band3_tests 2347/2348 (the one failure is main's own, settings_categories' Content Import line);
  band3_sdk_tests 52/52; the patched module's container, filesystem and content tests 166 passed,
  1 skipped.
- Deluxe and vanilla TU5: first boot, then 20th Century Boy on autoplay (native renderer), picture
  right, quit in about 2 s, saves written, band3.toml unchanged.
- Emulated renderer: first boot to the main menu, picture right.

- Song packages through the patched module, from a network share: 50 customs and RBN packages (133
  songs, as on main; a custom played) and 37 DLC packs (3,533 songs; a DLC song played). The song
  list came up in the script's usual time with either.

Fixed: with a microphone connected, quit hung ("Guest thread ... still running after 2000 ms", entry
82B677C0). The SDK ends guest threads by request, which only its own waits and calls into the game
notice, and usb_mic.cpp's loop for a slot without a microphone only slept with
std::this_thread::sleep_for. It sleeps with KernelThread::SleepFor now, which ends the thread. With a
microphone connected, band3 closes in 1.1 s from the intro and 1.7-3.4 s from a song.

A hook that waits in a loop on a game thread needs KernelThread::SleepFor (or CheckStop) for the same
reason. net_calls.cpp's FinishWaitingReceive still uses sleep_for; whether the game ever waits there at
quit isn't known.

Not checked: singing into a microphone, online play, real controllers and
instruments, VR, Linux, CI and the nightly.

## Main merged in on v0.16.1 (2026-12-28)

The user's "merge main into the port branch": main's 104 commits a1498b53..e7e2d554. 20 files
conflicted; the port's SDK names and structure were kept with main's changes in them.

Ported by hand, as the port has its own version of the code:

- Launcher window setting and Alt+Enter: v0.16.1 has no window object, and applies `ui.fullscreen`
  itself. `src/window_mode.{h,cpp}` switches the SDK's SDL window; while the launcher is up, band3_app.h
  watches `fullscreen` and `launcher_window` and applies the mode after the SDK's own change. The
  watches come off as the launcher closes and at shutdown (below). A windowed launcher over a
  fullscreen game opens fullscreen for a moment first, as the SDK opens the window before OnInit.
  Alt+Enter is in close_guard's SDL event filter: a listener can't keep a key from ImGui.
- Mouse pointer setting: `mouse_cursor_dialog.{h,cpp}` hides the pointer through SDL.
- A gamepad as guitar: `v011/seat_players.cpp` has main's `NoteReportedSubtype` and `GuitarPadOf`.
- Paint watchdog: `native_view.cpp` tells it whether paints are expected (native only, not minimized).
- main's `rexglue-sdk-present-device-lost.patch` (Linux) isn't needed: v0.16.1's Vulkan presenter
  reports a device lost at submission.
- The unit tests' stand-ins for the SDK's cvar, filesystem and logging headers moved to the port's paths.

Found while testing: quitting after the launcher had been shown, with `--fullscreen` on the command
line, aborted ("GetUI is valid ... until Shutdown"). The SDK clears its settings' values after the UI
system is gone, which called the launcher's watches. A change callback that reaches into the UI has to be
unregistered in OnShutdown.

band3.toml gains `deluxe_settings_taken = true` with Deluxe: main's 93c6174e finds Deluxe where the
port used to log "no Rock Band 3 Deluxe, nothing to take out".

Checked on Windows (port 21093, a microphone connected): band3_tests 2534/2534 (2 skipped),
band3_sdk_tests 52/52. Deluxe, vanilla TU5, a custom from a package (50 packages) and the emulated
renderer each booted a fresh profile, played a song with the picture right, and quit in 1.7-2.3 s. Alt+Enter
both ways, the windowed launcher over a fullscreen game, Play into fullscreen, quitting from the
launcher, the pointer setting's hide, and the paint watchdog quiet while minimized.

Not checked: the pointer setting's idle hide, a gamepad as guitar, Clone Hero import, main's other new
features one by one, and what the section above lists (singing, online, real instruments, VR, Linux,
CI, the nightly).

## Every feature that can be tested on one PC (2026-12-28)

The user's "test the new features, singing, online etc as much as we can automated on this pc". Found and
fixed:

- Player 1's virtual instrument kept its old type: the SDK's keyboard and idle pad always answer for user
  0, so RB3 never saw the disconnect it reads a new type on (the ruling under "Final" accepted this).
  `band3::input::ReadsDisconnected` now answers as v0.10 did while that seat waits for its instrument
  (SeatTable::AwaitsInstrument, input_lock.cpp). Real controllers share the slot with the keyboard on
  main too, so they're as they were.
- Relative folders in band3.toml were taken from the folder band3 started in, not band3's own
  (docs/settings.md): GetCrashOptions in band3_app.h resolves them after the SDK's layers apply.
- The compile check's stand-in header had no GetRecompiledModule, so CI would have failed.
- On main as well: a first Clone Hero import could fail with "Could not move unpacked runtime into place".
  Windows refused the rename for a moment ("Access is denied", moved 0.2 s later), as something had a new
  file open. MoveIntoPlace tries again for 10 s, and the message now has the real reason.

Passed on fresh profiles, with no new errors in the logs:

- Singing: a 220 Hz test tone through the USB microphone path scores, the monitor, harmony falling back to
  vocals, the karaoke page.
- Play: two and four players, duplicate parts, Head to Head (Duel, Tug of War), drums and the other
  instruments' screens, MIDI keys and MIDI guitar (test devices), a pretend Xbox 360 pad as a guitar
  (remapped frets, auto-strum, unplug and replug), score history, overdrive in both renderers.
- Online: a LAN pair and a Rooms pair with the same band score on both sides, the host leaving, joining
  from the offline screen, reconnecting, joining through Discord (a stand-in), port mapping; a login to
  GoCentral and to the Rooms server (no scores sent).
- Songs and looks: Clone Hero songs converted, found by keyboard search and played; music videos,
  visualizers, FSR, per-pixel lighting, 4:3, black background, CRT layouts for one and two players (a fake
  MiSTer).
- Menus and the rest: character lists and editor, Art Library, mouse in menus, the pointer's idle hide,
  party mode, profiles, the quit button, Home Assistant and Stage Kit (stand-ins).

band3_tests 2536/2536 (2 skipped), tools/compile_check passes locally.

Not checked: a real voice and real instruments, two PCs, a VR headset, a real CRT, Linux, CI and the
nightly themselves. MilkDrop ran without preset files.

Speed against main (e7e2d554's code, SDK v0.10) at 2560x1440 off screen, 120 fps, three alternating runs
of 45 s each, over Remote Desktop: both hold 120 fps. The native renderer takes 1.51 ms a frame on the
port and 1.40 on main, slower in all three pairs; GPU time a pass is within 0.02 ms. Hitches (3-77 on the
port, 6-34 on main) and game-thread time (2.49-3.20 ms, 2.29-2.94) vary too much between runs to tell.
Pacing on a real display wasn't measured.

## The nightly and Linux on v0.16.1 (2026-12-28)

- Compilers: Clang 22 on Windows, Clang 20 with lld and GCC 13's libstdc++ on Linux, which is what the
  SDK's packages are built with; its CMake config refuses others. nightly.yml, ci.yml and
  docs/building.md have them.
- Each platform builds the patched `rexfilesystem` module (tools/sdk/build_patched_sdk.py --platform) and
  puts it over the released SDK's, cached by the patch.
- The old SDK's Linux workarounds are gone: src/{heap,memory,renderdoc,timer_queue,wait_multiple}_posix.cpp
  and the two patches in tools/linux. v0.16.1 fixes timers, waits, /proc/self/maps and RenderDoc itself.
  Lost with them: the faster heap search, about 40 ms per 28 s on a Deck, and its `fast_heap_search`
  settings.
- ARM: band3_register.cpp is compiled at -O0 with the older instruction selector; at -O3 it took minutes.
- tests/launcher_settings_test.cpp was missing `<algorithm>`, which failed the Linux unit tests in CI (on
  main too).
- Only main's nightly publishes. `tools/publish_nightly.py --dispatch <commit> --ref <branch>` builds
  another branch's.

- `std::quick_exit` never finished once the SDK's systems were running on Windows (it runs every DLL's
  clean-up). `--settings_reference` hung on it; undoing a cut-off update and quitting on a missing data
  file, which called it too, would have as well. All three use band3::ExitNow (src/exit_now.h), and the
  reference is written before a window, the GPU or a pad is opened.
- tools/package.py takes the SDK's own LICENSE (licenses/rexglue.txt), and docs/settings-reference.md is
  the port's.
- tools/compile_check leaves out Dear ImGui's DX12 backend on Linux, as band3's build does.

The ARM build compiles and links on Windows against the sysroot. It hasn't been run.

The native renderer's picture and PipeWire playback were missing on Linux then; both follow below.

## Main merged in through 8d3939db (2026-12-28)

No conflicts. The two new hooks (song_mix.cpp, trainer_gems.cpp) take the port's headers, and
docs/settings-reference.md is regenerated. CI and the trial nightly passed before this, at 9b3ceac3.
In the game: the song mix part by part (tests/game/song_mix.b3t) and a song with native_sharper_crowd
on. The trainers' note order (trainer_gems.cpp) compiles but wasn't tried in a trainer.

## Linux: the native picture and PipeWire (2026-12-28)

**The picture.** Band3's graphics driver presents through a small interface now
(src/Render/v011/present.h), with two implementations:

- Windows: Direct3D 12, as before (present_d3d12.cpp).
- Linux: SDL_gpu on Vulkan (present_sdl.cpp). The native renderer draws on the same SDL device
  (GpuRenderer::ShareDevice), so its picture reaches the window without a copy through memory, and the
  overlays are drawn by Dear ImGui's own SDL_gpu backend (src/ThirdParty/imgui_backends, changes marked
  "band3 (rexglue port)").

`renderer` native therefore works off Windows (CanPresentNativeOnly). The default stays as on main:
emulated, with the Steam Deck's preset choosing native.

SDL 3.4.14's Vulkan backend says yes when it claims a window without a size and doesn't keep it, so the
claim is checked and made again, on the UI thread, once the window has one. Its wait for the window's next
image has no timeout. Quitting waits 3 s for a present stuck there, then ends band3 (ExitNow) rather than
hang in the SDK's shutdown.

For tests, in the environment:

| Variable | What it does |
|---|---|
| `BAND3_PRESENT=sdl` | Windows presents through SDL_gpu too |
| `BAND3_PRESENT=offscreen` | every present is drawn, and the window left alone |
| `BAND3_PRESENT_DUMP=<folder>` | one present in 300 is saved there as a PNG, overlays included |
| `SDL_GPU_DRIVER=vulkan` | SDL's Vulkan backend; the SDK's Windows SDL3.dll is built without it, so this needs one built with SDL_VULKAN on |

**PipeWire.** `pipewire_audio` works again: band3 has an audio driver for the SDK, `pipewire`
(src/Audio/pw_audio_driver.cpp), and picks it (`apu.driver`) once the settings are final. The SDK's audio
system is pulled now, so PipeWire's realtime callback takes the SDK's mix straight into its buffer. The
ring and the thread that released a game frame for each one played are gone. If the output fails, the SDK
keeps the game's audio clock running and tries to open it again each second. If PipeWire itself goes away,
band3 says so and stays silent until it starts again.

The SDK opens its audio before the launcher shows, so Play restarts band3 when the audio output's settings
changed there (audio::OutputChanged), as it does for the renderer. ConfigureUsbMicAudioBuffers, SDL's short
buffers for a monitored mic on Linux, had lost its caller in the port and is called again.

Checked on Windows: boot, a song, resize, minimize and restore, quit, and the launcher, through SDL_gpu on
Direct3D 12 and on Vulkan. The Vulkan runs were off-screen, as the remote session was disconnected
(vkcube never got its third image there either).

The first start on a computer compiles the native renderer's 3,096 pipelines (the driver's cache has them
after). It did so on the UI thread, one after another, with the window frozen for over a minute on this
PC's Vulkan driver and 105 s on the nightly's software Vulkan; main still does. The port makes them on
threads of their own (src/Render/pipeline_cache.h), those a frame can't be drawn without first. On this PC,
Vulkan, nothing cached (a copy of the exe with its shaders' SPIR-V generator word changed): all made in
16 s, the window's longest silence 0.9 s (0.5 of it the 20-odd full-screen pipelines the device starts
with), a second's wait for the game's first frame and none after it through the menus and a song. Cached:
0.3 s instead of 2.8 on Vulkan, 0.1 instead of 0.3 on Direct3D 12.

The nightly starts the Linux zip it built as far as the launcher (its `smoke` job, tools/linux_smoke.sh),
under Xvfb with Mesa's software Vulkan and a PipeWire of its own: the window drawn on Vulkan, the audio
driver linked to an output, and a clean quit.

That quit failed once (2026-12-29: glibc's "corrupted size vs. prev_size", then a hang, as the crash
handler waits for the allocator the abort holds). band3 never ended its PipeWire streams, so PipeWire's
realtime thread went on calling the output's callback while exit destroyed the program's statics, and the
callback looked `audio_mute` up by name, through the settings layer's maps (since the move to v0.11's
settings; main reads a variable). The lookup also wrote the SDK's "audio_mute is now apu.mute" line at
every buffer, some 190 a second. The callback reads a flag a watch keeps now, and main ends the streams
after the app's Shutdown (pw_audio.h's `Stop`). It's a rare race: 26 plain quits of that build were
clean, and glibc's checks (MALLOC_CHECK_, MALLOC_PERTURB_, with libc_malloc_debug.so.0 preloaded) caught
it in 2 of 8.

## The patched rexfilesystem is gone (2026-12-29)

v0.14 mounts a file tree a program supplies (`IFileSystemProvider`), so band3 serves song packages
itself again, as it did before the port: `src/Content/stfs_provider.cpp` over `stfs_reader.cpp`. The
lazy-stfs patch, `tools/sdk/build_patched_sdk.py` and the nightly's steps for them are removed (in git
before this), and band3 runs on the released SDK as it is. An SVOD package still goes to the SDK's reader.
A package the SDK opens from its own content folder does too, and mounts slowly there if it's big.

The mount keeps `MountFlags::kSTFS`, which the game's asynchronous reads depend on. A file with damaged
blocks fails its own reads (`band3_sdk_tests`, stfs_provider_test.cpp).

Checked on Windows with the released module: 37 DLC packs (87 GB) on a network share opened in 9.10 s,
9.08 with the patched one (both with warm caches; 10.02 and 9.73 on each one's first run), and a song
from a 3.7 GB pack played; 50 customs and RBN packages listed and one played. The ARM Linux compile
check passes for the changed files. Not checked: an SVOD package, Linux at run time, the nightly.

## Linux on a real Steam Deck: the phase lock and the Deck's renderer (2026-12-29)

Nightly 6ef0948f ran a song on a Steam Deck through SDL_gpu's present: zero-copy, the world drawn ahead, the
window's picture done on the GPU 9 ms after the game's Present (26 ms on SDK v0.10.1). Two faults, both fixed:

- **native_phase_lock ran away.** It steers the cap by the time from a frame's publishing to its paint. This
  present paints as each frame is published, so that was always about 0 against a target of half a refresh,
  and the cap moved 4.1 ms earlier every 30 frames for ever: 60.5 fps on a 60 Hz display. The lock now goes by
  the display's refreshes, which the kernel tells (src/Render/vblank_clock.cpp: DRM's vblank times), less a
  quarter of a refresh for the window's draw and the desktop taking the picture. Without a display it can tell,
  it doesn't steer. present_stats can't see any of this: its repeats are always 0 on this present.
- **A Steam Deck ran the emulated GPU** unless band3.toml set `renderer`: the Deck's defaults were applied in
  OnInit, after gpu.driver was read. They're applied in GetCrashOptions now, where the audio driver is picked.

Three runs each, 1080p in a headless gamescope, 20 s of a song. When each picture was finished on the GPU, set
against the monitor's own refreshes, a picture having to be done 2 or 4 ms before one to make it:

| | 6ef0948f | fixed |
|---|---|---|
| Game rate | 60.6 fps | 60.1 fps |
| Repeats in 10 s, 2 ms before | 39 (33-44) | 0.3 (0-1) |
| Repeats in 10 s, 4 ms before | 33 (25-38) | 1.5 (1-2) |
| The picture's age at its refresh, p50 / p95 | 19.6 / 27.0 ms | 20.0 / 22.8 ms |

Not tested: how it looks on the monitor itself, Game Mode, two displays, other GPUs, and Windows, whose present
waits for the display and still steers by its paints.
