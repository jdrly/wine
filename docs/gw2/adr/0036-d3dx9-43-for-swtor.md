# d3dx9_43.dll is a fourth file of mine, for SWTOR on Mac

Decided 2026-12-24. Status: accepted. Amended 2026-12-25 with the scene scale,
2026-12-29 with the prepared evaluation, the batched state manager and the fixes to Wine's own code,
and 2027-01-02 with the x64 hot setters.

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

## The prepared evaluation

`BeginPass` and `CommitChanges` work out the constants of both shaders each time. Per call Wine looked
each constant's parameter up through the effect's copy of a shared one, derived the shape of each upload
again, interpreted the preshader operand by operand, and walked all samplers of the pass. The answers
don't change between two calls, so an evaluator now makes a plan when it is first used, in
`swtor_eval.h`, and keeps it:

- where each parameter's version and value are, how its value gets into the registers, and which
  registers go up in one call,
- the preshader as a flat list of operations. When none of its inputs has other bytes than last time, it
  doesn't run, and its outputs still go up as before,
- whether a commit has samplers to look at. When their states come only from constants and objects, there
  is nothing to set until an object changes.

A setter also compares a handle's four magic bytes inline, where `strncmp` was a call into
`ucrtbase.dll`.

**The device and the state manager see no difference:** the same calls, in the same order, with the same
bytes, also when a call fails or a state manager sets a parameter in the middle of a commit. So it
has no switch, for the same reason as the first two patches above. What a plan can't express, more than
64 constants or a preshader that indexes its registers for instance, stays with Wine's code.

**A plan holds addresses in the pool,** and a pool moves its shared parameters when a new effect makes it
grow. The pool counts its moves, and a plan with an older count looks its addresses up again, also after
each call of the state manager, which could have created that effect.

**A plan costs memory:** about 2 KB for each shader that is used, kept until the effect goes.

**It has not run in the game.** In a benchmark on my M5 Max, a made-up frame of 3,778 draws, the effect
calls took 1.16 ms instead of 1.77 with warm caches and 1.50 instead of 2.45 with cold ones (medians).
That was the build before I added two checks, for a register that a parameter shares with the
preshader and for the pool moving during a call, and compared a handle a byte at a time. What it saves in the game is still to be measured.

## The batched state manager

SWTOR's renderer gives its effects an `ID3DXEffectStateManager`, and its methods are x64 code. `BeginPass`
called them one by one, for a shader, each run of its constants and each state of its samplers, and every
call left ARM64EC code for the emulator and came back.

Now `swtor_manager.h` lists these calls, and x64 code inside `d3dx9_43.dll`, `swtor_batch_x64.c`, makes
them. That is one transition for a shader. I look at one thing only: whether the manager's `SetTexture` is x64
code, which `RtlIsEcCode` says. What the manager does with a call I neither know nor ask. One that is ARM64EC
code gets its calls as before, and so does the device when there is no manager.

**The manager sees no difference:** the same calls, in the same order, with the same arguments, and the
effect in the same state. A batch evaluates the constants before the shader is set, where Wine does it after.
So:

- the x64 code records the evaluation after the shader was set, and not before, because a manager can commit
  or begin a pass from that call,
- the batch stops at a call that failed, and at one that took a new version of a parameter: it set one, or began
  or committed a pass. `SetStateManager` takes a version too, so a batch also stops when its manager is
  replaced. The calls left are made one by one, as Wine makes them. When it was the shader's own call, the
  constants are evaluated again,
- a shader whose constants come out different when they are evaluated twice gets no batch. That is one with a
  preshader that reads a temporary register before it writes it, and one with a matrix of another type than its
  registers, which Wine converts in place with the components the matrix doesn't fill. Neither does a shader
  without a plan or with more than 64 calls,
- a shader gets no batch while the state manager is getting its registers. A manager can set a parameter and
  begin the pass again from such a call. When the shader can't be set then, Wine leaves the registers as they
  were, and a batch would already have the new values in them.

One case is left. `OnLostDevice` releases an effect's textures without a new version of their parameters. A
manager that calls it from the middle of a batch would still get the old pointer for a texture later in that
batch, where Wine passes null.

