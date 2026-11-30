# Native fullscreen is a registry option, ported from SWTOR on Mac

Decided 2026-11-30. Status: accepted.

SWTOR on Mac's Mac driver can move the game's borderless window that covers one screen into a
fullscreen Space of its own, so Cmd-Tab, Mission Control and Space swipes treat it as a Mac game
(jdrly/swtor-on-mac#127, `patches/winemac-native-fullscreen.patch`). GW2 on Mac gets the same in
the hotfixes 0.2.2.1 and 0.1.4.1 (jdrly/gw2-on-mac#422, #423, #424). The port keeps the patch's
behaviour and its `NATIVEFS:` lines, and its option: `NativeFullscreen`, read by the driver from
`HKCU\Software\Wine\AppDefaults\<exe>\Mac Driver` or `HKCU\Software\Wine\Mac Driver`, off unless
set, read once when the driver starts. My app writes it for `Gw2-64.exe` only, as SWTOR on Mac's
writes it for `swtor.exe`.

That makes it the one change of mine whose switch is a registry value and not an environment
variable, an exception to ADR 0004. One option in both apps keeps the two drivers' code and the
two apps' settings the same, and the Mac driver reads all its own options from that key, per
program.

## Consequences

- The topic is `macdrv-nativefs` in `docs/gw2/SERIES.md`. The decision is
  `dlls/winemac.drv/nativefs.h`, plain C with no Wine or Cocoa type. The window's side is
  `nativefs_window.h`, which `cocoa_window.m` includes at file scope, and `nativefs_methods.h`,
  which it includes inside `@implementation WineWindow`. The hooks in `cocoa_window.m`,
  `cocoa_app.m`, `cocoa_app.h` and `macdrv_main.c` are listed in `.github/gw2/UPSTREAM.md`. Each
  is a call into those files, or in `cocoa_app.m` one short method, after a test of
  `native_fullscreen`, so with the option unset no
  new path runs. `compare.py patched` holds every object without a changed input to the base
  build's. Touched are `cocoa_window.o`, `cocoa_app.o`, `macdrv_main.o` and the objects that
  include `cocoa_app.h`, which gains one declaration and no code. Which functions changed is the
  fork report's listing, which the pull request names: the hooked ones and the new ones. The
  names aren't a gate.
- `.github/gw2/SWITCHES.md` names the option apart from its table. Lint reads `getenv` calls, and a
  build's `switches:` line in `VERSION` names variables, so neither knows it. My app knows the
  option from the fork commit it pins.
- `tests/gw2/native/nativefs.zsh` runs SWTOR's decision test on the runner, with the two broken
  stubs that have to fail it. `tests/gw2/fullscreen.c` is the window test: a popup covering the
  monitor, with the option set and unset, under the engine with my winemac.so. On GitHub's runner
  no Wine process becomes the active application by itself (the first run, 2026-11-30, had Finder
  in front and no `enter` line), so `tests/gw2/native/activate.m` sends it the activate Apple
  event first. If the runner refuses that, the step warns, and the `enter` to `exited` lines are a
  check on my Mac.
- What differs from SWTOR's patch, because Wine 11.21's Mac driver differs from CrossOver 26.3's:
  - No hunks for raw mouse-look. SWTOR's came from its own mouse patches, which stop on a window
    off the active Space. athei's GameController mouse sends to the target window wherever it is.
  - Display changes reach the windows from athei's CGDisplay reconfiguration callback
    (`cgDisplay:wasReconfiguredWithFlags:`), which only real reconfigurations call. SWTOR's driver
    filtered EDR noise out of `applicationDidChangeScreenParameters:`, which this driver doesn't
    have.
  - The Space's presentation options keep the cursor location assistance bit, which athei's
    `window:willUseFullScreenPresentationOptions:` adds to every native full screen, and after a
    transition the controller sets that bit again, as athei's own exit does.
  - The frame Wine hears after the window leaves is `wine_fractionalFrame`, as athei's
    `windowDidResize:` posts it.
  - SWTOR's last hunk in `windowDidResize:` is left out: the two early returns before it leave
    `nfsOwnsFrame` false there.

## GW2's two fullscreen modes against the decision

The decision doesn't know the game's mode. It asks two things of the window: does Wine's last
request make it borderless and cover exactly one screen, and are the displays captured. The Mac
driver captures them to set a real display mode (`setMode:forDisplay:` in `cocoa_app.m`), and for
any window covering a screen when its own option `CaptureDisplaysForFullscreen` is set, which is
off unless set. A captured display logs `skipped (displays captured)` and leaves the window as it
is today.

- **Windowed Fullscreen.** The game's own borderless window covers the monitor, and no mode is
  set. It qualifies.
- **Fullscreen.** It qualifies when the window ends borderless over one screen and no real mode
  was set. Which path gets it there, the logs I have don't show. If the game goes through DXGI's
  `SetFullscreenState`, my DXMT fork's `EnterFullscreenMode` (`src/d3d11/d3d11_swapchain.cpp`)
  has `ChangeDisplayMode` pick the output's closest supported mode, to the swap chain's size with
  `DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH`, else to the desktop's, and `wsi::setMonitorDisplayMode`
  sets nothing when that is the current mode. `wsi::enterFullscreenMode` then takes
  `WS_OVERLAPPEDWINDOW` out of the style and makes the window topmost over the monitor's rect, so
  at the display's own mode it qualifies, and at any other the displays are captured and it
  doesn't. But the dev.4 session's closest-mode lines come before GW2's DXGI initialization, and
  its log has no `Setting display mode` line, which DXMT prints even for a mode it then skips: so
  GW2 may size its window itself, and the same two questions decide. With `EmulateModeset`=`Y`
  win32u answers mode sets without the driver, so nothing is captured, and whether the window
  then covers a screen exactly is for a session to show. My app writes `N`. DXMT's
  `dxgi.handleAltTab` is off unless set, so Cmd-Tab doesn't make DXMT leave a fullscreen state.

## Alternatives I rejected

- **A `WINE_MACDRV_NATIVEFS` variable**, as ADR 0004 has it for every other change. It would split
  the option between my two apps' drivers, and my app would have to write a compatdb rule's `env=`
  where SWTOR on Mac's writes a registry value.
- **The patch's code inline in `cocoa_window.m`**, as SWTOR on Mac carries it. Some 650 lines in an
  upstream file would each be a possible conflict at the next rebase (`AGENTS.md`).

## Evidence

- jdrly/gw2-on-mac#422. jdrly/swtor-on-mac#127 (`ba7ff73e`) and its design,
  `research/nf-2026-11-14/DESIGN.md` in my swtor-mac-proper workspace.
- My DXMT fork's `gw2-on-mac` at `3c6a5a9`: `src/d3d11/d3d11_swapchain.cpp` (`SetFullscreenState`,
  `EnterFullscreenMode`, `ChangeDisplayMode`, `handle_alt_tab_`) and `src/util/wsi_window_win32.cpp`
  (`setMonitorDisplayMode`, `enterFullscreenMode`).
- GW2 on Mac workspace: the dev.4 session's logs, `work/player-logs/2026-11-27/dev4-1542/`
  (`wine.log`'s closest-mode lines, before DXGI's initialization), and
  `docs/research/arm64-direct-flip-macdrv-2026-11-12.md` (the dev.8 trace).
