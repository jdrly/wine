#!/usr/bin/env python3
# gw2 (jdrly/gw2-on-mac#569, docs/gw2/adr/0032): what a run of .depot/workflows/gw2.yml owes, from
# the files the change touches. The workflow's first job runs it, and tested.py imports it, so the
# two can't disagree about a file.
#
#   scope.py run                 this run's plan as NAME=value lines for $GITHUB_OUTPUT, with the
#                                reasons on stderr. Reads GITHUB_EVENT_NAME, GH_REPO, COMMIT, and
#                                PR_BASE on a pull request or PUSH_BEFORE on a push, and asks GitHub
#                                for the files with gh
#   scope.py files <path>...     a pull request's plan for these paths, to try the table by hand
#   scope.py --self-test         the offline checks, which Lint runs
#
# scope: docs (nothing is built), winemac, mmdevapi, d3dx9, steamclient or ntdll (a pull request that
# reaches one of my files), or full. A pull request is full when it reaches two of them, when it touches a file no row
# names, and when I can't get its list of files. A push and the nightly run are always full.
import fnmatch
import json
import os
import re
import subprocess
import sys

DOCS, WINEMAC, MMDEVAPI, D3DX9, NTDLL, FULL = "docs", "winemac", "mmdevapi", "d3dx9", "ntdll", "full"
# gw2steamclient (docs/gw2/adr/0037) isn't one of LIBS: the engine has none of it to compare with
STEAMCLIENT = "steamclient"
LIBS = [NTDLL, WINEMAC, MMDEVAPI, D3DX9]

# The first row that matches a path decides, and * matches a / as well. A path without a row is
# FULL: include/, server/ and tools/ reach more than one file, dlls/win32u is linked into
# winemac.so, and .depot/, .github/ and the tests' shared scripts decide what a green run means.
# A row that is too narrow costs minutes. One that is too wide skips a test without a sound.
TABLE = [(pattern, kind) for kind, patterns in (
    # the Mac driver's steam_overlay.c has them in it (docs/gw2/adr/0038)
    (FULL, tuple(f"dlls/gw2steamclient/{name}" for name in ("trust.c", "session.h", "unixlib.h"))),
    (DOCS, ("*.md", "docs/*")),
    (WINEMAC, ("dlls/winemac.drv/*", "tests/gw2/winemac.zsh", "tests/gw2/fullscreen.c",
               "tests/gw2/layered.c", "tests/gw2/window.c", "tests/gw2/native/activate.m",
               "tests/gw2/native/app_*", "tests/gw2/native/frames*", "tests/gw2/native/mouse_scale*",
               "tests/gw2/native/nativefs*", "tests/gw2/native/ratio.c")),
    (MMDEVAPI, ("dlls/mmdevapi/*", "tests/gw2/mmdevapi*", "tests/gw2/sessions.c")),
    (D3DX9, ("dlls/d3dx9_36/*", "dlls/d3dx9_43/*", "tests/gw2/d3dx9*")),
    (STEAMCLIENT, ("dlls/gw2steamclient/*", "tests/gw2/steamclient*", "tests/gw2/gw2steam.c")),
    (NTDLL, ("dlls/ntdll/*", "tests/gw2/ntdll*", "tests/gw2/matrix.zsh", "tests/gw2/addon/*",
             "tests/gw2/arm64/*") +
     tuple(f"tests/gw2/{name}.c" for name in (
         "avx", "dlsuspend", "evpool", "gameprio", "mutexall", "prof", "putback", "requests",
         "rundll", "spin", "startup", "timeout", "timers", "unreg", "wakes")) +
     tuple(f"tests/gw2/native/{name}.c" for name in (
         "alert", "compat_trap", "fexstats", "sem_one", "spin_clock", "x18"))),
) for pattern in patterns]

