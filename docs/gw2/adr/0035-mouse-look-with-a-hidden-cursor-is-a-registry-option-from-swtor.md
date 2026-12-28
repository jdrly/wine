# Mouse-look with a hidden cursor is a registry option, ported from SWTOR on Mac

Decided 2026-12-24. Changed on 2026-12-27: one move for each `SetCursorPos`.
Changed on 2026-12-28: the hold starts with the first `SetCursorPos` that follows a move. Status: accepted.

SWTOR turns its camera by `WM_MOUSEMOVE`. While the right button is down it hides the cursor, and after
each move it puts it back with `SetCursorPos`. It never asks for raw input, so the GameController
mouse in Mach9's driver (`cocoa_gcmouse.m`), which GW2's mouse-look uses, does nothing for it. In
the driver each of those `SetCursorPos` calls waits for the main thread, warps the Mac's cursor and
drops the moves that were on their way, and the camera stutters.

SWTOR on Mac has had an answer since 0.1.0-dev.2, the Mac driver option `RawMouseWhenCursorHidden`
(`patches/winemac-swgl-relative-mouse.patch` and `patches/winemac-swtor-mouse.patch` in
jdrly/swtor-on-mac). It comes over to this fork so that SWTOR on Mac can use the same `winemac.so` as
GW2 on Mac. With it on:

| | Cursor shown | Cursor hidden over the program's window: relative mode |
|---|---|---|
| The Mac's cursor | as in athei's driver | stands still, apart from the mouse |
| Mouse moves | as in athei's driver | the mouse's own movement, as relative moves |
| `SetCursorPos` | warps the cursor and waits | stores the position and doesn't wait |
| `GetCursorPos` | asks Quartz on the calling thread | the wineserver's position |
| Clicks and scrolls | at the Mac's cursor | at the Windows cursor |

- **A registry value, as in SWTOR on Mac**, for the reason in ADR 0026. I read it once in
  `setup_options()` from `HKCU\Software\Wine\AppDefaults\<exe>\Mac Driver` or
  `HKCU\Software\Wine\Mac Driver`. It is my fourth switch that is no variable (ADR 0004).
- **Off unless set, and GW2 on Mac doesn't set it.** Each hook tests the option first, so with it
  unset the driver takes the path it took before.
- **The pointer always comes back.** Relative mode ends when the program shows the cursor, when the
  application is no longer the active one, when the window closes, hides, is minimized or isn't on
  the active Space, and when a Mac menu opens. The Mac's cursor then goes to where the Windows cursor
  is. On another Space the program loses the mouse capture too, as on deactivation, since the
  button's release goes elsewhere.
- **The order stays.** The main thread takes the driver's blocks in order, so a `SetCursorPos` that
  didn't wait comes after the hide before it and ahead of the show after it. Until it is taken,
  `GetCursorPos` keeps the wineserver's position.
- **The movement is AppKit's**, with the pointer's tracking speed and two pixels a point in Retina
  mode, times `WINE_MACDRV_MOUSE_SCALE`. The sum goes through `gcmouse_scale.h`, so the fractions carry
  over as the GameController mouse's do. A trackpad works too.
- **One move for each `SetCursorPos`** (jdrly/swtor-on-mac#212). SWTOR adds the cursor's distance from the
  centre to its camera at every move but re-centres once a frame, so it counted the first moves of a
  frame again with each later one: 4.3 to 4.7 times the mouse's movement in SWTOR on Mac's log, and the
  factor followed the frame rate. After a move goes out, the driver holds what follows until the next
  `SetCursorPos` and sends it then as one move. The first move after a rest goes out at once.
- **No hold until the game re-centres** (jdrly/swtor-on-mac#212). The game can ignore the first moves after
  it hides the cursor or a button goes down, and then no `SetCursorPos` answers them. The driver waited
  50 ms for one, so a quick turn with the right button barely registered. Now moves go out as they come
  until a `SetCursorPos` has followed one, and each button press starts that again. Until then the game
  may count a move more than once, for about a frame.
- **Held movement can't get stuck.** It goes out 50 ms after the last move if no `SetCursorPos` comes,
  and the hold then ends until the next one. It also goes out ahead of a button's release, and when relative mode ends for any reason. In a frame where that happens
  the game may still count a move twice. Each relative mode starts with nothing held.
- **A warp's distance comes off the next move.** macOS adds it to that move's deltas, and the
  camera would jump when the program centres the cursor just before it hides it.

## Consequences

- The code is in `swtor_mouse.h` and `swtor_mouse_methods.h`, with hooks in `cocoa_app.m`, `mouse.c`
  and `macdrv_main.c`, and those three objects change. I left `macdrv_cocoa.h` alone for the reason in
  ADR 0029. No object is new.
- `WINE_MACDRV_MOUSE_SCALE` acts on both kinds of mouse-look. A game that reads raw input gets the
  GameController mouse's counts, and one that hides the cursor gets these moves.
- With `UseConfinementCursorClipping=n` a clipped cursor stays out of relative mode, since that way
  of clipping keeps the mouse and the cursor apart itself.
- Mission Control is no Space change and leaves the application active, so while the button is held
  there the pointer stands still until the button is released or Mission Control closes.
- SWTOR's camera turns slower than before #212 at the same speed setting, since the game no longer counts
  a move several times. SWTOR on Mac has to set its default speed again.
- A game that hides the cursor and never re-centres it gets each move as it comes.
- `tests/gw2/native/mouse_scale.c` checks the arithmetic, and that a turn comes out the same at 60 and 120
  frames a second, also when the game ignores the first move. Lint runs it on Linux under ASan and UBSan. `tests/gw2/window.c` checks the cursor's
  position before, during and after it is hidden, with the option unset and on, and
  `tests/gw2/winemac.zsh` reads in the driver's trace that relative mode began and ended. No test
  moves a real mouse, so how the camera turns, and the Space change, are checks on a Mac.

## Alternatives I rejected

- **A `WINE_MACDRV_*` variable**, as ADR 0004 has it, for the reasons in ADR 0034.
- **GameController's counts for these moves**, as SWTOR on Mac sends them from a thread of its own.
  They need a measured factor to turn as fast as the pointer, and in this driver the main thread
  hands the moves to win32u itself.
- **A speed option of its own**, `RawMouseGameControllerScale` there. `WINE_MACDRV_MOUSE_SCALE` does it.
- **`IgnoreStaleCursorWarps`**, which SWG needs. SWTOR never sets an old position again.

## Evidence

- jdrly/swtor-on-mac `2be501f` (0.1.0-dev.2), `6f6d25e` (the Space change, its #124) and `bcaca2c`
  (`SetCursorPos` and `GetCursorPos` without the wait).