**The build rule is Wine's.** `#pragma makedep arm64ec_x64` compiles a source with `x86_64_CC` for the ARM64EC
half of a module, as `oleaut32` and `rpcrt4` have it for their thunks. So the file is one more line in
`dlls/d3dx9_43/Makefile.in`, and `wine.zsh` and the workflow stay as they are. In the ARM64 half the object is
empty. Other versions of the DLL don't have the line, and `swtor_batch.h` leaves batches out of them.

**The file has one import more,** `RtlIsEcCode` from `kernel32.dll`, in the ARM64EC view alone. The engine's
`kernel32.dll` exports it. `pe.zsh compare` allows that import in `d3dx9_43.dll` once and nothing else, and
`pe.zsh objects` allows `swtor_batch_x64.o` as a new object, when it is x64 code in the ARM64EC half and ARM64
code in the other.

**It has not run on a Mac.** I built the whole ARM64X file on Linux with the llvm-mingw the workflow pins. Its x64
code is in the X64 range of the code map, and both gates pass against a build of the engine's commit there. In
the benchmark above, an earlier version with the x64 code in a module of its own took the frame from 1.16 to
1.02 ms with warm caches and from 1.50 to 1.37 with cold ones.

## The x64 hot setters

In my modelled frame of SWTOR's renderer, x64 code calls `SetMatrix`, `SetVector`, `SetFloat` and
`SetInt` about 19,000 times per frame. Each call left FEX for ARM64EC just to compare a few bytes and
bump a version counter. Now `swtor_batch_x64.c` carries x64 entries for those four methods as well, and
on ARM64EC `swtor_manager.h` installs them into a copy of `ID3DXEffect_Vtbl` once through
`InitOnceExecuteOnce`.

- **No hardcoded offsets.** `struct d3dx_effect` and `struct d3dx_scene` live in `d3dx9_private.h`, so
  both `effect.c` (ARM64EC) and `swtor_batch_x64.c` (x64) read the same C struct definitions with
  `offsetof` and `_Static_assert` checks at compile time. `swtor_batch_x64.c` also exports a read-only
  `struct d3dx_x64_layout` table of its `sizeof` and `offsetof` values, and `swtor_manager.h` compares
  it against the ARM64EC compile's own table before installing the x64 vtable. Any ABI mismatch falls
  back to the ARM64EC vtable instead of corrupting memory.
- **Common cases inline, everything else to ARM64EC.** A handle is validated for alignment and its four
  magic bytes short-circuit byte by byte so a short parameter name never reads past its NUL terminator.
  The fast path runs only when there is no active parameter block, the value pointer and backing data
  are non-null, the parameter is not an array (`element_count == 0`) or annotation
  (`top_level_param != NULL`), and its class, type and dimensions match the hot case: 4x4 row-major
  float matrix for `SetMatrix`, 2/3/4-component float vector for `SetVector` (falling back for the
  three `D9MT_SCENE_SCALE` parameters when scene scale is active), and 1x1 float or int scalar for
  `SetFloat` and `SetInt`. Equal bytes return `D3D_OK` without dirtying; changed bytes are copied
  inline with `__builtin_memcpy` and bump `versions->counter` and either `shared_data->update_version`
  or `top_level_param->update_version` (stopping any enclosing state-manager batch identically to
  `set_dirty`). Every other case (NULL pointers, names, wrong class/type, color fixups, column-major or
  partial matrices, arrays, annotations, parameter blocks, scaled scene parameters) tail-calls the
  native ARM64EC setter directly.
- **No new import and no new object.** All four setters live in `swtor_batch_x64.c`, using only inline
  copies and XOR compares, so `d3dx9_43.dll`'s imports stay identical to the engine's plus the single
  `RtlIsEcCode` import already allowed by `pe.zsh compare`, and `pe.zsh objects` stays unchanged.
- **No Mac measurement yet.** In the synthetic frame benchmark on my M5 Max, an earlier version with the
  x64 code in a module of its own, hardcoded offsets and simpler fallbacks took the frame from 1.02 to
  0.87 ms with warm caches and from 1.37 to 1.18 ms with cold ones. Real in-game impact and live Mac
  `d3dx9.zsh` verification for this build remain pending.

