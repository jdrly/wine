# Steam's overlay loads before AppKit, behind a switch

Decided 2026-12-25. Status: accepted.

Steam's overlay is a library, `gameoverlayrenderer.dylib`, that Steam puts into a native game as it
starts the game. A purchase in GW2's Gem Store opens in it. Steam doesn't start Wine, so a player who
logs in through `gw2steamclient` (ADR 0037) has none. My standalone probe on an M5 Max with macOS
27.2 showed that the library can also come later: loaded before the first `NSApplication` and the
first Metal device, and told once that the game's run loop starts, it draws over both ways of
presenting a Metal frame, and Steam counts the overlay as enabled (jdrly/gw2-on-mac#636).

So with `WINE_MAC_STEAM_OVERLAY=1` the Mac driver does that, in three steps from `cocoa_main.m`:

1. **Check**, on the thread that starts the driver. The player's Steam, the overlay's library and
   everything it loads have to pass the checks of ADR 0037, with the same one exception for
   `Breakpad.h`, and Steam has to be running and be Valve's.
2. **Load**, on the main thread, while there is no `NSApplication`. The files must be the ones I
   checked, and nothing else may be loaded from Steam's folder. Then `SteamAppId`, `SteamGameId` and
   `SteamOverlayGameId` go into the environment and `dlopen` runs with `RTLD_NOW | RTLD_GLOBAL`.
3. **Announce**, right after the `NSApplication` is made, as in the probe. dyld applies a library's
   `__interpose` table only at launch, so I look up the table's `CFRunLoopRunInMode` and call it once,
   with a mode no source has. I take only an entry that points into that library.

- **Unset, nothing happens.** I read one variable and look at nothing of Steam's. Any value but `1`
  counts as unset and is logged.
- **Every failure leaves the game without the overlay**, with one word in the log and no path.
- **The checks are one file.** `dlls/winemac.drv/steam_overlay.c` includes
  `dlls/gw2steamclient/trust.c`, so the driver and `gw2steamclient` can't differ in what they trust.
- **`gw2steamclient` accepts the overlay only after a check of its own.** When a library of that name
  is in the process, it checks Steam's as well, and refuses the login when the check fails or when
  the loaded one isn't Steam's. It now looks at the loaded libraries before it opens Steam's too.
  Without an overlay in the process it doesn't ask for the file.

## Consequences

- With the switch on, the program's start waits for `codesign`, which reads the whole of Steam.app.
  That is why the check doesn't run on the main thread, for which the driver waits 5 s. It waits up
  to 30 s when there is a library to load.
- It acts in every process that has the variable and starts the driver, so it belongs in the game's
  compatdb rule or in one session's environment. A program the game starts inherits it, and the three
  variables of Steam's.
- `winemac.so` has one new object, `steam_overlay.o`, and `cocoa_main.o` changes.
- `trust.c`, `session.h` and `unixlib.h` of `gw2steamclient` are now in two of my files, so a pull
  request that changes one of them runs everything (ADR 0032).
- The Linux fixtures (`tests/gw2/steamclient/run.sh`) build `steam_overlay.c` too: the switch unset,
  each way to refuse, a file changed between the check and the load, and the table's parser. On the
  runner, which has no Steam, `window.exe` shows that the driver starts without the overlay. That it
  appears in the game is a check on a Mac.

## Alternatives I rejected

- **`DYLD_INSERT_LIBRARIES`.** The engine's loader would need an entitlement for it, and every program
  under Wine would get the library, without a check.
- **Loading it from `gw2steamclient`.** The login comes long after the first window.
- **A list of its own in the driver.** Two copies of the checks would drift apart.
