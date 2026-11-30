#!/usr/bin/env python3
"""Compare a KiCad netlist export with netlist_spec.csv.

CSV columns are ref,pin,net. Power symbols and PWR_FLAG instances (reference
starting with '#') are not part of plan section 5.8 and are ignored.
Prints "0 differences" and exits 0 when the two sets match.
"""

from __future__ import annotations

import csv
import sys
from pathlib import Path


class Q(str):
    pass


def tokenize(text: str) -> list:
    tokens = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c.isspace():
            i += 1
            continue
        if c in "()":
            tokens.append(c)
            i += 1
            continue
        if c == '"':
            i += 1
            buf = []
            while i < n:
                if text[i] == "\\":
                    i += 1
                    esc = text[i]
                    buf.append({"n": "\n", "t": "\t", '"': '"', "\\": "\\"}.get(esc, esc))
                    i += 1
                    continue
                if text[i] == '"':
                    i += 1
                    break
                buf.append(text[i])
                i += 1
            tokens.append(Q("".join(buf)))
            continue
        j = i
        while i < n and not text[i].isspace() and text[i] not in "()":
            i += 1
        tokens.append(text[j:i])
    return tokens


def parse(text: str):
    tokens = tokenize(text)

    def rec(idx: int):
        if tokens[idx] != "(":
            raise SystemExit(f"netlist: expected '(' at token {idx}")
        node = []
        idx += 1
        while tokens[idx] != ")":
            if tokens[idx] == "(":
                child, idx = rec(idx)
                node.append(child)
            else:
                node.append(tokens[idx])
                idx += 1
        return node, idx + 1

    tree, idx = rec(0)
    if idx != len(tokens):
        raise SystemExit("netlist: trailing tokens")
    return tree


def _field(node, name: str):
    for child in node:
        if isinstance(child, list) and child and str(child[0]) == name and len(child) > 1:
            return str(child[1])
    return None


def netlist_rows(tree) -> set[tuple[str, str, str]]:
    skip = set()
    rows = set()
    for child in tree:
        if not (isinstance(child, list) and child):
            continue
        if str(child[0]) == "components":
            for comp in child[1:]:
                if not (isinstance(comp, list) and comp and str(comp[0]) == "comp"):
                    continue
                ref = _field(comp, "ref") or ""
                value = _field(comp, "value") or ""
                if ref.startswith("#") or value == "PWR_FLAG":
                    skip.add(ref)
        elif str(child[0]) == "nets":
            for net in child[1:]:
                if not (isinstance(net, list) and net and str(net[0]) == "net"):
                    continue
                name = _field(net, "name")
                if name is None:
                    raise SystemExit("netlist: net without a name")
                # no_connect pins are not in the plan netlist
                if name.startswith("unconnected-"):
                    continue
                for node in net:
                    if not (isinstance(node, list) and node and str(node[0]) == "node"):
                        continue
                    ref = _field(node, "ref")
                    pin = _field(node, "pin")
                    if ref is None or pin is None:
                        raise SystemExit("netlist: node without ref/pin")
                    if ref in skip or ref.startswith("#"):
                        continue
                    rows.add((ref, pin, name))
    return rows


def csv_rows(path: Path) -> set[tuple[str, str, str]]:
    rows = set()
    with path.open(newline="") as handle:
        for row in csv.reader(handle):
            if not row or not row[0].strip() or row[0].strip().lower() == "ref":
                continue
            if len(row) < 3:
                raise SystemExit(f"csv: short row {row!r}")
            rows.add((row[0].strip(), row[1].strip(), row[2].strip()))
    return rows


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print("usage: check_netlist.py NETLIST.kicad_net SPEC.csv", file=sys.stderr)
        return 2
    got = netlist_rows(parse(Path(argv[1]).read_text(encoding="utf-8")))
    want = csv_rows(Path(argv[2]))
    only_spec = sorted(want - got)
    only_net = sorted(got - want)
    count = len(only_spec) + len(only_net)
    if count == 0:
        print("0 differences")
        return 0
    print(f"{count} differences")
    for ref, pin, net in only_spec:
        print(f"only in spec: {ref} {pin} {net}")
    for ref, pin, net in only_net:
        print(f"only in netlist: {ref} {pin} {net}")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
