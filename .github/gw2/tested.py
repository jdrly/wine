#!/usr/bin/env python3
# gw2 (jdrly/gw2-on-mac#531, #688, ADRs 0028 and 0041): a publishing run skips the three full lanes
# only when an earlier run passed them on the same tree. The proof is the check run that the workflow's
# job every-case leaves on its commit: that job succeeds only after a full run whose build, lanes and
# Lint were all green. I look for it on the commit I publish, then on the head of the pull request that
# became the commit. No answer costs another run of the lanes. Lint runs --self-test.
import json
import os
import re
import subprocess
import sys

# python3 -I leaves this folder out of the path, and the import shouldn't leave a __pycache__ in it
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
import scope  # noqa: E402

PROOF = "Every engine case ran and passed"
# who leaves the check run, and its name: Depot puts the workflow's name before the job's
CHECKS = {("depot-checks", f"GW2 / {PROOF}"), ("github-actions", PROOF)}
TEST = "Tests on the engine ("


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
    # every page, or none of it counts
    rows = [row for page in pages for row in page[key]]
    if not pages or any(page.get("truncated") or page["total_count"] != len(rows) for page in pages):
        raise ValueError(f"incomplete {key}")
    ids = {row["id"] for row in rows}
    if len(ids) != len(rows) or not all(ids):
        raise ValueError(f"missing or repeated ID in {key}")
    return rows


def proven(commit, get):
    # filter=all: a scoped run after the full one leaves a skipped check run of the same name
    pages = get(f"commits/{commit}/check-runs?filter=all&per_page=100", paginate=True)
    return any(run["conclusion"] == "success" and run["head_sha"] == commit and
               (run["app"]["slug"], run["name"]) in CHECKS for run in complete(pages, "check_runs"))


def lookup(commit, get):
    if proven(sha(commit), get):
        return 1, "a full run tested this commit"
    pages = get(f"commits/{commit}?per_page=100", paginate=True)
    names = changed(commit, pages)
    if any(map(scope.harness, names)):
        return 0, "the commit changes CI"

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
            if proven(head, get):
                return 1, f"a full run tested this tree, on pull request #{pull['number']}'s head {head}"
    return 0, "no full run of this commit, or of a merged pull request with this tree and its parent"


def tested(publish, commit, get=api):
    if publish != "1":
        return 0, "only a publishing run can skip the engine tests"
    try:
        return lookup(commit, get)
    except (OSError, subprocess.SubprocessError, LookupError, TypeError, ValueError, AttributeError) as e:
        return 0, f"lookup failed ({e})"


