#!/usr/bin/env python3
# gw2 (jdrly/gw2-on-mac#688, docs/gw2/adr/0041): whether docs/gw2/SERIES.md places every commit of mine.
#
#   series.py check <base>   every commit since <base> has a row in series-topics, or only paths that
#                            series-rules place, as my workspace's series-replay.zsh wants it. A row names a
#                            commit since <base>, once, and its topic has a title or is skipped
#   series.py --self-test    the offline checks, which Lint runs
#
# A commit can't name itself, and a pull request is squashed into a new one. So a commit that
# origin/gw2-on-mac doesn't have yet, and the one checked out, get a warning, and the next pull request
# adds their row. In CI's checkout of a pull request, GitHub's merge commit, gw2-on-mac's tip isn't one
# of these.
import fnmatch
import subprocess
import sys

SERIES = "docs/gw2/SERIES.md"


def git(*args):
    return subprocess.check_output(["git", *args], text=True).split("\n")[:-1]


def block(text, label):
    lines, found = [], False
    for line in text.splitlines():
        if found and line.startswith("```"):
            return lines
        if found and line.strip():
            lines.append(line)
        found = found or line == "```" + label
    raise ValueError(f"no block {label}")


def problems(text, commits, paths, new):
    """what is wrong, and what the next pull request has to add. <commits> are the full ids since the
    base, <paths> gives a commit's paths, and <new> are the commits that can't have a row yet."""
    bad, later = [], []
    known = {line.split()[0] for line in block(text, "series-titles")} | set(block(text, "series-skip"))
    rules = [line.split() for line in block(text, "series-rules")]
    rows = [line.split() for line in block(text, "series-topics")]
    for row in rows:
        if len(row) != 2 or row[1] not in known:
            bad.append(f"a topic without a title: {' '.join(row)}")
    ids, mapped = set(commits), set()
    for commit in (row[0] for row in rows):
        if commit not in ids:
            bad.append(f"{commit} isn't the full id of a commit since the base")
        elif commit in mapped:
            bad.append(f"{commit} has two rows")
        mapped.add(commit)
    for commit in commits:
        if commit in mapped:
            continue
        loose = [path for path in paths(commit) if not any(fnmatch.fnmatchcase(path, rule[0]) for rule in rules)]
        if loose:
            (later if commit in new else bad).append(f"{commit} has no topic, and no rule places {' '.join(loose[:3])}")
    return bad, later


def check(base):
    # a base that isn't an ancestor would make the range another one
    subprocess.check_call(["git", "merge-base", "--is-ancestor", base, "HEAD"])
    commits = git("rev-list", "--no-merges", f"{base}..HEAD")
    new = set(git("rev-list", "origin/gw2-on-mac..HEAD") + git("rev-parse", "HEAD"))
    with open(SERIES, encoding="utf-8") as f:
        bad, later = problems(f.read(), commits, lambda commit: git(
            "diff-tree", "-r", "--no-renames", "--name-only", "--no-commit-id", commit), new)
    for line in later:
        print(f"::warning::{SERIES}: {line}. The next pull request adds the row of the commit it lands as")
    for line in bad:
        print(f"::error::{SERIES}: {line}")
    if bad:
        sys.exit(1)
    print(f"ok    {SERIES} places the {len(commits)} commits since {base[:11]}")


def self_test():
    a, b, c = (x * 40 for x in "abc")
    changed = {a: ["dlls/x/window.c"], b: [".github/w.yml", "docs/a/b.md"], c: ["docs/a.md", "dlls/x/window.c"]}

    def series(rows, rules=".github/* ci\ndocs/* docs", titles="ci CI: text\ndocs Docs\nx X", skip="old"):
        return "".join(f"text\n```{label}\n{lines}\n```\n" for label, lines in (
            ("series-topics", rows), ("series-rules", rules), ("series-skip", skip), ("series-titles", titles)))

    def expect(bad, later, text, commits=(a, b, c), new=()):
        got = problems(text, list(commits), changed.get, set(new))
        if (bad, later) != tuple(map(len, got)):
            sys.exit(f"series.py: expected {bad} errors and {later} warnings, got {got} for\n{text}")

    expect(0, 0, series(f"{a} x\n{c} old"))
    expect(0, 0, series(f"{a} x\n{b} ci\n{c} docs"))
    expect(1, 0, series(f"{a} x"))
    expect(2, 0, series(""))
    expect(0, 1, series(f"{a} x"), new=[c])
    expect(1, 1, series(""), new=[c])
    expect(1, 0, series(f"{a} x\n{c} y"))
    expect(1, 0, series(f"{a} x\n{c} x\n{a} x"))
    expect(1, 0, series(f"{a} x\n{c} x\n{'d' * 40} x"))
    expect(2, 0, series(f"{a} x\n{c[:11]} x"))
    try:
        problems("```series-topics\n```\n", [], changed.get, set())
    except ValueError:
        print("ok    series")
        return
    sys.exit("series.py: took a file without its blocks")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    elif len(sys.argv) == 3 and sys.argv[1] == "check":
        check(sys.argv[2])
    else:
        sys.exit("usage: series.py check <base> | --self-test")
