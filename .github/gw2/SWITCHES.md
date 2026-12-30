# My switches

A switch is an environment variable that turns one change of mine on. Unset, each file behaves
as athei's does. I read `WINE_HEAT_NO_AVX` once at prefix boot, before compatdb. It applies to
every process sharing that page (ADR 0027). I read the other `WINE_HEAT_*` switches once in `heat_init()` at process start,
right after compatdb, so that a compatdb rule's `env=` can set them. I read the Mac driver's once in
`setup_options()` when the driver loads, except the `WINE_MAC_*` ones. I read `WINE_MAC_APP_ICON` once in
`set_app_icon()`, when the process first asks for the desktop window, `WINE_MAC_STEAM_OVERLAY` in
`steam_overlay_check()`, right before the driver starts Cocoa, and the other three in
`transformProcessToForeground:`, when it gets its Dock tile. A value a switch doesn't know counts as unset, and
the Mac driver logs it. The lists
(`WINE_HEAT_WAKE`, `WINE_HEAT_SPIN`, `WINE_HEAT_PROF_THREADS`) skip an entry they don't know and
keep the rest. The per-process `WINE_HEAT_*`
switches act only in the process `WINE_HEAT_EXE` names. The line `switches: …` of a build's
`VERSION` names the variables each file reads (`.github/gw2/switches.zsh`), and my app greys a
switch its file doesn't have. Issue numbers are in jdrly/gw2-on-mac.

Lint holds this table to the sources: a `getenv` of a `WINE_HEAT_*`, `WINE_MACDRV_*` or
`WINE_MAC_*` name without a row fails it, and so does a row whose name nothing reads.

