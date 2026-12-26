#!/usr/bin/env python3
# gw2 (jdrly/gw2-on-mac#688, docs/gw2/adr/0041): which archives Publish deletes from arm64-builds.
#
#   prune.py <kind>        reads the release's assets on stdin, "<created_at>\t<id>\t<name>" a line, and
#                          prints "<id>\t<name>" for each archive of <kind> that is neither one of the 30
#                          newest nor of a commit in protected-pins.txt
#   prune.py --self-test   the offline checks, which Lint runs
#
# It prints nothing and exits 1 when it can't read the pins or a line of its input.
import os
import re
import sys

KEEP = 30
PINS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "protected-pins.txt")


def read_pins(text):
    pins = [line.split("#")[0].strip() for line in text.splitlines()]
    pins = [pin for pin in pins if pin]
    for pin in pins:
        if not re.fullmatch("[0-9a-f]{40}", pin):
            raise ValueError(f"not a full commit id: {pin}")
    if not pins or len(set(pins)) != len(pins):
        raise ValueError("no pins, or one of them twice")
    return set(pins)


def doomed(kind, lines, pins):
    mine = []
    for line in lines:
        created, asset, name = line.rstrip("\n").split("\t")
        if not re.fullmatch(r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ", created) or not asset.isdecimal():
            raise ValueError(f"not an asset: {line!r}")
        archive = re.fullmatch(re.escape(kind) + r"-arm64-([0-9a-f]{40})\.tar\.xz", name)
        if archive:
            mine.append((created, int(asset), name, archive[1]))
    mine.sort(reverse=True)
    return [(asset, name) for _, asset, name, commit in mine[KEEP:] if commit not in pins]


def self_test():
    def check(want, got, what):
        if want != got:
            sys.exit(f"prune.py: {what}: expected {want}, got {got}")

    def fails(what, call, *args):
        try:
            call(*args)
        except ValueError:
            return
        sys.exit(f"prune.py: took {what}")

    def asset(i, kind="ntdll", commit=None):
        return f"2026-12-01T00:{i:02}:00Z\t{i + 100}\t{kind}-arm64-{commit or f'{i:040x}'}.tar.xz\n"

    with open(PINS, encoding="utf-8") as f:
        pins = read_pins(f.read())
    pinned = sorted(pins)
    new = [asset(i) for i in range(20, 20 + KEEP)]
    check([], doomed("ntdll", new, pins), "30 archives")
    old = [asset(i) for i in range(3)]
    want = [(100 + i, f"ntdll-arm64-{i:040x}.tar.xz") for i in (2, 1, 0)]
    check(want, doomed("ntdll", old + new, pins), "33 archives")
    check(want, doomed("ntdll", new[::-1] + old[::-1], pins), "33 archives in another order")
    # every pin, each of them older than the 30 newest
    kept = [asset(10 + i, commit=pin) for i, pin in enumerate(pinned)]
    check(want, doomed("ntdll", old + kept + new, pins), "old archives of the pinned commits")
    check([110 + i for i in reversed(range(len(pinned)))] + [102, 101, 100],
          [i for i, _ in doomed("ntdll", old + kept + new, set())], "the same without the pins")
    others = [asset(i, kind) for i in range(9) for kind in ("macdrv", "my-ntdll")] + [
        "2026-12-01T00:00:00Z\t7\tntdll-arm64-notes.txt\n"]
    check([], doomed("ntdll", others + new, pins), "assets of another kind")
    check([], doomed("ntdll", [], pins), "no assets")

    check({"a" * 40, "b" * 40}, read_pins(f"# text\n\n{'a' * 40}\n  {'b' * 40} # why\n"), "a file of pins")
    for text in ("", "# nothing\n", "a" * 39, "A" * 40, "a" * 41, "a" * 40 + " b", ("a" * 40 + "\n") * 2):
        fails(f"the pins {text!r}", read_pins, text)
    for line in ("", "x", "today\t1\tntdll", "2026-12-01T00:00:00Z\tx\tntdll", "2026-12-01T00:00:00Z\t1"):
        fails(f"the asset {line!r}", doomed, "ntdll", [line], pins)
    print("ok    prune")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    elif len(sys.argv) == 2:
        try:
            with open(PINS, encoding="utf-8") as f:
                out = doomed(sys.argv[1], sys.stdin, read_pins(f.read()))
        except (OSError, ValueError) as e:
            sys.exit(f"prune.py: {e}")
        for asset, name in out:
            print(f"{asset}\t{name}")
    else:
        sys.exit("usage: prune.py <kind> | --self-test")
