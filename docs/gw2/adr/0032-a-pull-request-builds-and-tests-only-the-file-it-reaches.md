# A pull request builds and tests only the file it reaches

Decided 2026-12-24. Status: accepted. Replaces the selection of ADR 0012 and the lanes of ADR 0016,
reverses 0012's "no cached base build", and changes what ADR 0028 asks of a pull request's run.

Changed on 2026-12-26 by ADR 0041: no pull request, push or night starts a run. I name the scope when I start
one, a narrow one can publish its own archives, and `trust.c`, `session.h` and `unixlib.h` mean
`winemac+steamclient`.

Changed on 2026-12-25 by ADR 0040: the workflow is `.depot/workflows/gw2.yml` and runs on Depot, on
`depot-macos-27`. The tiers are as below, but no push skips its lanes, also not after a full run.

Changed on 2026-12-25 by ADR 0039: every lane runs in the build job, on the same runner, as the tests of
`winemac.so` do. The lanes and what they run are as below.

Changed on 2026-12-25 by ADR 0038: `trust.c`, `session.h` and `unixlib.h` of `gw2steamclient` are in
`winemac.so` too, so they mean a full run.

Changed on 2026-12-25 by ADR 0037: `gw2steamclient` is a scope of its own, without a base build or a
compare. Its fixtures run in Lint, so every run has them.

Changed on 2026-12-24 by ADR 0036: `d3dx9_43.dll` is a fourth file, tested as `mmdevapi.dll` is.

Since ADR 0025 I have three files, and most of my pull requests change one of them. Each still ran
nearly everything, because nearly every one touched `tests/gw2` or `gw2.yml`, and that set `TESTS=1`.
It had to touch `gw2.yml`, since the Mac driver's tests were steps in there. In run 51459340820 the
build job took about 281 s and the lanes came after it, one of them with 118 s of fullscreen tests
that only the Mac driver can fail.

So a run has one of three sizes:

| Run | Builds | Tests |
|---|---|---|
| Only `*.md` and `docs/` | nothing | nothing |
| A pull request that reaches one of my files | that file | `winemac.so` or `mmdevapi.dll`: its script, in the build job, on the same runner. `ntdll.so`: the lanes `ntdll-core` and `ntdll-heat`, with short runs |
| A pull request that reaches two, a shared file or a file I don't know, every push and the nightly run | all three | the lanes `full-window`, `full-core` and `full-heat`, at full length |

- **One table says what a path reaches**, in `.github/gw2/scope.py`. A path without a row, everything
  under `.github` but Markdown, `run.zsh` and `lib.zsh` mean a full run. So does a list of changed
  files that GitHub doesn't give me whole. `tested.py` imports the same table, so the two can't
  disagree.
- **Each file's tests are in a script of their own**: `tests/gw2/winemac.zsh`, `ntdll.zsh` and
  `mmdevapi.zsh`. A new test goes there, and `gw2.yml` stays as it is.
- **A pull request takes the base build from a cache.** Its key has the macOS build, Xcode, the SDK,
  both compilers, Homebrew's packages, the deployment target, the engine and its commit, the gate and
  the hashes of `wine.zsh`, `compare.py` and `pe.zsh`. Anything missing is a miss, and the run builds
  the engine's commit itself. Only a push to `gw2-on-mac` writes one, after its compares are green.
  The kept build is held to the engine's file again in every run that uses it.
- **A pull request compiles through the ccache a push left**, so mostly the objects it changes.
  `compare.py fork` and the fork point's build are gone from the workflow.
- **A push and the nightly run read none of these caches.** They start from an empty ccache, compile
  every object, compare the base build with the engine's file and run both broken builds. Publish
  happens only on a push to `gw2-on-mac`.
- **The nightly run** (`schedule`, 03:23 UTC) also owes the engine's own bugs (ADR 0009) every time.
  It shows a new runner image or a rare failure on a day I push nothing.

