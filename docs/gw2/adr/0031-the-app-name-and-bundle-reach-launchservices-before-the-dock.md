# The app's name and bundle reach LaunchServices before the Dock

Decided 2026-12-23. Status: accepted.

macOS shows the game as `wine`. The Dock labels a process after the `.app` folder it runs from, and
the Hide and Quit items in Wine's application menu take the name from the loader's `Info.plist`. On
macOS 27.2 a display name given to LaunchServices reaches Cmd+Tab, but the Dock ignores it while
LaunchServices has no bundle path for the process. The Dock takes that path when the activation
policy becomes regular and doesn't look again (jdrly/gw2-on-mac#564).

So `transformProcessToForeground:` hands LaunchServices three values right before it sets the policy:

| Variable | What it sets | Condition |
|---|---|---|
| `WINE_MAC_APP_NAME` | the display name, and the name in Hide and Quit | not empty |
| `WINE_MAC_APP_BUNDLE` | `LSBundlePath` | an absolute path to a folder I can read and search |
| `WINE_MAC_APP_BUNDLE_ID` | `CFBundleIdentifier` | not empty, with a `WINE_MAC_APP_BUNDLE` I can use |

- **Unset or empty, nothing happens.** Without a name and a usable bundle I don't open LaunchServices
  at all, and the menu keeps its name.
- **The Dock's label is the bundle's folder name.** It isn't `WINE_MAC_APP_NAME`, so my app has to
  name the folder after the game.
- **A bundle I can't use takes only its identifier with it.** I log both and still set the name. An
  identifier without its bundle would point at an app the path contradicts.
- **The calls are private**, `_LSGetCurrentApplicationASN`, `_LSSetApplicationInformationItem` and
  `_kLSDisplayNameKey`, which WebKit uses too. I look them up at run time and never link them, so a
  macOS without one still loads the driver. Then I log it and leave the identity alone. The menu's
  name doesn't need them and stays.
- **I open LaunchServices by its install name**, first with `RTLD_NOLOAD`, since AppKit has loaded it
  already. I close the handle after the calls.

## Consequences

- Changed objects: `cocoa_app.o` alone. The code is in `app_identity.h`, which only `cocoa_app.m`
  includes, with one call and one line for the menu. I left `macdrv_cocoa.h` alone for the reason in
  ADR 0029. No object is new, so no list of the gates changes.
- The names start with `WINE_MAC_`, so Lint's switch index and the `switches:` line of `winemac.so`
  have them without a change (ADR 0030).
- I read them when a process gets its Dock tile and not in `setup_options()`. A process that never
  shows a window never reads them.
- They act in every process that has them. Set for a whole session, they name the launcher and
  Wine's own programs after the game too. A compatdb rule's `env=` sets them for one exe.
- `tests/gw2/native/app_identity.m` runs the driver's own `transformProcessToForeground:` with
  stand-ins for `NSApp` and LaunchServices, which show the values and that they came before the
  policy. It then runs once on the runner's real LaunchServices and reads the name back. Under the
  engine, `window.exe` shows that the driver complains about a missing bundle and not about a good
  one.
- What macOS 27 makes of it is a check on my Mac once my app has this build: the Dock tile's name as
  `System Events` reads it, Cmd+Tab, the menu bar and the Game Mode banner. `NSRunningApplication`
  and `lsappinfo` don't show it, since both have the display name also when the Dock ignores it.

## Alternatives I rejected

- **The display name alone.** The Dock ignores it without a bundle path.
- **Setting them after the policy**, where the menu is made. The Dock doesn't look again.
- **Linking the private symbols.** A macOS without one would refuse to load `winemac.so`, and no
  program would get a window.
