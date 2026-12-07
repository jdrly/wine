# My lines in upstream files

Every line of mine in a file that athei's Wine has is a possible conflict when I rebase onto a
newer engine, so a rebase starts here, and so does `MOVING.md`. A change that adds or removes a
line of mine in an upstream file changes its row in this file.

My own files (`dlls/ntdll/unix/heat*`, `dlls/winemac.drv/gcmouse_scale.h`, `surface_frame.h`,
`nativefs*.h`, `dlls/mmdevapi/sessionnotify.h`) aren't listed. Issue numbers are in jdrly/gw2-on-mac. To list the hunks:

```zsh
git diff 501796b0ed1 HEAD -U0 -- dlls server include | grep -E '^(diff --git|@@)'
```

## Hooks

Calls into my files and the state they need. The Switch column names the switch each serves,
without its `WINE_HEAT_` or `WINE_MACDRV_` prefix.

| File | Function | What the hook does | Switch | Issue |
|---|---|---|---|---|
| `dlls/ntdll/Makefile.in` | `SOURCES` | Builds the six `heat*.c` | all `WINE_HEAT_*` | #40 |
| `dlls/ntdll/unix/unix_private.h` | after `mutex_unlock` | Includes `heat.h` in every unix file | all `WINE_HEAT_*` | #40 |
| `dlls/ntdll/unix/unix_private.h` | `server_async` | The pool forgets an event the server sets when the I/O ends | `EVPOOL` | #42 |
| `dlls/ntdll/unix/loader.c` | `start_main_thread` | Calls `heat_init()` right after `load_compatdb()` | all `WINE_HEAT_*` | #40 |
| `dlls/ntdll/unix/file.c` | `NtSetInformationObject` | The pool forgets a handle that may become inheritable | `EVPOOL` | #42 |
| `dlls/ntdll/unix/registry.c` | `NtNotifyChangeMultipleKeys` | The pool forgets the event the server sets on a change | `EVPOOL` | #42 |
| `dlls/ntdll/unix/socket.c` | `sock_ioctl` | The pool forgets the event the server sets on a socket event | `EVPOOL` | #42 |
| `dlls/ntdll/unix/server.c` | `server_call_unlocked` | Records each request, its reply and its time | `COUNT` | #60 |
| `dlls/ntdll/unix/server.c` | `NtDuplicateObject` | Counts a close of the source in this process and clears its event mark, and the pool answers for a parked handle | `COUNT`, `EVPOOL` | #40, #42 |
| `dlls/ntdll/unix/server.c` | `NtClose` | Counts the close and clears the handle's event mark, and the pool parks an event instead of closing it | `EVPOOL`, `COUNT` | #40, #42 |
| `dlls/ntdll/unix/server.c` | `server_init_process_done` | Reapplies the game thread's Mach precedence if `init_process_done` changed it | `GAME_PRIO` | #453, #468 |
| `dlls/ntdll/unix/sync.c` | `heat_inproc_sync_idle` (new) | Says whether no thread of this process holds the handle's in-process sync | `EVPOOL` | #42 |
| `dlls/ntdll/unix/sync.c` | `NtCreateEvent` | Takes a parked event, offers a new one to the pool, counts creations | `EVPOOL`, `COUNT` | #40, #42 |
| `dlls/ntdll/unix/sync.c` | `NtPulseEvent` | The pool forgets an event that may keep an untaken pulse | `EVPOOL` | #42 |
| `dlls/ntdll/unix/sync.c` | `NtYieldExecution` | Times the yield, the `swtch()` call of WineHQ's `53ba24d` (ADR 0022) | `COUNT` | #40, #342 |
| `dlls/ntdll/unix/sync.c` | `NtQueryPerformanceCounter` | Counts calls | `COUNT` | #40 |
| `dlls/ntdll/unix/sync.c` | `NtAlertThreadByThreadId` | Counts alerts, times the wake call, and passes on whether the call returned `ENOENT`. Outside FEX, `heat.c` also records the call's site | `COUNT` | #99, #365 |
| `dlls/ntdll/unix/sync.c` | `NtWaitForAlertByThreadId` | Counts each call on entry, spins before the first sleep, outside the emulator, and times the sleeps. `heat.c` leaves FEX's own waits out of the entry count, the guest sleeps and their sites | `SPIN=lock`, `COUNT` | #45, #99, #365 |
| `dlls/ntdll/unix/msync.c` | `msync_wait_single` | Times the sleep, and counts the sleepers on a semaphore | `COUNT`, `WAKE=skip` | #40, #99 |
| `dlls/ntdll/unix/msync.c` | `msync_wait_multiple` | Times the sleep, and counts the contention bailout's unregister, which athei's msync makes since Mach9 0.4.0 | `COUNT` | #44, #99 |
| `dlls/ntdll/unix/msync.c` | `signal_all` | Takes a semaphore release's count for `one` and `skip`, and times each wake call. `skip` decides by msync's reference count and this process's sleepers | `WAKE`, `COUNT` | #40, #99, #249 |
| `dlls/ntdll/unix/msync.c` | `msync_release_semaphore_obj`, `msync_set_event_obj`, `msync_release_mutex_obj` | Pass `signal_all` its count (0 for an event or a mutex), and count releases and sets | `WAKE`, `COUNT` | #40, #99 |
| `dlls/ntdll/unix/msync.c` | `msync_pulse_event_obj` | Keeps a pulse that a spinner may take | `SPIN=event` | #45 |
| `dlls/ntdll/unix/msync.c` | `heat_spin_objs` (new) | The spin on events and on a semaphore | `SPIN=event`, `SPIN=sem` | #45 |
| `dlls/ntdll/unix/msync.c` | `msync_wait_objs` | Counts waits and wakeups, spins once before the first sleep, and with `one` a wait-all woken on a semaphore passes the wake on. Its three fixes are in the second table | `COUNT`, `SPIN`, `WAKE=one` | #40, #45, #99 |
| `dlls/ntdll/unix/signal_arm64.c` | `save_context`, `restore_context`, `NtSetContextThread`, `save_syscall_entry_frame`, `usr2_handler` | Uses `heat_cpsr_user_mask()` and `heat_cpsr_host_mask()` so NZCV bit 27 stays in saved ARM64 flags when on | `APFLG` | #463 |
| `dlls/ntdll/unix/thread.c` | includes | Includes `heatprof.h` | `PROF` | #43 |
| `dlls/ntdll/unix/thread.c` | `context_to_server` | Uses `heat_cpsr_user_mask()` on ARM64 `pstate` | `APFLG` | #463 |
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
| `dlls/winemac.drv/cocoa_gcmouse.m` | `gcmouse_post_movement`, `gcmouse_moved` | Scales the counts through `gcmouse_scale.h` and carries the fractions | `MOUSE_SCALE` | #59 |
| `dlls/winemac.drv/surface.c` | `struct macdrv_window_surface`, `macdrv_surface_flush`, `macdrv_surface_destroy` | Hands Cocoa a copy of the frame, skips an equal one, and counts flushes on the `macsurface` channel | `SURFACE` | #57 |
| `dlls/mmdevapi/audiosessionmanager.c` | includes, `struct session_mgr`, `ASM_Release`, `ASM_RegisterSessionNotification`, `ASM_UnregisterSessionNotification`, `AudioSessionManager_Create` | Keeps the manager's session notifications through `sessionnotify.h`, a fix without a switch (the second table) | none | #387 |

