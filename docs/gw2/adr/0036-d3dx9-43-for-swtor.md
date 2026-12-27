# d3dx9_43.dll is a fourth file of mine, for SWTOR on Mac

Decided 2026-12-24. Status: accepted. Amended 2026-12-25 with the scene scale.

SWTOR draws through D3DX9 effects, Wine's `d3dx9_43.dll`. It sets an effect's parameters again in each
effect phase, also those that hold the value already, and at each commit Wine reruns the preshaders
that read them and uploads their constants again. SWTOR on Mac has installed
a cheaper `d3dx9_43.dll` of its own since 0.1.11, an x86_64 build for CrossOver's engine. To run the
game on this fork's engine it needs the ARM64X one, and the build, the checks and the publishing for
that are here.

So the fork builds a fourth file, my `d3dx9_43.dll`: the engine's commit plus three of SWTOR on Mac's
patches (`patches/` in jdrly/swtor-on-mac), and a fourth since the amendment, the scene scale below.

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

**None of these three has a switch.** ADR 0004 wants one for a change of behaviour. The first two change no
result. The third does change what is uploaded, and SWTOR on Mac had it behind
`WINE_D3DX9_SKIP_EQUAL_SETS=1`, which its wrapper set for the game. Here the file itself is the
switch: only SWTOR on Mac installs it, for one game that wants it, and the engine's own file turns it
off. The setters run for every parameter of every object, so I don't want a test of a variable
in them either.

**GW2 stays as it is.** GW2 on Mac doesn't install the file, and the game is a DirectX 11 program. No
other file of mine contains or links this code.

## The scene scale

d9mt, SWTOR on Mac's Direct3D 9 driver, can draw the 3D scene smaller than the backbuffer, let MetalFX
scale it up and draw the interface at full size. `D9MT_SCENE_SCALE` turns that on, from 0.5 to 0.9. The
game doesn't know about it and goes on setting the backbuffer's size in its effects. Their preshaders
compute texel steps from it, so d9mt only sees the results, in registers without a name.
`shadowDitherCinematicMutiplier` (the game's spelling) is in 2,500 preshader tables of the game's
`shaders.bin` and in no shader's own table. So the values have to change here, before the preshader runs,
and I left this out at first only because it is a feature and not a cheaper call.

This is `d3dx9-scene-scale.patch` of SWTOR on Mac. With the variable set and a single-sample backbuffer
of at least 1280x720, `SetVector`, `SetValue` and `SetFloatArray` store other values for three
parameters of four floats:

- `renderTargetSize` and `screenSize`, when they are set to the backbuffer's size, get the scene's size
  and its texel steps. Any other size, a shadow map's for instance, stays.
- `shadowDitherCinematicMutiplier` gets no jitter and a filter of 0.85/1.5 of its width. Upscaling
  would sharpen the dither into a checkerboard.

What I decided for the port:

- **No switch of mine.** The file reads d9mt's variable, once, at the first effect. Without it the only
  thing left is a test of one field per set, and every value is stored as before.
- **The size is d9mt's.** `d3dx_scene_scale_size()` is `computeSceneScaleDims()` of d9mt's
  `driver/mtl/mtl_metalfx.h`. The two have to change together, or the effects sample beside the scene.
  The test has 40 sizes that d9mt's function gave.
- **No new import.** `pe.zsh` holds the file to the engine's imports. `getenv` is one of them. I look up
  `strtof`, which d9mt parses the variable with, in `ucrtbase.dll` at run time.
- **The names are looked up once per effect,** and a set compares pointers. The patch compared strings.
- **Each effect keeps the backbuffer's size,** where the patch had one cache for all, with a lock-free
  protocol around it. `OnLostDevice`, `OnResetDevice` and a new effect make every effect ask again, and so
  does a size that isn't the one it kept.

A parameter block records the values as they are set, and applying it stores them unscaled. An effect
read back with `GetVector` returns the scaled values. SWTOR on Mac's patch does both too. The default
values in an effect file stay as they are.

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
  has to fail, a value held already that is uploaded again. A third run has my file with
  `D9MT_SCENE_SCALE=0.6666667`, and the three parameters have to come out of a preshader scaled.
- No test here draws anything or measures time. How much it saves in the game on this engine is a
  measurement on a Mac.

## What I left out

- **The counters** (`d3dx9-counters.patch`). They measure the effects behind a variable of their own,
  which this file doesn't need to work.
- **An i386 file.** The game is an x64 program, and the engine's own i386 file stays.

## Evidence

- jdrly/swtor-on-mac `59b36d0` (its #165, the first two patches) and `398d663` (its #166, equal sets),
  both in 0.1.11, and `patches/d3dx9-scene-scale.patch` at `530e846`.
- `computeSceneScaleDims()` of jdrly/d9mt `12d7a1b`.
