#!/usr/bin/env python3
# gw2 (jdrly/gw2-on-mac#531, #569, ADRs 0028 and 0032): I skip the engine lanes on a push only when
# one pull request run passed the build, Lint and all three full lanes on this tree. A reduced run,
# one of my files on one runner or ntdll.so's two short lanes, has no job with a full lane's name,
# so it never counts. Lint runs --self-test.
import json
import os
import re
import subprocess
import sys

# python3 -I leaves this folder out of the path, and the import shouldn't leave a __pycache__ in it
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
import scope  # noqa: E402

BUILD = "Build ntdll.so, winemac.so, mmdevapi.dll, d3dx9_43.dll and gw2steamclient"
TEST = "Tests on the engine ("
LANES = {f"{TEST}{lane})" for lane in scope.FULL_LANES}


def api(path, paginate=False):
    args = ["gh", "api", f"repos/{os.environ['GH_REPO']}/{path}"]
    if paginate:
        args += ["--paginate", "--slurp"]
    return json.loads(subprocess.check_output(args, timeout=30))


def sha(value):
    if not re.fullmatch("[0-9a-f]{40}", value):
        raise ValueError("missing commit or tree")
    return value


def changed(commit, pages):
    # GitHub repeats the commit on each page. Only the files change.
    files = []
    for page in pages:
        if page["sha"] != commit or page.get("truncated") or not page["files"]:
            raise ValueError("incomplete commit")
        files.extend(page["files"])
    if not 0 < len(files) < 300:
        raise ValueError("empty or possibly cut file list")
    if len({file["filename"] for file in files}) != len(files):
        raise ValueError("repeated commit files")
    names = []
    for file in files:
        names.append(file["filename"])
        if file["status"] == "renamed" or "previous_filename" in file:
            names.append(file["previous_filename"])
    if not all(isinstance(name, str) and name for name in names):
        raise ValueError("missing file name")
    return names


def complete(pages, key):
    # I need even the last job, which could be a skipped lane.
    rows = [row for page in pages for row in page[key]]
    if not pages or any(page.get("truncated") or page["total_count"] != len(rows) for page in pages):
        raise ValueError(f"incomplete {key}")
    ids = {row["id"] for row in rows}
    if len(ids) != len(rows) or not all(ids):
        raise ValueError(f"missing or repeated ID in {key}")
    return rows


def passed(jobs):
    required = {BUILD, "Lint"} | LANES
    for job in jobs:
        name = job["name"]
        if name in (BUILD, "Lint") or name.startswith(TEST):
            if job["conclusion"] != "success":
                return False
            required.discard(name)
    return not required


def tested_run(head, get):
    path = f"actions/workflows/gw2.yml/runs?event=pull_request&status=success&head_sha={head}"
    for run in complete(get(path, paginate=True), "workflow_runs"):
        if (run["event"] != "pull_request" or run["head_sha"] != head or
                run["conclusion"] != "success"):
            continue
        jobs = get(f"actions/runs/{run['id']}/jobs", paginate=True)
        if passed(complete(jobs, "jobs")):
            return run["id"]
    return None


def lookup(commit, get):
    pages = get(f"commits/{sha(commit)}?per_page=100", paginate=True)
    names = changed(commit, pages)
    if any(map(scope.harness, names)):
        return 0, "the push changes CI"

    tree = sha(pages[0]["commit"]["tree"]["sha"])
    parent = sha(pages[0]["parents"][0]["sha"])
    for pulls in get(f"commits/{commit}/pulls", paginate=True):
        for pull in pulls:
            if not pull["merged_at"] or pull["base"]["ref"] != "gw2-on-mac":
                continue
            head = sha(pull["head"]["sha"])
            if get(f"commits/{head}")["commit"]["tree"]["sha"] != tree:
                continue
            if get(f"compare/{parent}...{head}")["status"] != "ahead":
                continue
            run = tested_run(head, get)
            if run:
                return 1, f"pull request #{pull['number']}, run {run} tested this tree"
    return 0, "no merged pull request with this tree, its parent and a full run's jobs"


def tested(event, commit, get=api):
    if event != "push":
        return 0, "only a push can skip the engine tests"
    try:
        return lookup(commit, get)
    except (OSError, subprocess.SubprocessError, LookupError, TypeError, ValueError, AttributeError) as e:
        return 0, f"lookup failed ({e})"


