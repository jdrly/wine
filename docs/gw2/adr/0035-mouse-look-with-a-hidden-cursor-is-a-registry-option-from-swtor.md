# Mouse-look with a hidden cursor is a registry option, ported from SWTOR on Mac

Decided 2026-12-24. Changed on 2026-12-27: one move for each `SetCursorPos`.
Changed on 2026-12-28: the hold starts with the first `SetCursorPos` that follows a move.
Changed on 2026-12-29: the last button's release drops what is held.
Changed on 2026-12-30: the thread that reads the messages sends the moves. Status: accepted.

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
| `SetCursorPos` | warps the cursor and waits | stores the position on the calling thread |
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
- **The thread that reads sends.** The main thread only adds up the movement, under a lock, and wakes the
  event queue of the look's window. That window's thread sends the sum as one move in `macdrv_ProcessEvents`,
  just ahead of its read. The driver used to send from the main thread, and moves got lost: the server merges
  a new move into the last message of its queue, also into one whose copy the reading thread already has, and
  then removes both. A game that reads a few microseconds after its `SetCursorPos` could lose every move of a
  turn, and the camera stood still for seconds. One thread that sends and then reads can't meet its own
  move halfway. It sends only for a window of its own and only when win32u asks for all input, since a
  narrower question isn't followed by a read of the mouse.
- **`SetCursorPos` never sends.** It stores the position, ends the hold and wakes the look's thread, which
  need not be the calling one. Two calls without a read between them would lose a move sent there.
- **The order stays.** The main thread takes the driver's blocks in order. A `SetCursorPos` that finds no
  relative mode waits for the main thread, and so for a hide before it. In relative mode the position is there
  at once, and a show after it finds it. The end of the mode holds the lock from before it reads the position
  until the Mac's cursor is there, so a call from another thread comes ahead of that or warps the cursor itself.
- **The movement is AppKit's**, with the pointer's tracking speed and two pixels a point in Retina
  mode, times `WINE_MACDRV_MOUSE_SCALE`. The sum goes through `gcmouse_scale.h`, so the fractions carry
  over as the GameController mouse's do. A trackpad works too.
