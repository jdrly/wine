# The engine tests run on the build's runner

Decided 2026-12-25. Status: accepted. Replaces the one job per lane of ADR 0016, and changes where
ADR 0028 looks for the lanes.

Changed on 2026-12-25 by ADR 0040: the one runner is Depot's `depot-macos-27`, not `xcode-27`, and
`tested.py` finds no pull request run there, so every push runs its lanes.

GitHub often has no `xcode-27` runner for me. A job that gets none is cancelled after about 15 minutes
without having run a step. A full run asked for four, one for the build and one for each lane, and a
pull request that reaches only my `ntdll.so` asked for three. Each was another chance to wait, and one
that failed held up the whole run:

- Run 51761118800, a push. In attempt 1 the build got no runner. In attempt 2 it did and passed in
  7 minutes, and then none of the three lanes got one. In attempt 3 none of them did again. The push
  published nothing.
- Run 51752510412, a pull request. In attempt 1 the build, `full-window` and `full-heat` passed, and
  `full-core` was cancelled after 35 minutes without a step. It needed a second attempt.

So the build job runs the lanes itself, on the runner it already has, as it has done since ADR 0032
for a pull request that reaches only my `winemac.so`, `mmdevapi.dll`, `d3dx9_43.dll` or
`gw2steamclient`. The lanes stay as they were, `full-window`, `full-core` and `full-heat`, or
`ntdll-core` and `ntdll-heat`. Each is a step named `Tests on the engine (<lane>)`, one after the
other.

- **No lane starts unless everything before it passed**: the compares, the staging and the uploads. A
  red lane doesn't stop the next, so one push shows every failure, and the job is red after it.
- **Each lane has a folder of its own**, with its engine trees unpacked from the tarball, its booted
  prefixes and its copy of the test programs. The next lane deletes it before it starts.
- **The build waits for "Tested tree"**, since a step has to know whether the push owes its tests.
  That job takes seconds and runs beside "What this run owes", which the build waited for already.
- **`tested.py` reads the build job's steps.** In one run it wants Lint, a green build job and in that
  job exactly the three `full-*` steps run and green. A full run lists the two `ntdll-*` steps as
  skipped, so a skipped step counts as one that isn't there. Its self-test also holds the names in
  `gw2.yml` to `scope.py`'s.
- **Publish wants proof of the lanes, not only a green build.** Either `tested.py` found the tree
  green, or the build job says that all three full lanes passed in it.

## Consequences

- A run asks for one `xcode-27` runner, not three or four.
- A full run takes longer when runners are free. From the steps of 51752510412 and 51761118800 I expect
  5 to 7 minutes for the build, then about 5 for `full-window`, 7 for `full-core` and 5.5 for
  `full-heat`, so 23 to 25 in all. Side by side it was about 15 without a queue. These are sums, not
  measurements.
- Running a failed lane again runs the build again, since GitHub repeats whole jobs.
- A lane has 20 minutes, as its job had, and the job keeps its 60. If all three lanes hang, the job's
  limit ends the last one.
- The test programs are no longer an artifact, since no other job reads them.
- What a lane leaves outside its folder, in `/tmp` or in the window server, the next lane now sees.
  `full-core` fails on a counters file in `/tmp`, so it runs before `full-heat`, and `full-window` runs
  before both, under the engine's own `ntdll.so`, which writes none.

## Alternatives I rejected

- **Running the cancelled jobs again.** That is what I did, and attempt 3 of 51761118800 shows that it
  can fail as often as I try.
- **One job for the build and one for all the lanes.** Two runners are still two chances to wait, and
  the second would repeat the setup.
- **The lanes side by side on the one runner.** It has 3 CPUs, and `matrix.zsh`'s blocks already run
  several programs at once and check their timing (ADR 0016).
- **One pair of trees for `full-core` and `full-heat`.** It would save about 30 s, and a prefix or a
  program that one lane changed could then decide the other's result.
- **Another runner image for the tests.** ADR 0003 has why I am on `xcode-27`. `winemac.so` is built for
  macOS 27, so an older image can't run it.

## Evidence

- Runs 51761118800 (attempts 1 to 3) and 51752510412 (attempts 1 and 2), their jobs and steps.
- Runs 51648965378 and 51625087060, where the build job tested my `winemac.so` itself and passed.
- `tested.py --self-test`, which Lint runs.
