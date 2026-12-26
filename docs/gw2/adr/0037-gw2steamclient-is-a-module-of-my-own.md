# gw2steamclient is a module of my own, for the player's macOS Steam

Decided 2026-12-25. Status: accepted.

Changed on 2026-12-25 by ADR 0038: the Mac driver can load Steam's overlay, with the checks of this
module's `trust.c`, and `gw2steamclient` accepts that library after a check of its own.

Changed on 2026-12-26 for jdrly/gw2-on-mac#686: `codesign` and the kernel check the running Steam, in
place of `SecCodeCheckValidity`.

GW2's own Steam library loads the DLL that `SteamClientDll64` under
`HKCU\Software\Valve\Steam\ActiveProcess` names. With a Windows Steam in the prefix that is Valve's.
I want a player who has Steam on the Mac to log in with that one, without a second Steam under Wine
(jdrly/gw2-on-mac#627).

So the fork builds a module the engine doesn't have, `gw2steamclient`: an ARM64X
`gw2steamclient.dll` with the seven functions the library asks for, and an arm64 `gw2steamclient.so`
that opens the `steamclient.dylib` of the player's own Steam. There is no patch to `ntdll.so`, no DLL
override and no stand-in for `steam.exe`. It has none of Valve's headers or binaries in it. I wrote
the few declarations it needs.

## How it works

- **One thread owns Steam.** Every native call, from `dlopen` to the last release, runs on one
  pthread of the unix side. Signals are blocked on it only around `dlopen` and `dlsym`, while dyld
  may hold its lock (ADR 0020), and no lock of Wine's is held in a call. The guest's threads hand it
  a request and wait with a limit: 30 s to load, 30 s for a ticket, 5 s for anything else. A request
  nobody waits for any more stays the owner's, which undoes what it made. When the owner itself hangs
  in Steam, later calls fail at once.
- **All or nothing.** The five native functions are published together, and only after all five are
  there and Steam gave out exactly `SteamClient023`.
- **A small surface.** `SteamClient023`, `SteamUser023`, `SteamUtils010` and
  `STEAMAPPS_INTERFACE_VERSION009`, with the methods GW2 uses. Every other method logs once that it
  isn't supported and returns 0. `SteamClient017` is NULL: the library asks for it as well and does
  without.
- **24 known versions.** `Steam_IsKnownInterface` says yes to a version only when it is on my list
  and the player's Steam has it. One that is missing makes the login fail instead of calling into an
  interface I haven't seen.
- **Callbacks are converted by size.** 152 goes from 16 to 24 bytes, 331 from 12 to 16 and 163 stays
  at 8. One whose size or content isn't what I know is dropped, counted and logged. The queue holds
  64 and then stops asking Steam for more, so a purchase is never lost.
- **A ticket comes with its genuine 163, or not at all.** `GetAuthSessionTicket` returns a handle only
  when Steam's own callback for it is in the queue. After 30 s, or on an error, I cancel the ticket
  and return 0. I never make a 163 up, and it goes only to the thread that asked.
- **The guest gets pipe and user numbers of mine**, new for each session, so it can't use an old one.
- **I check whose library it is before I open it.** `codesign` has to accept Steam's app and the
  library for Valve's team, they and their folders have to be the player's and not writable for
  everyone, and a file that changes during the check fails it. Steam has to be running and be Valve's
  too. There is one exception: Valve ships the header `Breakpad.h` with Windows line endings but
  signed it with Unix ones. I accept that one file when its content with Unix line endings has the
  signed hash, and nothing else.
- **The running Steam is checked from outside.** `SecCodeCheckValidity` fails with -108 in a process
  that has Mach9's `winerealloc.dylib`, as all of Mach9's do. So `codesign`, in a process of its
  own, checks the file that Steam runs for Valve's team. The kernel (`csops`) has to say
  that the process's signature is valid, not ad hoc, not the linker's and not debugged, and that its
  code hash is one `codesign` reads from that file. Then I look again: the file, the process's start,
  path, flags and hash have to be what they were. This check goes without `--strict`, which refuses
  the Finder attribute that Steam's updater leaves on its folder.
- **No secrets in the log.** A failure is one of a fixed set of words. No ticket, Steam ID, handle,
  order or path is ever logged.

It has no switch (ADR 0004). Nothing loads it until that registry value names it, and that is the
app's to write.

## Consequences

- `wine.zsh build steamclient` makes both files. The name isn't in the default list, because the
  engine's commit has no such module and the base build would fail on it.
- **Nothing compares it.** ADR 0002's gates hold my files to the engine's, and here there is none. The
  step "Stage gw2steamclient" checks that the DLL is ARM64X with the spec's exports, and that the
  unix side is arm64 and links macOS's own libraries and Wine's `ntdll.so` only.
- It is published as `gw2steamclient-arm64-<commit>.tar.xz` in `arm64-builds`. The DLL goes to
  `lib/wine/aarch64-windows` and the `.so` to `lib/wine/aarch64-unix`. Wine puts the DLL into
  `system32` when it makes or updates a prefix. A prefix that is up to date already gets it at its
  next `wineboot -u`, or from the app.
- A pull request that reaches only this module builds and tests only it (ADR 0032).
- `tests/gw2/steamclient/run.sh` compiles the module's own sources on Linux and runs them against a
  made-up Steam library, in Lint: 20 login cycles and the ways each step can fail, under ASan with
  UBSan and under TSan. `tests/gw2/gw2steam.c` loads the real files in the engine, on a runner without
  Steam. No test here has a real Steam behind it. That is a check on a Mac.
- `configure` and `configure.ac` get a line each for the module, the first lines of mine in them
  (`UPSTREAM.md`).
- `SteamAppId` and `SteamGameId` are set in the process before Steam's library opens, and a program
  the game starts afterwards inherits them.

## What I left out

- **Steam's overlay.** It has to be in the process before the first Metal device, which is the Mac
  driver's part and a change of its own (ADR 0038).
- **The rest of Steam's interfaces.** GW2 asks whether it knows them and doesn't call them.
