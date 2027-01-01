# Paid CI runs only for a release or a pin, and two apps share this branch

Decided 2026-12-26. Status: accepted. Amends ADR 0040: no push, pull request or schedule starts a build
any more. Replaces the triggers of ADR 0032 and the proof ADR 0028 reads.

A full run takes about 17 minutes of `depot-macos-27`, up to 227 of the 8,000 plan minutes I stop at. It
ran for every pull request, again for the merge, and every night on a commit nothing had changed since
the night before. My M5 Max builds the same files and runs most of the tests without a runner. What it
can't make is an archive I'd let an app download: that has to come from a clean machine.

## The runs

- **`gw2.yml` starts by hand only**, on Depot and in GitHub's copy, for a public release or for an
  archive an app pins:

  ```sh
  depot ci dispatch --org jhrqfkmrdn --repo jdrly/wine --workflow gw2.yml --ref gw2-on-mac \
    --input scope=full --input publish=true
  ```

  `scope` is `full` unless I say otherwise, and `publish` is off. `scope.py` checks the two before a Mac
  starts: only `gw2-on-mac` publishes, and only the scopes `full`, `d3dx9`, `mmdevapi`, `dwrite` (ADR 0043),
  `kernel32` (ADR 0045), `steamclient` and `winemac+steamclient`. A narrower scope uploads and prunes only the archives it built. `ntdll`
  alone runs its tests short, and `winemac` alone leaves out the adapter that shares its sources, so
  neither publishes.
- **`lint.yml` runs for every pull request and push**, on GitHub's free Linux runner. It is
  `.github/gw2/lint.sh`, every check that needs no Mac, and `gw2.yml` runs the same script before it
  publishes. One of its checks fails when `gw2.yml` gets another trigger than `workflow_dispatch`.
- **A job is the proof of a full run**, as in my FEX fork's ADR 0028. "Every engine case ran and
  passed" succeeds only after a full run whose build, three lanes and Lint were green, and leaves a check
  run on the commit. A publishing run that finds it there, or on the head of the merged pull request with
  the same tree, skips the lanes. It still compiles everything itself. The rules of ADR 0028 on the tree,
  the parent and changes to CI stay for the pull request's head.
- **`trust.c`, `session.h` and `unixlib.h` mean `winemac+steamclient`**, not a full run (ADR 0038 has
  why both files need them). So does a branch that changes both the Mac driver and `gw2steamclient`.
- **A publishing run has the rules a push had**: no cache is read, configure asks everything again, and
  only a full one fills the caches of the compiler and the base build, since a restore takes the newest.
  Any other run reads them, as a pull request did.
- **Publish never deletes a pinned archive.** `.github/gw2/protected-pins.txt` names the commits an app,
  a rollback line or another repository's CI downloads. `prune.py` keeps those beside the 30 newest of
  each kind, and deletes nothing when it can't read the file.
- **Every commit has a topic.** `series.py` fails Lint when a commit of mine since the engine's has
  neither a row in `docs/gw2/SERIES.md` nor only paths its rules place, since 18 commits had none before
  the next move. A commit can't name itself, so the next pull request adds its row.

## Two apps, one branch

GW2 on Mac and SWTOR on Mac both build on `gw2-on-mac`, and both own it, through Mach9 v0.9.0. Two
branches would double the builds and tests of `winemac.so` and put a second rebase in front of that move.
The shared branch holds as long as nothing for one game reaches the other. So each pull request names its
class:

| Class | What it is | What it needs |
|---|---|---|
| `engine-fix` | Corrects what is wrong for any program | A test that fails on the engine's own file, and why it is right for both games |
| `gated` | Off unless a variable, a registry value or a rule for an exe turns it on | Tests with it unset, with it on, and in another process |
| `module` | A DLL of its own that no app installs unless it pins it | Its own scope and tests |

- `ntdll.so` and `winemac.so` get no code for one game or addon without a switch. The click-through
  overlay of ADR 0033 is one from before this rule. My players' poll decides whether it goes or gets a
  registry value.
- After Mach9 v0.9.0 no shared file compiles a game module's source. `steam_overlay.c` includes
  `gw2steamclient`'s `trust.c` until then.
- When a game needs a fix and can't take the commits after its pin, I cut `hotfix/<game>-<version>` from
  the pin. The fix also goes to `gw2-on-mac`, and the branch goes at the game's next pin.
  `gw2.yml` doesn't publish from such a branch, so its archive needs a decision of mine then.

I split the branch into a common core and a thin branch for each game at the next safe point once one of
these happens:

- **T1, behaviour.** `ntdll.so` or `winemac.so` needs a change that can't be gated and that fails the
  other game's tests or measurements, or an app has to ship without that code.
- **T2, base.** The two games need different Mach9 bases for more than 30 days, or the same difference
  needs a backport in two release candidates in a row.
- **T3, adoption.** A game skips a pin it wants twice because of the other's commits, or a ready
  candidate waits more than 24 hours for the other's work here three times in 30 days.

## My own Mac

- **Tier A runs there freely**: builds with `wine.zsh`, `compare.py`, and `ntdll.zsh`, `d3dx9.zsh`,
  `mmdevapi.zsh` and `steamclient.zsh`, one session at a time. None needs the desktop, and the last one
  needs my Steam closed. `run.zsh` now takes
  only a prefix of its own in a temporary folder before it ends a wineserver, and `ntdll.zsh` ends only
  the leftover process of its own run.
- **Tier B asks first**: `winemac.zsh` takes the front, clicks and switches Spaces, so it needs my
  explicit go or an hour I leave the Mac alone. It also runs in every paid full run.
- **A local build is never published**, and a check that didn't run is pending, not passed.

## Consequences

- A merge to `gw2-on-mac` publishes nothing. An app that wants it asks for a run first.
- A mistake that only a Mac shows can sit on `gw2-on-mac` until the next local build or paid run.
- Nothing notices a new runner image on a quiet day. The next run does, and its keys name the image.
- The caches are as old as the last full publishing run. A run without one builds the engine's commit
  itself.

## Alternatives I rejected

- **Paid runs on pull requests with a narrow scope.** Most minutes went to runs nobody downloaded from.
- **A nightly run only when the commit is new.** A merge isn't a release, so it would still pay for
  builds no app pins.
- **Two branches now.** See above. T1 to T3 say when.

## Evidence

- jdrly/gw2-on-mac#688, and my notes on the shared forks of 2026-12-26 in the GW2 on Mac workspace.
- `series-replay.zsh gate1 wine` at `973ac716054` with the 18 rows: the series and its replay both have
  the head's tree, `acef7f967917`.