# The tests of ntdll.zsh's core lane that its heat lane doesn't run. Any other ntdll file owes both.
CORE_ONLY = ("tests/gw2/addon/*", "tests/gw2/avx.c", "tests/gw2/dlsuspend.c", "tests/gw2/mutexall.c",
             "tests/gw2/putback.c", "tests/gw2/rundll.c", "tests/gw2/startup.c", "tests/gw2/timeout.c",
             "tests/gw2/unreg.c")
# mutexall's and putback's runs under the engine's ntdll.so (jdrly/gw2-on-mac#324, ADR 0009) also
# run when MACH9_VERSION changes
ENGINE_BUGS = ("dlls/ntdll/unix/msync.c", "tests/gw2/mutexall.c", "tests/gw2/putback.c",
               "tests/gw2/matrix.zsh", "tests/gw2/run.zsh")
# GitHub's copy of it (docs/gw2/adr/0040) has the same pins, and Lint holds the two together
WORKFLOW = ".depot/workflows/gw2.yml"
# What the two broken builds test. MACH9_VERSION and the rest of the engine's pins are in WORKFLOW.
GATE = (".github/gw2/compare.py", ".github/gw2/wine.zsh", WORKFLOW)
# What decides whether a test runs and what its result means. A push that changes one of these
# tests itself, whatever its pull request ran.
HARNESS = (".depot/*", ".github/*", "tests/gw2/lib.zsh", "tests/gw2/run.zsh")

# The full run's lanes have names of their own, and only they run everything at full length.
# tested.py looks for all three, so no reduced run can stand in for a full one.
FULL_LANES = ["full-window", "full-core", "full-heat"]


def matches(name, patterns):
    return any(fnmatch.fnmatchcase(name, pattern) for pattern in patterns)


def kind(name):
    return next((k for pattern, k in TABLE if fnmatch.fnmatchcase(name, pattern)), FULL)


def harness(name):
    return kind(name) != DOCS and matches(name, HARNESS)


def some(names):
    names = sorted(names)
    return " ".join(names[:3]) + (f" and {len(names) - 3} more" if len(names) > 3 else "")


def plan(event, names, new_engine=False):
    """the run's outputs and the reason for each. <names> are the changed paths, a renamed file
    under both names, or None when I don't know them. <new_engine> says whether MACH9_VERSION
    changed, or that I can't tell."""
    why = {}
    if event != "pull_request":
        scope, why["scope"] = FULL, f"{event}: everything"
    elif names is None:
        scope, why["scope"] = FULL, "I don't have the list of changed files"
    else:
        kinds = {}
        for name in names:
            kinds.setdefault(kind(name), []).append(name)
        code = [k for k in kinds if k != DOCS]
        if FULL in kinds:
            scope, why["scope"] = FULL, f"no row of its own, or shared: {some(kinds[FULL])}"
        elif len(code) > 1:
            scope, why["scope"] = FULL, "more than one of my files: " + ", ".join(sorted(code))
        elif code:
            scope, why["scope"] = code[0], f"changed: {some(kinds[code[0]])}"
        else:
            scope, why["scope"] = DOCS, f"only documents: {some(names)}"

    heat = bugs = gate = False
    if scope == FULL:
        heat, why["heat"] = True, "a full run"
    elif scope == NTDLL:
        theirs = [name for name in names if kind(name) != DOCS and not matches(name, CORE_ONLY)]
        heat, why["heat"] = bool(theirs), f"changed: {some(theirs)}" if theirs else "only the core lane's tests changed"
    if scope in (NTDLL, FULL):
        theirs = [name for name in names or () if matches(name, ENGINE_BUGS)]
        if event == "schedule" or names is None:
            bugs, why["engine_bugs"] = True, "the nightly run" if event == "schedule" else why["scope"]
        elif theirs or new_engine:
            bugs, why["engine_bugs"] = True, f"changed: {some(theirs)}" if theirs else "MACH9_VERSION changed"
        else:
            why["engine_bugs"] = "MACH9_VERSION, msync.c and those tests are as before"
    if scope == FULL:
        theirs = [name for name in names or () if name in GATE]
        gate = event != "pull_request" or names is None or bool(theirs)
        why["selftest"] = (f"changed: {some(theirs)}" if theirs else why["scope"] if gate else
                           "compare.py, wine.zsh and gw2.yml are as before")

    lanes = FULL_LANES if scope == FULL else ["ntdll-core"] + ["ntdll-heat"] * heat if scope == NTDLL else []
    out = {"scope": scope, "libs": " ".join(LIBS if scope == FULL else [scope] if scope in LIBS else []),
           "steamclient": int(scope in (STEAMCLIENT, FULL)),
           "engine_bugs": int(bugs), "selftest": int(gate), "lanes": json.dumps(lanes)}
    why["lanes"] = {DOCS: "nothing to test", WINEMAC: "the build job tests it", MMDEVAPI: "the build job tests it",
                    D3DX9: "the build job tests it", STEAMCLIENT: "the build job tests it",
                    NTDLL: f"the heat lane: {why.get('heat')}", FULL: "all of them, at full length"}[scope]
    return out, why


