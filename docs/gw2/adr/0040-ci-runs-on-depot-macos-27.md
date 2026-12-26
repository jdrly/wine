# My CI runs on Depot, on depot-macos-27

Decided 2026-12-25. Status: accepted. Moves the runs of ADRs 0032 and 0039 from GitHub Actions to
Depot CI, and turns off the skip of ADR 0028.

Changed on 2026-12-26 by ADR 0041: the workflow starts by hand only, for a release or a pinned archive. The skip is
back, with a job of its own as the proof, and GitHub's copy can publish too.

ADR 0039 brought a run down to one `xcode-27` runner, and the next push didn't get even that one. In
run 51776481992 the build was cancelled three times out of three, each after 15 minutes in the queue
and without a step, so `22f1db89ea0` published nothing. SWTOR on Mac and GW2 on Mac both wait for
these builds.

Depot CI runs workflows in GitHub's syntax from `.depot/workflows` and has a macOS 27 runner,
`depot-macos-27`: an M4 with 8 cores and 20 GB of memory, macOS 27.2, Xcode 27.0 to 27.3 under the
names GitHub's image has, and the same user and paths. A probe there started in about 5 seconds, ran a
program built for macOS 27.0 and ran Mach9 0.8.1's `wine`.

So `.depot/workflows/gw2.yml` is my CI now, for pull requests, pushes and the nightly run. The jobs,
the three tiers, the compares, the lanes and what Publish asks for are as they were.

- **GitHub's copy stays, and starts by hand only.** `.github/workflows/gw2.yml` has `workflow_dispatch`
  and nothing else, so GitHub and Depot never run for the same push or pull request, and only one of
  them can publish. From `permissions:` on it is the same file but for the runners' names. Lint compares
  the two, since a copy with an old engine or an old test would be no help on the day I need it.
- **The gate is the structural one** (ADR 0003). The engine was built on `xcode-27`, and I can't show
  that Depot's image has the same compiler and SDK to the byte, so I don't ask for the engine's bytes.
  The patched compare, the two broken builds and `pe.zsh` hold my files as before. A run of GitHub's copy
  still gets the strict gate.
- **`tested.py` answers 0 for every push**, so every push runs the three full lanes before it
  publishes. It needs proof that one run of the pull request had all three, and those are steps. Depot
  shows GitHub a check for each job, without steps, so a build that tested one file looks like one that
  tested all. A run I start with `depot ci run` from a patched checkout leaves checks on the commit too.
  Its event is `api`, so it can't publish or fill a push's caches.
  The code stays, and the push tests are the safe answer when it finds nothing.
- **No push trusts a cache that a pull request could have written.** GitHub keeps a pull request's
  caches from the branch. Depot's documents don't promise that. llvm-mingw is now kept as its tarball
  and checked against its sha256 in every run, as Mach9's is, and only a push to `gw2-on-mac` saves
  configure's answers. The base build and the compiler cache came from pushes only already, and a push
  reads neither.
- **The image's name** is `$ImageOS $ImageVersion` on GitHub. Depot sets neither, so there it is the
  runner's label with the macOS version and build, in `VERSION` and in the key of configure's answers.

## Consequences

- A macOS minute costs $0.08 at Depot, where GitHub's were free. A full run is one macOS job.
- A push after a full pull request run repeats its lanes, which it could skip before.
- A change to the workflow goes into two files.
- A new image at Depot can change macOS or Xcode under me, as at GitHub. The keys of the caches name
  both, and a missing Xcode 27.2 stops the job in its first minute.
- The compares' reports now count functions whose bytes differ from the engine's, if Depot's toolchain
  makes any.
- The lanes' timing checks were written on a runner with 3 CPUs and now run on 8.
- Every job gets a fresh machine, where the overlay test's first look at the screen (ADR 0033) brings up
  a dialog of macOS's `UserNotificationCenter`. It takes the front, and the overlay rightly stops
  floating. So `layered.c` brings its Wine process to the front again after that look.

## Alternatives I rejected

- **Running the cancelled jobs again.** Three attempts in 90 minutes gave no runner.
- **NoMac.** Its Macs have macOS 26.6.2, and my files are built for macOS 27.0 like the engine's
  (`minos 27.0`), so nothing I build runs there.
- **GitHub and Depot side by side.** Two runs for each push would race to publish, and the one without a
  runner would keep every pull request red.
- **Reading Depot's checks in `tested.py`.** A check named after a full run could carry the proof, but
  not which checkout it came from. A wrong skip publishes files nobody tested, and a repeated run costs
  about two dollars.

## Evidence

- Run 51776481992, attempts 1 to 3, their build jobs without a step.
- Depot run `h2n0rc2hw2` on `22f1db89ea0`, the probe of the runner, and `vtphjt1k7g`, this workflow's
  Lint.
- Depot run `b29gr1p24x`, whose two attempts failed in the overlay test alone. Runs `pb2tc00g0n`, which
  logged the frontmost application there, and `mxj0kgkkcg`, the same with the fix.
- Depot's documents: "Depot CI compatibility with GitHub Actions" and "GitHub checks", read on
  2026-12-25.
- `scope.py --self-test` and `tested.py --self-test`, which Lint runs.
