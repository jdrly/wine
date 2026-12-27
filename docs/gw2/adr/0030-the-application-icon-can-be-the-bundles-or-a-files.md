# The application icon can be the bundle's or a file's

Decided 2026-12-23. Status: accepted.

When a Windows program gets its Dock tile, `winemac.drv` takes the icon out of its exe and sets it
as the application's. A Windows icon fills its whole square, and a macOS icon has a margin around
its shape. So on macOS 26 and later the game's icon looks too large in Cmd+Tab and in the Dock, and
it replaces the native icon of the signed bundle the loader runs from (jdrly/gw2-on-mac#559).

`WINE_MAC_APP_ICON` names another source for it:

| Value | The icon |
|---|---|
| unset or empty | the exe's, as upstream |
| `bundle` | the one macOS gives the process, from its bundle's `Assets.car` or `.icns` |
| an absolute path | the image in that file, an `.icns` or anything else `NSImage` reads |
| a path without an image I can read, or anything else | the exe's, and the driver logs an error |

- **`bundle` never reads the exe's icon.** `transformProcessToForeground:` still hands AppKit
  `applicationIcon`, which is nil then. Apple documents nil as the way back to the app's original
  icon, so that upstream line stays as it is.
- **A file is loaded before I decide.** The driver loads it on the main thread and the Wine thread
  waits for the answer. Only a file that failed needs the exe's icon, and reading that takes a
  callback into the program, which only the Wine thread can make. The icon is never cleared on the
  way.
- **The image goes to `NSApp` at once** and stays in `applicationIcon`. So it shows whether the
  process gets its Dock tile before or after.
- **The wait handles no window queries.** `set_app_icon()` runs inside a `pthread_once`, and a
  window procedure must not run while the thread holds it.

## Consequences

- The name has no `WINE_MACDRV_` prefix. Lint's switch index and the `switches:` line of `winemac.so`
  now read `WINE_MAC_*` as well, so my app can see whether the file knows it.
- I read it in `set_app_icon()`, which runs once per process, and not in `setup_options()`. The whole
  change is then one line and an include in `window.c` and an include in `cocoa_app.m`. The rest is
  in `app_icon.h` and `app_icon_file.h`.
- Changed objects are `window.o` and `cocoa_app.o`. I left `macdrv_cocoa.h` alone for the reason in
  ADR 0029, so `compare.py patched` still holds the driver's other objects to the base build's. No
  object is new, so no list of the gates changes.
- The variable acts in every process that has it. Set for a whole session, it gives the launcher and
  Wine's own programs that icon too. A compatdb rule's `env=` sets it for one exe.
- `tests/gw2/native/app_icon.c` runs the driver's own `set_app_icon()` on stand-ins, and `app_icon.m`
  the Cocoa side with AppKit, a nil icon included. Under the engine, `window.exe` shows when the
  exe's icon is read. How the icon looks in the Dock and in Cmd+Tab is a check on my Mac.

## Alternatives I rejected

- **Passing the exe's icons and the path together** and choosing on the main thread. Every process
  would read the icons, also when the file is good.
- **Adding the margin to the exe's icon in the driver.** It would still be a flat Windows picture in
  place of my bundle's native icon.