def self_test():
    commit, parent, head, tree = (c * 40 for c in "abcd")
    build = {"id": 1, "name": BUILD, "conclusion": "success"}
    lint = {"id": 2, "name": "Lint", "conclusion": "success"}

    def lanes(*names):
        return [{"id": i, "name": f"{TEST}{name})", "conclusion": "success"} for i, name in enumerate(names, 3)]
    full = [build, lint] + lanes(*scope.FULL_LANES)
    # what a reduced pull request run leaves: the skipped lane job of a build that tested its one
    # file itself, ntdll.so's short lanes, or no build at all
    skipped = dict(id=3, name=TEST + "${{ matrix.lane }})", conclusion="skipped")
    one_runner = [build, lint, skipped]
    short = [build, lint] + lanes("ntdll-core", "ntdll-heat")
    nothing = [dict(build, conclusion="skipped"), lint, skipped]
    driver = "dlls/winemac.drv/window.c"
    ntdll = "dlls/ntdll/unix/heat.c"
    sessions = "dlls/mmdevapi/sessionnotify.h"

    def check(want, paths=(ntdll,), jobs=full, *, old=None, trigger="push", status="ahead",
              same=True, merged=True, missing=0, cut=False, error=False, **run_fields):
        files = [{"filename": name, "status": "modified"} for name in paths]
        # an ID of its own for each, so that no list fails on a repeated one
        jobs = [dict(job, id=i) for i, job in enumerate(jobs, 1)]
        if old is not None:
            files[0].update(status="renamed", previous_filename=old)
        push = {"sha": commit, "parents": [{"sha": parent}], "commit": {"tree": {"sha": tree}}}
        pull = {"number": 1, "merged_at": "today" if merged else None,
                "base": {"ref": "gw2-on-mac"}, "head": {"sha": head}}
        run = {"id": 9, "head_sha": head, "event": "pull_request", "conclusion": "success"}
        run.update(run_fields)
        replies = {
            f"commits/{commit}?per_page=100": [
                dict(push, files=files[i:i+100], truncated=cut) for i in range(0, len(files), 100)],
            f"commits/{commit}/pulls": [[pull]],
            f"commits/{head}": {"commit": {"tree": {"sha": tree if same else parent}}},
            f"compare/{parent}...{head}": {"status": status},
            f"actions/workflows/gw2.yml/runs?event=pull_request&status=success&head_sha={head}":
                [{"total_count": 1, "workflow_runs": [run]}],
            "actions/runs/9/jobs": [{"total_count": len(jobs) + missing, "jobs": part}
                                    for part in (jobs[:2], jobs[2:])],
        }

        def get(path, paginate=False):
            if error:
                raise subprocess.CalledProcessError(1, ["gh", "api"])
            assert path in replies, path
            result = replies[path]
            assert paginate == isinstance(result, list)
            return result

        green, why = tested(trigger, commit, get)
        if green != want:
            sys.exit(f"expected green={want}, got {green}: {why}")

    check(1)
    # a full run proved the tree, whatever part of it the change is
    for paths in ([driver], [sessions], [driver, sessions], ["include/foo.h"], ["docs/notes", "README.md"],
                  ["tests/gw2/fullscreen.c", "tests/gw2/winemac.zsh"], ["tests/gw2/matrix.zsh", ntdll],
                  ["tests/gw2/mmdevapi.zsh", ".github/gw2/SWITCHES.md", ".github/gw2/UPSTREAM.md"]):
        check(1, paths)
        # and a reduced one never does, not even for the files it tested
        for jobs in (one_runner, short, nothing, [build, lint], short + [skipped],
                     [build, lint] + lanes("window", "matrix-a", "matrix-b"),
                     [build, lint] + lanes("full-window", "ntdll-core", "ntdll-heat")):
            check(0, paths, jobs)
    # nor do two reduced lanes beside two full ones
    check(0, jobs=full[:-1] + lanes("ntdll-heat"))
    check(0, jobs=full + [dict(short[-1], id=9, conclusion="skipped")])
    for job in full:
        check(0, jobs=[j for j in full if j != job])
        check(0, jobs=[dict(j, conclusion="failure") if j == job else j for j in full])
        check(0, jobs=[dict(j, conclusion="skipped") if j == job else j for j in full])
    for path in (".github/workflows/gw2.yml", ".github/gw2/tested.py", ".github/gw2/scope.py",
                 ".github/gw2/wine.zsh", ".github/gw2/compare.py", ".github/gw2/trees.zsh",
                 ".github/actionlint.yaml", "tests/gw2/run.zsh", "tests/gw2/lib.zsh"):
        check(0, [driver, path])
        check(0, [driver], old=path)
    check(1, [driver], old=ntdll)
    check(0, [driver], old="")
    for status in ("identical", "behind", "diverged"):
        check(0, status=status)
    check(0, same=False)
    check(0, merged=False)
    check(0, head_sha=parent)
    check(0, conclusion="failure")
    check(0, event="push")
    check(0, trigger="pull_request")
    check(0, error=True)
    check(0, missing=1)
    check(0, cut=True)
    check(0, [])
    paths = [f"include/{i}.h" for i in range(300)]
    check(1, paths[:299])
    check(0, paths)
    check(0, paths[:100] + [".github/workflows/gw2.yml"])
    print("ok    tested tree")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    else:
        green, why = tested(os.getenv("GITHUB_EVENT_NAME"), os.getenv("COMMIT"))
        print(f"Tested tree: {green}, {why}", file=sys.stderr)
        print(f"green={green}")