- **One move for each `SetCursorPos`** (jdrly/swtor-on-mac#212). SWTOR adds the cursor's distance from the
  centre to its camera at every move but re-centres once a frame, so it counted the first moves of a
  frame again with each later one: 4.3 to 4.7 times the mouse's movement in SWTOR on Mac's log, and the
  factor followed the frame rate. After a move goes out, the driver holds what follows until the next
  `SetCursorPos`, and it goes out as one move at the next read. The first move after a rest doesn't wait.
- **No hold until the game re-centres** (jdrly/swtor-on-mac#212). The game can ignore the first moves after
  it hides the cursor or a button goes down, and then no `SetCursorPos` answers them. The driver waited
  50 ms for one, so a quick turn with the right button barely registered. Now moves go out as they come
  until a `SetCursorPos` has followed one, and the first button down starts that again. Until then the game
  may count a move more than once, for about a frame. A second button during a look changes nothing: the game
  goes on re-centring, and a click used to have it count moves twice.
- **Held movement can't get stuck.** It goes out 50 ms after the last move if no `SetCursorPos` comes,
  and the hold then ends until the next one. In a frame where that happens the game may still count a move
  twice. Each relative mode starts with nothing held. A timer from an earlier one only asks again.
- **A release or the end sends nothing.** Held movement used to go out ahead of every button's release. When the
  game hadn't re-centred yet, it counted the move before that one again, and the camera twitched as the
  button went up. Now what isn't sent stays while another button is down, as when I run with left and right.
  The last button's release drops it, fractions included, and so does the end of relative mode, after which a
  move would leave the Windows cursor somewhere else than the Mac's. That is less than a frame of movement.
- **Clicks and scrolls stay with the look.** Without a mouse capture the driver asks which window is under the
  Mac's cursor. In relative mode that cursor stands still somewhere, so they go to the look's window instead.
- **The warp comes before the cursor shows.** The Mac's cursor goes to the Windows cursor's place while it is
  still blank, so it no longer shows up in the old place first.
- **A warp's distance comes off the next move.** macOS adds it to that move's deltas, and the
  camera would jump when the program centres the cursor just before it hides it.

## The log

`warn+rawmouse` logs one line when a look ends: why, what the mouse moved, what went out, what the release
dropped, how many `SetCursorPos` calls came and the longest a move waited for one, the changes of the
clip, the longest `SetCapture` call, and the windows the pointer looked through (ADR 0026). It logs at once
when a hidden cursor gets no relative mode, with the reason, and when 20 moves in a row of 2 points or more
stay on one axis. I have a report of a camera that turned on one axis only and no log of it, so this is
there to find the cause. A quick turn straight to the side can log that line too.

## Consequences

- The code is in `swtor_mouse.h` and `swtor_mouse_methods.h`, with hooks in `cocoa_app.m`, `event.c`,
  `mouse.c` and `macdrv_main.c`, and those four objects change. I left `macdrv_cocoa.h` alone for the reason in
  ADR 0029. No object is new.
- `WINE_MACDRV_MOUSE_SCALE` acts on both kinds of mouse-look. A game that reads raw input gets the
  GameController mouse's counts, and one that hides the cursor gets these moves.
- win32u keeps the GameController mouse's raw frames for each thread until that thread sends something else, or
  until there are 64. In relative mode the main thread sends clicks and scrolls but no moves, so a program with
  this option that reads raw input too gets its frames later. SWTOR reads none, and it is the option's only user.
- Since Mach9 0.9.2 the driver tells win32u when a program posted a move, for which GameController has no
  frame. A move in relative mode counts as the mouse's own, so its raw motion still comes from those frames.
- With `UseConfinementCursorClipping=n` a clipped cursor stays out of relative mode, since that way
  of clipping keeps the mouse and the cursor apart itself.
- Mission Control is no Space change and leaves the application active, so while the button is held
  there the pointer stands still until the button is released or Mission Control closes.
- SWTOR's camera turns slower than before #212 at the same speed setting, since the game no longer counts
  a move several times. SWTOR on Mac has to set its default speed again.
- A game that hides the cursor and never re-centres it gets each move as it comes.
- `tests/gw2/native/mouse_scale.c` checks the arithmetic, and that a turn comes out the same at 60 and 120
  frames a second, also when the game ignores the first move. Lint runs it on Linux under ASan and UBSan.
  So does `tests/gw2/native/mouse_replay.c`, which plays whole looks with a model of the server's queue, the
  main thread, the reading thread and the game: steady turns, releases, chords, quick second looks and 500 random
  plays. Its control sends from the main thread as before and loses nearly all of a turn. It runs the driver's
  own steps from `swtor_mouse.h`, on real threads too and there under TSan, but only repeats their order in the
  Cocoa code. `tests/gw2/window.c` checks the cursor's
  position before, during and after it is hidden, with the option unset and on, and
  `tests/gw2/winemac.zsh` reads in the driver's trace that relative mode began and ended. There
  `window.exe` also turns a camera while `tests/gw2/native/mouse_moves.c` posts movement to macOS, and the camera
  has to turn by what the driver sent. How a turn feels, and the Space change, are checks on a Mac.

## Alternatives I rejected

- **A `WINE_MACDRV_*` variable**, as ADR 0004 has it, for the reasons in ADR 0034.
- **GameController's counts for these moves**, as SWTOR on Mac sends them from a thread of its own.
  They need a measured factor to turn as fast as the pointer, and in this driver the main thread
  hands the moves to win32u itself.
- **A check for messages on their way out in the wineserver.** It would cure the loss for every program, but I
  would have to ship a wineserver of my own (ADR 0024 is why I don't ship `win32u.so` either).
- **A speed option of its own**, `RawMouseGameControllerScale` there. `WINE_MACDRV_MOUSE_SCALE` does it.
- **`IgnoreStaleCursorWarps`**, which SWG needs. SWTOR never sets an old position again.

## Evidence

- jdrly/swtor-on-mac `2be501f` (0.1.0-dev.2), `6f6d25e` (the Space change, its #124) and `bcaca2c`
  (`SetCursorPos` and `GetCursorPos` without the wait).
