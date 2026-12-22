#!/usr/bin/env python3
"""Print the order in which ESPHome will run setup() for a generated build.

Usage: setup_order.py <build dir>   (the dir that contains src/main.cpp,
       usually <config dir>/.esphome/build/<name>)

It reads src/main.cpp, finds every registered component and on_boot trigger,
resolves each class's get_setup_priority() from the headers under src/esphome,
and sorts them the way Application::setup() does: highest priority first,
registration order for ties. Priorities it cannot resolve are printed as "?"
so they can be checked by hand; nothing is guessed.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

NAMED = {
    "POWER": 1200.0,
    "BUS": 1000.0,
    "IO": 900.0,
    "HARDWARE": 800.0,
    "DATA": 600.0,
    "PROCESSOR": 400.0,
    "BLUETOOTH": 350.0,
    "AFTER_BLUETOOTH": 300.0,
    "WIFI": 250.0,
    "ETHERNET": 250.0,
    "BEFORE_CONNECTION": 220.0,
    "AFTER_WIFI": 200.0,
    "AFTER_CONNECTION": 100.0,
    "LATE": -100.0,
}
DEFAULT = NAMED["DATA"]  # Component::get_setup_priority()

NEW_RE = re.compile(r"^\s*new\((\w+)\)\s+([\w:]+?)(?:<.*>)?\(")
REG_RE = re.compile(r"App\.register_component_\((\w+)")
OVERRIDE_RE = re.compile(r"(\w+)->set_setup_priority\(([-\d.]+)f?\)")
PRIO_INLINE_RE = re.compile(r"get_setup_priority\(\)\s*const\s*(?:override\s*)?\{\s*return\s+([^;]+);")
PRIO_DECL_RE = re.compile(r"get_setup_priority\(\)\s*const\s*override\s*;")
UNRESOLVED = object()  # the class sets its own priority, but not in a form this script can evaluate


def evaluate(expr: str) -> float | None:
    """Evaluate `setup_priority::NAME [+-] number`, a bare number, or None when it is anything else."""
    m = re.fullmatch(
        r"\s*(?:(?:esphome::)?setup_priority::(\w+))?\s*(?:([+-])?\s*([\d.]+)f?)?\s*", expr
    )
    if not m or (m.group(1) is None and m.group(3) is None):
        return None
    base = NAMED.get(m.group(1), None) if m.group(1) else 0.0
    if base is None:
        return None
    if m.group(3) is None:
        return base
    num = float(m.group(3))
    return base - num if m.group(2) == "-" else base + num


def index_headers(root: Path) -> dict:
    """Map class name -> (file, base classes, own priority: float, None or UNRESOLVED)."""
    out_of_line: dict[str, str] = {}
    for src in root.rglob("*.cpp"):
        text = src.read_text(errors="ignore")
        for m in re.finditer(
            r"(\w+)::get_setup_priority\(\)\s*const\s*\{(.*?)\n\}", text, re.S
        ):
            body = re.sub(r"//[^\n]*", "", m.group(2))
            rets = re.findall(r"return\s+([^;]+);", body)
            out_of_line[m.group(1)] = rets[0] if len(rets) == 1 else ""
    classes: dict = {}
    class_re = re.compile(r"class\s+(\w+)\s*(?:final\s*)?:\s*([^{;]+)\{")
    for header in root.rglob("*.h"):
        text = header.read_text(errors="ignore")
        for m in class_re.finditer(text):
            name = m.group(1)
            bases = [
                b.strip().split()[-1].split("::")[-1].split("<")[0]
                for b in m.group(2).split(",")
                if b.strip()
            ]
            # The class body ends at the next top level "class " or end of file; good enough
            # for ESPHome headers, which keep one class per block.
            nxt = class_re.search(text, m.end())
            body = text[m.end() : nxt.start() if nxt else len(text)]
            prio = None
            if pm := PRIO_INLINE_RE.search(body):
                prio = evaluate(pm.group(1))
                if prio is None:
                    prio = UNRESOLVED
            elif PRIO_DECL_RE.search(body):
                prio = evaluate(out_of_line.get(name, "")) if name in out_of_line else None
                if prio is None:
                    prio = UNRESOLVED
            classes.setdefault(name, (str(header), bases, prio))
    return classes


def resolve(cls: str, classes, depth: int = 0) -> float | None:
    if depth > 8:
        return None
    if cls == "Component" or cls == "PollingComponent":
        return DEFAULT
    info = classes.get(cls)
    if info is None:
        return None
    _, bases, prio = info
    if prio is UNRESOLVED:
        return None
    if prio is not None:
        return prio
    for base in bases:
        if (p := resolve(base, classes, depth + 1)) is not None:
            return p
    return None


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    build = Path(sys.argv[1])
    main_cpp = build / "src" / "main.cpp"
    if not main_cpp.is_file():
        print(f"{main_cpp} not found; run `esphome compile --only-generate` first")
        return 2
    classes = index_headers(build / "src" / "esphome")
    id_class: dict[str, str] = {}
    overrides: dict[str, float] = {}
    order: list[str] = []
    triggers: dict[str, float] = {}
    for line in main_cpp.read_text(errors="ignore").splitlines():
        if m := NEW_RE.match(line):
            ident, cls = m.group(1), m.group(2).split("::")[-1]
            id_class[ident] = cls
            if cls == "StartupTrigger" and (t := re.search(r"StartupTrigger\(([-\d.]+)f?\)", line)):
                triggers[ident] = float(t.group(1))
        if m := REG_RE.search(line):
            order.append(m.group(1))
        if m := OVERRIDE_RE.search(line):
            overrides[m.group(1)] = float(m.group(2))

    rows = []
    for pos, ident in enumerate(order):
        cls = id_class.get(ident, "?")
        if ident in overrides:
            prio, src = overrides[ident], "yaml setup_priority"
        elif ident in triggers:
            prio, src = triggers[ident], "on_boot"
        else:
            prio, src = resolve(cls, classes), ""
        rows.append((prio, pos, ident, cls, src))

    known = sorted((r for r in rows if r[0] is not None), key=lambda r: (-r[0], r[1]))
    unknown = [r for r in rows if r[0] is None]
    print(f"{'priority':>9}  {'#reg':>4}  {'id':<40} class")
    for prio, pos, ident, cls, src in known:
        note = f"  [{src}]" if src else ""
        print(f"{prio:>9.1f}  {pos:>4}  {ident:<40} {cls}{note}")
    for _, pos, ident, cls, _ in unknown:
        print(f"{'?':>9}  {pos:>4}  {ident:<40} {cls}  [priority not resolved, check the header]")
    return 0


if __name__ == "__main__":
    sys.exit(main())