Six options of mine are registry values and no variables. The first is `NativeFullscreen` under
`HKCU\Software\Wine\AppDefaults\<exe>\Mac Driver` or `HKCU\Software\Wine\Mac Driver`, `y`, `t` or
`1` for on, off unless set. The Mac driver reads it once in `setup_options()`, and with it on moves
the game's borderless window that covers a screen into a fullscreen Space of its own
(`nativefs.h`, #422). My app writes it for `Gw2-64.exe`, as SWTOR on Mac's writes it for
`swtor.exe`. Lint and the `switches:` line know variables only, so neither names it (ADR 0026).

The second is `MonitorBelowHousing` under `HKCU\Software\Wine\Mac Driver`, with the same values, off
unless set and read at the same place. It holds for the whole prefix, so I don't read it from an
`AppDefaults` key. With it on, the monitor of a display with a camera housing starts below the
housing, where a fullscreen Space starts, and its modes are that much shorter (`nativefs_display.h`,
#548, ADR 0029). A display without a housing stays as it is.

The third is `PhysicalKeyboard`, with the same keys and values as `NativeFullscreen`, off unless set
and read at the same place. With it on, a key has the virtual-key code and the name of its position
on a US keyboard, and still types what the current layout has there (`physical_keyboard.h`, ADR
0034). SWTOR on Mac writes it for `swtor.exe`. GW2 on Mac doesn't write it.

The fourth is `RawMouseWhenCursorHidden`, with the same keys and values as `NativeFullscreen`, off
unless set and read at the same place. With it on, a program that hides the cursor over its window gets
the mouse's own movement while the Mac's cursor stands still, `SetCursorPos` doesn't wait for the main
thread then, and `GetCursorPos` never does. One move goes out for each `SetCursorPos`, or after 50 ms
without one, from the thread that reads the window's messages (`swtor_mouse.h`, ADR 0035). `warn+rawmouse` logs one line a look. `WINE_MACDRV_MOUSE_SCALE` is a
factor on that movement too. SWTOR on Mac writes it for `swtor.exe`. GW2 on Mac doesn't write it.

The fifth and the sixth are `CursorScale` and `CursorScaleFilter`, under the same keys as
`NativeFullscreen` and read at the same place. `CursorScale` is a decimal number, kept between 1 and 4, by
which the cursors a program draws itself get larger, and 1 unless set. `CursorScaleFilter` is `nearest`,
`smooth` or `xbr`, and `xbr` unless set (`cursor_scale.h`, ADR 0044). SWTOR on Mac writes them for
`swtor.exe`. GW2 on Mac doesn't write them.

`WINE_MACDRV_VIEW`, `WINE_MACDRV_CLIP`, `WINE_MACDRV_CALL`, `WINE_MACDRV_DRAIN` (#62),
`WINE_WIN32U_SETCURSOR` and `WINE_WIN32U_PEEK_YIELD` (#61) are gone since 2026-11-27, with my
`win32u.so` (#374, `docs/gw2/adr/0024`).

| Variable | Read in, then used in | Values | When unset | What it does | Issue |
|---|---|---|---|---|---|
| `WINE_HEAT_EXE` | `heat.c` | an exe's file name, any case | `Gw2-64.exe` | The process the other heat switches target, except `NO_AVX` | #40 |
| `WINE_HEAT_NO_AVX` | `heat.c`, `system.c` | `1` | off, Wine 12 advertises AVX | I omit XSAVE, AVX, AVX2 and x86 XState from the shared page. I set this in the Unix environment before starting the prefix | #509 |
| `WINE_HEAT_LOG` | `heat.c` | a directory | `/tmp` | Where the counters', the requests' and the sampler's files go | #40 |
| `WINE_HEAT_COUNT` | `heat.c`, `heatreq.c` | `1`, `1,prio`, `detail`, `1,detail`, `1,prio,detail` | off | Per-thread counters and validated two-address lock/wake call sites in `heat-<pid>.log`, every 5 s and at exit, plus the server requests of the game thread and two more in `heat-requests-<pid>.log`; also starts the game-thread watcher (without changing priorities) so `game_lock_site`/`game_wake_site` track the active game thread. I log the same TID and epoch with its requests. Plain `1` records a thread's first 64 call sites of each kind then samples 1 in 31, and skips per-release/per-wake producer breakdown, gap recording and `SEQ_CST` `would_skip_zero` reads (keeping all standard summary counters and worker alert outcomes); `detail` (or `1,detail`) records every call site plus semaphore credits, gaps and wake outcomes by producer. With `FEX_PROFILESTATS=1` those get FEX's counters too. `prio` also reads each thread's Mach `THREAD_PRECEDENCE_POLICY` importance (`prio <n>`) on each dump | #40, #60, #99, #111, #453, #483, #484, #532 |
| `WINE_HEAT_DUMP_MS` | `heat.c` | 100 to 60000 | 5000 | The counters' dump period in milliseconds. Only the tests set it | #222 |
| `WINE_HEAT_WAKE` | `heat.c`, `heatwake.c`, `heatevc.h`, `msync.c` | a list of `one`, `skip`, `eventcount` | off: msync wakes every waiter on every release | `one`: a semaphore release of count n makes at most n wake-one calls and stops at the first that finds no waiter. `skip`: no wake call for a semaphore that only this process has looked up (msync's reference count at most 2) and that no thread of this process sleeps on. `eventcount`: turns `skip` on too, and a single, non-alertable wait with a finite timeout on such a semaphore sleeps on a word private to this process. The first release after it went to sleep claims the one wake call, so the releases until it runs make none (`evc_wake`). If another process's first use of the semaphore comes during such a sleep, its release can go unseen for up to 100 ms (ADR 0042) | #40, #249 |
| `WINE_HEAT_EVPOOL` | `heat.c`, `heatpool.c` | `1`, `1,mask` | off | `NtClose` parks an event only this process can hold, and `NtCreateEvent` takes one parked for at least 2 ms, so GW2's event churn makes no server call. `1,mask` blocks signals around the pool's mutex instead of using the per-thread flag | #42 |
| `WINE_HEAT_ALERT_PARK` | `heat.c`, `sync.c`, `heatalert.h`, `thread.c` | `1` | off | I keep early alerts in the game's thread alert word, arm PARKING with a single fast-path CAS from 0 and call the kernel only for the first alert after the waiter sets PARKING | #517, #532 |
| `WINE_HEAT_SPIN` | `heat.c`, `heatspin.c`, `msync.c`, `sync.c` | `lock=<us>,wlock=<us>,event=<us>,sem=<us>`, each 1 to 1000 and optional, with optional scope `:all`, `:game`, `:game+halfworkers` or `:not=<priority>` on `lock`, `event`, `sem` | off | Spins up to that long before a lock sleep, a sleep on events only, or a single wait's sleep on a semaphore. `wlock=<us>` gives `ABOVE_NORMAL` worker threads a secondary lock spin budget when `lock` leaves them out (or is unset). `:game+halfworkers` is `:game` except that every other `ABOVE_NORMAL` thread spins, numbered at its first wait of any kind with that scope (ADR 0023) | #45, #368, #532 |
| `WINE_HEAT_SEM_ONE_SPIN` | `heat.c`, `heatspin.c`, `heatsem.h`, `msync.c` | 1 to 100 µs, decimal digits only | off | I replace `SPIN=sem` with one spinning waiter per local semaphore bucket (128-byte aligned) on single, infinite, non-alertable waits and hand single credits (`count == 1`) directly from producer to waiter without touching `sem->count` or calling `__ulock_wake`. `count > 1` takes the normal path, and the spin ends when it sees the count rise (`sem1_posted`). A thread spins only on a warm slot: its last two takes at most 250 µs apart, and back within 100 µs. A miss rests the bucket for 1 ms, a hit doesn't | #519, #532, #550 |
| `WINE_HEAT_SPIN_ISB` | `heat.c`, `heatspin.h`, `heatspin.c`, `heatsem.h`, `msync.c` | `1` | off (unset or `0`) | On arm64 I precompute tick budgets in `heat_init()`, pause with `isb` and read `cntvct_el0` once on spin entry (no `heat_now()` on entry or exit; elapsed ticks convert to ns only when counting). Both conversions use the rate in `cntfrq_el0`, never Mach's timebase, which is another clock's (24 MHz against 1 GHz on M5 Max). I enable no spins with this switch alone | #527, #532, #550 |
| `WINE_HEAT_SPIN_PAUSE` | `heat.c`, `heatspin.c` | 0 to 1000000 | 32 | After 4 misses in a row, that many waits of the kind go to sleep without a spin | #45 |
| `WINE_HEAT_PROF` | `heat.c`, `heatprof.c` | `1` | off | Samples the game thread by x86 address under FEX, into `heat-prof-<pid>.bin` and `.txt` | #43 |
| `WINE_HEAT_PROF_GAME` | `heat.c`, `heatprof.c` | a thread's name as the program sets it, case included, up to 63 bytes | the game thread is the busiest unnamed one started in the exe | For the sampler and `WINE_HEAT_COUNT`, the game thread is the one that gave itself exactly this name, `GameThread` for SWTOR. With none I sample no game thread. `worker` in `WINE_HEAT_PROF_THREADS` is then the busiest unnamed thread wherever it started, SWTOR's render thread for instance, and the counters' call sites include the program's own DLLs, with a `site_module` line each. It doesn't change whom `WINE_HEAT_GAME_PRIO` raises | none |
| `WINE_HEAT_PROF_HITCH` | `heat.c`, `heatprof.c`, `heathitch.h` | `1` | off, and `heat_prof_frame()` returns at once | Turns the sampler on by itself, at 500 samples a second whatever `WINE_HEAT_PROF_HZ` says, and keeps each thread's last 2,048 samples in memory instead of writing the `.bin`. The thread whose graphics bridge calls `heat_prof_frame()`, which `ntdll.so` exports, is the render thread. A frame of 50 ms or more writes the samples from 500 ms before it to 250 ms after it to `heat-hitch-<pid>-<n>.bin`, and one still open after 500 ms writes them at once, 200 files at most. The windows are listed in `heat-prof-<pid>.txt` | none |
| `WINE_HEAT_PROF_HZ` | `heatprof.c` | 10 to 10000 | 1000 | The sampler's mean rate per second | #43 |
| `WINE_HEAT_PROF_RAW` | `heatprof.c`, `heatraw.h`, `heatfex.h` | `1` | off | Only with `WINE_HEAT_PROF=1` and `WINE_HEAT_LOG` set, otherwise it counts as unset. The sampler's signal handler then copies six registers and reads nothing of FEX's or the game's, and I write them to `heat-raw-<pid>.bin`, 32 MiB at most, in place of `heat-prof-<pid>.bin` and `.txt`. Each sample has the cursor of my FEX's block map from before and after it, when there is a `fex-blockmap-<pid>.bin` in `FEX_BLOCKMAP_DIR` or `WINE_HEAT_LOG`, so a tool can find the x86 addresses later. It takes any FEX, and `WINE_HEAT_PROF_HITCH` does nothing beside it | none |
| `WINE_HEAT_PROF_THREADS` | `heatprof.c` | a list of `render`, `worker` | the game thread only | Also samples bgfx's render thread (`render`), or the next busiest unnamed thread the exe started after the game thread (`worker`) | #43 |
| `WINE_HEAT_PROF_FEX` | `heatprof.c`, `heatfex.h` | `<GUID>:<age>:<SizeOfImage>`: the CodeView GUID's 16 bytes as 32 hex digits in file order (not a GUID string without its hyphens), the age in decimal, the size in hex with `0x` or decimal, as my FEX's `VERSION` line `libarm64ecfex.dll: build id …` gives them | only the engine's FEX, pinned in `heatprof.h` | Names a FEX of mine the sampler may read | #111 |
| `WINE_HEAT_GAME_PRIO` | `heat.c`, `thread.c`, `server.c` | `1` | off | Finds the active game thread (the busiest unnamed non-`ABOVE_NORMAL` thread started in the exe, or the initial thread in a single-thread program), raises its Mach precedence to importance 9 (Wine's HIGHEST, above ABOVE_NORMAL's 5) and keeps it at least there across in-process priority and boost changes, restoring the old target on handoff and leaving workers at 5 | #453, #468 |
| `WINE_HEAT_APFLG` | `heat.c`, `signal_arm64.c`, `thread.c` | `1` | off, Wine 12's `0xf0200000` | Adds Apple hardware PF and AF (NZCV bits 26 and 27, `0x0c000000`) on ARM64 signal save and restore, syscall frames and server contexts. The x64-only bits (`0x0000c020`) stay in contexts only | #463, #503 |
| `WINE_MACDRV_SURFACE` | `macdrv_main.c`, `surface.c` | `copy`, `copy,skip` | off | `copy` uses Mach9's own double-buffered IOSurface copy. `copy,skip` also skips handing over an identical frame when the shape is unchanged | #57, #503 |
| `WINE_MACDRV_MOUSE_SCALE` | `macdrv_main.c`, `cocoa_gcmouse.m` | a number above 0 and up to 100, digits and a point | `1` | A factor on a GameController mouse's counts, for the game's mouse-look | #59 |
| `WINE_MACDRV_FAKE_HOUSING` | `macdrv_main.c`, `nativefs_display.h` | a whole number from 1 to 200 | off | Only the tests set it. With `MonitorBelowHousing` on, every screen counts as one with a camera housing and a safe area inset of that many points. Without that option it does nothing | #548 |
| `WINE_MACDRV_TEST_KEYBOARD_LAYOUT` | `macdrv_main.c`, `physical_keyboard.h` | the input source ID of an installed keyboard layout, `com.apple.keylayout.Czech` for instance | off, the current layout | Only the tests set it. A thread starts with that layout, and the system's input source stays. If no such layout is installed, I log it and use the current one | ADR 0034 |
| `WINE_MAC_APP_ICON` | `app_icon.h`, `window.c`, `app_icon_file.h` | `bundle`, or an absolute path to an `.icns` or another image | the exe's Windows icon | The process's icon in the Dock and Cmd+Tab. `bundle` keeps the one of the bundle it runs from, a path takes that file's image. If the file has no image I can read, I log it and use the exe's. It acts in every process that has it (ADR 0030) | #559 |
| `WINE_MAC_APP_NAME` | `app_identity.h`, `cocoa_app.m` | a name in UTF-8 | the loader's | The process's display name in LaunchServices, which Cmd+Tab shows, and the name in the Hide and Quit items of the application menu. The Dock doesn't take it from here but from `WINE_MAC_APP_BUNDLE`. It acts in every process that has it, as the next two do (ADR 0031) | #564 |
| `WINE_MAC_APP_BUNDLE` | `app_identity.h` | an absolute path to an `.app` folder I can read and search | the loader's | The process's bundle in LaunchServices, set before the activation policy. The Dock shows the folder's name without `.app`. I log any other path and ignore it together with `WINE_MAC_APP_BUNDLE_ID` (ADR 0031) | #564 |
| `WINE_MAC_APP_BUNDLE_ID` | `app_identity.h` | that bundle's identifier | the loader's | The process's bundle identifier in LaunchServices. Without a `WINE_MAC_APP_BUNDLE` I can use I log it and ignore it (ADR 0031) | #564 |
| `WINE_MAC_STEAM_OVERLAY` | `steam_overlay.c`, `cocoa_main.m` | `1` | off, and I look at nothing of Steam's | Loads `gameoverlayrenderer.dylib` of the player's own running Steam before there is an `NSApplication`, after a check of Valve's signature, and starts the overlay. If a check fails, I log one word and go on without it. The start takes longer by `codesign`'s look at Steam.app. It acts in every process that has it and starts the driver (ADR 0038) | #636 |
