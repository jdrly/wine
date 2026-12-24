# A layered, transparent window lets the mouse and the picture below through

Decided 2026-12-24. Status: accepted. Extended the same day with the level of a topmost overlay
(jdrly/gw2-on-mac#610).

Blish HUD draws its overlay with Direct3D into a top-level window with `WS_EX_LAYERED` and
`WS_EX_TRANSPARENT`, on top of the game, which is another process. On Windows the mouse goes through
such a window and its clear parts show the game. In athei's Mac driver the window took every click,
an opaque black Metal view and an opaque window surface covered the game, and showing it gave its
process a Dock tile (jdrly/gw2-on-mac#592).

So the driver treats a top-level window by its two styles, and by nothing else:

| The window has | What it gets |
|---|---|
| both styles | `ignoresMouseEvents`, and showing or focusing it neither activates its process nor gives it a Dock tile |
| also `SetLayeredWindowAttributes`' attributes and a Metal view | a clear, non-opaque Metal view and window, and the window surface below them isn't shown |
| also `WS_EX_TOPMOST` | it floats while a Wine process is the frontmost application, and otherwise is an ordinary window behind all others |
| one style or none | what athei's driver does |

- **There is no switch.** It is Windows' behavior for these styles, no window without both reaches
  the code, and the game's own window has neither. A switch would have to be set for each overlay.
- **The pair, not `WS_EX_TRANSPARENT` alone.** The wineserver takes the same pair for a window that
  the mouse goes through. It already hands a click on to the window below, but only once macOS has
  given it to the overlay's process, which that makes the active one.
- **It follows the window.** Clearing a style, or losing the last Metal view, puts back the opaque
  window and views and the window surface. A window that takes clicks again gets its process a Dock
  tile, without activating it.
- **A Metal view that comes or goes counts one turn of the main queue later.** The driver hears of it
  while AppKit is still at work on the view, and on GitHub's runner a new view then said it was opaque.
- **I never take a Dock tile away.** A process that already had one keeps it, since other windows
  of it may need it.
- **Without the Dock tile the process still gets the driver's activity against App Nap**, which
  otherwise comes with the tile.
- **I call `setIgnoresMouseEvents:` only for a window that has or had both styles.** The first call
  ends AppKit's own rule that a click on a clear pixel goes through, for good. A window that once
  was an overlay takes clicks on its clear pixels too.
- **`UpdateLayeredWindow` windows are click-through only.** Their content is the window surface and
  has its own alpha.
- **A topmost overlay floats only over Wine.** Blish HUD's process is never the active one, so the
  driver kept its window above every application after Command-Tab, always with
  `WindowsFloatWhenInactive=all` and also without it for a window that doesn't cover the screen.
  Blish HUD doesn't clear `WS_EX_TOPMOST` by itself, because it looks for the window above the game's
  and a Mac application's is none to Wine. So `WindowsFloatWhenInactive` no longer counts for a
  click-through window, and what counts is whether the frontmost application is a Wine process.
- **A Wine process is one that runs the same loader file as this one**, by `proc_pidpath`. The name
  and the bundle LaunchServices has can be the game's (ADR 0031). A program in another prefix of the
  same engine counts too.
- **Behind all others, not only at the normal level.** Cocoa puts a window whose level goes down in
  front of its new level, where it could cover windows of the Mac application. So while the game is
  in the background its overlay can be below the game's window too, until a Wine process is
  frontmost again.
- **`NSWorkspaceDidActivateApplicationNotification` is observed from the first click-through window
  on.** The first notification after the last one is gone ends that. No other process observes it.
- **A trace line on the `macdrv` channel** says when a window enters or leaves either state, with
  what Cocoa then answers, and another when the frontmost application changes between Wine and not.

## Consequences

- Changed objects: `window.o` and `cocoa_window.o`, and since #610 `cocoa_app.o`, whose
  `adjustWindowLevels:` lifts topmost windows above the Dock. The code is in `overlay_window.h`. I left
  `macdrv_cocoa.h` alone for the reason in ADR 0029, so the two flags have a call of their own and
  aren't in `struct macdrv_window_state`. No object is new.
- What the program draws with GDI into the overlay's own window isn't shown while the Metal view is
  clear. Child windows above the view still show, through the driver's client overlay.
- Windows needs `DwmExtendFrameIntoClientArea` before it uses the alpha of Direct3D's picture in a
  window with these attributes. The driver doesn't hear of that call, so it does without it.
- A renderer can set its layer opaque again. DXMT does for each swapchain, unless `DXMT_LAYER_ALPHA`
  is on in my DXMT. jdrly/gw2-on-mac#593 has my app set it for Blish HUD alone.
- In the Space of `NativeFullscreen` (ADR 0026) the overlay of another process isn't above the game.
  jdrly/gw2-on-mac#593 keeps my app from offering the two together.
- `tests/gw2/layered.c` puts such an overlay over a window of a second process and changes the
  styles step by step. `tests/gw2/native/app_overlay.m` asks macOS which window a click would hit
  there and which one is on top, clicks, and reads the color. It also puts a Mac window there and Finder
  to the front, and the overlay has to be below that window until a Wine process is back. The Metal view comes from the call DXMT
  uses, without a GPU, since the engine's Vulkan finds no device on GitHub's runner. Nothing presents
  to it, so the test covers the views and not a renderer's alpha. How Blish HUD looks over the game is
  a check on my Mac.

## Alternatives I rejected

- **An environment variable or a registry value.** See above.
- **Hearing of the DWM margins.** `dwmapi.dll` would have to tell the driver, and I build neither
  that file nor `win32u.so`.
- **Making the process an accessory again** when an overlay shows. It would take the Dock tile from
  the program's ordinary windows.
- **`WindowsFloatWhenInactive=none` for Blish HUD.** An overlay that covers the screen would never
  float, since its own process is inactive while the game is played too.
- **Only `ignoresMouseEvents`.** The black view would still cover the game.
