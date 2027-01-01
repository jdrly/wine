#!/usr/bin/env python3
# gw2 (jdrly/gw2-on-mac#569, #688, docs/gw2/adr/0032 and 0041): what a run of
# .depot/workflows/gw2.yml owes, from the scope I start it with. The workflow's first job runs it, and
# tested.py imports it, so the two can't disagree about a file.
#
#   scope.py run                 this run's plan as NAME=value lines for $GITHUB_OUTPUT, with the
#                                reasons on stderr. Reads the workflow's inputs in SCOPE and PUBLISH,
#                                GITHUB_REF, GH_REPO and COMMIT. It exits 1 on a run that asks to
#                                publish what it can't, before a Mac starts
#   scope.py files <path>...     the plan of SCOPE=auto for these paths, to try the table by hand
#   scope.py --self-test         the offline checks, which Lint runs
#
# scope: full, or one of my files: winemac, mmdevapi, d3dx9, dwrite, kernel32, steamclient or ntdll, or the
# pair winemac+steamclient. auto asks GitHub with gh for the files a branch changes against gw2-on-mac and
# takes the table's word: docs when nothing has to be built, one file or the pair when the branch reaches
# no more, and full when it reaches more, touches a file no row names, or I can't get the list. On
# gw2-on-mac's tip there is nothing to compare, so auto is full there.
import fnmatch
import json
import os
import re
import subprocess
import sys

DOCS, WINEMAC, MMDEVAPI, D3DX9, NTDLL, FULL = "docs", "winemac", "mmdevapi", "d3dx9", "ntdll", "full"
# the PE file alone, beside the engine's own dwrite.so (docs/gw2/adr/0043)
DWRITE = "dwrite"
# a PE file without a unix side (docs/gw2/adr/0045)
KERNEL32 = "kernel32"
# gw2steamclient (docs/gw2/adr/0037) isn't one of LIBS: the engine has none of it to compare with
STEAMCLIENT = "steamclient"
# the Mac driver has some of gw2steamclient's sources in it (docs/gw2/adr/0038)
PAIR = "winemac+steamclient"
LIBS = [NTDLL, WINEMAC, MMDEVAPI, D3DX9, DWRITE, KERNEL32]
# the archives of each scope on arm64-builds, by the names Publish gives them
KINDS = {DOCS: [], WINEMAC: ["macdrv"], MMDEVAPI: ["mmdevapi"], D3DX9: ["d3dx9"], NTDLL: ["ntdll"],
         DWRITE: ["dwrite"], KERNEL32: ["kernel32"], STEAMCLIENT: ["gw2steamclient"],
         PAIR: ["macdrv", "gw2steamclient"],
         FULL: ["ntdll", "macdrv", "mmdevapi", "d3dx9", "dwrite", "kernel32", "gw2steamclient"]}
# What Publish takes. The scope ntdll runs its tests short, and my winemac.so alone leaves out the
# adapter that shares its sources.
PUBLISHABLE = (FULL, D3DX9, MMDEVAPI, DWRITE, KERNEL32, STEAMCLIENT, PAIR)
BRANCH = "gw2-on-mac"

# The first row that matches a path decides, and * matches a / as well. A path without a row is
# FULL: include/, server/ and tools/ reach more than one file, dlls/win32u is linked into
# winemac.so, and .depot/, .github/ and the tests' shared scripts decide what a green run means.
# A row that is too narrow costs minutes. One that is too wide skips a test without a sound.
TABLE = [(pattern, kind) for kind, patterns in (
    # steam_overlay.c includes trust.c, and trust.c the two headers
    (PAIR, tuple(f"dlls/gw2steamclient/{name}" for name in ("trust.c", "session.h", "unixlib.h"))),
    (DOCS, ("*.md", "docs/*")),
    (WINEMAC, ("dlls/winemac.drv/*", "tests/gw2/winemac.zsh", "tests/gw2/fullscreen.c",
               "tests/gw2/layered.c", "tests/gw2/window.c", "tests/gw2/native/activate.m",
               "tests/gw2/native/app_*", "tests/gw2/native/cursor_scale*", "tests/gw2/native/frames*",
               "tests/gw2/native/mouse_*",
               "tests/gw2/native/nativefs*")),
    (MMDEVAPI, ("dlls/mmdevapi/*", "tests/gw2/mmdevapi*", "tests/gw2/sessions.c")),
    (D3DX9, ("dlls/d3dx9_36/*", "dlls/d3dx9_43/*", "tests/gw2/d3dx9*")),
    (DWRITE, ("dlls/dwrite/*", "tests/gw2/dwrite*")),
    (KERNEL32, ("dlls/kernel32/*", "tests/gw2/kernel32*", "tests/gw2/toolhelp.c",
                "tests/gw2/native/toolhelp_ownpid.c")),
    (STEAMCLIENT, ("dlls/gw2steamclient/*", "tests/gw2/steamclient*", "tests/gw2/gw2steam.c")),
    (NTDLL, ("dlls/ntdll/*", "tests/gw2/ntdll*", "tests/gw2/matrix.zsh", "tests/gw2/addon/*",
             "tests/gw2/arm64/*", "tests/gw2/cases.h", "tests/gw2/heatlog.h") +
     tuple(f"tests/gw2/{name}.c" for name in (
         "avx", "dlsuspend", "evpool", "gameprio", "prof", "putback", "requests",
         "rundll", "spin", "startup", "timeout", "timers", "unreg", "wakes")) +
     tuple(f"tests/gw2/native/{name}.c" for name in (
         "alert", "compat_trap", "fexstats", "heat_raw", "sem_eventcount", "sem_one",
         "spin_clock"))),
) for pattern in patterns]

