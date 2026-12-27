# The monitor can start below the camera housing

Decided 2026-12-23. Status: accepted.

On a MacBook with a camera housing a fullscreen Space starts below it. On a 14-inch one at
1512x982 points the Space's content is 1512x949, but Windows' monitor is still the whole display,
(0,0)-(3024,1964). GW2 takes its size from the monitor's rect. In my native fullscreen (ADR 0026)
its picture and its clicks were then 66 pixels apart. The driver told Wine the Space's real
frame, the game set the monitor's rect again, and the driver ignored that, since it tells Wine
once per request (jdrly/gw2-on-mac#548).

With the registry option `MonitorBelowHousing` the driver reports the part below the housing as
the monitor: (0,66)-(3024,1964) there. The monitor's rect is then the Space's content, and the
game has nothing to correct.

- **Off unless set, for the whole prefix.** I read it once in `setup_options()` from
  `HKCU\Software\Wine\Mac Driver` alone, as `RetinaMode` is read, and not from an `AppDefaults`
  key. Every process shares the prefix's monitors, and explorer.exe or whichever process asks
  first enumerates them. It is my second switch that is a registry value (ADR 0004, 0026).
- **The strip.** It is the larger of how far the visible frame starts below the screen's top and
  the safe area inset plus one point, in whole points, and 0 for a screen without a safe area
  inset. The Space starts a point below the safe area. The visible frame says so on the desktop,
  but not in the Space or with a menu bar that hides itself.
- **The largest strip seen holds** for a display at a size in points. The visible frame changes
  with the menu bar, and a monitor that changes with it would have the game reset its device.
- **The modes lose the same strip.** win32u builds the monitor's rect from the current mode's
  position and size and matches a mode it is asked for by its exact height. So the current mode, the
  list of modes and the search for a mode all read one table, in `nativefs_display.h`. The strip of
  the mode the prefix started with is kept as `HousingStrip` in the volatile key that already keeps
  that mode, for a process that starts while another mode is set. The strip of a mode I haven't
  seen on the screen is 0 until it is set.
- **A repeated request is a refusal.** When a window in the Space asks again for the rect I have
  just corrected, it leaves the Space (reason `fight`) and stays out until it gets a title bar or is
  hidden, or the player enters by hand. A borderless 1x1 window on the way to the next size doesn't
  end it. This part needs only `NativeFullscreen`. So on a display with a housing and without
  `MonitorBelowHousing`, a game that insists on the monitor's rect now ends up outside the Space,
  where its picture and its clicks agree, instead of clipped in it. A request that comes while the
  correction is still in the window's queue isn't a refusal, since Wine sends its frame along with
  every change of order or focus.

## Consequences

- With the option on, a window at the monitor's rect outside a Space leaves the strip beside the
  housing to the desktop and the menu bar. My app has to offer the option together with native
  fullscreen, and nothing changes until it writes the value.
- `window.c` gets a hook I didn't plan. A program that sets its rect from inside
  `WM_WINDOWPOSCHANGED`, while Wine delivers the Space's frame, never reached Cocoa: Wine sends no
  frame back during that event. The hook passes the rect on, or the refusal would go unseen.
- Changed objects are `cocoa_app.o`, `cocoa_display.o`, `cocoa_window.o`, `display.o`,
  `macdrv_main.o` and `window.o`. I left `macdrv_cocoa.h` alone, because nearly every object of the
  driver includes it, and `compare.py patched` holds an object to the base build's only while none
  of its inputs changed. No object is new, so no list of the gates changes.
- GitHub's runner has no housing. `WINE_MACDRV_FAKE_HOUSING`, which only the tests set, stands in
  for the safe area inset. `tests/gw2/fullscreen.c` checks the monitor, the modes, the work area and
  the refusal with it. The Space there still covers the whole screen, so that the game stays in the
  Space on a real housing, with picture and clicks in the same place, is a check on such a Mac.
- The option needs win32u's mode emulation off. With it on, win32u answers a mode set without the
  driver, puts the primary monitor at (0,0) and keeps it there, only shorter: the first run on the
  runner went from (0,60)-(1024,768) to (0,0)-(1024,708) when the program set the current mode. I
  build no `win32u.so` (ADR 0024), so I don't handle that. Mach9 0.8.1's compatdb turns emulation on
  for every program, over the registry's `EmulateModeset`. My app has the rule
  `exe=*;emulate_modeset=false` since jdrly/gw2-on-mac#541, and the engine test runs with it too.

## Alternatives I rejected

- **Per program**, as `NativeFullscreen` is. The processes of a prefix would disagree about the
  monitor.
- **The Space's content alone, told to the game.** The driver does that already. A game that takes
  its size from the monitor sets it again.
- **Changing the frame inside the Space** so that the window covers the housing. AppKit owns the
  frame there.