def changed_files(reply):
    """the paths of GitHub's compare, and whether MACH9_VERSION may have changed. A list GitHub cut
    at 300 files, or an empty one, is no list."""
    files = reply["files"]
    if not 0 < len(files) < 300:
        raise ValueError(f"GitHub's compare lists {len(files)} files")
    names, new_engine = [], False
    for file in files:
        names.append(file["filename"])
        if file.get("previous_filename"):
            names.append(file["previous_filename"])
        if WORKFLOW in names[-2:]:
            # GitHub leaves the patch out when it is too long
            patch = file.get("patch")
            new_engine = new_engine or patch is None or bool(re.search(r"^[+-] *MACH9_VERSION:", patch, re.M))
    if not all(isinstance(name, str) and name for name in names):
        raise ValueError("missing file name")
    return names, new_engine


def compare(base, head):
    if not re.fullmatch("[0-9a-f]{40}", base) or not base.strip("0"):
        raise ValueError(f"no commit to compare with ({base or 'none'})")
    return json.loads(subprocess.check_output(
        ["gh", "api", f"repos/{os.environ['GH_REPO']}/compare/{base}...{head}"], timeout=60))


def run(env, get=compare):
    event = env["GITHUB_EVENT_NAME"]
    names, new_engine, note = None, True, None
    if event in ("pull_request", "push"):
        try:
            names, new_engine = changed_files(get(env["PR_BASE" if event == "pull_request" else "PUSH_BEFORE"], env["COMMIT"]))
        except (OSError, subprocess.SubprocessError, LookupError, TypeError, ValueError, AttributeError) as e:
            note = f"the lookup of the changed files failed: {e}"
    out, why = plan(event, names, new_engine)
    if note:
        why["scope"] += f" ({note})"
    return out, why


def show(out, why):
    for name, value in out.items():
        print(f"{name}={value}")
    print("### What this run owes\n```", file=sys.stderr)
    for name, value in out.items():
        print(f"{name}={value}" + (f", {why[name]}" if name in why else ""), file=sys.stderr)
    print("```", file=sys.stderr)