## Fixes to Wine's own code

The test for the two parts above had to leave out some of the sanitizers' checks, since Wine's own code
failed them. These bugs are in the engine's file too, and I fixed them in mine, so the test leaves out nothing:

- a vector of floats or integers in fewer boolean registers than it has components wrote past the end of the
  register table. A matrix there lost the part of its last row that has registers,
- a preshader without a literal section failed an assertion, and one with an empty section copied 0 bytes to null,
- an effect never freed its copy of its file, nor the names of the constants to skip. Each clone has a copy too,
- a pass that sets one register from a shorter value (`VertexShaderConstant1[1] = 3.0f`) sent what was on the
  stack for the rest. Wine's own test found garbage there on native as well. It is 0 now,
- a value of 4 bytes in a parameter block put the next record, with its pointers, at an address that isn't
  aligned for them, and `CloneEffect` took an address in a null pool. Both worked, but C leaves them undefined.

A pass that sets several registers still sends only the first vector and zeros for the others. That looks like
a bug, but native does it, and Wine's test holds it to that (`test_effect_states`).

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
  the game loads. The copies and compares are in `swtor_d3dx9.h`, the plans in `swtor_eval.h` and the batches
  in `swtor_manager.h`, `swtor_batch.h` and `swtor_batch_x64.c`, files of mine, with hooks in `effect.c`,
  `preshader.c` and `shader.c`.
- Up to the prepared evaluation I left `d3dx9_private.h` alone, and `pe.zsh objects` held every object but
  two to my base build's. The plan and the versions need fields in that header, and all objects but
  `d3dx_helpers.o` include it. So the gate now lets those differ, and holds `d3dx_helpers.o` alone. In
  a local build of the commits before and after, with debug info stripped, only `effect.o`,
  `preshader.o` and `shader.o` differed, for both architectures. `pe.zsh compare` still holds the whole
  file to the engine's sections, exports and imports, but for the batch's one import. The prepared
  evaluation adds none.
- A pull request that reaches only this file builds and tests only this file (ADR 0032). A full run
  builds one more module, and its lane `full-window` runs `tests/gw2/d3dx9.zsh`.
- `tests/gw2/d3dx9_effect.c` counts what an effect uploads, through a state manager and a stub of a
  device. Under the engine with my file every check has to pass, including verifying that `SetInt`,
  `SetFloat`, `SetVector` and `SetMatrix` sit in x64 code via `RtlIsEcCode`. Under the engine's own only
  check 7 has to fail, a value held already that is uploaded again. A third run has my file with
  `D9MT_SCENE_SCALE=0.6666667`, and the three parameters have to come out of a preshader scaled. Its state
  manager is x64 code, so under my file each `BeginPass` is a batch. With `GW2_D3DX9_FUZZ=24:12000`,
  `d3dx9.zsh` also runs 288,000 random operations (24 seeds x 12,000 ops) on both my `d3dx9_43.dll` and
  the engine's own and requires all 24 per-seed digests of return codes, getter readbacks and shadow
  constant registers to match byte-for-byte.
- `tests/gw2/d3dx9_eval` builds `effect.c`, `preshader.c`, `shader.c` and `swtor_batch_x64.c` with gcc
  for Linux, and Lint runs it under ASan and UBSan. It makes the same 288,000 random calls (24 seeds x
  12,000 ops) on two sets of random effects, one with plans, batches and x64 setters and one without,
  and compares each call on the device and the state manager as well as periodic `GetValue` readbacks.
  The effects are cloned, share pools that grow, record and apply parameter blocks, carry annotations,
  and some of the calls fail or set parameters from a callback. Before the random effects it runs small
  cases for each bug of Wine's under "Fixes to Wine's own code", plus adversarial edge cases and
  `D9MT_SCENE_SCALE` checks for the x64 setters. Afterward it runs six negative break controls (mutating
  a temporary copy of `swtor_batch_x64.c` to corrupt an offset, skip dirtying, skip parameter-block
  recording, skip shared-parameter versioning, skip scene scaling or truncate a vec3 copy) and confirms
  every fault is caught.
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
