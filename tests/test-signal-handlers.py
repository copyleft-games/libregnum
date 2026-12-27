#!/usr/bin/env python3
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Handlers must take what their signals carry.

g_signal_connect() casts every handler, so the compiler says nothing about one with a
parameter too many or too few.  Too few and user_data is a parameter of the signal, which
crashes; too many and it depends on how a system passes numbers: right by luck on Linux,
wrong on Windows.  This compares each handler with the g_signal_new() of its signal, by
the number of parameters.

Usage: test-signal-handlers.py [--self-test] [ROOT]
"""
import re
import sys
from pathlib import Path

FOLDERS: list[str] = ["src", "tests", "examples", "launcher", "tools"]


def split_arguments(text: str) -> list[str]:
    """The arguments of a call, whose brackets are respected."""
    out: list[str] = []
    depth: int = 0
    word: str = ""
    for ch in text:
        depth += (ch in "([{") - (ch in ")]}")
        if ch == "," and depth == 0:
            out.append(word.strip())
            word = ""
        else:
            word += ch
    out.append(word.strip())
    return out


def calls(text: str, name: str) -> list[tuple[str, list[str]]]:
    """Every call of a function whose name matches: its name and arguments."""
    out: list[tuple[str, list[str]]] = []
    for m in re.finditer(r"\b(" + name + r")\s*\(", text):
        depth: int = 1
        i: int = m.end()
        while depth and i < len(text):
            depth += (text[i] == "(") - (text[i] == ")")
            i += 1
        out.append((m.group(1), split_arguments(text[m.end():i - 1])))
    return out


def file_of(type_name: str) -> str:
    """LrgSpinBox is made in lrg-spin-box.c."""
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "-", type_name).lower() + ".c"


def check(sources: dict[str, str]) -> tuple[list[str], int]:
    """What is wrong in {path: text}, and how many handlers were compared."""
    signals: dict[str, dict[str, int]] = {}
    clean: dict[str, str] = {p: re.sub(r"/\*.*?\*/", "", t, flags=re.S) for p, t in sources.items()}
    for path, text in clean.items():
        for _, a in calls(text, "g_signal_new"):
            if len(a) >= 9 and a[0].startswith('"') and re.fullmatch(r"\d+u?", a[8]):
                signals.setdefault(a[0].strip('"'), {})[Path(path).name] = int(a[8].rstrip("u"))
    wrong: list[str] = []
    n: int = 0
    for path, text in clean.items():
        handlers: dict[str, list[str]] = {}
        for m in re.finditer(r"\n(\w+) \(([^(){};]*)\)\s*\n\{", text):
            handlers[m.group(1)] = [x.strip() for x in m.group(2).split(",")]
        for call, a in calls(text, r"g_signal_connect(?:_data|_object|_after)?"):
            back = re.match(r"G_CALLBACK \((\w+)\)", a[2]) if len(a) > 3 else None
            name: str = a[1].strip('"').split("::")[0] if len(a) > 3 else ""
            if back is None or name not in signals or back.group(1) not in handlers or "SWAPPED" in a[-1]:
                continue
            takes: list[str] = handlers[back.group(1)]
            first = re.match(r"(?:const )?(\w+)", takes[0])
            kind: str = first.group(1) if first else ""
            # those of GLib and others have signals that are not made here
            # one that takes only the object, or nothing, reads nothing wrong
            if len(takes) == 1 or (kind.startswith("G") and kind != "GObject"):
                continue
            made: dict[str, int] = signals[name]
            can: set[int] = {made[file_of(kind)]} if file_of(kind) in made else set(made.values())
            n += 1
            if len(takes) - 2 not in can:
                wrong.append(f"{path}: {back.group(1)}() takes {len(takes)} parameters; \"{name}\" gives "
                             + " or ".join(str(c + 2) for c in sorted(can)))
    return wrong, n


def self_test() -> None:
    """It finds one too many and one too few, and leaves the right one alone."""
    made: str = '\nx = g_signal_new ("moved", T, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);\n'
    text: str = ("\nstatic void\nmany (LrgThing *a, gint b, gdouble c, gpointer d)\n{\n}\n"
                 "\nstatic void\nfew (LrgThing *a, gpointer d)\n{\n}\n"
                 "\nstatic void\nright (LrgThing *a, gint b, gpointer d)\n{\n}\n")
    for name in ("many", "few", "right"):
        text += f'g_signal_connect (thing, "moved", G_CALLBACK ({name}), self);\n'
    wrong, n = check({"lrg-thing.c": made, "user.c": text})
    assert n == 3 and len(wrong) == 2 and "many()" in wrong[0] and "few()" in wrong[1], (n, wrong)


def main() -> int:
    arguments: list[str] = [a for a in sys.argv[1:] if a != "--self-test"]
    self_test()
    if "--self-test" in sys.argv:
        return 0
    root: Path = Path(arguments[0] if arguments else ".")
    sources: dict[str, str] = {}
    for folder in FOLDERS:
        for path in sorted((root / folder).rglob("*.c")):
            if "build" not in path.relative_to(root).parts:
                sources[str(path.relative_to(root))] = path.read_text(errors="replace")
    wrong, n = check(sources)
    if wrong:
        print("\n".join(wrong), file=sys.stderr)
        return 1
    if n < 100:
        print(f"only {n} handlers were found: is this the source tree?", file=sys.stderr)
        return 1
    print(f"signal handlers: {n} take what their signals carry")
    return 0


if __name__ == "__main__":
    sys.exit(main())