# The tests of ntdll.zsh's core lane that its heat lane doesn't run. Any other ntdll file owes both.
CORE_ONLY = ("tests/gw2/addon/*", "tests/gw2/avx.c", "tests/gw2/dlsuspend.c", "tests/gw2/putback.c",
             "tests/gw2/rundll.c", "tests/gw2/startup.c", "tests/gw2/timeout.c",
             "tests/gw2/unreg.c")
# What can change how a program that has to fail under the engine's ntdll.so ends there
# (jdrly/gw2-on-mac#324, ADR 0009), as a new MACH9_VERSION can. No script reads it since Mach9 0.9.0
ENGINE_BUGS = ("dlls/ntdll/unix/msync.c", "tests/gw2/putback.c", "tests/gw2/matrix.zsh",
               "tests/gw2/run.zsh")
# GitHub's copy of it (docs/gw2/adr/0040) has the same pins, and Lint holds the two together
WORKFLOW = ".depot/workflows/gw2.yml"
# What the two broken builds test. MACH9_VERSION and the rest of the engine's pins are in WORKFLOW.
GATE = (".github/gw2/compare.py", ".github/gw2/wine.zsh", WORKFLOW)
# What decides whether a test runs and what its result means. A publishing run of a commit that
# changes one of these runs the lanes itself, whatever its pull request's branch ran.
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


def reached(names):
    """auto's scope for these paths, a renamed file under both names, and the reason. None when I don't
    know them."""
    if names is None:
        return FULL, "I don't have the list of changed files"
    kinds = {}
    for name in names:
        kinds.setdefault(kind(name), []).append(name)
    code = {k for k in kinds if k != DOCS}
    if FULL in code:
        return FULL, f"no row of its own, or shared: {some(kinds[FULL])}"
    if not code:
        return DOCS, f"only documents: {some(names)}"
    if len(code) == 1:
        only = code.pop()
        return only, f"changed: {some(kinds[only])}"
    what = ", ".join(sorted(code))
    if code <= {WINEMAC, STEAMCLIENT, PAIR}:
        return PAIR, f"the Mac driver and gw2steamclient: {what}"
    return FULL, f"more than one of my files: {what}"


def plan(asked, names=None, new_engine=False):
    """the run's outputs and the reason for each. <names> are the changed paths, which only auto has.
    <new_engine> says whether MACH9_VERSION changed, or that I can't tell."""
    why = {}
    if asked == "auto":
        scope, why["scope"] = reached(names)
    elif asked in KINDS and asked != DOCS:
        scope, names, why["scope"] = asked, None, "asked for"
    else:
        raise ValueError(f"there is no scope {asked!r}")

    heat = bugs = gate = False
    if scope == FULL:
        heat, why["heat"] = True, "a full run"
    elif scope == NTDLL:
        theirs = [name for name in names or () if kind(name) != DOCS and not matches(name, CORE_ONLY)]
        heat = names is None or bool(theirs)
        why["heat"] = (why["scope"] if names is None else f"changed: {some(theirs)}" if theirs else
                       "only the core lane's tests changed")
    if scope in (NTDLL, FULL):
        theirs = [name for name in names or () if matches(name, ENGINE_BUGS)]
        if names is None:
            bugs, why["engine_bugs"] = True, why["scope"]
        elif theirs or new_engine:
            bugs, why["engine_bugs"] = True, f"changed: {some(theirs)}" if theirs else "MACH9_VERSION changed"
        else:
            why["engine_bugs"] = "MACH9_VERSION, msync.c and those tests are as before"
    if scope == FULL:
        theirs = [name for name in names or () if name in GATE]
        gate = names is None or bool(theirs)
        why["selftest"] = (f"changed: {some(theirs)}" if theirs else why["scope"] if gate else
                           "compare.py, wine.zsh and gw2.yml are as before")

    lanes = FULL_LANES if scope == FULL else ["ntdll-core"] + ["ntdll-heat"] * heat if scope == NTDLL else []
    libs = LIBS if scope == FULL else [WINEMAC] if scope == PAIR else [scope] if scope in LIBS else []
    out = {"scope": scope, "libs": " ".join(libs), "steamclient": int(scope in (STEAMCLIENT, PAIR, FULL)),
           "engine_bugs": int(bugs), "selftest": int(gate), "lanes": json.dumps(lanes),
           "kinds": " ".join(KINDS[scope])}
    why["lanes"] = {DOCS: "nothing to test", NTDLL: f"the heat lane: {why.get('heat')}",
                    FULL: "all of them, at full length"}.get(scope, "the build job tests it")
    return out, why


