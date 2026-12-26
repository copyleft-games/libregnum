#!/usr/bin/env python3
"""Sums up what ThreadSanitizer wrote.

    build-aux/tsan-report.py LOG...

A GLib of a distribution is not instrumented: what it does with its own memory looks like
a race when all of one side is inside it.  Those are counted apart; everything else is
listed with both sides, and makes the exit status 1.
"""
import collections
import re
import sys

WITHIN: re.Pattern[str] = re.compile(r"\((libglib|libgobject|libgio|libtsan|libc)[-.]")


def sides(report: str) -> list[list[str]]:
    """The frames of both accesses, innermost first."""
    found: list[list[str]] = []
    for block in re.split(r"\n\s*\n", report)[:2]:
        found.append([line.strip() for line in block.splitlines() if re.match(r"\s*#\d+ ", line)])
    return found


def short(frame: str) -> str:
    return re.sub(r"^#\d+ ", "", re.sub(r" \([^)]*\+0x.*$", "", frame))


def main() -> int:
    ours: collections.Counter[str] = collections.Counter()
    theirs: int = 0
    for path in sys.argv[1:]:
        with open(path, errors="replace") as log:
            for report in log.read().split("WARNING: ThreadSanitizer")[1:]:
                both = sides(report)
                if any(side and all(WITHIN.search(frame) for frame in side) for side in both):
                    theirs += 1
                    continue
                ours["\n    beside\n".join("\n".join("  " + short(f) for f in side[:5]) for side in both)] += 1
    for text, n in ours.most_common():
        print(f"{n} times:\n{text}\n")
    print(f"{sum(ours.values())} of ours, {theirs} within GLib")
    return 1 if ours else 0


if __name__ == "__main__":
    sys.exit(main())
