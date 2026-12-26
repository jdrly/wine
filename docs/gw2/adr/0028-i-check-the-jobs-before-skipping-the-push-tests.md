# I check the jobs before skipping the push tests

Decided 2026-12-16. Status: accepted. Replaces #323's rule for pushes in ADR 0013.

Changed on 2026-12-26 by ADR 0041: a publishing run takes the place of the push, and the proof is the check run
of the job "Every engine case ran and passed", on the commit or on the pull request's head.

Changed on 2026-12-25 by ADR 0040: my pull requests run on Depot, whose checks don't show a job's steps,
so I find no proof and every push runs its tests.

Changed on 2026-12-25 by ADR 0039: the three `full-*` lanes are steps of the build job, and I read them
there. The build waits for this check.

Changed on 2026-12-24 by ADR 0032: the one run needs the build, Lint and all three `full-*` lanes,
whatever paths changed. A pull request that built and tested one file has none of those lanes, so the
push after it runs them. The paths that always cost the push its tests are `scope.py`'s harness paths:
everything under `.github` but Markdown, `run.zsh` and `lib.zsh`.

I kept repeating the engine tests after a green pull request because a Markdown-only
run can pass without building anything, and I want to try changes to CI on a push.
When GitHub couldn't find an `xcode-27` runner for a matrix lane, that second run
held up `arm64-builds` without running a single step.

On a push I now check the merged pull request while I build. I keep ADR 0013's two
checks. The head must have the pushed tree and be strictly ahead of the pushed
commit's first parent. I also read the jobs of a successful `gw2.yml` pull request
run on that head. In that one run I need the build, Lint, the window lane and every
other engine lane it lists to have passed. I need both matrix lanes unless every
changed path is under `dlls/winemac.drv/`, `dlls/mmdevapi/` or `docs/`, or ends in
`.md`. I count a rename under both names.

I run the push tests for a Markdown-only change, any workflow, a Python or zsh
script under `.github/gw2/`, or `.github/actionlint.yaml`. I can still skip them
when I update the switch and upstream tables alongside the code. A failed lookup,
an incomplete list or 300 or more changed files costs me the full push tests.

With a match I skip all three lanes. I still compile from an empty cache and run
the comparisons on the push. Publish waits for that build and Lint either way.
A Markdown-only pull request still skips the build, tests and Publish.

## Evidence

- jdrly/gw2-on-mac#241, #323 and #531, ADRs 0013 and 0017.
- jdrly/wine pull request #78, run 49594420498. I checked the lookup against its
  squash commit `d038076424b` and the jobs of that run.