def self_test():
    def check(want, got, what):
        if want != got:
            sys.exit(f"scope.py: {what}: expected {want}, got {got}")

    winemac = ["dlls/winemac.drv/cocoa_window.m", "dlls/winemac.drv/nativefs.h", "tests/gw2/winemac.zsh",
               "dlls/winemac.drv/steam_overlay.c",
               "tests/gw2/fullscreen.c", "tests/gw2/window.c", "tests/gw2/layered.c", "tests/gw2/native/app_icon.m",
               "tests/gw2/native/app_identity.zsh", "tests/gw2/native/nativefs.c", "tests/gw2/native/frames.c",
               "tests/gw2/native/mouse_scale.c", "tests/gw2/native/activate.m"]
    mmdevapi = ["dlls/mmdevapi/sessionnotify.h", "tests/gw2/mmdevapi.zsh", "tests/gw2/sessions.c"]
    d3dx9 = ["dlls/d3dx9_36/effect.c", "dlls/d3dx9_36/swtor_d3dx9.h", "dlls/d3dx9_43/Makefile.in",
             "tests/gw2/d3dx9.zsh", "tests/gw2/d3dx9_effect.c"]
    steam = ["dlls/gw2steamclient/session.c", "dlls/gw2steamclient/Makefile.in", "tests/gw2/steamclient.zsh",
             "tests/gw2/steamclient/fixture.c", "tests/gw2/gw2steam.c"]
    core = ["tests/gw2/mutexall.c", "tests/gw2/rundll.c", "tests/gw2/addon/d3d11.c", "tests/gw2/avx.c"]
    heat = ["dlls/ntdll/unix/heat.c", "dlls/ntdll/unix/msync.c", "dlls/ntdll/loader.c", "tests/gw2/ntdll.zsh",
            "tests/gw2/matrix.zsh", "tests/gw2/wakes.c", "tests/gw2/spin.c", "tests/gw2/evpool.c",
            "tests/gw2/arm64/apflg.c", "tests/gw2/native/sem_one.c", "tests/gw2/native/fexstats.c"]
    docs = ["AGENTS.md", ".github/gw2/SWITCHES.md", "docs/gw2/adr/README.md", "docs/notes", "tests/gw2/NOTES.md"]
    shared = [WORKFLOW, ".depot/workflows/new.yml", ".github/workflows/gw2.yml", ".github/actionlint.yaml", "tests/gw2/run.zsh", "tests/gw2/lib.zsh"] + [
        f".github/gw2/{f}" for f in ("wine.zsh", "compare.py", "tested.py", "scope.py", "trees.zsh", "programs.zsh",
                                     "pe.zsh", "switches.zsh", "heatreq.py")]
    unknown = ["dlls/gw2steamclient/trust.c", "dlls/gw2steamclient/session.h", "dlls/gw2steamclient/unixlib.h",
               "include/wine/server_protocol.h", "server/thread.c", "tools/makedep.c", "configure.ac",
               "dlls/win32u/sysparams.c", "dlls/winemac.drv2/x.c", "dlls/d3dx9_42/x.c", "dlls/ntdll.c", "tests/gw2/new.c",
               "tests/gw2/smoke.c", "tests/gw2/leftover.c", "tests/gw2/native/new.c", "AUTHORS", "winemac.drv"]
    two, all_lanes = ["ntdll-core", "ntdll-heat"], FULL_LANES

    def pr(names, scope, lanes, **more):
        out, why = plan("pull_request", names, more.pop("new_engine", False))
        check((scope, lanes), (out["scope"], json.loads(out["lanes"])), names)
        check(int(scope in (STEAMCLIENT, FULL)), out["steamclient"], names)
        check({DOCS: "", STEAMCLIENT: "", FULL: "ntdll winemac mmdevapi d3dx9"}.get(scope, scope), out["libs"], names)
        for name, want in more.items():
            check(want, out[name], f"{name} of {names}")

    for files, scope, lanes in ((winemac, WINEMAC, []), (mmdevapi, MMDEVAPI, []), (d3dx9, D3DX9, []),
                                (steam, STEAMCLIENT, []), (core, NTDLL, two[:1]),
                                (heat, NTDLL, two), (docs, DOCS, []), (shared, FULL, all_lanes),
                                (unknown, FULL, all_lanes)):
        for name in files:
            pr([name], scope, lanes)
            pr([name] + docs, scope, lanes)
        pr(files, scope, lanes)
    for a, b in ((winemac, mmdevapi), (winemac, core), (mmdevapi, heat), (d3dx9, mmdevapi), (steam, winemac), (core, unknown), (docs, shared)):
        pr([a[0], b[0]], FULL, all_lanes)
    pr(core + heat, NTDLL, two)
    pr(None, FULL, all_lanes, engine_bugs=1, selftest=1)

    pr(["dlls/ntdll/unix/heat.c"], NTDLL, two, engine_bugs=0, selftest=0)
    pr(["dlls/ntdll/unix/msync.c"], NTDLL, two, engine_bugs=1, selftest=0)
    pr(["tests/gw2/run.zsh"], FULL, all_lanes, engine_bugs=1, selftest=0)
    pr(["include/a.h"], FULL, all_lanes, engine_bugs=0, selftest=0)
    pr([WORKFLOW], FULL, all_lanes, engine_bugs=0, selftest=1)
    pr([WORKFLOW], FULL, all_lanes, engine_bugs=1, selftest=1, new_engine=True)
    for name in GATE:
        pr(winemac + [name], FULL, all_lanes, selftest=1)
    for name in shared:
        check(True, harness(name), f"harness {name}")
    for name in docs + winemac + mmdevapi + d3dx9 + steam + core + heat + unknown:
        check(False, harness(name), f"harness {name}")

    for event, names in (("push", winemac), ("push", docs), ("push", None), ("schedule", None)):
        out, _ = plan(event, names)
        check((FULL, all_lanes, 1), (out["scope"], json.loads(out["lanes"]), out["selftest"]), f"{event} {names}")
        check(int(names is None), out["engine_bugs"], f"{event} {names}")

    base, head = "a" * 40, "b" * 40

    def lookup(files, event="pull_request", base=base):
        env = {"GITHUB_EVENT_NAME": event, "PR_BASE": base, "PUSH_BEFORE": base, "COMMIT": head}

        def get(b, h):
            check((base, head), (b, h), "the compare's ends")
            if files is None:
                raise subprocess.CalledProcessError(1, ["gh", "api"])
            return {"files": files}
        out, _ = run(env, get)
        return out["scope"], out["engine_bugs"]

    driver = {"filename": winemac[0], "status": "modified"}
    check((WINEMAC, 0), lookup([driver]), "a driver change")
    check((FULL, 0), lookup([dict(driver, status="renamed", previous_filename="dlls/mmdevapi/a.c")]), "a rename")
    check((FULL, 0), lookup([{"filename": WORKFLOW, "patch": "+  # MACH9_VERSION: text\n-  RUNNER: x"}]), "gw2.yml")
    check((FULL, 1), lookup([{"filename": WORKFLOW, "patch": "-  MACH9_VERSION: v1\n+  MACH9_VERSION: v2"}]), "a new engine")
    check((FULL, 1), lookup([{"filename": WORKFLOW}]), "gw2.yml without its patch")
    check((WINEMAC, 0), lookup([dict(driver, filename=f"dlls/winemac.drv/{i}.c") for i in range(299)]), "299 files")
    check((FULL, 1), lookup([dict(driver, filename=f"dlls/winemac.drv/{i}.c") for i in range(300)]), "300 files")
    for files in ([], None, [{}], [{"filename": ""}]):
        check((FULL, 1), lookup(files), f"the reply {files}")
    check((FULL, 0), lookup([driver], "push"), "a push")
    check((FULL, 1), lookup([dict(driver, filename=ENGINE_BUGS[0])], "push"), "a push of msync.c")
    check((FULL, 1), lookup(None, "push"), "a push without a list")
    check((FULL, 1), lookup(None, "schedule"), "the nightly run")
    for bad in ("", "0" * 40, "gw2-on-mac"):
        try:
            compare(bad, head)
        except ValueError:
            continue
        sys.exit(f"scope.py: compared with {bad!r}")
    print("ok    scope")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    elif sys.argv[1:] == ["run"]:
        show(*run(os.environ))
    elif len(sys.argv) > 2 and sys.argv[1] == "files":
        show(*plan("pull_request", sys.argv[2:], WORKFLOW in sys.argv[2:]))
    else:
        sys.exit("usage: scope.py run | files <path>... | --self-test")
