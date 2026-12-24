# d3dx9_43.dll is a fourth file of mine, for SWTOR on Mac

Decided 2026-12-24. Status: accepted.

SWTOR draws through D3DX9 effects, Wine's `d3dx9_43.dll`. It sets an effect's parameters again in each
effect phase, also those that hold the value already, and at each commit Wine reruns the preshaders
that read them and uploads their constants again. SWTOR on Mac has installed
a cheaper `d3dx9_43.dll` of its own since 0.1.11, an x86_64 build for CrossOver's engine. To run the
game on this fork's engine it needs the ARM64X one, and the build, the checks and the publishing for
that are here.

So the fork builds a fourth file, my `d3dx9_43.dll`: the engine's commit plus three of SWTOR on Mac's
patches (`patches/` in jdrly/swtor-on-mac).

- **Fixed copies** (`d3dx9-fixed-copies.patch`). Parameter values and shader constants of the usual
  sizes, 4 to 64 bytes, are copied inline and not through `memcpy`, which here is a call into
  `ucrtbase.dll` for a few bytes.
- **Clean constant tables** (`d3dx9-clean-constant-tables.patch`). A commit first looks at whether any
  input of a shader's constants is newer than its last upload. When none is, it skips the walk over
  the table, which would have uploaded nothing.
- **Equal sets** (`d3dx9-equal-sets.patch`). A setter that gets the bytes a parameter holds already
  leaves it clean, so the next commit uploads nothing for it. Wine's `SetFloat` and `SetInt` do that
  today. This adds `SetValue` for numeric parameters, `SetBool`, and for float parameters
  `SetFloatArray`, `SetVector`, `SetVectorArray` and `SetMatrix`. The compare stops at 256 bytes. SWTOR on
  Mac's patch has that limit for arrays such as bone matrices, where comparing costs more than the
  upload it can save.

**None of them has a switch.** ADR 0004 wants one for a change of behaviour. The first two change no
result. The third does change what is uploaded, and SWTOR on Mac had it behind
`WINE_D3DX9_SKIP_EQUAL_SETS=1`, which its wrapper set for the game. Here the file itself is the
switch: only SWTOR on Mac installs it, for one game that wants it, and the engine's own file turns it
off. The setters run for every parameter of every object, so I don't want a test of a variable
in them either.

**GW2 stays as it is.** GW2 on Mac doesn't install the file, and the game is a DirectX 11 program. No
other file of mine contains or links this code.

## What equal sets can change for a program

A parameter set to its own value isn't uploaded again at the next commit. A program can see that when
it counted on the upload:

- it changed the constant on the device itself, past the effect, and set the parameter to bring it
  back,
- its state manager failed an upload, and it set the parameter again as a retry,
- a pass assigns a constant register that its shader's constants use as well.

`BeginPass` still uploads everything, and a parameter block still records every set. SWTOR on Mac has
had this on for the game since 0.1.11.

## Consequences

- `wine.zsh build` makes `dlls/d3dx9_43/aarch64-windows/d3dx9_43.dll` with the other three. It is
  checked, stripped, tested and published as `mmdevapi.dll` is (ADR 0025), as
  `d3dx9-arm64-<commit>.tar.xz` in `arm64-builds`.
- Its sources are in `dlls/d3dx9_36`, which every `d3dx9_*.dll` of Wine is built from. I build the one
  the game loads. The copies and compares are in `swtor_d3dx9.h`, a file of mine, with hooks in
  `effect.c` and `preshader.c`. I left `d3dx9_private.h` alone, so only those two objects may differ
  from my base build's, and `pe.zsh objects` holds the others to it.
- A pull request that reaches only this file builds and tests only this file (ADR 0032). A full run
  builds one more module, and its lane `full-window` runs `tests/gw2/d3dx9.zsh`.
- `tests/gw2/d3dx9_effect.c` counts what an effect uploads, through a state manager and a stub of a
  device. Under the engine with my file every check has to pass. Under the engine's own only the last
  has to fail, a value held already that is uploaded again.
- No test here draws anything or measures time. How much it saves in the game on this engine is a
  measurement on a Mac.

## What I left out

- **The counters** (`d3dx9-counters.patch`). They measure the effects behind a variable of their own,
  which this file doesn't need to work.
- **The scene scale** (`d3dx9-scene-scale.patch`). It is a feature with a setting, not a cheaper call.
- **An i386 file.** The game is an x64 program, and the engine's own i386 file stays.

## Evidence

- jdrly/swtor-on-mac `59b36d0` (its #165, the first two patches) and `398d663` (its #166, equal sets),
  both in 0.1.11.
