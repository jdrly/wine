# My decisions for this fork

Each file records one decision of mine about this fork: what I decided, why, what follows from it,
what I rejected and where the record is. Issue numbers are in jdrly/gw2-on-mac unless a line names
another repository. Evidence lines that name my GW2 on Mac workspace are pointers to files that
aren't public.

The order is by number, not by date. 0015 and 0016 were decided on 2026-11-17 and landed first.
0001 to 0014 record older decisions and landed after them, backfilled from my notes, the night logs
and the issue threads. 0017 was the second half of 0015, split out when the backfill landed. A new
decision takes the next free number.

| ADR | Decided | Decision |
|---|---|---|
| [0001](0001-three-drop-in-files-on-athei-mach9-wine.md) | 2026-11-11 | The fork starts at Mach9 0.3.1's commit and builds three drop-in files, two since 0024, and a PE one as well since 0025 and another since 0036. A module of my own joined them with 0037. I don't build an engine. Nothing goes to athei or WineHQ. |
| [0002](0002-every-build-is-compared-with-the-engine-file-object-by-object.md) | 2026-11-11 | The baseline is held to the engine's file, and a patched build to the baseline per object through relocations. |
| [0003](0003-the-fork-builds-on-xcode-27-with-a-structural-gate.md) | 2026-11-12 | `macos-26` runners stopped coming, so the build moved to Xcode 27 and the byte gate became a structural one. Narrows 0002. |
| [0004](0004-every-change-is-off-unless-its-switch-is-set.md) | 2026-11-11 | Each change of behaviour is off unless its variable is set, and the heat switches act in `Gw2-64.exe` only. |
| [0005](0005-the-app-carries-the-heat-defaults-on-0.2.md) | 2026-11-11 and 2026-11-12 | The app's rows hold the defaults on 0.2: job wakes and the event pool on, fast locks and launcher frames off until I've played them. |
| [0006](0006-a-fix-to-athei-or-wine-code-has-no-switch.md) | 2026-11-11, widened 2026-11-13 | A fix to athei's or Wine's own behaviour is always on and acts in every process. The `wine` setting is its off switch. |
| [0007](0007-a-wait-all-that-puts-an-object-back-wakes-its-waiters.md) | 2026-11-16 | athei's put-back made no wake. Mine does, always on. |
| [0008](0008-the-heat-dump-is-written-to-a-temp-file-and-renamed.md) | 2026-11-16 | The dumper writes `heat-<pid>.log.tmp` and renames it, so no reader finds a cut log. |
| [0009](0009-mutexall-stops-at-a-count-only-under-my-ntdll.md) | 2026-11-16 | The engine's runs keep 20 s to show the bug. Mine stop at 20,000 wait-alls. |
| [0010](0010-msync-sleep-timing-stays-at-the-call-sites.md) | 2026-11-16 | Moving the timing into `ulock_wait` would change the wake order under `skip`, so it stays. |
| [0011](0011-the-move-to-wine-11.22-waits-for-a-mach9-release.md) | 2026-11-13, planned 2026-11-16 | I take athei's rebase as the base. The trial runs on his first Mach9 release on 11.22, the move on his second. |
| [0012](0012-a-pull-request-runs-only-the-tests-its-change-can-reach.md) | 2026-11-16 | Tests are selected by the files a change can reach. No early stop at the first red block. Narrowed by 0015 and 0016, and the selection replaced by 0032. |
| [0013](0013-a-push-repeats-the-tests-only-when-no-green-pull-request-ran-them.md) | 2026-11-12, guarded 2026-11-16 | A push skipped the matrix only when a green pull request ran on the same tree. I removed the skip in #323 and restored it with more checks in 0028. |
| [0014](0014-the-project-rules-that-bind-this-fork.md) | recorded 2026-11-17 | The project-wide rules in a sentence each, pointing to the workspace ADRs. |
| [0015](0015-a-pull-request-that-changes-only-docs-skips-the-tests.md) | 2026-11-17 | A pull request that changes only docs runs the smoke test. Since #323 it builds nothing, and any change under `tests/gw2` or `.github` sets `TESTS` again. |
| [0016](0016-the-tests-run-as-three-lanes.md) | 2026-11-17 | The tests run as three lanes side by side, and block 7 goes with the window steps. Block 7 is gone since 0024, and the lanes are cut anew in 0032. Since 0039 they run one after the other in the build job. |
| [0017](0017-a-pull-request-whose-head-is-behind-stops-at-once.md) | 2026-11-17 | A pull request whose merge tree differs from its head's fails in its first minute and asks for a rebase. |
| [0018](0018-the-wake-skip-decides-by-msync-reference-count-alone.md) | 2026-11-17 | The wake skip decides by msync's reference count and my own sleepers, without the private mark. The put-back never skips. |
| [0019](0019-a-pull-request-configures-from-kept-answers.md) | 2026-11-17 | A pull request's configure starts from `config.cache` kept under a key that names its inputs. A push asks everything again, fails if its answers differ, and fills the cache. |
| [0020](0020-no-suspend-inside-dyld-and-no-virtual-mutex-across-dlopen.md) | 2026-11-19 | ntdll's own `dlopen`, `dlsym` and `dlclose` of unix libs run with the server's signals blocked, and `load_builtin_unixlib` drops `virtual_mutex` for `dlopen`. Steam's web helper deadlocked on both. |
| [0021](0021-upstream-picks-ahead-of-the-engine-have-no-switch.md) | 2026-11-26 | athei's AutoFill fix and WineHQ's yield, sleep and Rosetta changes come in as unchanged picks, always on, like the fixes of 0006. |
| [0022](0022-the-yield-timer-wraps-swtch-in-sync-c.md) | 2026-11-26 | My yield timer moves into the macOS branch around `swtch()`, in `sync.c`, and `yield` stops counting sleeps above 0. |
| [0023](0023-game-plus-halfworkers-splits-the-job-workers-in-one-session.md) | 2026-11-26 | `WINE_HEAT_SPIN`'s scope `:game+halfworkers` lets every other ABOVE_NORMAL thread spin, numbered by its first wait, and each thread's row says `spin 1` or `0`, so one session compares the two halves. |
| [0024](0024-win32u-and-the-mac-driver-calls-are-dropped.md) | 2026-11-27 | My `win32u.so` and the Mac driver's four call switches go, code, switches and tests. The `macdrv` archive has `winemac.so` alone. |
| [0025](0025-mmdevapi-dll-is-a-third-file-and-a-pe-one.md) | 2026-11-27 | My `mmdevapi.dll`, an ARM64X PE file, is a third file: session notifications register instead of failing, for Blish HUD. Checked by `pe.zsh`, published as `mmdevapi-arm64-<commit>`. |
| [0026](0026-native-fullscreen-is-a-registry-option-ported-from-swtor.md) | 2026-11-30 | SWTOR on Mac's native fullscreen comes over with its registry option `NativeFullscreen`, the one switch of mine that isn't a variable. Windowed Fullscreen qualifies, and Fullscreen when no real mode is set. |
| [0027](0027-hide-avx-at-prefix-boot.md) | 2026-12-14 | I read `WINE_HEAT_NO_AVX` at prefix boot so I can hide AVX on the shared page and keep its clocks live. |
| [0028](0028-i-check-the-jobs-before-skipping-the-push-tests.md) | 2026-12-16 | I skip the engine lanes on a push only after checking the paths, the tree, its ancestry and the jobs of one green pull request run. |
| [0029](0029-the-monitor-can-start-below-the-camera-housing.md) | 2026-12-23 | With the registry option `MonitorBelowHousing` the monitor and its modes leave out the strip beside a camera housing, as a fullscreen Space does. A window that insists on another rect leaves the Space. |
| [0030](0030-the-application-icon-can-be-the-bundles-or-a-files.md) | 2026-12-23 | `WINE_MAC_APP_ICON` keeps the icon of the process's bundle or takes a file's, in place of the exe's Windows icon. A file without an image falls back to the exe's. |
| [0031](0031-the-app-name-and-bundle-reach-launchservices-before-the-dock.md) | 2026-12-23 | `WINE_MAC_APP_NAME`, `WINE_MAC_APP_BUNDLE` and `WINE_MAC_APP_BUNDLE_ID` reach LaunchServices before the process gets its Dock tile, so macOS can show the game's name in place of `wine`. |
| [0032](0032-a-pull-request-builds-and-tests-only-the-file-it-reaches.md) | 2026-12-24 | A pull request that reaches one of my files builds and tests that one, from a base build a push cached. Shared files, pushes and a nightly run do everything, and only a full run lets a push skip its lanes. |
| [0033](0033-layered-overlay-click-through-and-alpha.md) | 2026-12-24 | A top-level window with both `WS_EX_LAYERED` and `WS_EX_TRANSPARENT` lets the mouse through and gives its process no Dock tile, and its Metal view shows what is below. A topmost one floats only while a Wine process is frontmost. There is no switch, and other windows stay as they are. |
| [0034](0034-keys-by-us-position-are-a-registry-option-from-swtor.md) | 2026-12-24 | SWTOR on Mac's registry option `PhysicalKeyboard` comes over: a key has the virtual-key code and the name of its position on a US keyboard, and types what the layout has there. GW2 on Mac doesn't set it. |
| [0035](0035-mouse-look-with-a-hidden-cursor-is-a-registry-option-from-swtor.md) | 2026-12-24 | SWTOR on Mac's registry option `RawMouseWhenCursorHidden` comes over: while a program hides the cursor, the Mac's stands still and the program gets the mouse's own movement, and `SetCursorPos` doesn't wait for the main thread. GW2 on Mac doesn't set it. |
| [0036](0036-d3dx9-43-for-swtor.md) | 2026-12-24 | My `d3dx9_43.dll`, an ARM64X PE file, is a fourth file, for SWTOR on Mac: cheaper effect calls, and no upload for a parameter set to the value it holds. It has no switch, since the file is one, and GW2 on Mac doesn't install it. |
| [0037](0037-gw2steamclient-is-a-module-of-my-own.md) | 2026-12-25 | `gw2steamclient`, an ARM64X DLL with an arm64 unix side, answers GW2's Steam library with the player's macOS Steam, on one native thread and only after a check of Valve's signature. The engine has no such module, so nothing compares it. It has no switch, since nothing loads it until the registry names it. |
| [0038](0038-steams-overlay-loads-before-appkit-behind-a-switch.md) | 2026-12-25 | With `WINE_MAC_STEAM_OVERLAY=1` the Mac driver loads the overlay of the player's own Steam before AppKit starts, after the checks `gw2steamclient` makes. Without it nothing of Steam's is touched, and a failed check leaves the game without the overlay. |
| [0039](0039-the-engine-tests-run-on-the-build-runner.md) | 2026-12-25 | The engine tests run in the build job, one lane after the other, so a run waits for one `xcode-27` runner and not for four. `tested.py` reads the lanes from that job's steps, and Publish wants proof of all three. |
| [0040](0040-ci-runs-on-depot-macos-27.md) | 2026-12-25 | GitHub had no `xcode-27` runner for me three times in a row, so my CI runs on Depot, on `depot-macos-27`, with the structural gate. GitHub's copy of the workflow starts by hand only. Every push runs the full lanes, since Depot's checks don't prove that a pull request did. |
