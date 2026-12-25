# jdrly/wine agent guidance

This fork belongs to GW2 on Mac, my app for Guild Wars 2 on Apple Silicon. Its branch `gw2-on-mac`
(the default) carries my changes to four files of athei's arm64 Wine, the engine of Mach9:
`ntdll.so`, `winemac.so` and the PE files `mmdevapi.dll` (`docs/gw2/adr/0025`) and `d3dx9_43.dll`
(`docs/gw2/adr/0036`). My app drops the first two into Mach9's engine in place of its own, and
doesn't install the third yet. The fourth is for SWTOR on Mac, and GW2 never loads it. Beside them
it builds a module the engine doesn't have, `gw2steamclient.dll` and `.so`, which connects GW2 to the
player's macOS Steam (`docs/gw2/adr/0037`). My app doesn't install it yet. Up to
2026-11-27 there was a `win32u.so` as well (`docs/gw2/adr/0024`). The branch starts at athei/wine
`ba2c1c0c41e` (wine-12.0-rc2-99), the commit Mach9 0.8.1's engine was built from, which
`.depot/workflows/gw2.yml` names as `BASE_COMMIT`. My earlier bases were `af7a71d3524`
(Mach9 0.7.0), `501796b0ed1` (Mach9 0.4.0) and `53def89293a` (Mach9 0.3.1).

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

## Builds and tests run on Depot's runner only

Depot CI runs `.depot/workflows/gw2.yml` on `depot-macos-27` (`docs/gw2/adr/0040`), and a macOS minute
there costs money. `.github/workflows/gw2.yml` is its copy for GitHub's runners and starts by hand only.
A change to one goes into the other, or Lint fails. `depot ci run list --org jhrqfkmrdn --repo jdrly/wine`
lists the runs.

GitHub disabled this fork's workflows once for wasted compute. A pull request that reaches only one
of my four files, or only gw2steamclient, builds and tests that one (`docs/gw2/adr/0032`). One that
reaches two, or a shared file, runs everything, as every push and the nightly run do. So: one run at a time, one push per
pull request, each push after my go, and never a push to find out whether something builds. Locally you can run `actionlint`, `shellcheck`,
`zsh -n` on the scripts, `python3 -I -m py_compile` on the Python and
`python3 -I .github/gw2/heatreq.py check include/wine/server_protocol.h dlls/ntdll/unix/heatreq.h`.
gw2steamclient's fixtures, `tests/gw2/steamclient/run.sh`, which test the Mac driver's `steam_overlay.c` too, run locally on Linux without Wine or Steam. `.github/gw2/wine.zsh build` uses `ccache` automatically
when it is on `PATH` (shared host `CCACHE_DIR`, opt out with `WINE_NO_CCACHE=1`).
Don't run `tests/gw2/run.zsh`, or `winemac.zsh`, `ntdll.zsh`, `mmdevapi.zsh`, `d3dx9.zsh`,
`steamclient.zsh` and `matrix.zsh`, which call it, anywhere but the runner. At its end it kills every process it takes
for the run's leftovers, and on a shared machine that can be another session's.

A new test goes into the script of the file it tests, `tests/gw2/winemac.zsh`, `ntdll.zsh` (or
`matrix.zsh`), `mmdevapi.zsh`, `d3dx9.zsh` or `steamclient.zsh`, and leaves `gw2.yml` alone, since a change to that runs everything.
A new file under `tests/gw2` needs a row in `.github/gw2/scope.py`'s table. Without one its pull
requests run everything. `python3 -I .github/gw2/scope.py files <path>...` says what a change would
run, and `scope.py --self-test` and `tested.py --self-test` run locally too.

## Keep verification lean

Fix real review findings directly without padding the pull request with bloated regression tests
for trivial or obvious fixes — add a test only when it catches a real failure mode the existing
suite misses. Don't run multi-round benchmarks on trivial or non-performance changes (build, CI,
cleanup or docs deltas need no benchmark passes).

## Where my code goes

My code lives in files of my own: `dlls/ntdll/unix/heat*.{c,h}`,
`dlls/winemac.drv/gcmouse_scale.h`, `surface_frame.h`, `nativefs*.h`,
`app_icon*.h`, `app_identity.h`, `overlay_window.h`, `physical_keyboard.h`, `steam_overlay.[ch]`, `swtor_mouse*.h`, `dlls/mmdevapi/sessionnotify.h`, `dlls/d3dx9_36/swtor_d3dx9.h`, `dlls/gw2steamclient/`, `tests/gw2/`, `.github/gw2/`, `docs/gw2/` and the workflow.
An upstream file gets a narrow hook, a call into a function of mine, with a comment that names the
issue.
Every line of mine in an upstream file is a possible conflict at the next rebase.
`.github/gw2/UPSTREAM.md` lists them, and a change that adds or removes one changes its row.

Every change in behaviour sits behind a switch, an environment variable that is off unless set and
read once. `.github/gw2/SWITCHES.md` lists them, and Lint fails when it misses one the sources read.
The four exceptions are in the Mac driver, behind registry values: native fullscreen,
`NativeFullscreen`, which SWTOR on Mac's driver reads too (`docs/gw2/adr/0026`), the monitor
below a camera housing, `MonitorBelowHousing` (`docs/gw2/adr/0029`), SWTOR on Mac's keys by their
US position, `PhysicalKeyboard` (`docs/gw2/adr/0034`), and its mouse-look with a hidden cursor,
`RawMouseWhenCursorHidden` (`docs/gw2/adr/0035`). A click-through overlay window
has neither: the window's own styles turn it on (`docs/gw2/adr/0033`). My `d3dx9_43.dll` has none
either: only SWTOR on Mac installs it, and its scene scale follows d9mt's own `D9MT_SCENE_SCALE`
(`docs/gw2/adr/0036`). Nor has gw2steamclient, which nothing loads until the registry names it
(`docs/gw2/adr/0037`).
A fix to athei's or Wine's code without a switch goes into `UPSTREAM.md`'s second table.

## Read on

- the header of `.depot/workflows/gw2.yml`: what each job does and what the two gates mean
- the header of `tests/gw2/matrix.zsh`: the test matrix, and `tests/gw2/ntdll.zsh`'s: its two lanes
- `.github/gw2/MOVING.md`: moving to another Mach9 release
- the GW2 on Mac workspace's `AGENTS.md` and `docs/research/`: the project's rules and measurements

Comments, commit messages and documents here are in my first person, in plain words.