def changed_files(reply):
    """the paths of GitHub's compare, and whether MACH9_VERSION may have changed. A list GitHub cut
    at 300 files, or an empty one, is no list."""
    files = reply["files"]
    if not 0 < len(files) < 300:
        raise ValueError(f"GitHub's compare lists {len(files)} files")
    names, new_engine = [], False
    for file in files:
        paths = [file["filename"]] + ([file["previous_filename"]] if file.get("previous_filename") else [])
        names += paths
        if WORKFLOW in paths:
            # GitHub leaves the patch out when it is too long
            patch = file.get("patch")
            new_engine = new_engine or patch is None or bool(re.search(r"^[+-] *MACH9_VERSION:", patch, re.M))
    if not all(isinstance(name, str) and name for name in names):
        raise ValueError("missing file name")
    return names, new_engine


def compare(head):
    return json.loads(subprocess.check_output(
        ["gh", "api", f"repos/{os.environ['GH_REPO']}/compare/{BRANCH}...{head}"], timeout=60))


def run(env, get=compare):
    # a run without inputs, such as one "depot ci run" starts, is a full one that publishes nothing
    asked, publish = env.get("SCOPE") or FULL, env.get("PUBLISH") or "false"
    if publish not in ("true", "false"):
        raise ValueError(f"publish is true or false, not {publish!r}")
    names, new_engine, note = None, True, None
    if asked == "auto":
        try:
            names, new_engine = changed_files(get(env["COMMIT"]))
        except (OSError, subprocess.SubprocessError, LookupError, TypeError, ValueError, AttributeError) as e:
            note = f"the lookup of the changed files failed: {e}"
    out, why = plan(asked, names, new_engine)
    if note:
        why["scope"] += f" ({note})"
    if publish == "true":
        if env["GITHUB_REF"] != f"refs/heads/{BRANCH}":
            raise ValueError(f"I publish from {BRANCH} only, not from {env['GITHUB_REF']}")
        if out["scope"] not in PUBLISHABLE:
            raise ValueError(f"I don't publish the scope {out['scope']}, only {', '.join(PUBLISHABLE)}")
    out["publish"] = int(publish == "true")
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
               "tests/gw2/native/mouse_scale.c", "tests/gw2/native/mouse_replay.c", "tests/gw2/native/mouse_moves.c",
               "tests/gw2/native/cursor_scale.c", "tests/gw2/native/activate.m"]
    mmdevapi = ["dlls/mmdevapi/sessionnotify.h", "tests/gw2/mmdevapi.zsh", "tests/gw2/sessions.c"]
    d3dx9 = ["dlls/d3dx9_36/effect.c", "dlls/d3dx9_36/swtor_d3dx9.h", "dlls/d3dx9_43/Makefile.in",
             "tests/gw2/d3dx9.zsh", "tests/gw2/d3dx9_effect.c"]
    dwrite = ["dlls/dwrite/font.c", "dlls/dwrite/shapers/arabic.c", "tests/gw2/dwrite.zsh", "tests/gw2/dwrite_fonts.c"]
    kernel32 = ["dlls/kernel32/toolhelp.c", "tests/gw2/kernel32.zsh", "tests/gw2/toolhelp.c",
                "tests/gw2/native/toolhelp_ownpid.c"]
    steam = ["dlls/gw2steamclient/session.c", "dlls/gw2steamclient/Makefile.in", "tests/gw2/steamclient.zsh",
             "tests/gw2/steamclient/fixture.c", "tests/gw2/gw2steam.c"]
    core = ["tests/gw2/putback.c", "tests/gw2/rundll.c", "tests/gw2/addon/d3d11.c", "tests/gw2/avx.c"]
    heat = ["dlls/ntdll/unix/heat.c", "dlls/ntdll/unix/msync.c", "dlls/ntdll/loader.c", "tests/gw2/ntdll.zsh",
            "tests/gw2/matrix.zsh", "tests/gw2/wakes.c", "tests/gw2/spin.c", "tests/gw2/evpool.c",
            "tests/gw2/cases.h", "tests/gw2/heatlog.h", "tests/gw2/arm64/apflg.c",
            "tests/gw2/native/sem_one.c", "tests/gw2/native/sem_eventcount.c",
            "tests/gw2/native/fexstats.c", "tests/gw2/native/heat_raw.c"]
    docs = ["AGENTS.md", ".github/gw2/SWITCHES.md", "docs/gw2/adr/README.md", "docs/notes", "tests/gw2/NOTES.md"]
    shared = [WORKFLOW, ".depot/workflows/new.yml", ".github/workflows/gw2.yml", ".github/actionlint.yaml", "tests/gw2/run.zsh", "tests/gw2/lib.zsh"] + [
        f".github/gw2/{f}" for f in ("wine.zsh", "compare.py", "tested.py", "scope.py", "trees.zsh", "programs.zsh",
                                     "pe.zsh", "switches.zsh", "heatreq.py")]
    pair = ["dlls/gw2steamclient/trust.c", "dlls/gw2steamclient/session.h", "dlls/gw2steamclient/unixlib.h"]
    unknown = ["include/wine/server_protocol.h", "server/thread.c", "tools/makedep.c", "configure.ac",
               "dlls/win32u/sysparams.c", "dlls/winemac.drv2/x.c", "dlls/d3dx9_42/x.c", "dlls/ntdll.c", "tests/gw2/new.c",
               "tests/gw2/smoke.c", "tests/gw2/leftover.c", "tests/gw2/native/new.c", "AUTHORS", "winemac.drv"]
    two, all_lanes = ["ntdll-core", "ntdll-heat"], FULL_LANES

    def pr(names, scope, lanes, **more):
        out, why = plan("auto", names, more.pop("new_engine", False))
        check((scope, lanes), (out["scope"], json.loads(out["lanes"])), names)
        check(int(scope in (STEAMCLIENT, PAIR, FULL)), out["steamclient"], names)
        check({DOCS: "", STEAMCLIENT: "", PAIR: "winemac", FULL: "ntdll winemac mmdevapi d3dx9 dwrite kernel32"}.get(scope, scope),
              out["libs"], names)
        for name, want in more.items():
            check(want, out[name], f"{name} of {names}")

    for files, scope, lanes in ((winemac, WINEMAC, []), (mmdevapi, MMDEVAPI, []), (d3dx9, D3DX9, []), (dwrite, DWRITE, []),
                                (kernel32, KERNEL32, []),
                                (steam, STEAMCLIENT, []), (pair, PAIR, []), (core, NTDLL, two[:1]),
                                (heat, NTDLL, two), (docs, DOCS, []), (shared, FULL, all_lanes),
                                (unknown, FULL, all_lanes)):
        for name in files:
            pr([name], scope, lanes)
            pr([name] + docs, scope, lanes)
        pr(files, scope, lanes)
    for a, b in ((winemac, mmdevapi), (winemac, core), (mmdevapi, heat), (d3dx9, mmdevapi), (dwrite, d3dx9), (kernel32, heat), (steam, core), (pair, d3dx9), (core, unknown), (docs, shared)):
        pr([a[0], b[0]], FULL, all_lanes)
    for names in (winemac + steam, winemac + pair, steam + pair, winemac + steam + pair + docs):
        pr(names, PAIR, [])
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
    for name in docs + winemac + mmdevapi + d3dx9 + dwrite + kernel32 + steam + pair + core + heat + unknown:
        check(False, harness(name), f"harness {name}")

    for scope, want in (
            (FULL, ("ntdll winemac mmdevapi d3dx9 dwrite kernel32", 1, all_lanes,
                    "ntdll macdrv mmdevapi d3dx9 dwrite kernel32 gw2steamclient")),
            (WINEMAC, ("winemac", 0, [], "macdrv")), (MMDEVAPI, ("mmdevapi", 0, [], "mmdevapi")),
            (D3DX9, ("d3dx9", 0, [], "d3dx9")), (DWRITE, ("dwrite", 0, [], "dwrite")),
            (KERNEL32, ("kernel32", 0, [], "kernel32")),
            (STEAMCLIENT, ("", 1, [], "gw2steamclient")),
            (PAIR, ("winemac", 1, [], "macdrv gw2steamclient")), (NTDLL, ("ntdll", 0, two, "ntdll"))):
        out, _ = plan(scope)
        check((scope,) + want, (out["scope"], out["libs"], out["steamclient"], json.loads(out["lanes"]), out["kinds"]), scope)
        check((int(scope in (NTDLL, FULL)), int(scope == FULL)), (out["engine_bugs"], out["selftest"]), scope)

    tip, head = f"refs/heads/{BRANCH}", "b" * 40

    def refused(**env):
        try:
            run({"GITHUB_REF": tip, "COMMIT": head, **env}, lambda _: {"files": []})
        except ValueError:
            return
        sys.exit(f"scope.py: took {env}")

    for scope in PUBLISHABLE:
        check(1, run({"SCOPE": scope, "PUBLISH": "true", "GITHUB_REF": tip})[0]["publish"], f"publishing {scope}")
        refused(SCOPE=scope, PUBLISH="true", GITHUB_REF="refs/heads/feat/1-x")
        refused(SCOPE=scope, PUBLISH="true", GITHUB_REF=f"refs/tags/{BRANCH}")
    for scope in (WINEMAC, NTDLL):
        check(0, run({"SCOPE": scope, "PUBLISH": "false", "GITHUB_REF": tip})[0]["publish"], f"testing {scope}")
        refused(SCOPE=scope, PUBLISH="true")
    for bad in ({"SCOPE": DOCS}, {"SCOPE": "win32u"}, {"SCOPE": FULL, "PUBLISH": "1"}):
        refused(**bad)
    for env in ({}, {"SCOPE": "", "PUBLISH": ""}):
        out, _ = run(env)
        check((FULL, 0), (out["scope"], out["publish"]), "a run without inputs")

    def lookup(files, publish="false"):
        def get(commit):
            check(head, commit, "the compare's end")
            if files is None:
                raise subprocess.CalledProcessError(1, ["gh", "api"])
            return {"files": files}
        out, _ = run({"SCOPE": "auto", "PUBLISH": publish, "GITHUB_REF": tip, "COMMIT": head}, get)
        return out["scope"], out["engine_bugs"]

    driver = {"filename": winemac[0], "status": "modified"}
    check((WINEMAC, 0), lookup([driver]), "a driver change")
    check((FULL, 0), lookup([dict(driver, status="renamed", previous_filename="dlls/mmdevapi/a.c")]), "a rename")
    check((FULL, 0), lookup([{"filename": WORKFLOW, "patch": "+  # MACH9_VERSION: text\n-  RUNNER: x"}]), "gw2.yml")
    check((FULL, 1), lookup([{"filename": WORKFLOW, "patch": "-  MACH9_VERSION: v1\n+  MACH9_VERSION: v2"}]), "a new engine")
    check((FULL, 1), lookup([{"filename": WORKFLOW}]), "gw2.yml without its patch")
    runner = {"filename": WORKFLOW, "patch": "-  RUNNER: x\n+  RUNNER: y"}
    check((FULL, 0), lookup([runner, driver]), "gw2.yml's runner, then a file without a patch")
    check((FULL, 0), lookup([runner, {"filename": ".github/workflows/gw2.yml", "patch": "+  MACH9_VERSION: v2"}]),
          "gw2.yml's runner, then another file's MACH9_VERSION")
    check((FULL, 1), lookup([driver, {"filename": "old.yml", "previous_filename": WORKFLOW}]), "gw2.yml renamed")
    check((WINEMAC, 0), lookup([dict(driver, filename=f"dlls/winemac.drv/{i}.c") for i in range(299)]), "299 files")
    check((FULL, 1), lookup([dict(driver, filename=f"dlls/winemac.drv/{i}.c") for i in range(300)]), "300 files")
    for files in ([], None, [{}], [{"filename": ""}]):
        check((FULL, 1), lookup(files), f"the reply {files}")
    check((FULL, 1), lookup([], "true"), "publishing gw2-on-mac's tip")
    print("ok    scope")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    elif sys.argv[1:] == ["run"]:
        try:
            show(*run(os.environ))
        except ValueError as e:
            sys.exit(f"::error::{e}")
    elif len(sys.argv) > 2 and sys.argv[1] == "files":
        show(*plan("auto", sys.argv[2:], WORKFLOW in sys.argv[2:]))
    else:
        sys.exit("usage: scope.py run | files <path>... | --self-test")
