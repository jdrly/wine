# kernel32.dll is a sixth file, for module snapshots

Decided 2027-01-01. Status: accepted.

`swtor.exe` lists its own modules about every 2.2 seconds, with `CreateToolhelp32Snapshot()` and its own
process id. Wine opens a handle to the process even then, and a read through a handle is a call to the
wineserver. I counted 224 `read_process_memory` calls for one list, and the game's main thread stalled for
1.9 to 3.0 ms on each. With `GetCurrentProcess()` in place of a handle, `ntdll` copies the memory itself.
Wine does that already when the id is 0.

How much of the stall that saves in the game is still to be measured.

So the fork builds a sixth file, my `kernel32.dll`: the engine's commit plus changes to `fetch_module()` in
`dlls/kernel32/toolhelp.c`.

- **Our own id gets no handle.** It takes the path of the id 0, and that pseudo-handle is never closed.
- **A handle is closed on every way out.** One stayed open when `IsWow64Process()` failed.
- **A rewritten path has room for its NUL.** A 64-bit process that lists a 32-bit one turns `system32` into
  `syswow64` in each path, and `lstrcpyW()` wrote two bytes past a path that was the folder alone.
- **The list of modules doubles when it is full.** It grew by one entry at a time, with a copy of all of
  it each time. When there is no memory for more, the snapshot fails with `ERROR_NOT_ENOUGH_MEMORY` and
  frees what it had. Wine lost the old array and then read through a null pointer. It also lost one when
  the first module's name couldn't be read.

**It has no switch** (ADR 0006). A program gets the same list. Two results change: a process that lets
nobody open it can now list its own modules, as it could with the id 0, and a snapshot without memory fails
and no longer crashes.

## Consequences

- `wine.zsh build kernel32` makes `dlls/kernel32/aarch64-windows/kernel32.dll`. The scope `kernel32` checks,
  strips, tests and publishes it as `dwrite.dll` is (ADR 0043), as `kernel32-arm64-<commit>.tar.xz` in
  `arm64-builds`. A full run builds it too, and its lane `full-window` runs `tests/gw2/kernel32.zsh`. The
  other files and their archives stay as they are.
- Every program loads `kernel32.dll`, so `pe.zsh` matters more here than for my other PE files: the machine,
  sections, exports and imports are the engine's, and `toolhelp.o` is the only object that changes.
- `tests/gw2/native/toolhelp_ownpid.c` builds `toolhelp.c` for Linux over a made-up process, and Lint runs
  it. It counts handles and fails each allocation and each read in turn.
- `tests/gw2/toolhelp.c` lists modules under the engine. With my file it passes. With the engine's own only
  the last check has to fail, the list of a process that nobody may open.
- An app that wants the file pins it. I build the ARM64X file alone, so a 32-bit program keeps the engine's
  i386 `kernel32.dll` and its old behaviour.