def self_test():
    commit, parent, head, tree = (c * 40 for c in "abcd")
    proof = {"name": f"GW2 / {PROOF}", "app": {"slug": "depot-checks"}, "conclusion": "success"}
    github = dict(proof, name=PROOF, app={"slug": "github-actions"})
    skipped = dict(proof, conclusion="skipped")
    # the other checks of a full run, which prove nothing: a scoped run leaves them too
    others = [dict(proof, name=f"GW2 / {name}") for name in ("Build", "Lint", "Tested tree", "Publish")]
    driver = "dlls/winemac.drv/window.c"
    ntdll = "dlls/ntdll/unix/heat.c"

    def check(want, paths=(ntdll,), *, own=(), theirs=(proof,), old=None, publish="1", status="ahead",
              same=True, merged=True, missing=0, cut=False, error=False):
        files = [{"filename": name, "status": "modified"} for name in paths]
        if old is not None:
            files[0].update(status="renamed", previous_filename=old)
        push = {"sha": commit, "parents": [{"sha": parent}], "commit": {"tree": {"sha": tree}}}
        pull = {"number": 1, "merged_at": "today" if merged else None,
                "base": {"ref": "gw2-on-mac"}, "head": {"sha": head}}

        def runs(on, found):
            # an ID of its own for each, on two pages
            rows = [dict({"head_sha": on}, **run, id=i) for i, run in enumerate(found, 1)]
            return [{"total_count": len(rows) + missing, "check_runs": part} for part in (rows[:1], rows[1:])]
        replies = {
            f"commits/{commit}?per_page=100": [
                dict(push, files=files[i:i+100], truncated=cut) for i in range(0, len(files), 100)],
            f"commits/{commit}/pulls": [[pull]],
            f"commits/{head}": {"commit": {"tree": {"sha": tree if same else parent}}},
            f"compare/{parent}...{head}": {"status": status},
            f"commits/{commit}/check-runs?filter=all&per_page=100": runs(commit, own),
            f"commits/{head}/check-runs?filter=all&per_page=100": runs(head, theirs),
        }

        def get(path, paginate=False):
            if error:
                raise subprocess.CalledProcessError(1, ["gh", "api"])
            assert path in replies, path
            result = replies[path]
            assert paginate == isinstance(result, list)
            return result

        green, why = tested(publish, commit, get)
        if green != want:
            sys.exit(f"expected green={want}, got {green}: {why}")

    check(1)
    # a full run proved the tree, whatever part of it the change is
    for paths in ([driver], ["include/foo.h"], ["docs/notes", "README.md"], ["tests/gw2/matrix.zsh", ntdll],
                  ["tests/gw2/mmdevapi.zsh", ".github/gw2/SWITCHES.md", ".github/gw2/UPSTREAM.md"]):
        check(1, paths)
        for runs in ((), others, [skipped], [skipped] + others):
            check(0, paths, theirs=runs)
    # on the head of the pull request and on the commit itself, whatever else is there
    for found in ([github], others + [proof], [proof, skipped], [skipped, proof], [skipped, github]):
        check(1, theirs=found)
        check(1, theirs=(), own=found)
    for result in ("failure", "cancelled", "neutral", None):
        check(0, theirs=[dict(proof, conclusion=result)])
    # another app's check run of that name, another host's name for it, or another commit's
    for change in ({"app": {"slug": "someone"}}, {"app": {"slug": "github-actions"}}, {"name": PROOF},
                   {"name": f"Lint / {PROOF}"}, {"head_sha": parent}, {"app": None}):
        check(0, theirs=[dict(proof, **change)])
        check(0, theirs=(), own=[dict(proof, **change)])
    for path in (".depot/workflows/gw2.yml", ".github/workflows/gw2.yml", ".github/gw2/tested.py", ".github/gw2/scope.py",
                 ".github/gw2/wine.zsh", ".github/gw2/compare.py", ".github/gw2/trees.zsh",
                 ".github/actionlint.yaml", "tests/gw2/run.zsh", "tests/gw2/lib.zsh"):
        check(0, [driver, path])
        check(0, [driver], old=path)
        # the commit's own run had these files as they are
        check(1, [driver, path], own=[proof])
    check(1, [driver], old=ntdll)
    check(0, [driver], old="")
    for status in ("identical", "behind", "diverged"):
        check(0, status=status)
    check(0, same=False)
    check(0, merged=False)
    for publish in ("0", "", None):
        check(0, own=[proof], publish=publish)
    check(0, error=True)
    check(0, missing=1)
    check(0, own=[proof], missing=1)
    check(0, cut=True)
    check(0, [])
    paths = [f"include/{i}.h" for i in range(300)]
    check(1, paths[:299])
    check(0, paths)
    check(0, paths[:100] + [scope.WORKFLOW])

    # the workflow's own lines: one step for each lane, which runs the lane it is named after, and the
    # job whose check run is the proof, after a full run alone
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..", scope.WORKFLOW), encoding="utf-8") as f:
        workflow = f.read()
    steps = re.findall(r"^      - name: Tests on the engine \((.*)\)\n(?:        id: .*\n)?"
                       r"        if: .* contains\(fromJSON\(needs\.changes\.outputs\.lanes\), '\1'\) }}\n"
                       r"        timeout-minutes: .*\n        env:\n          LANE: \1\n", workflow, re.M)
    if steps != scope.FULL_LANES + ["ntdll-core", "ntdll-heat"] or workflow.count(f"name: {TEST}") != len(steps):
        sys.exit(f"gw2.yml's lanes aren't scope.py's: {steps}")
    if workflow.count(f"""  every-case:
    name: {PROOF}
    needs: [changes, build, lint]
    if: github.event_name == 'workflow_dispatch' && needs.changes.outputs.scope == 'full' && needs.build.outputs.full == 'true'
""") != 1 or not workflow.count("\nname: GW2\n") == workflow.count(PROOF) == 1:
        sys.exit("gw2.yml's job every-case isn't the proof I look for")
    print("ok    tested tree")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    else:
        green, why = tested(os.getenv("PUBLISH"), os.getenv("COMMIT"))
        print(f"Tested tree: {green}, {why}", file=sys.stderr)
        print(f"green={green}")
