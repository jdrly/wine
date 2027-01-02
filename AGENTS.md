# jdrly/wine agent guidance

This fork belongs to GW2 on Mac, my app for Guild Wars 2 on Apple Silicon, and to SWTOR on Mac. Its branch `gw2-on-mac`
(the default) carries my changes to six files of athei's arm64 Wine, the engine of Mach9:
`ntdll.so`, `winemac.so` and the PE files `mmdevapi.dll` (`docs/gw2/adr/0025`), `d3dx9_43.dll`
(`docs/gw2/adr/0036`), `dwrite.dll` (`docs/gw2/adr/0043`) and `kernel32.dll` (`docs/gw2/adr/0045`). My app drops the first two into Mach9's engine in place of its own, and
doesn't install the third yet. The fourth is for SWTOR on Mac, and GW2 never loads it.
No app installs the fifth yet, nor the sixth, which is for SWTOR on Mac. Beside them
it builds a module the engine doesn't have, `gw2steamclient.dll` and `.so`, which connects GW2 to the
player's macOS Steam (`docs/gw2/adr/0037`). My app doesn't install it yet. Up to
2026-11-27 there was a `win32u.so` as well (`docs/gw2/adr/0024`). The branch starts at athei/wine
`c8d00efb0e1` (wine-12.0-rc3-240), the commit Mach9 0.9.2's engine was built from, which
`.depot/workflows/gw2.yml` names as `BASE_COMMIT`. My earlier bases were `5f1357d9069` (Mach9 0.9.0),
`ba2c1c0c41e` (Mach9 0.8.1), `af7a71d3524` (Mach9 0.7.0), `501796b0ed1` (Mach9 0.4.0) and `53def89293a` (Mach9 0.3.1).

- Nothing goes to athei's repositories or to WineHQ: no pull request, issue, comment or mail from
  this fork's work. The changes here are AI-written. A finding upstream should hear about goes to
  me, and I decide.
- Every AI-written commit says so in its body.
- Issues are disabled here. The tracker is jdrly/gw2-on-mac, with the labels `area:wine` (ntdll,
  wineserver, the heat counters and switches), `area:mac-driver` (the Mac driver and win32u) and
  `area:build` (the build and CI).
- Work branches off `gw2-on-mac` as `<type>/<issue>-<slug>` (`feat`, `fix`, `refactor`, `docs`)
  and comes back through a squashed pull request except for engine moves, which I merge without
  squashing (`.github/gw2/MOVING.md` §3b). Nobody pushes to `gw2-on-mac` directly. Commit
  subjects read `Area: What it does`, and the body names the issue as `Refs jdrly/gw2-on-mac#<issue>`.

## Two apps share this branch

GW2 on Mac and SWTOR on Mac both build on `gw2-on-mac`, at least through Mach9 v0.9.0
(`docs/gw2/adr/0041`, which also says what would split it). Each pull request names its class in its body:

- `engine-fix`: corrects what is wrong for any program. It has a test that fails on the engine's own file
  and says why it is right for both games.
- `gated`: off unless a variable, a registry value or a rule for an exe turns it on, and tested unset, on
  and in another process.
- `module`: a DLL of its own that no app installs unless it pins it.

`ntdll.so` and `winemac.so` get no code for one game or addon without a switch. After v0.9.0 no shared
file compiles a game module's source. When a game needs a fix without the commits after its pin, it gets
`hotfix/<game>-<version>`, cut from the pin, and the fix goes to `gw2-on-mac` too.

## Builds and tests

Paid CI is for public releases and the archives the apps pin (`docs/gw2/adr/0041`).
`.depot/workflows/gw2.yml` runs on `depot-macos-27` and starts by hand only, after my go:

```sh
depot ci dispatch --org jhrqfkmrdn --repo jdrly/wine --workflow gw2.yml --ref <branch> \
  --input scope=<auto|full|winemac|mmdevapi|d3dx9|dwrite|kernel32|steamclient|winemac+steamclient|ntdll> [--input publish=true]
```

The workflow's header says what each scope does. `.github/workflows/gw2.yml` is its copy for GitHub's
runners. A change to one goes into the other, or Lint fails.
`depot ci run list --org jhrqfkmrdn --repo jdrly/wine` lists the runs. One run at a time, and never one to
find out whether something builds.

`.github/workflows/lint.yml` runs for free on each pull request and push. Before a push, run the same
checks here: `.github/gw2/lint.sh <dir>`, where `<dir>` keeps its downloads, or only some of them with
`lint.sh <dir> <check>...`. They need Linux, but neither Wine nor Steam.

When an app moves its pin, the new commit goes into `.github/gw2/protected-pins.txt`, or Publish deletes
its archives once 30 newer ones exist. When a pull request landed with a path that no rule of
`docs/gw2/SERIES.md` places, the next one adds its commit to `series-topics`.

