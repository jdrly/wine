# My lines in upstream files

Every line of mine in a file that athei's Wine has is a possible conflict when I rebase onto a
newer engine, so a rebase starts here, and so does `MOVING.md`. A change that adds or removes a
line of mine in an upstream file changes its row in this file.

My own files (`dlls/ntdll/unix/heat*`, `dlls/winemac.drv/gcmouse_scale.h`, `surface_frame.h`,
`nativefs*.h`, `app_icon*.h`, `app_identity.h`, `overlay_window.h`, `physical_keyboard.h`, `steam_overlay.[ch]`, `swtor_mouse*.h`, `dlls/mmdevapi/sessionnotify.h`, `dlls/d3dx9_36/swtor_d3dx9.h`, `dlls/gw2steamclient/`) aren't listed. Issue numbers are in jdrly/gw2-on-mac. To list the hunks:

```zsh
git diff 5f1357d9069 HEAD -U0 -- dlls server include configure configure.ac | grep -E '^(diff --git|@@)'
```

## Hooks

Calls into my files and the state they need. The Switch column names the switch each serves,
without its `WINE_HEAT_`, `WINE_MACDRV_` or `WINE_MAC_` prefix.

| File | Function | What the hook does | Switch | Issue |
|---|---|---|---|---|
| `dlls/ntdll/Makefile.in` | `SOURCES` | Builds the six `heat*.c` | all `WINE_HEAT_*` | #40 |
| `dlls/ntdll/unix/unix_private.h` | after `mutex_unlock` | Includes `heat.h` in every unix file | all `WINE_HEAT_*` | #40 |
| `dlls/ntdll/unix/unix_private.h` | `server_async` | The pool forgets an event the server sets when the I/O ends | `EVPOOL` | #42 |
| `dlls/ntdll/unix/loader.c` | `start_main_thread` | Calls `heat_init()` right after `load_compatdb()` | all `WINE_HEAT_*` except `NO_AVX` | #40 |
| `dlls/ntdll/unix/system.c` | `init_shared_data_cpuinfo` | I check `heat_hide_avx()` before setting XSAVE, AVX, AVX2 and XState for x86 on Arm | `NO_AVX` | #509 |
| `dlls/ntdll/unix/file.c` | `NtSetInformationObject` | The pool forgets a handle that may become inheritable | `EVPOOL` | #42 |
| `dlls/ntdll/unix/registry.c` | `NtNotifyChangeMultipleKeys` | The pool forgets the event the server sets on a change | `EVPOOL` | #42 |
| `dlls/ntdll/unix/socket.c` | `sock_ioctl` | The pool forgets the event the server sets on a socket event | `EVPOOL` | #42 |
| `dlls/ntdll/unix/server.c` | `server_call_unlocked` | Snapshots the request before the reply overlays it, inside the ended-main-thread guard | `COUNT` | #60 |
| `dlls/ntdll/unix/server.c` | `NtDuplicateObject` | Counts a close of the source in this process and clears its event mark, and the pool answers for a parked handle | `COUNT`, `EVPOOL` | #40, #42 |
| `dlls/ntdll/unix/server.c` | `NtClose` | Counts the close and clears the handle's event mark, and the pool parks an event instead of closing it | `EVPOOL`, `COUNT` | #40, #42 |
| `dlls/ntdll/unix/server.c` | `server_init_process_done` | Reapplies the game thread's Mach precedence if `init_process_done` changed it | `GAME_PRIO` | #453, #468 |
| `dlls/ntdll/unix/sync.c` | `heat_inproc_sync_idle` (new) | Says whether no thread of this process holds the handle's in-process sync | `EVPOOL` | #42 |
| `dlls/ntdll/unix/sync.c` | `NtCreateEvent` | Takes a parked event, offers a new one to the pool, counts creations | `EVPOOL`, `COUNT` | #40, #42 |
| `dlls/ntdll/unix/sync.c` | `NtPulseEvent` | The pool forgets an event that may keep an untaken pulse | `EVPOOL` | #42 |
| `dlls/ntdll/unix/sync.c` | `NtYieldExecution` | Times the yield, the `swtch()` call of WineHQ's `53ba24d` (ADR 0022) | `COUNT` | #40, #342 |
| `dlls/ntdll/unix/sync.c` | `NtQueryPerformanceCounter` | Counts calls | `COUNT` | #40 |
| `dlls/ntdll/unix/sync.c` | `NtAlertThreadByThreadId` | Counts alerts, times the wake call, and passes on the wake error so I can separate empty calls from other failures. Outside FEX, `heat.c` also records the call's site. With `ALERT_PARK` I wake only on the first source added to PARKING | `COUNT`, `ALERT_PARK` | #99, #365, #484, #517 |
| `dlls/ntdll/unix/sync.c` | `NtWaitForAlertByThreadId` | Counts each call on entry, spins before the first sleep, outside the emulator, and times the sleeps. `heat.c` leaves FEX's own waits out of the entry count, the guest sleeps and their sites. I include `heatalert.h` for the optional wait on PARKING after the spin | `SPIN=lock`, `COUNT`, `ALERT_PARK` | #45, #99, #365, #517 |
| `dlls/ntdll/unix/msync.c` | `msync_wait_single` | Times the sleep, and counts the sleepers on a semaphore | `COUNT`, `WAKE=skip` | #40, #99 |
| `dlls/ntdll/unix/msync.c` | `msync_wait_multiple` | Times the sleep, and counts the contention bailout's unregister, which athei's msync makes since Mach9 0.4.0 | `COUNT` | #44, #99 |
| `dlls/ntdll/unix/msync.c` | `signal_all` | Takes a semaphore release's count for `one` and `skip`, and times each wake call. Under `COUNT=detail` I sample remaining credits before each semaphore wake. `skip` decides by msync's reference count and this process's sleepers. With `eventcount` I first wake the private sleepers of a semaphore, after a put-back too | `WAKE`, `COUNT` | #40, #99, #249, #484, #532 |
| `dlls/ntdll/unix/msync.c` | `msync_release_semaphore_obj`, `msync_set_event_obj`, `msync_pulse_event_obj`, `msync_release_mutex_obj`, `wake_for_release`, the put-back in `wait_objs` | Pass `signal_all` its count (0 for all but a semaphore's release), and count releases and sets. The count and the wakes, the private one of `eventcount` too, stay between athei's `defer_signals()` and `allow_signals()`, so a thread killed or suspended there still makes its wake. With `SEM_ONE_SPIN` I try wait-free direct atomic handoff for `count == 1` before touching `sem->count` or calling `__ulock_wake`. Under `COUNT=detail` I record credits, prior count, multiple waiters and references | `WAKE`, `COUNT`, `SEM_ONE_SPIN` | #40, #99, #484, #519, #532 |
| `dlls/ntdll/unix/msync.c` | after `struct semaphore`, `msync_abort_thread` | I include `heatsem.h` and `heatevc.h`, and drop claims held by a killed thread | `SEM_ONE_SPIN`, `WAKE=eventcount` | #519, #532 |
| `dlls/ntdll/unix/msync.c` | `heat_spin_objs` (new) | I spin on events and on a semaphore with precomputed tick budgets under `SPIN_ISB`. On events I ask athei's `must_wait_for_event()`, which counts the spinner as a waiter, so a pulse leaves a release for it | `SPIN=event`, `SPIN=sem`, `SPIN_ISB` | #45, #527, #532 |
| `dlls/ntdll/unix/msync.c` | `wait_objs` | Counts waits and wakeups, spins once before the first sleep, and with `one` a wait-all woken on a semaphore passes the wake on. With `SEM_ONE_SPIN`, I record each take of a semaphore for the warm test, a direct handoff returns `WAIT_0` immediately, and a spin that saw the count rise tries the count again before it sleeps. With `eventcount` a single, non-alertable wait with a timeout on a local semaphore sleeps in `heat_evc_wait()`. Its lazy deadline is in the second table | `COUNT`, `SPIN`, `WAKE=one`, `WAKE=eventcount`, `SEM_ONE_SPIN` | #40, #45, #99, #519, #532, #550 |
| `dlls/ntdll/unix/signal_arm64.c` | `save_context`, `restore_context`, `NtSetContextThread`, `save_syscall_entry_frame`, `usr2_handler` | Uses `heat_cpsr_user_mask()` and `heat_restore_pstate()` so NZCV bits 26 and 27 stay in saved ARM64 flags when on | `APFLG` | #463 |
| `dlls/ntdll/unix/thread.c`, `dlls/ntdll/unix/sync.c` | `create_server_thread`, `heat_alert_reset` (new) | I clear any old alert word before I start a thread with a reused ID | `ALERT_PARK` | #517 |
| `dlls/ntdll/unix/thread.c` | includes | Includes `heatprof.h` | `PROF` | #43 |
| `dlls/ntdll/unix/thread.c` | `context_to_server` | Uses `heat_cpsr_user_mask()` together with `cpsr_x64_only_mask` for ARM64 server contexts | `APFLG` | #463 |
| `dlls/ntdll/unix/thread.c` | `pthread_exit_wrapper`, `spawn_thread` | Keeps the sampler's and game-thread watcher's lists of threads, and drops `game_prio` on target exit | `PROF`, `GAME_PRIO`, `COUNT` | #43, #468, #483 |
| `dlls/ntdll/unix/thread.c` | `abort_thread` | Releases the game-priority mutex if a thread is killed mid-server call | `GAME_PRIO` | #453 |
| `dlls/ntdll/unix/thread.c` | `set_native_thread_name` | Gives the counters the thread's name | `COUNT` | #99 |
| `dlls/ntdll/unix/thread.c` | `NtSetInformationThread` | Records the base priority a thread sets for itself, for the spin's scope and `ABOVE_NORMAL` exclusion, and keeps the game thread's Mach precedence across priority and boost changes | `SPIN`, `GAME_PRIO` | #45, #453, #468 |
| `dlls/winemac.drv/macdrv_main.c` | includes, globals, `setup_options` | Reads every `WINE_MACDRV_*` | all `WINE_MACDRV_*` | #57, #59 |
| `dlls/winemac.drv/macdrv_main.c` | includes, the `nativefs` channel, globals, `setup_options`, `macdrv_init` | Reads the registry option `NativeFullscreen`, takes `warn+nativefs` for the Cocoa side and says "on" there (ADR 0026) | `NativeFullscreen`, a registry value | #422 |
| `dlls/winemac.drv/cocoa_window.m` | includes: `nativefs_window.h` after the `WineContentView` interface, `nativefs_methods.h` inside `@implementation WineWindow` | Native fullscreen's decision, the window's fields for it and its methods | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_window.m` | `createWindowWithFeatures:`, `setWindowFeatures:`, `setFrameFromWine:` | Record Wine's style and frame requests. While AppKit holds the window in its Space they apply neither, and the way out does | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_window.m` | `setWindowFeatures:`, `setMacDrvState:`, `orderBelow:orAbove:activate:`, `doOrderOut`, `setFrameFromWine:`, `setMacDrvParentWindow:` | Ask the decision again at their end | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_window.m` | `adjustFullScreenBehavior:`, `minimumLevelForActive:`, `window:willUseFullScreenPresentationOptions:` | FullScreenPrimary for a window that qualifies, the normal level in the Space, and the Space hides the Dock and menu bar | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_window.m` | `sendResizeStartQuery`, `window:willUseFullScreenContentSize:`, `windowDidEndLiveResize:`, `windowWillResize:toSize:`, `windowWillStartLiveResize:`, `windowWillUseStandardFrame:defaultFrame:`, `windowDidResize:skipSizeMove:` | No query to the window's thread and no frame to Wine while the driver's transition runs or the window is in its Space | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_window.m` | `doOrderOut`, `windowWillEnterFullScreen:`, `windowDidEnterFullScreen:`, `windowWillExitFullScreen:`, `windowDidExitFullScreen:`, `windowDidFailToEnterFullScreen:`, `windowDidFailToExitFullScreen:` | Start and end the driver's transitions, and take over the player's own | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_window.m` | `validateMenuItem:`, `toggleFullScreen:` | The Window menu's full screen item and its shortcut work for the game's maximized fullscreen window, which the driver's own check refuses for a maximized window | `NativeFullscreen` | #435 |
| `dlls/winemac.drv/cocoa_window.m` | `checkTransparency`, `macdrv_set_window_alpha` | Ask the decision again when the window became see-through or stopped being so | `NativeFullscreen` | #435 |
| `dlls/winemac.drv/cocoa_app.m` | includes, `activeSpaceDidChange`, `cgDisplay:wasReconfiguredWithFlags:`, `applicationDidBecomeActive:`, `applicationDidResignActive:` | Every window asks the decision again, and after a display change waits a second first | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_app.m`, `cocoa_app.h` | `windowDidChangeNativeFullscreen:` (new) | After a transition: the next mouse move absolute, the cursor clip, the levels and the cursor location assistance bit set again | `NativeFullscreen` | #422 |
| `dlls/winemac.drv/cocoa_gcmouse.m` | `configure_mouse` | Scales the counts through `gcmouse_scale.h` and carries the fractions per mouse | `MOUSE_SCALE` | #59 |
| `dlls/winemac.drv/macdrv_main.c` | globals, `setup_options` | Reads the registry option `MonitorBelowHousing` for the prefix, and `WINE_MACDRV_FAKE_HOUSING` for the tests (ADR 0029) | `MonitorBelowHousing`, a registry value | #548 |
| `dlls/winemac.drv/cocoa_display.m` | includes, `macdrv_get_monitors` | Includes `nativefs_display.h` and takes the strip beside a camera housing off the monitor and its work area | `MonitorBelowHousing`, a registry value | #548 |
| `dlls/winemac.drv/display.c` | includes, `mode_housing_strip` (new), `find_best_display_mode`, `macdrv_ChangeDisplaySettings`, `display_get_modes`, `display_get_current_mode`, `apply_latent_mode_to_monitor` | The modes lose the monitor's strip, the current one starts below it, and a mode is found by its shorter height | `MonitorBelowHousing`, a registry value | #548 |
| `dlls/winemac.drv/display.c` | `write_display_settings`, `create_original_display_mode_descriptor` | Keep the original mode's strip as `HousingStrip` in the volatile key of that mode | `MonitorBelowHousing`, a registry value | #548 |
| `dlls/winemac.drv/cocoa_window.m` | includes, `screen_covered_by_rect` | The part of a screen below the housing counts as the whole screen | `NativeFullscreen` and `MonitorBelowHousing` | #548 |
| `dlls/winemac.drv/cocoa_app.m` | `macdrv_clip_cursor` | A clip to the whole monitor below the housing is no clip | `MonitorBelowHousing`, a registry value | #548 |
| `dlls/winemac.drv/window.c` | includes, `macdrv_window_frame_changed` | Passes on a rect the program set while Wine delivered the Space's frame, for which Wine sends Cocoa none | `NativeFullscreen` | #548 |
| `dlls/winemac.drv/window.c` | `app_icon.h` after the debug channel, `set_app_icon` | Reads the exe's icon only when `WINE_MAC_APP_ICON` hasn't settled the process's (ADR 0030) | `APP_ICON` | #559 |
| `dlls/winemac.drv/cocoa_app.m` | `app_icon_file.h` after `macdrv_set_application_icon` | Sets the application icon from a file, and says whether it had an image | `APP_ICON` | #559 |
| `dlls/winemac.drv/cocoa_app.m` | `app_identity.h` after the debug channel, `transformProcessToForeground:` | Gives LaunchServices the name, the bundle and its identifier before the activation policy becomes regular, and puts the name into the Hide and Quit items (ADR 0031) | `APP_NAME`, `APP_BUNDLE`, `APP_BUNDLE_ID` | #564 |
| `dlls/winemac.drv/window.c` | includes, `set_cocoa_window_properties`, `macdrv_SetLayeredWindowAttributes` | Tell the Cocoa window whether it is click-through and an overlay (`overlay_window.h`, ADR 0033) | none | #592 |
| `dlls/winemac.drv/cocoa_window.m` | `overlay_window.h` after `WineWindow`'s class extension, `updateLayer`, `updateHasMetalViewExcluding:`, `updateForGLSubviews`, `WineMetalView`'s `isOpaque`, `needsTransparency` | The overlay's Metal view and window are clear, and the window surface isn't shown below them | none | #592 |
| `dlls/winemac.drv/cocoa_window.m` | `orderBelow:orAbove:activate:`, `makeFocused:` | A click-through window neither activates its process nor gives it a Dock tile | none | #592 |
| `dlls/winemac.drv/cocoa_window.m`, `cocoa_window.h`, `cocoa_app.m` | `minimumLevelForActive:`, a category for `WineWindow` after its interface, `adjustWindowLevels:` | A topmost click-through window floats while a Wine process is the frontmost application, and otherwise goes behind all windows at the normal level (`overlay_window.h`, ADR 0033) | none | #610 |
| `dlls/winemac.drv/macdrv_main.c` | globals, `setup_options` | Reads the registry option `PhysicalKeyboard`, and `WINE_MACDRV_TEST_KEYBOARD_LAYOUT` for the tests (ADR 0034) | `PhysicalKeyboard`, a registry value, and `TEST_KEYBOARD_LAYOUT` | none |
| `dlls/winemac.drv/keyboard.c` | `physical_keyboard.h` after `dead_key_names`, `macdrv_compute_keyboard_layout`, `macdrv_GetKeyNameText`, `macdrv_MapVirtualKeyEx` | A key gets the virtual-key code, the name and the `MAPVK_VK_TO_CHAR` label of its position on a US keyboard | `PhysicalKeyboard`, a registry value | none |
| `dlls/winemac.drv/cocoa_app.m` | `physical_keyboard.h` after the debug channel, `macdrv_get_input_source_info` | Takes the tests' keyboard layout in place of the current one | `TEST_KEYBOARD_LAYOUT` | none |
| `dlls/winemac.drv/macdrv_main.c` | includes, globals, `setup_options` | Reads the registry option `RawMouseWhenCursorHidden` (ADR 0035) | `RawMouseWhenCursorHidden`, a registry value | none |
| `dlls/winemac.drv/cocoa_app.m` | `swtor_mouse.h` after the debug channel, `swtor_mouse_methods.h` inside `@implementation WineApplicationController`, before `setCursorPosition:` | Relative mode's state and methods | `RawMouseWhenCursorHidden`, a registry value | none |
| `dlls/winemac.drv/cocoa_app.m` | `hideCursor`, `unhideCursor`, `handleMouseMove:`, `startClippingCursor:`, `windowWillOrderOut:`, `setupObservations` | Begin and end relative mode, and in it take the mouse moves | `RawMouseWhenCursorHidden`, a registry value | none |
| `dlls/winemac.drv/cocoa_app.m` | `setCursorPosition:` | Stores the position in relative mode, and otherwise notes how far the warp moved the cursor | `RawMouseWhenCursorHidden`, a registry value | none |
| `dlls/winemac.drv/cocoa_app.m` | `macdrv_get_cursor_position`, `macdrv_set_cursor_position` | Ask Quartz on the calling thread, and don't wait for the main thread in relative mode | `RawMouseWhenCursorHidden`, a registry value | none |
| `dlls/winemac.drv/mouse.c` | includes, `macdrv_send_mouse_input`, `macdrv_GetCursorPos` | In relative mode a click or scroll has no position of its own, and the wineserver's position stays | `RawMouseWhenCursorHidden`, a registry value | none |
| `dlls/winemac.drv/Makefile.in` | `SOURCES` | Builds `steam_overlay.c` | `STEAM_OVERLAY` | #636 |
| `dlls/winemac.drv/cocoa_main.m` | includes, `run_cocoa_app`, `macdrv_start_cocoa_app` | Checks Steam before the main thread's turn, loads its overlay before `sharedApplication` and announces it right after. The wait for the main thread is 30 s in place of 5 when there is an overlay to load (`steam_overlay.h`, ADR 0038) | `STEAM_OVERLAY` | #636 |
| `dlls/winemac.drv/surface.c` | `struct macdrv_window_surface`, `macdrv_surface_flush`, `macdrv_surface_destroy` | Keeps the IOSurface front buffer for an equal frame, and counts flushes on the `macsurface` channel | `SURFACE` | #57 |
| `dlls/mmdevapi/audiosessionmanager.c` | includes, `struct session_mgr`, `ASM_Release`, `ASM_RegisterSessionNotification`, `ASM_UnregisterSessionNotification`, `AudioSessionManager_Create` | Keeps the manager's session notifications through `sessionnotify.h`, a fix without a switch (the second table) | none | #387 |
| `dlls/d3dx9_36/effect.c` | `struct d3dx_effect`, `param_set_data` (mine), `d3dx_effect_OnLostDevice`, `d3dx_effect_OnResetDevice`, `d3dx9_effect_init_from_binary` | Keep the scene's size per effect, ask for the backbuffer again after a reset, and give `renderTargetSize`, `screenSize` and `shadowDitherCinematicMutiplier` the values of d9mt's scaled scene (`swtor_d3dx9.h`, ADR 0036) | `D9MT_SCENE_SCALE`, d9mt's variable | none |
| `dlls/d3dx9_36/effect.c` | includes, `set_matrix`, `set_value`, `param_set_data` (mine, after `param_get_data_and_dirtify`), `d3dx_effect_SetValue`, `d3dx_effect_SetBool`, `d3dx_effect_SetFloatArray`, `d3dx_effect_SetVector`, `d3dx_effect_SetVectorArray`, `d3dx_effect_SetMatrix` | Copy and compare values through `swtor_d3dx9.h`, without a switch (the second table) | none | none |
| `dlls/d3dx9_36/preshader.c` | includes, `regstore_set_values`, `d3dx_param_eval_set_shader_constants` | Copy constants through `swtor_d3dx9.h`, and return before the walk over a constant table without a newer input, without a switch (the second table) | none | none |
| `configure.ac`, `configure` | the list of makefiles, and in `configure` the `enable_` names | One line in the first and two in the second for `dlls/gw2steamclient`, in alphabetical order. After a rebase that changes `configure`, write its two again by hand or with athei's autoconf (ADR 0037) | none | #627 |

## Fixes without a switch

Changes to athei's or Wine's behaviour that are always on. I checked the "Upstream has it" column
against athei/wine `5f1357d9069`, the commit of Mach9 0.9.0, on 2026-12-27.
I dropped my two fixes to the wait-all's rollback, #44's and #219's: his `4e275ab78e5` has both.
I dropped the AutoFill, Rosetta, yield, sleep, cursor warp, display mode and window restore
backports. I use the engine's builtin unixlib lifetime handling (`a5c9836`) and keep my signal
mask only for by-name loads and unloads. The initializer runs with the caller's mask.

| File, function | What | Issue | Commit | Upstream has it |
|---|---|---|---|---|
| `dlls/ntdll/unix/msync.c`, `wait_objs` | A relative timeout's deadline is computed before the first spin or sleep, not at the wait's start | #101 | `41ca59151dc` | no |
| `dlls/ntdll/unix/loader.c`, `load_unixlib_by_name` and `dlls/ntdll/unix/virtual.c`, `NtQueryVirtualMemory` | Block server signals across allocation, path lookup, `dlopen`, symbol lookup, failure cleanup and unload for by-name loads (ADR 0020) | #304, #367 | at merge | no |
| `dlls/ntdll/unix/server.c`, `init_wineserver_port`, `server_init_process_done`, `wine_server_send_mach_port`, `server_call_unlocked`, and `thread.c`, `abort_thread` | I lock the prefix's Mach queue from the first send through the reply for startup and D3DKMT. I close the lock fd on thread abort too (`heatmach.h`, ADR 0006) | #513 | at merge | athei: in the wineserver, `079aa879962` and `ccb929c4f7a` (athei/mach9#342). I keep my lock until a run of 300 rounds of 16 processes passes without it |
| `dlls/mmdevapi/audiosessionmanager.c`, `ASM_RegisterSessionNotification`, `ASM_UnregisterSessionNotification`, `ASM_Release`, `AudioSessionManager_Create` | A session notification registers and unregisters with `S_OK` instead of `E_NOTIMPL`: the manager keeps a reference until the unregister or its own release (`sessionnotify.h`, the hook above). An unknown pointer gets `E_INVALIDARG`. No session event is sent. In `mmdevapi.dll`, a PE file of its own (ADR 0025). Its test is `test_session_notification` in `dlls/mmdevapi/tests/render.c`, which the fork doesn't build, and `tests/gw2/sessions.c` | #387 | at merge | athei: no. WineHQ: no, master `ecca8e75524` on 2026-11-26 |
| `dlls/d3dx9_36/effect.c` and `preshader.c`, the hooks above | An effect parameter set to the bytes it holds, up to 256, stays clean, so the next commit uploads nothing for it, as Wine has it for `SetFloat` and `SetInt`. A commit without a newer input skips the constant table, and values of the usual sizes are copied inline. No fix but a cheaper path for SWTOR on Mac, the only app that installs this `d3dx9_43.dll`, a PE file of its own (ADR 0036). Its test is `tests/gw2/d3dx9_effect.c` | none | at merge | athei: no |
| `dlls/winemac.drv/window.c` and `cocoa_window.m`, the #592 hooks above | A top-level window with both `WS_EX_LAYERED` and `WS_EX_TRANSPARENT` lets the mouse through and gives its process no Dock tile. With `SetLayeredWindowAttributes`' attributes and a Metal view it also shows what is below its clear parts (`overlay_window.h`, ADR 0033) | #592 | at merge | athei: no |
| `dlls/winemac.drv/cocoa_window.m` and `cocoa_app.m`, the #610 hooks above | A topmost window with both of those styles floats only while a Wine process is the frontmost application, whatever `WindowsFloatWhenInactive` says (`overlay_window.h`, ADR 0033) | #610 | at merge | athei: no |
