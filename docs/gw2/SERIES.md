# My Wine fork as a patch series

- Fork: jdrly/wine, branch `gw2-on-mac`.
- I build on athei/wine `5f1357d9069` (wine-12.0-rc3-185), Mach9 0.9.0, protocol 1001.
- I verified the 0.8.1 inventory at `c158b159626` after mapping #104. The 47 commits gave 109
  slices across 32 commits in 28 topics, with the head's tree `b7a1bf222f0b`. On `5f1357d9069`
  21 of the 32 were clean. Eight conflicted in `msync.c`, whose events, deferred signals and
  put-back athei rewrote, and one each in `unix_private.h`, `server.c` and `cocoa_app.m`.
- I use the engine's builtin unixlib lifetime handling. My `dlopen-fix` protects the
  by-name path. My `apflg` adds both hardware bits to Wine 12's user mask when enabled.
  My `macdrv-surface` uses the engine's IOSurface copy and skips equal frames on request.
- I keep the entire previous line through `c158b159626` under the second parent of the
  engine move (MOVING.md §3b). I skip its 472 non-merge commits. The script skips merges
  itself.
- In `avx-hide` (#509) I check `WINE_HEAT_NO_AVX` (off by default) in
  `system.c`'s `init_shared_data_cpuinfo` through `heat_hide_avx()`. I can leave the
  prefix's shared page at Wine 11.21's x86 feature set for FEX (ADR 0027).
- In `mach-ports` (#513) I keep the startup port pair and `init_process_done` together
  under a per-prefix lock in my `ntdll.so`. I take the same lock for D3DKMT Mach ports.
  I run `startup.exe` once in matrix block 2 against the engine's wineserver. Mach9 0.9.0's has a
  fix of its own. I keep my lock until a longer run passes without it.
- In `counters` (#483, #484) I use one game thread and epoch for sites and requests.
  I count semaphore gaps, credits and wake outcomes and separate empty alert wakes.
- In `macdrv-nativefs` (#548) I read the registry option `MonitorBelowHousing` once for the
  prefix, off by default. With it on, the monitor of a display with a camera housing and its
  modes start below the housing, as a fullscreen Space does (ADR 0029). With `NativeFullscreen`
  alone, a window that asks again for a rect I have corrected leaves the Space and stays out.
- In `macdrv-app-icon` (#559) I read `WINE_MAC_APP_ICON` once per process, off by default. With
  `bundle` the process keeps the icon of the bundle it runs from, and with an absolute path it gets
  that file's image, in place of the exe's Windows icon. A file without an image falls back to the
  exe's (ADR 0030).
- In `macdrv-app-identity` (#564) I read `WINE_MAC_APP_NAME`, `WINE_MAC_APP_BUNDLE` and
  `WINE_MAC_APP_BUNDLE_ID` when a process gets its Dock tile, all off by default. I give them to
  LaunchServices before the activation policy becomes regular, since the Dock doesn't look again.
  The name also goes into the Hide and Quit items (ADR 0031).
- In `macdrv-overlay` (#592) I read no switch. A top-level window with both `WS_EX_LAYERED` and
  `WS_EX_TRANSPARENT` lets the mouse through and gives its process no Dock tile, and its Metal view
  shows what is below. When a style goes, so does that. With `WS_EX_TOPMOST` too it floats only while
  a Wine process is the frontmost application (#610, ADR 0033).
- In `macdrv-physical-keyboard` I read the registry option `PhysicalKeyboard` once per process, off
  by default. With it on, a key has the virtual-key code and the name of its position on a US
  keyboard, and types what the current layout has there. SWTOR on Mac sets it (ADR 0034).
- In `macdrv-swtor-mouse` I read the registry option `RawMouseWhenCursorHidden` once per process, off
  by default. With it on, a program that hides the cursor gets the mouse's own movement while the
  Mac's cursor stands still, one move for each `SetCursorPos`. SWTOR on Mac sets it (ADR 0035).
- In `macdrv-cursor-scale` I read the registry options `CursorScale` and `CursorScaleFilter` once per
  process, 1 and `xbr` by default. Above 1 the cursors a program draws itself get that much larger.
  SWTOR on Mac sets it (jdrly/swtor-on-mac#20, ADR 0044).
- In `d3dx9-swtor` I have no switch of my own. The file is for SWTOR on Mac alone: its D3DX9 effect calls
  cost less, a parameter set to the value it holds isn't uploaded again, and a shader's constants are
  evaluated through a plan made on first use. A state manager in x64 code gets the calls that set a shader
  in one transition. With d9mt's `D9MT_SCENE_SCALE` three effect parameters get the scaled scene's values
  (ADR 0036). It also has my fixes for memory bugs in Wine's own effect code.
- In `dwrite-fonts` (#715) I read no switch. A program's own font collection keeps the dot-named families
  that the system's leaves out. Only the PE file is mine, and the engine's `dwrite.so` stays (ADR 0043).
- In `kernel32-toolhelp` I read no switch. A process that lists its own modules reads them without the
  wineserver, and I fix `toolhelp.c`'s handle leak, overflow and handling of no memory (ADR 0045).
- In `steamclient` (#627) I read no switch. It is a module the engine doesn't have, and nothing loads
  it until the registry names it (ADR 0037).
- In `macdrv-steam-overlay` (#636) I read `WINE_MAC_STEAM_OVERLAY` once per process, off by default.
  With it on, the Mac driver loads the overlay of the player's own Steam before AppKit starts, after
  the checks in `gw2steamclient`'s `trust.c`, which it compiles in. So this topic comes after
  `steamclient` (ADR 0038).
- In `spins` (#517) I read `WINE_HEAT_ALERT_PARK=1` once for the game, off by default.
  After the spin I change an idle alert word to PARKING (8) and wait on that value.
  An earlier source prevents the change. A later one changes the kernel comparison
  and only the first calls wake. On timeout I clear just PARKING so a late alert stays
  pending. On interruption I drain the sources and retry against the same deadline.
  An inner FEX wait takes the outer marker too. I check for a deferred guest alert
  after arming so an inner wait either leaves that alert or breaks the comparison.
  I reclaim the word after exit or abort when I get the ID for a new thread, before
  starting it. A late exit handler could otherwise erase the new thread's alert.
  In matrix block 4 I compare `alert_wake_none` for 1,024 early alerts with and
  without the switch, and run the alert races both with and without a lock spin.
- In `spins` (#519) I read `WINE_HEAT_SEM_ONE_SPIN` once for the game. I accept 1 to
  100 µs in decimal. Anything else leaves it off and keeps `WINE_HEAT_SPIN` intact.
  When on, it replaces only the semaphore spin. I arm it after two successful single,
  non-alertable, infinite waits on the same slot within 250 µs, if the thread comes
  back within 100 µs. I exclude wait-all, shared slots and registered multiple waits.
  I check the clock every 16 polls. I use 1,024 fixed buckets. Collisions can only deny a spin. I leave a bucket idle
  for three times the claim duration (25% duty limit), at least 1 ms after a miss.
  I drop the claim on a lost CAS, timeout of the spin budget, success or thread abort.
  If an abort resumes the interrupted Unix call I let the claimant finish there.
  The claimant takes no credit until the usual CAS wins. If it sleeps, it joins
  `WAKE=skip`'s sleeper count with the usual barrier and kernel comparison.
  With `WAKE=one` I sample the claimant before posting one credit. I omit the wake
  only if the slot still looks local, has no registered multiple waiters and the
  count after posting is zero. Another post has its own wake and a wait-all rollback
  still wakes everyone. The producer never waits.
  With `COUNT=1` I compare `sem1_claim`, `sem1_hit` (the CAS won), `sem1_miss`,
  elapsed `sem1_ms` including preemption, and `sem1_skip_wake` (confirmed zero)
  against #484's wake counts and worker CPU time. Counting gives a claimant more
  time to win before the producer checks for zero. I compare counted runs together.
  In matrix block 4 I check cancellation and duty, report wakes separately for one
  and four workers and require fewer wakes across the two bursts together.

- In `spins` (#527) I use `WINE_HEAT_SPIN_ISB=1` on arm64 to pause with `isb` and
  check `cntvct_el0` every 16 turns. I round the budget up to ticks with the cached
  Mach timebase. Even at 1,000,000 ns, multiplying by a 32-bit denominator and
  adding the numerator fits in 52 bits. I add the ticks to a raw counter sample
  and check the unsigned difference against half the counter range so the deadline
  can wrap. With the switch unset or zero I keep `yield` and check `heat_now()` as before.
- In `spins` and `counters` (#532) I align `struct heat_sem_bucket` to 128 bytes and
  replace post-hoc `heat_sem_consumed()` with wait-free direct atomic handoff
  (`IDLE -> WATCHING -> HANDED`) for `count == 1`, preserving exact max-count overflow
  and `prev_count` semantics. A hit skips touching `sem->count` and skips `__ulock_wake`
  completely with zero spinner-caused spurious wakes; `count > 1` takes the normal
  release path while the watcher never steals from `sem->count`. Timeout cancellation
  uses a single `CAS(WATCHING -> IDLE)` and consumes `HANDED` if a producer won the
  race. Each watch has a number in the state's upper half, so a producer can't hand over to a
  later watch than the one it read the count under (#695). I drop the 3x hit-rest and per-thread 250/100 us gates in favor of 0 rest on
  hits and a 150 us per-bucket cooldown after 4 consecutive misses, checked with
  relaxed loads before claiming. I precompute tick budgets in `heat_init()` so
  `HEAT_SPIN_ISB` reads `cntvct_el0` once on spin entry with zero 64-bit divisions and
  no `heat_now()` calls, converting elapsed ticks to ns only when counting. I collapse
  `heatalert.h` to a single `CAS(0 -> PARKING)` fast path, add `wlock=<us>` in
  `WINE_HEAT_SPIN` for `ABOVE_NORMAL` worker lock spins when `lock` leaves them out,
  and keep `WINE_HEAT_COUNT=1` lean by recording a thread's first 64 sites of each
  kind then sampling `heat_site()` 1 in 31, and gating per-release/per-wake producer
  breakdowns, `heat_gap_record()` and `SEQ_CST` `would_skip_zero` behind
  `WINE_HEAT_COUNT=detail`.
- In `spins` (#550) I convert `cntvct_el0` ticks by `cntfrq_el0`, for the budgets and for the
  logged times. #527 and #532 used Mach's timebase, and on M5 Max `mach_absolute_time()` runs at
  24 MHz and `cntvct_el0` at 1 GHz, so with `WINE_HEAT_SPIN_ISB=1` every spin was 41.67 times too
  short and its logged time as much too long. Logs with ` spin_isb ` from before this fix have
  wrong `spin_ms` and `sem1_ms` on such a Mac. Both products split at the divisor, so they are
  exact and can't overflow. `heatspin.h` no longer knows Mach's timebase. `spin_clock.c` poisons
  its names, since a runner whose two clocks both run at 24 MHz can't measure the difference, and
  times real ISB spins against the system's clock.
- In `spins` (#550) I bring back two of #519's rules, which #532 had dropped. A thread spins on a
  semaphore only after two takes within 250 µs and when it is back within 100 µs, and one miss
  rests the bucket for 1 ms. This replaces #532's 150 µs after 4 misses. I left out #519's rest
  after a hit and its rest of three times the spin, which passes 1 ms only for a preempted spin.
  The spin also ends when `sem->count` rises, counted as `sem1_posted`, so `sem1_claim` is
  `sem1_hit`, `sem1_miss` and `sem1_posted` together. The spinner then competes for the count with
  the wait's own CAS. A sleeper woken by the same release can find its credit gone, as it can when
  any running thread comes to wait.
- In `job-wakes` I add `WINE_HEAT_WAKE=eventcount`, off by default. A single wait with a finite timeout
  on a semaphore only this process uses sleeps on a private word, and only the first release after it
  went to sleep makes a wake call (ADR 0042). `heat_evc_wake()` is the first thing `signal_all()`
  does, so it is inside the part of a release that athei's msync finishes before a kill or a
  suspend, and a wait-all's put-back makes that wake too.
- In `spins` an event spin asks athei's `must_wait_for_event()` since Mach9 0.9.0. His msync counts the
  waiters of an auto-reset event in its state, and a spinner is one of them, so a pulse leaves a
  release for it. My own counts of spinners, and the pulse I kept for them, went.
- `msync-fixes` keeps the lazy deadline (#101) and the count of the contention bailout. The rollback's
  two fixes (#44, #219) are athei's own since 0.9.0.

## Historical topic decisions on Mach9 0.4.0

I wrote the tables below against `c8d41f337ee` (#55) on 2026-11-26 and added later
decisions through #70. The counts and drop trials describe that line. For the current
hooks and defaults I use `UPSTREAM.md` and `SWITCHES.md` under `.github/gw2/`.

How to read the columns:

- **Fork default** is what the code does with the variable unset.
- **0.2.1** is what my app's 0.2.1 does in a release build. *Set* means the app writes the
  variable, in the game's compatdb rule or the session's environment. *Shipped, unset* means the
  code is in the file 0.2.1 installs and the fork default applies. *Not in use* means nothing a
  player runs reads it. 0.2.1 installs my `ntdll.so` at `43e22bd` and my `winemac.so` and
  `win32u.so` at `5e7bde7`.
- **App** is where my app's `arm64` branch names the variable. *Release* is a row or a line a
  release build writes when its setting asks for it, for the files that read it. *Dev list* is a list only a development build reads. Dropping a switch the release
  or the dev list writes takes away what that row does. The app leaves out a switch the file
  doesn't have and goes on.
- **Verdict.** A drop is a proposal, and I decide each one. Everything that never became a default
  and has no note against it is "decide", with the open case named.

| Topic | Commits | What it does | Switches (fork default) | 0.2.1 | App | Evidence | Verdict |
|---|---|---|---|---|---|---|---|
| `ci` | 18 | The `GW2` workflow: builds my two files on the engine's commit, compares each object with the engine's file, publishes the assets, and decides which tests a change runs. Since #323 a pull request picks blocks 4 to 6 and the two broken builds by the paths it changes (ADR 0012), one with only Markdown builds nothing, and every push runs every test. Since #569 a pull request that reaches one of my files builds and tests only that one, and a push skips its lanes only after a full run (ADR 0032) | none | not in use | no | n/a | **keep.** CI |
| `tests` | 11 | Commits made for `tests/gw2`, most of them with CI or doc lines as well: the leftover-process check, arcdps's crash window through `rundll32`, the mode-set and debugger-attach tests (gone in #323: both fixes are the engine's own since 0.4.0), and how the matrix runs | none | not in use | no | n/a | **keep.** Tests |
| `docs` | 4 | `AGENTS.md`, `SWITCHES.md`, `UPSTREAM.md`, `MOVING.md`, this file and the ADRs. The backfill brought 0001 to 0014 and 0017. The other ADRs came with their pull requests, and the rules put them here | none | not in use | no | n/a | **keep.** Docs |
| `engine-pins` | 1 | `f709c4cc012`: the values tied to Mach9 0.4.0 (`BASE_COMMIT`, the FEX pin of the sampler, the request list, the tests that must fail under the engine's file) | none | shipped | no | n/a | **keep.** Each move writes it again, per `MOVING.md` section 3 |
| `heat-core` | 2 | `heat.c`, `heat.h` and `heat_private.h`: the switch parser, the process filter and the hooks' shared state. Its two commits are the split into one file per switch family (#27) and the smaller hooks (#38) | `WINE_HEAT_EXE` (`Gw2-64.exe`), `WINE_HEAT_LOG` (`/tmp`) | `WINE_HEAT_LOG` set with Debug logging | Release: `WINE_HEAT_LOG` | Every `WINE_HEAT_*` topic needs it | **keep.** Always there |
| `counters` | 4, plus 2 after the table's head | Per-thread counters, validated two-address lock/wake call sites (and game-thread sites via the watcher under `WINE_HEAT_COUNT=1`, #483) and the game thread's server requests by name, written to `heat-<pid>.log` and `heat-requests-<pid>.log` | `WINE_HEAT_COUNT` (off), `WINE_HEAT_DUMP_MS` (5000, tests only) | `WINE_HEAT_COUNT=1` set with Debug logging, which is off in a release | Release: `WINE_HEAT_COUNT`. The session report reads the file | The triage of 2026-11-25 took its yield and native-exit numbers from it | **keep.** Diagnostics the app reads |
| `job-wakes` | 2 | A semaphore release of count n makes at most n wake-one calls, and a release of a semaphore only this process uses, with no thread of it asleep on it, can make none (#2, #48) | `WINE_HEAT_WAKE` (off) | set, `one,skip` (the *Job wakes* row, on) | Release | On 0.1.x the game thread's kernel time went from 6.0 to 2.9% of a core and lock waits from 75 to 25 ms a second (`heat-locks-2026-10-29.md`). The first arm64 session spent 6.7% of the game thread on waking workers (ADR 0005) | **keep.** A release default |
| `event-pool` | 2 | Reuses the events GW2 creates and closes 2,500 times a second (#4) | `WINE_HEAT_EVPOOL` (off) | set, `1` (the *Event pool* row, on) | Release | On 0.1.x server calls fell from 86 to 4 ms a second, about 4 FPS at the busy spot (`heat-workers-2026-10-28.md`) | **keep.** A release default |
| `msync-fixes` | 3 | Three fixes to athei's msync without a switch: the wait-all's rollback, the timeout's deadline, and the wake after a put-back (#3, #22, #36) | none | shipped, always on | no | `UPSTREAM.md`'s second table. athei took four of my fixes with 0.4.0 | **keep.** Always on |
| `spins` | 1 | Spins before a lock sleep, an event sleep and a worker's semaphore sleep (#12) | `WINE_HEAT_SPIN` (off), `WINE_HEAT_SPIN_PAUSE` (32) | shipped, unset (the *Faster locks* row, off) | Release row, off. Dev list: the row on, and a line with `sem=5:game` | Natively a hot lock gains 39 to 45% at 12 to 15% more CPU (`heat-r7-2026-11-04.md`). On 0.1.x the `game` scope never spun on the game thread (`perf-review-2026-11-10.html`). On 0.2 the row waits for a session with more hits than misses, which hasn't happened (ADR 0005, #105) | **decide.** Never a default. The open case is #105's session |
| `sampler` | 3 | Samples the game thread by x86 address under FEX and reads FEX's counters (#13, #24, #28). With `WINE_HEAT_PROF_RAW` it writes registers alone, for a tool to resolve later | `WINE_HEAT_PROF` (off), `WINE_HEAT_PROF_RAW` (off), `WINE_HEAT_PROF_HZ` (1000), `WINE_HEAT_PROF_THREADS` (game thread), `WINE_HEAT_PROF_FEX` (the engine's FEX) | shipped, unset. `WINE_HEAT_PROF_FEX` set while my FEX is in place | Release: `WINE_HEAT_PROF_FEX`. The app also looks for `WINE_HEAT_PROF` and `WINE_HEAT_CONTROL` in my own rules | The game thread's split by address (`game-thread-breakdown-2026-10-31.md`, on 0.1.x) and the FEX time question (`fex-jit-time-2026-11-13.md`). #175 and #176 want it again | **decide.** A diagnostic, never a default. It is the costliest one to carry: its FEX pin and layouts follow every engine (`MOVING.md`), and my FEX fork's `GW2Contract.h` exists for it. I'd keep it while #175 and #176 are open |
| `game-prio` | 2, after the table's head | Finds the active game thread (busiest unnamed non-`ABOVE_NORMAL` thread started in the exe) and keeps its Mach `THREAD_PRECEDENCE_POLICY` importance at least 9 (Wine's HIGHEST, above GW2's `ABOVE_NORMAL` job workers at 5) across in-process priority and boost changes, restoring the old target on handoff (jdrly/gw2-on-mac#453, #468) | `WINE_HEAT_GAME_PRIO` (off) | not in 0.2.1 | not yet | GW2 leaves its game thread at `NORMAL` (importance 0) while putting its job workers at `ABOVE_NORMAL` (importance 5) | **keep.** Opt-in switch |
| `apflg` | 1, after the table's head | Adds Apple hardware AF (NZCV bit 27, `0x08000000`) to the ARM64 user CPSR mask alongside PF (bit 26) and clears it from the host mask so signals, exceptions and thread contexts preserve bit 27 (jdrly/gw2-on-mac#463) | `WINE_HEAT_APFLG` (off) | not in 0.2.1 | not yet | Needed for hardware AF preservation under FEX on Apple Silicon (#463) | **keep.** Opt-in switch |
| `dlopen-fix` | 1, plus 1 after the table's head | ntdll's `dlopen`, `dlsym`, `dlclose` and `load_unixlib_by_name`'s allocations run with the server's signals blocked, so no thread is suspended inside dyld's or malloc's lock, and `virtual_mutex` isn't held across `load_builtin_unixlib`'s `dlopen` and fresh-load `dlsym` or `release_builtin_module`'s `dlclose` and `free` (#52, #367) | none | shipped, always on | no | It fixed Steam's web helper hanging at its first start (#304, 0.2.0's notes). #367 masks `load_unixlib_by_name`'s allocations, moves `release_builtin_module`'s `dlclose` and `free` and `load_builtin_unixlib`'s fresh-load `dlsym` outside `virtual_mutex`, and samples unexpected test timeouts on the runner; the 1-in-35 `dlsuspend` hang isn't confirmed from a captured stack yet | **keep.** Always on |
| `upstream-picks` | 1, plus 1 after the table's head | Upstream changes ahead of athei's next base (#55, #488): in #55, athei's `5466044` turns AutoFill off for the input context, WineHQ's `dedead4` compiles the Rosetta workaround for x86_64 only, `53ba24d` yields with `swtch()`, and `48d67d3` makes a finite, nonzero sleep that isn't alertable a `nanosleep`, without the yield and `select()` before it, moving my yield timer into the `swtch()` branch (ADR 0022). In #488, athei's `aff368e` (`429b83995c9`) keeps an odd cursor position after a warp in retina mode (`mouse.c`) and `db6c3d1` (`b603f223093`) changes display modes without capturing the displays so Command-Tab still works (`cocoa_app.m`) | none | not in 0.2.1 | no | ADR 0021: the game thread yields 336 times a second at 0.31 µs, so `swtch()` can't save more than 0.1 ms a second. My trace of 2026-11-20 has a `com.apple.SafariPlatformSupport.Helper` next to the game, which AutoFill starts. `aff368e` and `db6c3d1` fix retina cursor warp readback and display-capture Command-Tab lockouts ahead of Mach9 0.6.0 | **keep.** Always on. A pick the new base has verbatim goes empty at the next move (like `aff368e`); `#488`'s `cocoa_app.m` hunk conflicts once in `applicationDidResignActive:` because its context was adapted for `501796b0ed1` (take the new base's version, which already carries `db6c3d1`), and the timer's move stays with my hook |
| `macdrv-surface` | 1 | Cocoa gets a copy of each GDI window frame and no frame equal to the last (#14) | `WINE_MACDRV_SURFACE` (off) | shipped, unset (the *Launcher frames* row, off) | Release row, off. Dev list: the row on | On 0.1.x the same fix ended the launcher's blank frames and took `Gw2-64.exe` from 117 to 36% of a core (`launcher-fix-2026-10-28.md`). On 0.2 the row waits until I've looked at the launcher on three starts (#105) | **decide.** Never a default on 0.2. The open case is #105 |
| `macdrv-mouse-scale` | 1 | A factor on the GameController mouse's counts (#18) | `WINE_MACDRV_MOUSE_SCALE` (1) | set while *Mouse-look speed* isn't 1 and *Raw mouse-look* is on | Release | A player's setting | **keep.** A release row writes it |
| `macdrv-restore` | 1 | A restored window becomes the foreground window before it is activated (#31) | none | shipped, always on | no | #160. WineHQ has it as `ede017e2b24`, so it goes empty on a base that has that commit | **keep.** Always on |
| `mmdevapi-sessions` | 1, after the table's head | `IAudioSessionManager2`'s session notifications register and unregister with `S_OK` instead of `E_NOTIMPL`, so NAudio doesn't throw from its finalizer and end Blish HUD (jdrly/gw2-on-mac#387). In `mmdevapi.dll`, a PE file (ADR 0025) | none | not in 0.2.1 | not yet: the app installs no PE file of mine | Blish HUD's test 1 on 0.2 died within 5 s on the finalizer's `NotImplementedException` (workspace `advisor-plans/2026-11-27-blish-hud/TEST1.md`) | **keep.** Always on, a fix without a switch (ADR 0006) |
| `d3dx9-swtor` | 2, after the table's head | D3DX9's effect calls cost less, and a parameter set to the value it holds isn't uploaded again, ported from SWTOR on Mac (ADR 0036). The second commit gives three parameters the scaled scene's values, a later one prepares the evaluation of a shader's constants, another batches the calls of an x64 state manager, and one fixes memory bugs of Wine's own effect code. In `d3dx9_43.dll`, a PE file of its own, with the code in `dlls/d3dx9_36/swtor_d3dx9.h`, `swtor_eval.h`, `swtor_manager.h` and `swtor_batch*` and hooks in `effect.c`, `preshader.c`, `shader.c`, `d3dx9_private.h` and `dlls/d3dx9_43/Makefile.in` | none of mine, d9mt's `D9MT_SCENE_SCALE` | not in 0.2.1 | no, for SWTOR on Mac only | SWTOR on Mac's x86_64 build has it since 0.1.11 | **keep.** Always on in a file only SWTOR on Mac installs |
| `dwrite-fonts` | 1, after the table's head | A program's own DirectWrite collection keeps families whose name starts with a dot, which only the system's leaves out now, so Chromium finds such web fonts (jdrly/gw2-on-mac#715). In `dwrite.dll`, a PE file of its own (ADR 0043), with the engine's `dwrite.so` untouched | none | not in 0.2.1 | not yet | #715, `tests/gw2/dwrite_fonts.c` | **keep.** Always on, a fix without a switch (ADR 0006) |
| `kernel32-toolhelp` | 1, after the table's head | A snapshot of a process's own modules by its id makes no wineserver call for its reads, and `toolhelp.c` no longer leaks a handle, writes past a path or crashes without memory. In `kernel32.dll`, a PE file of its own (ADR 0045) | none | not in 0.2.1 | not yet | `tests/gw2/native/toolhelp_ownpid.c`, `tests/gw2/toolhelp.c` | **keep.** Always on, a fix without a switch (ADR 0006) |
| `steamclient` | 1, after the table's head | `gw2steamclient.dll` and `.so`, a module of its own in `dlls/gw2steamclient`, answer GW2's Steam library with the player's macOS Steam (jdrly/gw2-on-mac#627, ADR 0037). Three lines in `configure.ac` and `configure` build it | none | not in 0.2.1 | not yet | #627 | **keep.** Nothing loads it until the registry names it |
| `macdrv-nativefs` | 3, after the table's head | With `NativeFullscreen` set, the game's borderless window that covers one screen goes into a fullscreen Space of its own and out again, ported from SWTOR on Mac (jdrly/gw2-on-mac#422, ADR 0026). Since #435 a maximized one counts too when it is opaque and can activate the app, as I take GW2's DX11 Fullscreen to make it, and under `warn+nativefs` a `NATIVEFS: facts` line says why a window doesn't qualify. Since #548 `MonitorBelowHousing` has the monitor and its modes start below a camera housing, and a window that insists on another rect leaves the Space (ADR 0029). In the Space the pointer looks through the invisible windows macOS keeps along the top, so the game's cursor stays there. The decision and the window's side are in `nativefs*.h`, with hooks in `cocoa_window.m`, `cocoa_app.m`, `cocoa_display.m`, `display.c` and `window.c` | `NativeFullscreen` and `MonitorBelowHousing`, registry values (off), and `WINE_MACDRV_FAKE_HOUSING` (off, tests only) | not in 0.2.1 | Release, from 0.2.2.1: *Native fullscreen (own Space)*, off by default (jdrly/gw2-on-mac#423) | SWTOR on Mac's option of the same name (jdrly/swtor-on-mac#127) | **keep.** A player's setting |
| `macdrv-app-icon` | 1, after the table's head | `WINE_MAC_APP_ICON` keeps the icon of the process's bundle or takes a file's, in place of the exe's Windows icon, which has no margin and looks too large on macOS 26 and later (jdrly/gw2-on-mac#559, ADR 0030). In `app_icon*.h`, with hooks in `window.c` and `cocoa_app.m` | `WINE_MAC_APP_ICON` (the exe's icon) | not in 0.2.1 | not yet | #559 | **keep.** For the app to set |
| `macdrv-app-identity` | 1, after the table's head | `WINE_MAC_APP_NAME`, `WINE_MAC_APP_BUNDLE` and `WINE_MAC_APP_BUNDLE_ID` give LaunchServices the process's name and bundle before it gets its Dock tile, so macOS can show the game's name in place of `wine` (jdrly/gw2-on-mac#564, ADR 0031). In `app_identity.h`, with hooks in `cocoa_app.m` | `WINE_MAC_APP_NAME`, `WINE_MAC_APP_BUNDLE`, `WINE_MAC_APP_BUNDLE_ID` (off) | not in 0.2.1 | not yet | #564 | **keep.** For the app to set |
| `macdrv-overlay` | 1, after the table's head | A top-level window with both `WS_EX_LAYERED` and `WS_EX_TRANSPARENT`, as Blish HUD's overlay is, lets the mouse through to other programs and gives its process no Dock tile. With `SetLayeredWindowAttributes`' attributes and a Metal view its clear parts show what is below (jdrly/gw2-on-mac#592, ADR 0033). A topmost one floats only while a Wine process is the frontmost application, so Mac applications cover it after Command-Tab (#610). In `overlay_window.h`, with hooks in `window.c`, `cocoa_window.m`, `cocoa_window.h` and `cocoa_app.m` | none | not in 0.2.1 | not yet | #592, #610 | **keep.** Always on, for windows with both styles only |
| `macdrv-physical-keyboard` | 1, after the table's head | With `PhysicalKeyboard` set, a key has the virtual-key code and the name of its position on a US keyboard, and types what the current layout has there, ported from SWTOR on Mac (ADR 0034). In `physical_keyboard.h`, with hooks in `keyboard.c` and `cocoa_app.m` | `PhysicalKeyboard`, a registry value (off), and `WINE_MACDRV_TEST_KEYBOARD_LAYOUT` (off, tests only) | not in 0.2.1 | no, SWTOR on Mac's setting | SWTOR on Mac's option of the same name | **keep.** A player's setting in SWTOR on Mac |
| `macdrv-swtor-mouse` | 2, after the table's head | With `RawMouseWhenCursorHidden` set, a program that hides the cursor gets the mouse's own movement while the Mac's cursor stands still, and `SetCursorPos` doesn't wait for the main thread, ported from SWTOR on Mac. It gets one move for each `SetCursorPos`, so its camera turns as far at any frame rate (jdrly/swtor-on-mac#212, ADR 0035), and a button's release sends no second move ahead of that call. The thread that reads the window's messages sends it, so the server can't merge it into a message on its way out. In `swtor_mouse*.h`, with hooks in `cocoa_app.m`, `event.c` and `mouse.c` | `RawMouseWhenCursorHidden`, a registry value (off) | not in 0.2.1 | no, SWTOR on Mac's setting | SWTOR on Mac's option of the same name | **keep.** A player's setting in SWTOR on Mac |
| `macdrv-cursor-scale` | 1, after the table's head | With `CursorScale` above 1, the cursors a program draws itself get that much larger, and the hot spot with them, ported from SWTOR on Mac (jdrly/swtor-on-mac#20, ADR 0044). In `cursor_scale*.h`, with a hook in `mouse.c` | `CursorScale`, a registry value (1), and `CursorScaleFilter`, a registry value (`xbr`) | not in 0.2.1 | no, SWTOR on Mac's setting | SWTOR on Mac's prototype of the same names | **keep.** A player's setting in SWTOR on Mac |
| `kept-0.3.1-history` | 87 | athei's 34 commits of the 0.3.1 base and the 53 on them (50 mine, 3 of his fixes picked early), reachable under the merges | n/a | n/a | n/a | n/a | **keep as history.** Not replayed. Its content is in the 59 |
| `engine-move-merges` | 2 | `9bcdcdd3048` and `5e7bde79c2a`, both with `d377654f9d1`'s tree | n/a | n/a | n/a | n/a | **keep as history.** No tree effect |

Sum: 18 + 11 + 4 + 1 + 2 + 4 + 2 + 2 + 3 + 1 + 3 + 1 + 1 + 1 + 1 + 87 + 2 = 145, and the 3 commits
of the two dropped topics below make 148.

### Dropped

A dropped topic's commits stay in `gw2-on-mac`'s history. The commit that drops it takes the
topic's name in `series-topics`, so the topic's series commit adds and removes the same lines and
comes out empty, and a replay has nothing of it to pick. Its CI, test and doc lines go the same way
through the rules.

| Topic | Commits | Dropped | What it did | Why | The drop's commit |
|---|---|---|---|---|---|
| `macdrv-calls` | 2 | 2026-11-27, jdrly/gw2-on-mac#374 (ADR 0024) | Nothing went to the Cocoa main thread for an unchanged view or cursor clip, and a synchronous call woke its caller without a byte in the event pipe (#23, jdrly/gw2-on-mac#62). `WINE_MACDRV_VIEW`, `_CLIP`, `_CALL`, `_DRAIN` | With the switches off, the view update is 0.6 ms of the game thread a second, and `macdrv_ClipCursor` has no sample. The stall it was written for was never measured | `9bbadf103a5`, takes `macdrv-calls` |
| `win32u` | 1 | 2026-11-27, jdrly/gw2-on-mac#374 (ADR 0024) | My build of `win32u.so`: `SetCursor` answered an unchanged cursor from shared memory, and an empty `PeekMessage` could skip its yield (#20, jdrly/gw2-on-mac#61). `WINE_WIN32U_SETCURSOR`, `WINE_WIN32U_PEEK_YIELD` | With the switch off, the cursor requests show no sample in 20.5 s. It was a third file in every process, and the one the next base changes first | `9bbadf103a5` (`dlls/win32u/* win32u` places its `dlls/win32u` lines here) |

Left out together, the two replay clean onto `501796b0ed1`: 19 series commits clean and 2 left out,
tree `ffa1a39f6d22`, which is `94c8b311781` with the two topics' series commits reverted. The
drop's commit is that tree's source, plus the switch lines in `macdrv_main.c` and the tests, CI
and docs of both.

The research notes named in the table are in my workspace's `docs/research/`.

### For me to decide

No Wine topic is a proposed drop. Three are open: `spins` and `macdrv-surface` (both wait for
#105's session) and `sampler` (I'd keep it while #175 and #176 are open). `macdrv-calls` and
`win32u` were dropped on 2026-11-27.

### What a drop costs

Each line is the series replayed onto `501796b0ed1` with one topic's commits left out, on
2026-11-26:

| Topic left out | Result |
|---|---|
| `macdrv-surface`, `macdrv-calls`, `win32u`, `macdrv-mouse-scale` | clean, each alone |
| `upstream-picks` | clean. Case 6 of `tests/gw2/timers.c` stays in `tests` and expects the new sleep, so without the topic it fails: the old sleep path yields once more per sleep of 1 ms |
| `sampler` | one conflict hunk, in `thread.c`, in `heat-core` part 2 |
| `spins` | conflicts in `sampler` (`thread.c`), `heat-core` part 2 (`msync.c`, `sync.c`, `thread.c`) and `msync-fixes` part 2 (`msync.c`). The prototype prints 7 conflict blocks over the three, and some of them are an earlier topic's conflict seen again in a file it left marked |

A clean drop of a topic with a switch still leaves the switch's lines in `macdrv-options` or `heat-core`, which read a
variable nothing acts on. They go in a small commit after the drop. Whether the rest builds
without the topic is the first run's answer after the drop.

## The original series branch on 0.4.0

The commits that aren't merges and aren't in a skipped topic are cut by the rules below: a commit's
files under a rule's paths go to that rule's topic, whatever the commit's own topic, so the CI,
test and doc lines of a feature commit land in `ci`, `tests` and `docs`. Then the slices are
picked onto the base topic by topic, in the order below (greedy): per round and topic, a topic
takes its slices until one doesn't apply yet, and the rest wait for the next round. A topic that
needs another topic's lines first gets a second commit further down.

| # | Series commit | Commits it takes slices from |
|---|---|---|
| 1 | `ci` | 39 |
| 2 | `heat-core` | 9 |
| 3 | `job-wakes` | 2 |
| 4 | `msync-fixes` | 1 |
| 5 | `event-pool` | 3 |
| 6 | `spins` | 2 |
| 7 | `sampler` | 5 |
| 8 | `counters` | 6 |
| 9 | `upstream-picks` | 1 |
| 10 | `macdrv-options` | 3 |
| 11 | `macdrv-surface` | 1 |
| 12 | `macdrv-mouse-scale` | 1 |
| 13 | `macdrv-calls` | 2 |
| 14 | `macdrv-restore` | 1 |
| 15 | `win32u` | 1 |
| 16 | `tests` | 39 |
| 17 | `docs` | 15 |
| 18 | `heat-core` (part 2) | 5 |
| 19 | `msync-fixes` (part 2) | 2 |
| 20 | `dlopen-fix` | 1 |
| 21 | `job-wakes` (part 2) | 1 |

That is 18 topics: 17 of the table's, and `macdrv-options`, which holds `macdrv_main.c` so a Mac
driver topic can be left out without a conflict in the file that reads every `WINE_MACDRV_*`
switch. `engine-pins` has no commit of its own, because the rules put its lines in `ci`, `tests`,
`docs`, `sampler` and `counters`. Rows 18 to 21 apply only after the rows above them: they edit
lines in `msync.c`, `sync.c`, `server.c` and `loader.c` that other topics wrote first. Each series
commit's message names its topic in `Series-Topic:` and lists the `gw2-on-mac` commits it is made
of.

Onto athei's `arm64-patched` at `5466044bde5`, the tip of 2026-11-25, all 21 apply clean.

## Machine blocks

My workspace's replay script reads these blocks by their fence label. Paths are globs where `*`
matches `/` too, and the first rule that matches wins.

Every commit since the engine's needs a row in `series-topics`, unless the rules place all its paths, and
Lint fails without one (`.github/gw2/series.py`). A squashed commit has no id before it lands, so the
next pull request adds its row.

```series-topics
e62b8f09123ede535c79f1744e96cd408f6221ff kept-0.8.1-history
34a8576ae145349318a126420c6992f20c532570 kept-0.8.1-history
df4b0fbc9f4a19708b263e8f752247ee41ce624f kept-0.8.1-history
1bf8fcf827a255e4908d4877e10cd5a88fd740dc kept-0.8.1-history
1dd1e61d212f85eb6933ea2bfe72aca730bbb116 kept-0.8.1-history
549b95b1f3ceddf85fd2958be73ab3ca0f5ee3df kept-0.8.1-history
e4e0a328b353bdefa63c9a8f0076455d8eb0bce0 kept-0.8.1-history
b1f867e4338a3626ecb1dd090be3407c67bde9ad kept-0.8.1-history
9fd2a2483dde9ec65a95ec8eec27b56338d87a81 kept-0.8.1-history
721f159ad93de7d45dcad452ca04c8263e2b71ad kept-0.8.1-history
d7b9daee5d97ae6b86e9c0e6ce1ac672bd26e451 kept-0.8.1-history
471b929569503cc1cefbcb06fbb3053ff1955254 kept-0.8.1-history
4caf119ec3c4ce165f3d75a1db1ab00a77a196fa kept-0.8.1-history
510b22976848b82044cf286fd8c778c1ecd9d2a4 kept-0.8.1-history
2ee90dab870f1238c9688752f3a732f4e04261ba kept-0.8.1-history
324003137423ec279d48d9167791389f02ad1acc kept-0.8.1-history
64ce9143c2da44e2326c734e9602880c37b860ce kept-0.8.1-history
7b8894c222cab7209c1f26924e231ef10dfe656e kept-0.8.1-history
9fbfb97d63a77baa04893d7b01a2d54a0598ac35 kept-0.8.1-history
ce41c8fef75d61250df16f6776f6595e293b2454 kept-0.8.1-history
21986a326f40ba74b6ac4780a8f37ca20b8e555a kept-0.8.1-history
180e25b662a82216300b3d9e33302c8c8bab904b kept-0.8.1-history
e4e860deae3bfadcde964a82c4b6e3ab84ee7901 kept-0.8.1-history
b2c1bc24a0b6f924904f2913b9ba97c5370d66a6 kept-0.8.1-history
50a71e464ebcd492199d9cb3e3fe3b87a4de2494 kept-0.8.1-history
f983e9d1531bd5af87090a2b6553cc057f8cc958 kept-0.8.1-history
2412bf9a4e246b4249f4a24f85c9b40e28389892 kept-0.8.1-history
52057a31d6e74315cc25ba6d2d42c8666c4d0230 kept-0.8.1-history
f4b9de58977af508375d890c55079bac47252800 kept-0.8.1-history
cc7ce385e15cb4cd306a15991153e88ce5812ae2 kept-0.8.1-history
4ce4bd9d10bbfedc08480e0593c53d01cf8064a3 kept-0.8.1-history
28fa9f47bb806f0052e1a79cb5d8c7b302290eba kept-0.8.1-history
dc4914baf59a62fb570520c726c251f47e6614af kept-0.8.1-history
7d515af201740cbe3ec4f5785d466f7987d79cd2 kept-0.8.1-history
3488bcb61d2b24b9f3a0ab82537ca98d3f9928aa kept-0.8.1-history
fd7aad8af54e2fdb68f26953d6904112d224db95 kept-0.8.1-history
48ffe15800b1c83036ae79509a31eb724830f073 kept-0.8.1-history
504b4fe33cff7840b92a850b3a90f615b76dc5cc kept-0.8.1-history
673353a3d90dfeade4ce2b46f93e8114a8d843e7 kept-0.8.1-history
30363211ad06b4e9a350315f5f930b3155b9ff72 kept-0.8.1-history
96ee7e089cb8db5e950a583a580993405f1a92b8 kept-0.8.1-history
f544c17868732a68215f2afb599bae5802726eae kept-0.8.1-history
64871291c113808a509a93b01bf27143ab3b7c95 kept-0.8.1-history
05801d71d469ff7657bc8ab10015e339a5cd5cdd kept-0.8.1-history
24ec9086f250e0142275c4e5d7107d249ea83ba7 kept-0.8.1-history
645d79cbd13bb6935dcf4678ad1e86acf81a7104 kept-0.8.1-history
7298d7a5a65b11df58edfeb27321c667e273f869 kept-0.8.1-history
6aa6d5897676f8bd6e99cad4cba35af2ff337e5b kept-0.8.1-history
7c69085a2b7d23828ee296be8a83c60ed2cb875a kept-0.8.1-history
1aa06c1d41574bc4f514766b7e1bc3da251a93fd kept-0.8.1-history
b537523203e84e0c846bd3fbda748cf5811c2165 kept-0.8.1-history
478443084ae7f8e23081999d9461ebbbca469303 kept-0.8.1-history
8cbede1f98b674111b14381b7332b6b1a22b864b kept-0.8.1-history
0bd3902b41e496d7eef444524880454d1ed949eb kept-0.8.1-history
ce8e5c3d4ebc33ba036b96d696520e50c054efca kept-0.8.1-history
feb82f58f23dfbbfbfefcaeedae15705fa73625f kept-0.8.1-history
0738079cbc8572268d05d8cb4a7f48c16e0783f7 kept-0.8.1-history
71334ef0a659a05a6de680f40ac5fa322c6696bb kept-0.8.1-history
3ae57ad528d61473955c7363982b7cac8a8a95f6 kept-0.8.1-history
e1e45db0a432cacd093e3c72c0ad94d0b498cee6 kept-0.8.1-history
a8d60c05cadb69496926fb05c66682f0d1e62a59 kept-0.8.1-history
ddbef24d8a4d8faa321396d3b080f2b582106b1c kept-0.8.1-history
681ff4c03883439deb7564628f3e1930b7860836 kept-0.8.1-history
49f905efc5b8fb67794ee91a3c7eff1f580dc3f3 kept-0.8.1-history
f0674cb3ba034661f8259798cfacf8422dd1fa35 kept-0.8.1-history
1a0c8c6d5245501b16a77ef826e3e468f82460a3 kept-0.8.1-history
e39b3da31e68aa8f197885cbeeee3dea97c1743d kept-0.8.1-history
b970dd775fda8eb5b8593bc07cad1dbe91b45dec kept-0.8.1-history
207a79310df640b73369359d9f90a960d16f9203 kept-0.8.1-history
12aacc83431dc26f333123f24f602f02eea76f7b kept-0.8.1-history
63a5d01c88b2922488374885efcdf37b473e4d1b kept-0.8.1-history
b8cbdf492e54fa03c8398b195c7e40c7589c516d kept-0.8.1-history
2a68b845d00c7f2463da4dc18b50dcf1a64c0c7a kept-0.8.1-history
ebdb0bd33b1ccfdc88e0ab0bebd3dd4b7d32024f kept-0.8.1-history
19e22611b33a2661c47d52cb897167c1897edb4d kept-0.8.1-history
0355233aaf8aa60b2bf0e467f3a89c432ee56f60 kept-0.8.1-history
da57fc298f7f89bc046c489e456b56b99a48bfa7 kept-0.8.1-history
6ce6c942273e30ec2854822c3316b0930d3bf6d4 kept-0.8.1-history
31420ea5996d3edb4eace827c0a5ecd1a1e7fe99 kept-0.8.1-history
e6cfa86c7f051e0a2db086276f5b0a0f413a13e8 kept-0.8.1-history
3ca30d4a11f28ffd6cebaebc52c1c435399fc89a kept-0.8.1-history
37f7d416bf58adada43b9bd37459fbd985a18190 kept-0.8.1-history
cc4105ff7f88c788e6d47ce5007df181a2fddd6b kept-0.8.1-history
73abfbe79303cdbf6960ada624cda4521eebe3d2 kept-0.8.1-history
3fb85a6c1cc5cfd862d73cc6917729de4407d726 kept-0.8.1-history
e3a3fdcbd95e0a6b9f9942c8b8e617da7e953d14 kept-0.8.1-history
3248712ca4069f492a31a824b07c3965aa10b1e5 kept-0.8.1-history
3be8983fd9eebc10909b3ef3c3067cf24131c528 kept-0.8.1-history
e52286ab795b02819250eefb08c60a9f22fadd9f kept-0.8.1-history
1b6e7914259f867c88711774a260d87bb2c56004 kept-0.8.1-history
5ad5f765eca5a85e8fa986ec15fb41bfe5cafc76 kept-0.8.1-history
f341002ed7e7ec6d5d7789d7f846e44851e07c91 kept-0.8.1-history
a95516a8be0a9a235afe55416acc1d7930b5d49e kept-0.8.1-history
61f0df1bc44dc4edffde401f1568ae956b86bfbf kept-0.8.1-history
4d645107c4e1ad015004a0e1595531d96770678e kept-0.8.1-history
2bda1a0e2ae9a398a75982bd9178223f7ca923eb kept-0.8.1-history
17e4fa499b94a5ca81b7a30220e2d4fe097e92e3 kept-0.8.1-history
303ee4912604604aca14ad33cfb999a3971f9451 kept-0.8.1-history
ba2c1c0c41e0c9d615c69dd25456b592c42849b7 kept-0.8.1-history
10cb908b4907efc22d1f7267b17dcdf601bdadd2 kept-0.8.1-history
9ad85b6c4eb88ffc28de69df368ae7dc2d3f5f7d kept-0.8.1-history
cfdb13c1fbae41a2824b010f6e94b4c5d95cbfa4 kept-0.8.1-history
ee5e373c044e95474512d7e4607e71f232f6b243 kept-0.8.1-history
fe378e693c4248eb640c286189215a6547f6c218 kept-0.8.1-history
1cd20b94f59d0b03c6cc8909c3623f35febf6ee5 kept-0.8.1-history
f0f05c033a0975ed74a042bb219d5c3d04f9458e kept-0.8.1-history
8c03ee47ceb67faf93a9ca274811c83aed4a84fc kept-0.8.1-history
497adefe1f2171f78c8e9a0f1c39187ac43d9079 kept-0.8.1-history
8fd455aab8b23efb13dc36462b0dc14faa089b40 kept-0.8.1-history
d0d8a866f4708751c1e2791e62e80db1c3ba1a83 kept-0.8.1-history
3a9097dd197bc1da9fc60414edae38150b71577f kept-0.8.1-history
d5f3b933317589f1391ff0fb218438fd909086d5 kept-0.8.1-history
db82b77f14e757da67f5cf5be833c05d53614988 kept-0.8.1-history
0efbd5efa942636d0b527d6ff188c496d10f2a08 kept-0.8.1-history
134cfff486e7e94690771303cf0988ccd71351dd kept-0.8.1-history
8b67994d218a4939610a0a94984cf5bdf4bc6dfa kept-0.8.1-history
93ab77e143529056fac701b22aac834c17be9f01 kept-0.8.1-history
346ad556b53c39b9b8d76e81eda938106b57e83a kept-0.8.1-history
f7be78eeb19974b89023987cbfa75ac17fea3015 kept-0.8.1-history
6da11fc839b0a205f828fd3535c20863e16b14a4 kept-0.8.1-history
8ce2833a492311c32a5894f355731f55fb9e4812 kept-0.8.1-history
5c40c45d79043437bd17139f6f99455e8fa1cc05 kept-0.8.1-history
abe8348f5a9af0451564e1696b4dd63fe353b1ea kept-0.8.1-history
32a5a28b4d7f645139de09101b1c17b4a12f30e5 kept-0.8.1-history
58e289c42e7c8922165fc97c425550b0194eccd7 kept-0.8.1-history
9da9478ed3c8736b8767c84aa47754ffa3947beb kept-0.8.1-history
d67e5ed1ed1e176ebf861a02426c509f5dc7ffed kept-0.8.1-history
553df9c8529b91916cd0666f40c06430498a3cfc kept-0.8.1-history
8bbd2c2694624f706032bf06cce7f4974606f5de kept-0.8.1-history
fe373841860293f07377c68a4e0a93e153abbbdb kept-0.8.1-history
72b7b9bb9cc403476e20373b992603eeed15cca9 kept-0.8.1-history
6473d6ad2c2c0b0ac70c96b0be0efdf981cfaa26 kept-0.8.1-history
08414ac119571ccb157841ef1cd0b2ba14a7cfee kept-0.8.1-history
975b15133efa9dbf94924e40062bf6df419c7990 kept-0.8.1-history
6b59f16c9d2314b4c350c0d63917171bb8df4664 kept-0.8.1-history
186a5c030514f2fec7466d90ae06e4db79a21256 kept-0.8.1-history
317be3872ce72162971fd7c9defbc69b8069d6fd kept-0.8.1-history
75eb77bbcf88ab52e9569a07bfb9cceb8d41f6f1 kept-0.8.1-history
2771f78e9aee89ee807124df259016cc02d08e7c kept-0.8.1-history
2bbef32c8b1708c9120be338884f7b98fa928b58 kept-0.8.1-history
0dca796cb7b5916addba45841ed2926ad4393f95 kept-0.8.1-history
43d28ab98e5c374f1c3fb2a44fbf7064129c9172 kept-0.8.1-history
c25418884106d9bfd36bc720906586e87a2044e7 kept-0.8.1-history
e7dc5ad1bcbbb49de793ef1211d7b55a021d5444 kept-0.8.1-history
7cc3ba3ba19939d7d750de4d9141be1a856aff03 kept-0.8.1-history
1c0278fa984cfcf9ad71e9ecccb56af5537f9bfb kept-0.8.1-history
c07cdcef580afffde6710df613d58fa133ae2840 kept-0.8.1-history
58075d5ae10eba0e933632a02c7bd6f9268aecee kept-0.8.1-history
2fc92a95667e3b4aa1548c47862cdcf40bddb135 kept-0.8.1-history
1d7d542f90c22ae84e660004266802d6f313a7e8 kept-0.8.1-history
95ca3c3325eb888c4dd2a372225c294706fb0a88 kept-0.8.1-history
4f2de38fc3b164c7c822c1354a380953297db0bb kept-0.8.1-history
45a19d65cc90daf0b459d79b3d8534f2dff933be kept-0.8.1-history
d0140bfd1c7d16c1907c6c1fef5b1e7299f20311 kept-0.8.1-history
1b037d6c4c0365863d027b925d4b5a38c8742754 kept-0.8.1-history
6844e8f3a52e600c2cea667c47bfc8781a3fd620 kept-0.8.1-history
7e3acbb8f6708d21745991cdf0266e1d151d8a32 kept-0.8.1-history
c329a6a186bdef714708fffc01ce488b0f7a6b48 kept-0.8.1-history
4c28ab23467eb154a59eb87537df0f1f7a9d4a19 kept-0.8.1-history
280b7badd36c92c3c300d8d2f36cb9545ca1f294 kept-0.8.1-history
f9ae061b26c578db4af120547ffd1d26ff6df1f6 kept-0.8.1-history
0b96de97e6b5847a2d0b42a41083740db0073f1b kept-0.8.1-history
7c9145a7f7573064d6ee10822defa07c6dcb71e8 kept-0.8.1-history
df01b10a7d347abc9ac6551ac0e26f505722a1ed kept-0.8.1-history
4856a16f667bbabe78f2371a4e7f4bc139a7233b kept-0.8.1-history
c560647e51adcb450976e5f04677a0b515ac60e8 kept-0.8.1-history
f80cc5f0372085af5bed1a270339887c2bdae2af kept-0.8.1-history
a08c9c417d94883ac0d8f6cbdb07b8b8e98bb425 kept-0.8.1-history
bd201c5c2b829c27c669bf5d0dd1870411dc3835 kept-0.8.1-history
508a3f5fe8173c8e62251973c365d308bb2ebcf5 kept-0.8.1-history
c2d74a35f7e16066ca9b634467b7bbdaf4cfc1d7 kept-0.8.1-history
36fe29dc9408513d1d9d3d0a27226073e95174ad kept-0.8.1-history
c1a094a8e4cc51e72cfe11bda81d7e26fa0b41b7 kept-0.8.1-history
516e46e066d0988f117f590fb585c2e73f9822f4 kept-0.8.1-history
a88e5a5d746e8122e6e8db0af5227793e2e0ad6f kept-0.8.1-history
ff7e0d94bbd6b301bc90959e9be28fb9e383540a kept-0.8.1-history
42a108cc8059b193edbc2698fdb998ce97813b22 kept-0.8.1-history
b17486f46993589189f602070f641bc85048c735 kept-0.8.1-history
c1f7c1da13c1daf92a1cdfa123c3f0bb762dcabe kept-0.8.1-history
429b83995c929ce5fdaec1e7fa909799fa3c00d6 kept-0.8.1-history
4bb395bda99d17cee1ab75e98d411ad7e685ebf6 kept-0.8.1-history
5ac4e65d201ba0a182b897a500d9c3b785048890 kept-0.8.1-history
57d813e9dcc134b38a89a15872ef2841f91ed830 kept-0.8.1-history
e5b1cfbdd5f8d6a5f891dc7fafb07157181c47c5 kept-0.8.1-history
750e92919c23d9f13be80bf59401bedfb025d42d kept-0.8.1-history
2d41bb27e0745c492a5c280a9c972849a0f6476f kept-0.8.1-history
0c3b9ac7d34910c1e663d14d7b8dc47d6481a028 kept-0.8.1-history
1f73ee45b8560431dd4b0623ee0e8c04a4e22567 kept-0.8.1-history
b603f223093cdaeafae54a155584249087281896 kept-0.8.1-history
8df877125a4375d0d466b9aff051187c5b80d81c kept-0.8.1-history
fc26be58e4483c8e4816faf6d490b7bc469d5b43 kept-0.8.1-history
bb1b778a07f439008af07826b4aa6534a3162db0 kept-0.8.1-history
694aa0487c0f6609a4559f1c567b17b1c006d977 kept-0.8.1-history
00c33117501ba8dc4757c0a793f57577039befb3 kept-0.8.1-history
a5c98362c15c873439391b35dcf395b4a54d4ba8 kept-0.8.1-history
19b30ee7e5a74fef0ee8f5d7dbff9ab9d8f5292d kept-0.8.1-history
5e5e916fe8223aa1354156ce06d687b6f8c4c5c8 kept-0.8.1-history
c04f25c010295e341102f79ecc260899ab748b35 kept-0.8.1-history
446ea2c1e5f46f4bf5d211b4f193aba944cad089 kept-0.8.1-history
c6da3f80c63f3a30eec6c84ffd011deebd5aaa62 kept-0.8.1-history
399b040f8b6183ff6f4c935c4f43e8a09aa39a7c kept-0.8.1-history
af7a71d3524c7187ea1896216c6a1602ef9c52bd kept-0.8.1-history
116ceea02f8dcae50b227ae9b263f35b1d6f9c21 kept-0.8.1-history
885a4d51339f6bdf58d56da30a42dbcc25097d48 kept-0.8.1-history
0a2afe1a3d4f14e8772c68e5d1e0c35d46097ef3 kept-0.8.1-history
a1223c8be516cd88d2780ea43023e4e8d776979d kept-0.8.1-history
7a4e68ccacbb5c793eec42a129021fa919643835 kept-0.8.1-history
89f2aa2fc0f50c0affa28f856b4a8d40046add3c kept-0.8.1-history
a8925e7a2cf1759a98c64bf44777d1eb7948c5b9 kept-0.8.1-history
7baf66bb9f4a83a8c49b1e4fd80452f21b249b35 kept-0.8.1-history
b7054f90d2473751e88e9a2e018bc5c257b52cec kept-0.8.1-history
e728ce62d0d57cb1c29e17ab67948669e422ef06 kept-0.8.1-history
8b1e9ebae5ca1d249e8092f90d64aded4f9c3800 kept-0.8.1-history
25671437d162482a47628ccbcf8229fd60fe1fb7 kept-0.8.1-history
22ff351692d0588f15ecc781584ef3da07532979 kept-0.8.1-history
eb197be60ccf3576638fdae2fb6bbf95ec48d112 kept-0.8.1-history
6735bb1422eba02419214a35f182f74e12a6a975 kept-0.8.1-history
c91f9808dda9fd7405afb653f7fe0dc698fe60f9 kept-0.8.1-history
9f9dc9a96be99d78b8a7e9f2b5e2939fa0c68d91 kept-0.8.1-history
cf589324016ba3a508c7c2fad813a7e94b488260 kept-0.8.1-history
29ee67283828cf7711b2d5a161cff9b7d4a3cf44 kept-0.8.1-history
99ab9e8e100463f9a36c71a2afd7baa0af150bb6 kept-0.8.1-history
aee922bce9ce585dbe0eaff44f736d2b089b1a70 kept-0.8.1-history
c0087d5d20cd110e0255f591169ae0c4c8c9f8fe kept-0.8.1-history
a3aa2569f08a2a30f9af12d158a5111a2def07be kept-0.8.1-history
1359c60a9fa9a8acb60e19e5d5760d0660906ee3 kept-0.8.1-history
d88f8f0b040dafc20291c4751c2c91f6cae4ee40 kept-0.8.1-history
aa0f8f213f6d74973b2bc19d271ca9fbff67a581 kept-0.8.1-history
6e14a17e88bbb6f93b5c9ad720ad58397ce455bb kept-0.8.1-history
0c5031dbc09e021d8762051c9b4e889c1c9327c1 kept-0.8.1-history
1c08a4fbc176dfc5446b43e57f810f6f570a45c4 kept-0.8.1-history
3e34ade105ef0d2918b7038bee92e0e0dd0f82f3 kept-0.8.1-history
6dd879b8e841503ad5d2c602a247a90a0f94183e kept-0.8.1-history
4bb74d836a1703d7decc8193a75b1cf2e01ef3ef kept-0.8.1-history
6639657b2414efe0301fbf059255c6305d2738a7 kept-0.8.1-history
959be339348bd728a231925c7a6bb053e1ea68db kept-0.8.1-history
353d995a733c2b57b04160cb3b6e40a401418a10 kept-0.8.1-history
70b2f66d2599355c2cb7ef9efba7e2a839e494e4 kept-0.8.1-history
cf8b5960761df332a05c1001f4d8781bfbc50ef5 kept-0.8.1-history
bd69e214678be99774c018a61f8b73de3a6f0ef9 kept-0.8.1-history
7b73e208352db20f03a4daf6d407704c9b9aafc7 kept-0.8.1-history
01e839961ecdb1f3fd0f3e557d47d015a6409446 kept-0.8.1-history
63f52d4f296a5a358afdbc051239fc2b687845eb kept-0.8.1-history
eebdb27a0e08e809a3aa382b713d5d32cb7a1ca5 kept-0.8.1-history
d7d3ecde8afefd9364e659051829282e6249839d kept-0.8.1-history
7e046c91ce3239b7ef59d215ba67231f36d194a6 kept-0.8.1-history
8d4173524fc76ac91e837841d74d5af057855fcf kept-0.8.1-history
08f57c0bab15eab9f2f79b69aca2fc2cfd182e72 kept-0.8.1-history
eb4837e44653273615e65146e602a6c371db4394 kept-0.8.1-history
26853fa6b15ce380cf0210c698ef69433b56adde kept-0.8.1-history
e6c1f8d7b6dcf4aa2a831b7a6c00b5921310456c kept-0.8.1-history
e225de134e09da6c9a54c3900627f7c65411b2b5 kept-0.8.1-history
566d28fe479cf034ac01d20c26437a05778b2907 kept-0.8.1-history
ea7559ad24354228ceb63cc05e7566c67bd6542d kept-0.8.1-history
5a5957fa3f65e340a4ce472a6ab27bb14eb026c5 kept-0.8.1-history
f41800347000fecb1d940bd93e602808f0914a2e kept-0.8.1-history
4785211c9ed8171a2a2f6f2c79d7008cbc50a75a kept-0.8.1-history
02d739ffb94e91529ea8e0e8720ab1bb43f16490 kept-0.8.1-history
44578c7296512b57384f3a5e3872bb908159718d kept-0.8.1-history
7fa60f574cf9ff3e7a4e866c763fa961c4d81b79 kept-0.8.1-history
ed2ff42d26d3540ee04b68fc92cf4cf62a63744a kept-0.8.1-history
4fc900cc21678362afed8d2fd2ed253acd296cf8 kept-0.8.1-history
8a2cfa4927f2ccf318df565391b3aeb567b237f0 kept-0.8.1-history
2315ad473d6a1e3b80992dd5ff875823259df7a7 kept-0.8.1-history
a48ac7a01eeb7be5a9fe56708e9a5f66c064eebe kept-0.8.1-history
85b5f40439403ce2505b4e3a1e6f6e03363700fa kept-0.8.1-history
68ba63608bfb41507b01f512de545c410c8fd1ef kept-0.8.1-history
0e76c397ea21d088d4d0c712e4577c019eaba59e kept-0.8.1-history
fe6a567bf63713ac7786ba702050812e77980c4b kept-0.8.1-history
0a62fa548a90d565cfb4933302dbc3faaad77fcf kept-0.8.1-history
dbf65222f89cc89ebd5ceed8704f5d52e2f5eaa5 kept-0.8.1-history
d39d8ae5dc4cbb07279e6ba9eda6f2c14e8b0e13 kept-0.8.1-history
d8465c5c039fb2794078caa9e05f7558a41bb8ed kept-0.8.1-history
9109279c742acd5fab93684693a049f0b240159d kept-0.8.1-history
dc0de4c31c304ff861a2b727c430b3f3a6c2a1d4 kept-0.8.1-history
787cd15bac9ba71d6f705221614ae971289291e1 kept-0.8.1-history
93e47dbe874b806d6a34400150685dfbb9a43068 kept-0.8.1-history
855e5037776c1349c87792abdcce629fcf07e8cb kept-0.8.1-history
f7a2ed8c8a4c172c07b331cc34ddcfb27cf235ee kept-0.8.1-history
f945c2cf8a1c48dd56f448c4f747848858d33212 kept-0.8.1-history
3769e01ca41a8112463e6f40594277735ca1e221 kept-0.8.1-history
501796b0ed15759127c2a5f415d31570cdee34f3 kept-0.8.1-history
ce7fd783e3bb29a0153188b31dac337ef1a9cc17 kept-0.8.1-history
ce040beff191d80d1577918a4a66f040a0e5d38f kept-0.8.1-history
e81da113fde21fe4b9e700ed57ee7f669729681e kept-0.8.1-history
b84839b8477ec9b54f6efc13b93829fcf67a7683 kept-0.8.1-history
7852d5024506916bff8d81cfcfeb680fae107308 kept-0.8.1-history
ba52d6f2f804f1af56050cd3a0b0b549ea51f8c2 kept-0.8.1-history
911a658d7ee6758e8fb4790cda842419fef3256e kept-0.8.1-history
c6060f6028ed9f156a3f4b7150ddc19a21f11c1c kept-0.8.1-history
abfdb233b7b5d7e1f6c15593a706faae0ee4ecc4 kept-0.8.1-history
0868c214fd5a64b6a66e4ccf7b59a29824d6303e kept-0.8.1-history
e605aa72e0ca886b63001cac2d7b86121d04bd88 kept-0.8.1-history
cd781e42de04e7a64f2fb777e48cec69641db29a kept-0.8.1-history
03f83f03340a06a6b03ea2ec967c15987bc3163f kept-0.8.1-history
d2c66daaf10553865861349e920113bcb48f66af kept-0.8.1-history
e28f8ece5ec67e502032c3084188c5c3593aea9c kept-0.8.1-history
cb454608a28a4167aac2d8674f027cf90d2de377 kept-0.8.1-history
7b2d968412d56f5796ec9d210875af4ae99bf22b kept-0.8.1-history
1243c26fee1397a03e0c0c10cd6e751bf7391814 kept-0.8.1-history
4b08126887d223156725b4146b1725fe9b426867 kept-0.8.1-history
9d27908697a319b9fd48bcb834d2fa4b20a0a4a9 kept-0.8.1-history
29eae08c7884e3c40b106f23296b4feec160dd1f kept-0.8.1-history
d49586f7bc6fb8649f19a5ff9e97bd0dff0d9e32 kept-0.8.1-history
6860c47cf7a804d1f083a97d5d3e1ec7de1ed0d8 kept-0.8.1-history
3ce1c9ff6120bd6aee517ae774cb7ad18996353f kept-0.8.1-history
e990b74e8ca34b8b673d5db73eade9b330a3a96e kept-0.8.1-history
45a316f14cdc8ddf8826e27d8901739de268d13d kept-0.8.1-history
2d4b1172acd7308341de2d025a8f151fe6c14aa2 kept-0.8.1-history
7b566fdae7d068795880827d1cda24a1cf696cd6 kept-0.8.1-history
53095008e2385588cc1d58a1109b2aad8c416c22 kept-0.8.1-history
f8165d5df4351f065708733c79eb58135ac7fbce kept-0.8.1-history
2d4007c5cd6a419e427084180a7f6ef66d5909b8 kept-0.8.1-history
1c3a4c523756d92d5c7644a9c36a5b577de1b426 kept-0.8.1-history
833419664604196d5b75ea083248b7314382193f kept-0.8.1-history
2e880b4f36019f33c0e86de3dfa3b24636ab9da7 kept-0.8.1-history
ddd71529d531e2095c4180c0bf95f317275d7f52 kept-0.8.1-history
a986cf29d9186ca6f2ddb7997b9756dfa0c83391 kept-0.8.1-history
2622db762cced829038a8b8e22484e9d624f49df kept-0.8.1-history
832bad20698f9b255cec6a0b6992381e24e4b24c kept-0.8.1-history
6cb27a4e37f015bbca108521b0a01e1e53e58a3f kept-0.8.1-history
aab554f0c2eb4d2ab429cf772e6265ec1cccc045 kept-0.8.1-history
6ad945df4ac0b6685a9debacc949273c12dfb74e kept-0.8.1-history
41ce92970dc3374f77759e2031429644cde50af3 kept-0.8.1-history
056c2843382da3ca48b1bed24ee51b26733c332a kept-0.8.1-history
4c5b18099596e590dc701f2ddd6f2e5f853daad8 kept-0.8.1-history
915a55ea7bf5e1d91c21f94f82c0222122c76820 kept-0.8.1-history
3a891dc144c66b8bf0c30d919ccae69750f7fbbb kept-0.8.1-history
4e625a2756e7763ebf59b469d46411e2ad452d16 kept-0.8.1-history
af2deec54242e57516593f116f89be02839e6eb9 kept-0.8.1-history
2539e95c96850e26cc61f601959e3d3499d53e68 kept-0.8.1-history
36a40c29fbd283acc74397ab7286abd441dcd138 kept-0.8.1-history
f709c4cc012aac39c068712811495794e1b5e665 kept-0.8.1-history
1d7f76939208e0d7f6e7c4b19f5659f2f171bca0 kept-0.8.1-history
f61569d1fa5fd946747a692aa1ce231c9a265713 kept-0.8.1-history
fee426fb73860a6d1661efeb58821dcbb1f80d31 kept-0.8.1-history
d377654f9d1fce4e14d8045bac641487e67e57dc kept-0.8.1-history
82619942fd5a16c4c171c0e2f8a857566443710f kept-0.8.1-history
c80227811cd7d066f2545d4c35e0dcec7c964a6b kept-0.8.1-history
99e5377924f2af7b0d8511f207a0ed108e7e0512 kept-0.8.1-history
684731797b1d92a1e635fe22ce76a3c73ccac6e4 kept-0.8.1-history
2801791df0ecdb84475ebeedd26ce049ebad2919 kept-0.8.1-history
6fc9a25f932551f415936d5b65ce0af7f1594163 kept-0.8.1-history
a9ffb3d78947d5f852e56275cac08f6d7b4a86ec kept-0.8.1-history
729b21e4f6a90a5b98928897749b5dbfc08b49dd kept-0.8.1-history
d77bb4c3c36ff8050886ab09e4dfed1169494eb4 kept-0.8.1-history
0ae2cd6ac966b363b4ec83ee1d3d8428845c8717 kept-0.8.1-history
f6a80b4920fb32b5623c3e188d49c1f43eb9f06a kept-0.8.1-history
82f5a15e1e3a3db54809a00fd1c828af91fdf641 kept-0.8.1-history
f1f66d9fc741f5bab57dab04ae7ec542f4db9bff kept-0.8.1-history
7e2f29a0abe23be24e9b15275335a4471450026f kept-0.8.1-history
105dd1b1197b08a97571444573bb385aa627ef57 kept-0.8.1-history
fb1d0214505382ea10c95be79b8d7317b1a095eb kept-0.8.1-history
da3e6ec92bc14825ab8092726226b0a5d13216cc kept-0.8.1-history
7ef93f79326f2caade6b16b0d0f20ef2abc4ab43 kept-0.8.1-history
1b8e611a25bb4d6b2186fb2a13346ae1de0374e5 kept-0.8.1-history
5ac13b02c170107bb26b1b11817b006be397223e kept-0.8.1-history
e75ab5b88b8aaf9422451932ec58c6a5104ab926 kept-0.8.1-history
e77f838d6e9a383281e132e055350afda9ddcc1b kept-0.8.1-history
4002a640a8809633cd12d0ca21a902795abd320d kept-0.8.1-history
f60b737750a82d1a21f7ad2ea1daa5981e6cc38a kept-0.8.1-history
f41d34f8021a5cfa3cf61b16fa0d0b05013160b0 kept-0.8.1-history
88912bf8fce7ddf5145852f1c9a24ca533fb2683 kept-0.8.1-history
8fcdfea7d0e675280a7d52b749ae85244ca2b300 kept-0.8.1-history
24bcb90aeaa25424323928d2a1e91c9a4240acb4 kept-0.8.1-history
2355e407038e798096474e146103543e5867ca6d kept-0.8.1-history
5e4fa0028da5305875ead2621651f6cd5d0b94ac kept-0.8.1-history
25aa72fde3d8a0f46c94a1579982bd6a97b4a240 kept-0.8.1-history
05740a91e3a32009a5975bf5864a123b5c197058 kept-0.8.1-history
df9a40146ec76bf682dbec33bc9495a5b9bca55c kept-0.8.1-history
53def89293adfe1a62c43ef46abe80a536e9ca49 kept-0.8.1-history
2fcc7139e340a4061bfd7aff9b02f4b2d5b0479b kept-0.8.1-history
3b0cfe652d00bf64608713ce6e5a4ad1714e0501 kept-0.8.1-history
21ec9b8a8805bc9c4e9243db512f10f54031e5b8 kept-0.8.1-history
e453c3afe8257c3658685532b91bd2f80e460d06 kept-0.8.1-history
8bfe1cee48e32b43d4cd2dd4a63c1164ba83045c kept-0.8.1-history
e3334049c55fb9fde7cc4c10c264d46e504b1d06 kept-0.8.1-history
3a201be7b1cd6e6fd6136278807e628b3341473c kept-0.8.1-history
f6097722b998ed3ffd130cd17132fc19835799ad kept-0.8.1-history
cba04c550cfe180acacca31ce7102f0e7e9e6e0c kept-0.8.1-history
683e2f123e4b36dcefeacb9bfd701865fbb0b3ef kept-0.8.1-history
361daafb1aaac427aaa058bfd20bd8a17e957bab kept-0.8.1-history
86f2dda8e282e59074bc2151bd5297e6bb831a48 kept-0.8.1-history
e53c4ea6385bb4122f42d2d1fdcc56e84a56be3e kept-0.8.1-history
1250bbe9817fbe6252d51368d7997be73522ae08 kept-0.8.1-history
3b95f7f2dc036a6fd965005d022c9f52c0311c0b kept-0.8.1-history
d831f808236c80a55da41ca1352d6b48e1af1eab kept-0.8.1-history
b496e499a640767d4c02dcd5f1758f312bd024b1 kept-0.8.1-history
bdf36d3cab07da0cd3ff2dc6284a8072dc79a05b kept-0.8.1-history
b7d314dffc333ea57d68214d2c2b36f2b6dd9eb0 kept-0.8.1-history
8752da04c30d76e489adee08fb36707632c7504b kept-0.8.1-history
41ca59151dc948966ed465519d7584c6fdb3d57d kept-0.8.1-history
29db621e1877b50d5c69fb6af205b0b42d14f9ab kept-0.8.1-history
472d77743682adff9cad62abee48d8b9154b3a04 kept-0.8.1-history
ebeb45098999e1c8a2492c5f5b4a2e7a1d609753 kept-0.8.1-history
e4b3c1e3cd69109999b800fb6eb3aec9cf3c4ef2 kept-0.8.1-history
d854fb294ae4e7ab130ffa4ba4e97f8d42b32004 kept-0.8.1-history
8e8931b4244b75379bab7c31122233147062448d kept-0.8.1-history
198d884e2f8509fab67db99a529c5cfacbc14018 kept-0.8.1-history
6d2623ab5f035f5955d01d41ad96d9b858c0cab6 kept-0.8.1-history
f4c7da17451dee254f5850330ce75efa8c1935cb kept-0.8.1-history
02f49072169eaac67deec749324156a446d33d24 kept-0.8.1-history
7d97ef7c0e50a486c9e096becc5c7787454d31a6 kept-0.8.1-history
8384433b85624e749f171665832d99dd0d569e48 kept-0.8.1-history
3fed5c1791bc05aa677a7fe9ee1edc0aeded87bc kept-0.8.1-history
c57a43e6869807ce07c825c0eac389765c7c3231 kept-0.8.1-history
f2d809d95a1992fe8a4162f6a03df063845e563c kept-0.8.1-history
02e36e1b0d47cfb780a81a2a7348bfdded713b5f kept-0.8.1-history
7c1ab3e1cb5ecd8a37609035bb788f764c796bf2 kept-0.8.1-history
30c65fd5a6dcb19e76f2c1ae73de70c3bd782938 kept-0.8.1-history
15172b2c0a8f91eef4a1859e7015b4d9dbf8e39d kept-0.8.1-history
08ecd6aad550c8160a01519ad76a88a90bd56ce5 kept-0.8.1-history
d839d05b1f68ccf6beb14b0ba436ae342a37d91a kept-0.8.1-history
64ad314cbc0aaf73b0b72148cf58f17c59ace4a2 kept-0.8.1-history
73344e9b1f6f306a35cd03752994650d30ced9be kept-0.8.1-history
c2b78d4953461cc0b625bfe8ce7108495c620758 kept-0.8.1-history
de45517d729811de0b9565eb7e5d55f5533c250c kept-0.8.1-history
82efd2c7e136b47677d03cc5fe9cf72c9b803653 kept-0.8.1-history
1f7ef153b2b884ef2844bdfce927f19bcf8c3ce0 kept-0.8.1-history
b094e4ac3b29cb175ee3c33eed2223d2ea7caf97 kept-0.8.1-history
cdfb47e84d852d6ebe4a4bb95ff63ace94da863a kept-0.8.1-history
cc8f1a453d1bca0147cc34e39d9e77b5c3b1afe1 kept-0.8.1-history
07a13e9418f6a881de21ffa7878bd0faf94a4f70 kept-0.8.1-history
4e55fb228c016cda5cd0c3bdd62d4aca8348a6d3 kept-0.8.1-history
43e22bdc25bb9bb00a16b9e5685e98836de080f3 kept-0.8.1-history
b4937621f4e5a045955074d0d64e163569556a2c kept-0.8.1-history
63f5aa66d5d14b07e390f962b7089693749436ab kept-0.8.1-history
c8d41f337ee063ff063697d7c23d4e1a191292b0 kept-0.8.1-history
f774ec8f6fb111ec0150df18ca28f8a2625b2efe kept-0.8.1-history
4722e8f3981770d8c9d30f1dad55a1fb69211845 kept-0.8.1-history
75369d439255bd34628e6208bab5ec254e82b832 kept-0.8.1-history
94c8b311781a3f35aae33bc5574a018986a4bb2f kept-0.8.1-history
9bbadf103a5d8ae34488211b91bc526f63784ab7 kept-0.8.1-history
c1442ed9021fe0a1fb13df05a092f2ba76bbc44b kept-0.8.1-history
acfd77f359dc238586826ff250d7924a762ced5e kept-0.8.1-history
31029e1584ac7b68b5fa9e3bdf68dd7660725f59 kept-0.8.1-history
e989d6c41196e039f409609c9e10d82784f80c9b kept-0.8.1-history
07a65af30afa08d9425f908d871b198e95bc2db5 kept-0.8.1-history
22561746866d5bc7a09e8a7fb75d83c14a6eaeda kept-0.8.1-history
664b86cf3495c8c87b61a031d6b440b8c93ba939 kept-0.8.1-history
bc7583ecbc4dd3b39acb1bf559234de19dbf6d01 kept-0.8.1-history
471b8d38bc92a1f995f4d40a94fe850b5145dfaf kept-0.8.1-history
bb2191817887995d497cb4eb7841dfb5246cc94c kept-0.8.1-history
c574df23723bf22cd023791d4656e652718ab14b kept-0.8.1-history
936e59e5d20054f68506a3be5b87d720899e1ead kept-0.8.1-history
d47c695c195c5e75d6e3f24d6245aeecc7a11fd6 kept-0.8.1-history
605b8c6604bd589a7c761ba5b89522214e418f41 kept-0.8.1-history
da5a06b8fe40d86ecd37662a9c4119632b4a1e34 kept-0.8.1-history
c7e3bdf11d5f570899468160a5033036e673bcde kept-0.8.1-history
d038076424bd64b3589257493ed2a3e71559fa60 kept-0.8.1-history
53202d4af5ebd054018f8d6afceb140af916b2dc kept-0.8.1-history
705f4f22e02b17990d401c836a8dc131733485a9 kept-0.8.1-history
c58cf357a57be807c46ee77a1008192de6c8a28f kept-0.8.1-history
3c5750422f51874316fb7e189c692419e5ff8820 kept-0.8.1-history
e47dbe13e7831f6ec80c20d9dd86f32aaf4b58b4 kept-0.8.1-history
e26dc87c35514a6602ba71f4489feb5e9cf5497b kept-0.8.1-history
0da27996c14f533a0a40dd63d14111728bbac266 kept-0.8.1-history
dd05963f45101887fe20bce402a8c0b6c8f20c4f kept-0.8.1-history
7923f6b9a423dc6a900aeacbaa2522d4822ff8a3 kept-0.8.1-history
ff4724695022e44c8db2a625d9ac1e146752c7ae kept-0.8.1-history
66aa92c277375958b62631f99adc37c82a03c4a9 kept-0.8.1-history
84568faaf4a59a6b5bf4694fc27430475f4d18dd kept-0.8.1-history
4b9c478eacbb54d28f0d2d7d9569bf2a7c54db12 kept-0.8.1-history
b75f3a8f1be9156bf5331e8540a4b3efef65310a kept-0.8.1-history
50dc5aec5caef5ccf26cd7d9abb0f1d172080e2f kept-0.8.1-history
6ddc70cc7a2d104eaf3302a13305d0453d9aa012 kept-0.8.1-history
22f1db89ea0ad82617e71b01748429c60dcd916a kept-0.8.1-history
973ac7160542973b8cdda951fbc2bb6fa4fd892b kept-0.8.1-history
9fac1f924db76cb108f6a7c6b8d0c6e4847a9608 kept-0.8.1-history
28e8153f931d884a698d944982cf9b83bfdd94de kept-0.8.1-history
18efe95f476a506005a00b422d8d70300038d217 kept-0.8.1-history
c158b1596266bf891f58f2ae377dc0682ae31c48 kept-0.8.1-history
3ace45cd0b642bb35caefae3e62c82948a203e76 ci
ac5c62a69b38a5a021a7685243986efb6380299c heat-core
db45c8229adc28e41e4b38f28f73f04b860e6e75 job-wakes
a2b58acd261a758e34916a8548c275f8d99136e4 msync-fixes
9222941b747a40ea6b5e3b44444a31e4af471a93 event-pool
57fa067ca0f17cbcd08d948dcf21c9c4b60cb093 spins
caa263b1b1b459dd88089232054da987bd887c45 sampler
7a574ad02ee4382c8ad6d80d11c898f5d5d1181b sampler
20e1e38e3c84d9610e629574d9e04deb4e53ef85 counters
ec62b6fa7ceb649d369d1d4be72a6add48057aac game-prio
ac673db23e4eada4848fea9b986a7b3dceabf591 apflg
3ffc1533b8d322ffd90c9747a1b569d814a20bb7 avx-hide
2aabe1f2b75c078c0ead14ac1920238d68911bc1 mach-ports
ede7845a7c8d2b6c7b26c8f74dd963f9af6df534 macdrv-options
bf8f509983c10e5b842eee98ff8b036ae9e45238 macdrv-surface
97aba04e198eb63a6619714e68ba8663272521bd macdrv-mouse-scale
51e79c128df523353ec3ce053d7d999e32ba0f79 macdrv-nativefs
315d718a592901c4f105ed405fad99e3aa1ff150 macdrv-nativefs
36557e305250168fc5ad801f75f6360f84a4f7cf macdrv-nativefs
79a7746f5e5c9179764644c852d3d8369abc469e macdrv-nativefs
6002afed817f440cf9f107f372df073673785363 macdrv-app-icon
ee79a65cf4a6f92c11e56b308026e9b21fe22f63 macdrv-app-identity
d78180dd5c61da75c68cd979fb0fd5d8e7e47361 macdrv-overlay
878eaf8689df617b189e69007bd36d024316b3d4 macdrv-physical-keyboard
0b041079fd77be8a10cd30037901939c2894ea9e macdrv-swtor-mouse
ff4e23f87c765dffbc9c748d989886082ac7c936 macdrv-swtor-mouse
099aae7956f92cf6a7c3194618a4fb7aedc4c133 macdrv-swtor-mouse
5cbe7184a85a11dd07014a69cc171c3f240383db macdrv-swtor-mouse
eb45c19f714137635b7f94b840e877755aa11f60 macdrv-swtor-mouse
17fe3bcce00e08e302c4fbbbfbf6fb6bd26ea9fd macdrv-cursor-scale
457128b230ccc2f8429f812a7e1139fad62045fb mmdevapi-sessions
0f4e1ca52998ae1d90845449a3201a0c1b3541fd d3dx9-swtor
38a8d449fa6d1bae21602a1ff2835fd6078d4307 d3dx9-swtor
74b025ede6a34fd010d8af9f95864f6086b2c2d7 d3dx9-swtor
4ea9ae2a3fd4e29db1d2f7f7e6ec2c99537464be steamclient
7ae1561e167b935f4efbad90efa3b6c00ea7582d macdrv-steam-overlay
c6dd665ff99577b32bcfd0ead732e8adf8eb2bba tests
151419294fc5903d6a5e60f125d1cb2a7fd7bc19 docs
2ad175fcf78bfe0216dc1fb57ee274ea2c1bf570 heat-core
5880b4e45a429f0cd992c418f13d2f15e1c5e41b msync-fixes
adf0f050c3fe2bc7d0947c2b7deff720f90839ee spins
888cb9cedee87473190be70424fd75650f489728 dlopen-fix
4dcd07ede0773019d20f97850932236ac53effdb job-wakes
9a355b6cd6df934366a336f4aef3d8199264c790 ci
81c920d704a3410597154a1b34dbeead999f8ac8 tests
```

```series-rules
.github/gw2/*.md docs
AGENTS.md docs
docs/* docs
.github/* ci
.depot/* ci
tests/gw2/* tests
dlls/ntdll/unix/heat.c heat-core
dlls/ntdll/unix/heat.h heat-core
dlls/ntdll/unix/heat_private.h heat-core
dlls/ntdll/Makefile.in heat-core
dlls/ntdll/unix/heatwake.c job-wakes
dlls/ntdll/unix/heatevc.h job-wakes
dlls/ntdll/unix/heatpool.c event-pool
dlls/ntdll/unix/heatspin.c spins
dlls/ntdll/unix/heatalert.h spins
dlls/ntdll/unix/heatsem.h spins
dlls/ntdll/unix/heatspin.h spins
dlls/ntdll/unix/heatprof.[ch] sampler
dlls/ntdll/unix/heatfex.h sampler
dlls/ntdll/unix/heathitch.h sampler
dlls/ntdll/unix/heatraw.h sampler
dlls/ntdll/unix/heatreq.[ch] counters
dlls/ntdll/unix/heatdl.h dlopen-fix
dlls/ntdll/unix/heatmach.h mach-ports
dlls/win32u/* win32u
dlls/winemac.drv/nativefs*.h macdrv-nativefs
dlls/winemac.drv/app_icon*.h macdrv-app-icon
dlls/winemac.drv/app_identity.h macdrv-app-identity
dlls/winemac.drv/overlay_window.h macdrv-overlay
dlls/winemac.drv/physical_keyboard.h macdrv-physical-keyboard
dlls/winemac.drv/swtor_mouse*.h macdrv-swtor-mouse
dlls/winemac.drv/cursor_scale*.h macdrv-cursor-scale
dlls/winemac.drv/steam_overlay.[ch] macdrv-steam-overlay
dlls/winemac.drv/macdrv_main.c macdrv-options
dlls/mmdevapi/* mmdevapi-sessions
dlls/d3dx9_36/* d3dx9-swtor
dlls/d3dx9_43/* d3dx9-swtor
dlls/dwrite/* dwrite-fonts
dlls/kernel32/* kernel32-toolhelp
dlls/gw2steamclient/* steamclient
configure steamclient
configure.ac steamclient
```

```series-order
mode greedy
ci
heat-core
job-wakes
msync-fixes
event-pool
spins
sampler
counters
game-prio
apflg
avx-hide
dlopen-fix
mach-ports
macdrv-options
macdrv-surface
macdrv-mouse-scale
macdrv-nativefs
macdrv-app-icon
macdrv-app-identity
macdrv-overlay
macdrv-physical-keyboard
macdrv-swtor-mouse
macdrv-cursor-scale
mmdevapi-sessions
d3dx9-swtor
dwrite-fonts
kernel32-toolhelp
steamclient
macdrv-steam-overlay
tests
docs
```

```series-skip
kept-0.8.1-history
```

```series-titles
ci CI: Build and compare my five files against Mach9 0.9.0
heat-core Heat core: The switch parser, the process filter and the hooks' shared state
job-wakes Job wakes: A semaphore release makes fewer wake calls, and can skip them without a waiter
msync-fixes msync: My fixes to athei's msync, without a switch
event-pool Event pool: Reuse the events GW2 creates and closes 2,500 times a second
spins Fast locks: Spin before lock, event and worker semaphore sleeps
sampler Sampler: The game thread by x86 address under FEX, with FEX's counters
counters Counts: Per-thread counters and the game thread's server requests by name
game-prio Game prio: Keep the game thread's Mach precedence above GW2's ABOVE_NORMAL job workers
apflg ARM64 flags: Preserve Apple hardware PF and AF in saved ARM64 flags behind WINE_HEAT_APFLG
macdrv-options Mac driver: The WINE_MACDRV_* switches, read in one place
macdrv-surface Launcher: Cocoa gets a copy of each frame, and no frame equal to the last
macdrv-mouse-scale Mac driver: A speed factor for the GameController mouse's counts
macdrv-nativefs Mac driver: Native fullscreen, the game's borderless window in a Space of its own
macdrv-app-icon Mac driver: The bundle's icon or a file's in place of the exe's
macdrv-app-identity Mac driver: The app's name and bundle for the Dock, Cmd+Tab and the menu
macdrv-overlay Mac driver: Click-through overlay windows with a clear Metal view
macdrv-physical-keyboard Mac driver: Keys by their position on a US keyboard
macdrv-swtor-mouse Mac driver: Mouse-look with a hidden cursor
macdrv-cursor-scale Mac driver: A program's own cursors at a larger size
tests Tests: The programs and the matrix under tests/gw2
docs Docs: AGENTS.md, the switch and hook lists, MOVING.md, SERIES.md and the ADRs
avx-hide ntdll: Hide x86 AVX on the shared page at prefix boot when requested
mach-ports ntdll: Serialize Mach port transfers to the wineserver
dlopen-fix ntdll: Block suspension during by-name unixlib lookup and unload
mmdevapi-sessions mmdevapi: Session notifications register and unregister instead of failing
d3dx9-swtor D3DX9: Cheaper effect calls for SWTOR on Mac
dwrite-fonts dwrite: Keep dot-named font families in custom collections
kernel32-toolhelp kernel32: Read our own modules without the wineserver
steamclient Steam: GW2's Steam library talks to the player's macOS Steam
macdrv-steam-overlay Mac driver: The overlay of the player's macOS Steam
```

## Rules

- A commit needs no line in `series-topics` when the rules place every path it changes. That
  covers the commit that adds this file, and later commits that only touch CI, tests or docs.
- Any other commit gets its line when the series is next rebuilt, and the build refuses one
  without it.
- The series branch is rebuilt under a new date, never rewritten.
- `gw2-on-mac` is never rewritten.