Development builds and tests run on my M5 Max, one session at a time:

- Builds: `.github/gw2/wine.zsh`, whose header has the variables for a local one. It uses `ccache`
  automatically when it is on `PATH` (shared host `CCACHE_DIR`, opt out with `WINE_NO_CCACHE=1`).
- Tier A needs no desktop and runs freely: `compare.py`, and `tests/gw2/ntdll.zsh`, `d3dx9.zsh`,
  `mmdevapi.zsh`, `dwrite.zsh`, `kernel32.zsh` and `steamclient.zsh`, with the work folder in `$TMPDIR`. They go through `run.zsh`,
  which takes only prefixes of its own there and ends only what it started. `steamclient.zsh` tests a Mac
  without Steam, so it waits until mine isn't running.
- Tier B is `tests/gw2/winemac.zsh`. It takes the front, clicks and switches Spaces, so it needs my
  explicit go or a time I leave the Mac alone.

A local build is never published, and a check that didn't run is pending, not passed.

A new test goes into the script of the file it tests, `tests/gw2/winemac.zsh`, `ntdll.zsh` (or
`matrix.zsh`), `mmdevapi.zsh`, `d3dx9.zsh`, `dwrite.zsh`, `kernel32.zsh` or `steamclient.zsh`, and leaves `gw2.yml` alone, since `auto` runs everything after a change to that.
A new file under `tests/gw2` needs a row in `.github/gw2/scope.py`'s table. Without one the scope `auto`
runs everything. `python3 -I .github/gw2/scope.py files <path>...` says what `auto` would run for a
change.

## Keep verification lean

Fix real review findings directly without padding the pull request with bloated regression tests
for trivial or obvious fixes — add a test only when it catches a real failure mode the existing
suite misses. Don't run multi-round benchmarks on trivial or non-performance changes (build, CI,
cleanup or docs deltas need no benchmark passes).

## Where my code goes

My code lives in files of my own: `dlls/ntdll/unix/heat*.{c,h}`,
`dlls/winemac.drv/gcmouse_scale.h`, `surface_frame.h`, `nativefs*.h`,
`app_icon*.h`, `app_identity.h`, `overlay_window.h`, `physical_keyboard.h`, `cursor_scale*.h`, `steam_overlay.[ch]`, `swtor_mouse*.h`, `dlls/mmdevapi/sessionnotify.h`, `dlls/d3dx9_36/swtor_d3dx9.h`, `dlls/d3dx9_36/swtor_eval.h`, `dlls/d3dx9_36/swtor_manager.h`, `dlls/d3dx9_36/swtor_batch*`, `dlls/gw2steamclient/`, `tests/gw2/`, `.github/gw2/`, `docs/gw2/` and the workflow.
An upstream file gets a narrow hook, a call into a function of mine, with a comment that names the
issue.
Every line of mine in an upstream file is a possible conflict at the next rebase.
`.github/gw2/UPSTREAM.md` lists them, and a change that adds or removes one changes its row.

Every change in behaviour sits behind a switch, an environment variable that is off unless set and
read once. `.github/gw2/SWITCHES.md` lists them, and Lint fails when it misses one the sources read.
The five exceptions are in the Mac driver, behind registry values: native fullscreen,
`NativeFullscreen`, which SWTOR on Mac's driver reads too (`docs/gw2/adr/0026`), the monitor
below a camera housing, `MonitorBelowHousing` (`docs/gw2/adr/0029`), SWTOR on Mac's keys by their
US position, `PhysicalKeyboard` (`docs/gw2/adr/0034`), its mouse-look with a hidden cursor,
`RawMouseWhenCursorHidden` (`docs/gw2/adr/0035`), and its larger cursors, `CursorScale` with
`CursorScaleFilter` (`docs/gw2/adr/0044`). A click-through overlay window
has neither: the window's own styles turn it on (`docs/gw2/adr/0033`). My `d3dx9_43.dll` has none
either: only SWTOR on Mac installs it, and its scene scale follows d9mt's own `D9MT_SCENE_SCALE`
(`docs/gw2/adr/0036`). Nor has gw2steamclient, which nothing loads until the registry names it
(`docs/gw2/adr/0037`).
A fix to athei's or Wine's code without a switch goes into `UPSTREAM.md`'s second table.

## Read on

- the header of `.depot/workflows/gw2.yml`: its inputs and what the two gates mean
- the header of `tests/gw2/matrix.zsh`: the test matrix, and `tests/gw2/ntdll.zsh`'s: its two lanes
- `.github/gw2/MOVING.md`: moving to another Mach9 release
- the GW2 on Mac workspace's `AGENTS.md` and `docs/research/`: the project's rules and measurements

Comments, commit messages and documents here are in my first person, in plain words.
