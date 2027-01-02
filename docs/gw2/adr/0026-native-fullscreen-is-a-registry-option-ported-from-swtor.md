# Native fullscreen is a registry option, ported from SWTOR on Mac

Decided 2026-11-30. Status: accepted.

Changed on 2026-12-23 by ADR 0029: a window that asks again for the rect the driver has just
corrected leaves the Space, and `MonitorBelowHousing` is a second registry option.
Changed on 2026-12-29: in the Space the pointer looks through macOS's own invisible windows, and a window
stays there while its display has the user's mode.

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
- `tests/gw2/native/nativefs.zsh` runs SWTOR's decision test on the runner, with the broken
  stubs that have to fail it (#435 added #422's own rule as the third, #548 two more). `tests/gw2/fullscreen.c`
  is the window test: a popup covering the monitor, the same window maximized (#435), and three
  maximized windows that must not qualify, with the option set and unset, under the engine with
  my winemac.so. On GitHub's runner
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

## The pointer at the top of the Space

macOS keeps a window of its own along the top of a fullscreen Space, also when the menu bar can't drop
down. The driver took the topmost window for the one under the pointer. In about the top 5% of the screen
that was no Wine window, so the arrow replaced the game's cursor, and a cursor hidden there got no relative
mode (ADR 0035). I take the window's class, `NSToolbarFullScreenWindow`, from AppKit's known behaviour. No
log names it yet.

Now `wineWindowUnderPoint:` looks through such windows to the game's. `nativefs_pointer.h` has the decision:

- Only in the driver's Space, for the active application, with a fullscreen Wine window at that point, and
  with no menu, drag or modal window. The driver's Space hides the menu bar for good. In a Space the player
  opens for another window the bar can drop down, so nothing changes there or on the desktop.
- Of this process's windows, it looks through AppKit's, but not a panel, a sheet, the key window or one as
  high as a menu.
- Of other processes' windows, it looks through one with opacity 0 and the window server's own. A window of
  another application still gets the arrow.

It only decides which window the cursor belongs to. A click still goes to the window macOS gives it to.

When the application asks to become active and isn't a second later, `warn+nativefs` says which one is in
front, since an inactive game doesn't enter its Space.

## A display mode given back while the application is inactive

A game can run at a mode that isn't the desktop's. When it loses the focus, the driver gives the user's
mode back and sets the game's again at the next activation. The Space takes the desktop's size in between.
The driver took that for a real change: the window left its Space, or Wine was told the temporary size. A
Direct3D 9 game then has a client rect that isn't its back buffer's and resets its device again and again,
and the repeated requests can count as a fight.

Now the driver holds such a display (`struct nfs_holds` in `nativefs.h`). A window in its Space there
doesn't leave, unless it is hidden, minimized or closed, and Wine hears no frame and counts no correction.
The hold ends a second after the last of three: the game's mode set again, a display change, a change of
Space. While the game's Space isn't the active one it stays, since AppKit may size a Space only when it
shows it. When the mode can't be set again, or the game asks for the desktop's mode meanwhile, it ends at
once and the usual decision runs. A game that goes windowed while it is inactive leaves its Space only once
the hold ends.

With Retina mode on, both mode changes also switch the driver's Retina scale, which rescaled the frame of
the window in its Space. That frame is AppKit's, so it is left alone now, in a hold or not.

`tests/gw2/native/nativefs.c` has the decision and the hold. `fullscreen.exe`'s `givenback` run has the
AppKit side.

## A display mode set while the application is inactive

A game can also set its mode before it is the active application, such as while a launcher is still in
front. With `emulate_modeset=false` the driver stores the mode until the activation and tells Windows its
size at once. The game's window then fills a monitor that the screen doesn't show yet. Two things kept it
out of its Space after the activation:

- On a Retina desktop 1920x1200 pixels are 960x600 points, which cover no screen. So AppKit moved the
  window below the menu bar, and Wine took that position over. Now `constrainFrameRect:toScreen:` leaves
  a window alone that fills the stored mode from the display's top left corner
  (`nfs_fills_stored_mode` in `nativefs.h`), with `NativeFullscreen` on.
- With Retina mode on, the activation sets a mode without the Retina scale, but nothing told the driver to
  drop the scale. The window stayed at half its size. Wine lost that check in `7db10092d99`. Now
  `macdrv_displays_changed` makes it before win32u reads the displays, and each window outside a Space
  gets its position from Wine again. This has no switch: the scale was wrong for any program with Retina
  mode on.

`tests/gw2/native/nativefs.c` has the first rule. `fullscreen.exe`'s `latent` and `latent-retina` runs have
both on a Mac.

## GW2's two fullscreen modes against the decision

The decision doesn't know the game's mode. It asks two things of the window: does Wine's last
request make it borderless and cover exactly one screen, and are the displays captured. Since
jdrly/gw2-on-mac#488 (athei's `db6c3d1` / `b603f223093`), `setMode:forDisplay:` changes a display
mode without capturing the displays, so `areDisplaysCaptured` is true only when the Mac driver's
own option `CaptureDisplaysForFullscreen` is set (off unless set). A captured display logs
`skipped (displays captured)` and leaves the window as it is today; a game that sets a real
display mode without `CaptureDisplaysForFullscreen` is no longer skipped by that check (GW2 isn't
affected because DXMT sets no mode for it below).

- **Windowed Fullscreen.** The game's own borderless window covers the monitor, and no mode is
  set. It qualifies.
- **Fullscreen.** DXMT sets no display mode for it (jdrly/gw2-on-mac#435): every GW2 session log
  I have with `screenMode=fullscreen` (dev.4 on 2026-11-27, the M5 validation on 2026-11-30)
  lacks the `Setting display mode` line that DXMT's `setMonitorDisplayMode` prints first
  (`src/util/wsi_window_win32.cpp`). That shows only that DXMT's fullscreen entry didn't get that
  far: `SetFullscreenState` returns earlier on some paths, and its window changes come after the
  mode set. The game tells DXGI `MakeWindowAssociation` flags 2 or 3. ArenaNet says the DX11 client has no exclusive full screen
  and makes a maximized window borderless fullscreen, so I take GW2's Fullscreen window to be
  borderless and maximized. No trace of its style shows that yet: the facts line below is how the
  next session confirms it or names the fact that fails. win32u puts a maximized window without a
  title bar at the monitor's rect (`get_maximized_rect`, `dlls/win32u/window.c`), so it is
  borderless and covers the screen. SWTOR's decision refused every maximized window without a
  word, which fits 0.2.2.1's draft logging `NATIVEFS: on` and nothing else. Since #435 a maximized
  window qualifies when it is opaque and can activate the app: one with a title bar isn't
  borderless, one off every screen covers none, and a see-through one (shaped, per-pixel alpha or
  an opacity below 1, as a layered launcher's is) or a `WS_EX_NOACTIVATE` one is no game's. A
  change of the see-through state asks the decision again, since a shape, per-pixel alpha or an
  opacity can come after the frame and style. The
  driver's own `validateMenuItem:` and `toggleFullScreen:` refuse a maximized window the Space, so
  both get a hook that lets the game's window in and out by hand. A maximized window leaving the
  Space gets Wine's latest request back and Wine keeps it maximized: no restore is sent while the
  driver's transition runs. The request is the monitor's rect, unless Wine was told the Space's
  shorter content below a notch and set the window again since, as a style change does; then it
  is that rect. If the display it was on went away, the window keeps
  the request's size on the screen AppKit moved it to, as any window does, and Wine is told that
  rect. With `EmulateModeset`=`Y` win32u answers mode sets
  without the driver, so nothing is captured. My app writes `N`. DXMT's `dxgi.handleAltTab` is off
  unless set, so Cmd-Tab doesn't make DXMT leave a fullscreen state.

Under `warn+nativefs` a `NATIVEFS: facts` line, at most one a second per window, gives each change
of the facts for a top-level window that has asked for a frame: every fact, whether it qualifies,
Wine's request in points and pixels, its screen's frame and visible frame, the window's level and
style mask, and the application's presentation options. A session that doesn't enter says why.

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
- jdrly/gw2-on-mac#435: 0.2.2.1's draft on my M5 Max logged only `NATIVEFS: on` in GW2's
  Fullscreen. The M5 validation session's logs, `work/player-logs/2026-11-30/m5-validation-1603/`.
- GW2 on Mac workspace: the dev.4 session's logs, `work/player-logs/2026-11-27/dev4-1542/`
  (`wine.log`'s closest-mode lines, before DXGI's initialization), and
  `docs/research/arm64-direct-flip-macdrv-2026-11-12.md` (the dev.8 trace).