## Fixes without a switch

Changes to athei's or Wine's behaviour that are always on. I checked the "Upstream has it" column
against athei's `arm64-patched` at `501796b0ed1`, the commit of Mach9 0.4.0, on 2026-11-17, when I
moved to it. A rebase starts by checking every row again. Since 0.4.0 athei's commit has four fixes
I carried, and they left this table: the unregister on msync's contention bailout (#44, #104), both
fixes of #159 and the break-in of #174.

| File, function | What | Issue | Commit | Upstream has it |
|---|---|---|---|---|
| `dlls/ntdll/unix/msync.c`, `msync_wait_objs` | The wait-all's rollback releases only the mutexes this pass took | #44 | `f6097722b99` | no |
| `dlls/ntdll/unix/msync.c`, `msync_wait_objs` | A relative timeout's deadline is computed before the first spin or sleep, not at the wait's start | #101 | `41ca59151dc` | no |
| `dlls/ntdll/unix/msync.c`, `msync_wait_objs` | A wait-all that puts an object back wakes its waiters, all of them in every `WINE_HEAT_WAKE` mode since #249 | #219, #249 | `30c65fd5a6d` | athei: no |
| `dlls/ntdll/unix/loader.c`, `load_unixlib_by_name`; `dlls/ntdll/unix/virtual.c`, `get_unixlib_funcs`, `NtQueryVirtualMemory` | `load_unixlib_by_name` blocks the server's signals across its heap allocations, path lookup and `dlopen` calls (`heatdl.h`), and `get_unixlib_funcs` and `NtQueryVirtualMemory` block them across `dlsym` and `dlclose`, so no thread is suspended inside malloc's or dyld's lock (ADR 0020) | #304, #367 | at merge | athei: no. WineHQ: no, master on 2026-11-19 |
| `dlls/ntdll/unix/virtual.c`, `load_builtin_unixlib`, `release_builtin_module`, `unmap_view_of_section` | `load_builtin_unixlib` drops `virtual_mutex` for `dlopen` and the fresh-load `dlsym`, keeps a handle another thread stored meanwhile, and runs `dlclose` and `free` with signals blocked. `release_builtin_module` detaches the record under `virtual_mutex` and `free_builtin_module` runs `dlclose` and `free` after `unmap_view_of_section` drops `virtual_mutex`, with signals blocked (ADR 0020) | #304, #367 | at merge | athei: no. WineHQ: no, master on 2026-11-19 |
| `dlls/winemac.drv/window.c`, `macdrv_window_did_unminimize` | A restored window becomes the foreground window before it is activated | #160 | `8384433b856` | WineHQ `ede017e2b24`. athei: no |
| `dlls/winemac.drv/cocoa_app.m`, `+[WineApplicationController initialize]` | `NSEnableTextInputContextBasedAutoFill` is registered as `NO`, so AppKit starts no AutoFill helper per process (ADR 0021) | #342 | at merge | athei `5466044bde5`, after 0.4.0's commit |
| `dlls/ntdll/unix/virtual.c`, `virtual_handle_fault` | Rosetta's workaround, a read fault in a readable page taken as a write fault, only on x86_64 (ADR 0021) | #342 | at merge | WineHQ `dedead43f26`, after `wine-11.22`. athei: no |
| `dlls/ntdll/unix/sync.c`, `NtYieldExecution` | On macOS `swtch()`, and `STATUS_NO_YIELD_PERFORMED` when it returns false (ADR 0021) | #342 | at merge | WineHQ `53ba24da06b`, after `wine-11.22`. athei: no |
| `dlls/ntdll/unix/sync.c`, `NtDelayExecution` | A sleep that isn't alertable: a zero timeout is only the yield, a relative one a `nanosleep`, again with the rest after `EINTR` (ADR 0021) | #342 | at merge | WineHQ `48d67d33670`, after `wine-11.22`. athei: no |
| `dlls/mmdevapi/audiosessionmanager.c`, `ASM_RegisterSessionNotification`, `ASM_UnregisterSessionNotification`, `ASM_Release`, `AudioSessionManager_Create` | A session notification registers and unregisters with `S_OK` instead of `E_NOTIMPL`: the manager keeps a reference until the unregister or its own release (`sessionnotify.h`, the hook above). An unknown pointer gets `E_INVALIDARG`. No session event is sent. In `mmdevapi.dll`, a PE file of its own (ADR 0025). Its test is `test_session_notification` in `dlls/mmdevapi/tests/render.c`, which the fork doesn't build, and `tests/gw2/sessions.c` | #387 | at merge | athei: no. WineHQ: no, master `ecca8e75524` on 2026-11-26 |
| `dlls/winemac.drv/mouse.c`, `macdrv_GetCursorPos` | Keeps the server's cursor position while the cursor sits on the whole point a warp to it lands on in retina mode, so `SetCursorPos(99, 99)` doesn't read back as `(98, 98)` (ADR 0021) | #488 | at merge | athei `aff368e8a63` (Mach9 0.6.0) / `429b83995c9` (`arm64-patched`) |
| `dlls/winemac.drv/cocoa_app.m`, `updateFullscreenWindows`, `setMode:forDisplay:`, `areDisplaysCaptured`, `releaseCapturedDisplays`, `applicationDidResignActive:` | Changes the display mode without capturing the displays so Command-Tab still switches apps, and restores the user's modes on deactivation (ADR 0021) | #488 | at merge | athei `db6c3d10ac3` (Mach9 0.6.0) / `b603f223093` (`arm64-patched`) |