## Consequences

- A reduced run can't stand in for a push's tests. `tested.py` wants the three `full-*` lanes green in
  one run, and only a full run has jobs with those names. So after a pull request with one scope the
  push runs the three lanes before it publishes. The full tests then run once, after the merge.
- A push after a full pull request run still skips the lanes, also when the pull request changed a
  subsystem's tests or documents: those tests ran at full length on the identical tree. A change to
  the workflow, a CI script, `run.zsh`, `lib.zsh` or actionlint's config always runs them again.
- `GW2_FULL=0` is the short ntdll run: 8 s bursts of `wakes.exe` instead of its long runs, one spin
  run less for each setting, and no `leftover.exe`. `matrix.zsh` no longer runs `dlsuspend.exe`,
  `fullscreen.exe`, `layered.exe` and `window.exe` a second time in block 2 there. The full lanes keep
  the 60 s soak and all of those, since a program with a window can hang on my `ntdll.so` too.
  Since 2026-12-29 both lengths run `spin.exe` the same way, once for each setting and clock, and
  neither runs `fullscreen.exe` in block 2, where it had nothing to do. The portable tests that Lint
  runs on Linux no longer run on the Mac too.
- Not set, `GW2_FULL` and `GW2_MATRIX_FULL` mean the long runs, so a forgotten variable costs minutes
  and hides nothing.
- A new block of `matrix.zsh` has to go into one lane's list in `ntdll.zsh`, or no lane runs it.
- A new test program needs a row in `scope.py`. Without one its pull requests run everything, which
  is slow but safe. A wrong row skips tests until the push runs them, before Publish.
- The first push after a move to another Xcode, image or engine commit fills the caches again. Until
  then pull requests build the engine's commit themselves. GitHub drops a cache nobody read for
  7 days, with the same result.
- Only a pull request's run is cancelled by its next push. Each push to `gw2-on-mac` has a
  concurrency group of its own, and Publish runs one at a time.
- GitHub runs the schedule from the default branch, leaves schedules off in a fork until I turn them
  on, and turns the workflow off after 60 days without activity in the repository.
- I expect 5 to 6 minutes for a pull request that changes only the Mac driver, about 2.5 for
  `mmdevapi.dll`, and about 3 plus 6 for `ntdll.so`. These are sums from run 51459340820's steps, not
  measurements. The fullscreen tests' 118 s are the largest part of the first. I put the measured
  times here once each kind has run.

## Alternatives I rejected

- **`WINE_NO_CCACHE=1` on a push.** Mach9 builds with ccache, and without it the source paths the
  compiler writes into the files differ, so the strict gate fails (`wine.zsh`). An empty ccache with
  `CCACHE_RECACHE=1` compiles every object just as well and keeps the paths.
- **A cache of the base build that a pull request may write.** The next run would trust objects no
  green push stood behind.
- **Trusting a kept base build without a compare.** The compare takes seconds, and it is the proof
  ADR 0002 asks for.
- **Letting a push skip its lanes after a reduced run.** Publish would then ship files whose other
  tests nobody ran.
- **Paths filters in the workflow's `on:`.** They can start a run or not, but can't choose its parts,
  and a second list of paths would drift from `tested.py`'s.
- **A runner for each script.** Five macOS jobs at once are all my account has, for four repositories.
  A Mac driver change needs one runner, and a second would only add its setup.

## Evidence

- jdrly/gw2-on-mac#569, and #217, #229, #323, #501 and #531 for what this replaces.
- Run 51459340820, the last green pull request run before this: the blocks of `matrix.zsh` took 94 s
  (1), 41 (1b), 122 (2), 29 (3), 54 (3b), 148 (4), 48 (5), 56 (6) and 37 (8), so 336 s for
  `full-core` and 293 s for `full-heat`.
- `scope.py --self-test` and `tested.py --self-test`, which Lint runs.
