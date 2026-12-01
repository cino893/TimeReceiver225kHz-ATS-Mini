#!/usr/bin/env python3
"""Generate standalone KiCad 10 schematics for e-CzasPL 225 kHz receiver:
  - ESP32/hardware/head/eczas_head.kicad_sch  (A4, ferrite tank + MMBFJ310 follower)
  - ESP32/hardware/main/eczas_main.kicad_sch  (A3, RF amp + 74HC4053D mixer +
    MFB filter + RV1 SMD gain + XC6206P332MR LDO/VREF + Seeed Studio XIAO ESP32-S3 + LEDs/J5)

Both sheets use real orthogonal wires, junctions, standard KiCad power symbols,
non-overlapping text labels, and pass KiCad ERC with 0 errors and 0 warnings.
"""

from __future__ import annotations

import csv
import json
import os
import re
import uuid
from dataclasses import dataclass, field
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATE = "2026-12-01"
REV = "2.2"

NS = uuid.UUID("7f31b8e0-5c2a-4c11-9c01-225000000001")


def uid(key: str) -> str:
    return str(uuid.uuid5(NS, key))


def find_kicad_sym_dir() -> Path:
    candidates = [
        Path(os.environ.get("KICAD_SYMBOL_DIR", "")),
        Path(r"C:\Users\debie\AppData\Local\Programs\KiCad\10.0\share\kicad\symbols"),
        Path(r"C:\Program Files\KiCad\10.0\share\kicad\symbols"),
        Path(r"C:\Program Files\KiCad\9.0\share\kicad\symbols"),
        Path(r"C:\Program Files\KiCad\8.0\share\kicad\symbols"),
        Path("/usr/share/kicad/symbols"),
    ]
    for p in candidates:
        if p and p.is_dir() and (p / "Device.kicad_sym").is_file():
            return p
    raise FileNotFoundError("KiCad symbols directory not found; set KICAD_SYMBOL_DIR")


SYM_DIR = find_kicad_sym_dir()
_LIB_CACHE: dict[str, str] = {}


def _load_lib(lib: str) -> str:
    if lib not in _LIB_CACHE:
        _LIB_CACHE[lib] = (SYM_DIR / f"{lib}.kicad_sym").read_text(encoding="utf-8")
    return _LIB_CACHE[lib]


def _extract_symbol_block(text: str, name: str) -> str:
    needle = f'\n\t(symbol "{name}"'
    idx = text.find(needle)
    if idx < 0:
        raise KeyError(f"Symbol {name!r} not found")
    i = idx + 2
    depth = 0
    in_str = False
    esc = False
    for j in range(i, len(text)):
        c = text[j]
        if in_str:
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
        else:
            if c == '"':
                in_str = True
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
                if depth == 0:
                    return text[i : j + 1]
    raise RuntimeError(f"Unbalanced parens in symbol {name!r}")


def _extract_sub_symbols(parent_blk: str, parent_name: str, child_name: str) -> str:
    """Pull sub-units (e.g. LM2904_0_1) from parent block and rename to child_name."""
    out = []
    pos = 0
    pat = f'(symbol "{parent_name}_'
    while True:
        idx = parent_blk.find(pat, pos)
        if idx < 0:
            break
        depth = 0
        in_str = False
        esc = False
        for j in range(idx, len(parent_blk)):
            c = parent_blk[j]
            if in_str:
                if esc:
                    esc = False
                elif c == "\\":
                    esc = True
                elif c == '"':
                    in_str = False
            else:
                if c == '"':
                    in_str = True
                elif c == "(":
                    depth += 1
                elif c == ")":
                    depth -= 1
                    if depth == 0:
                        sub = parent_blk[idx : j + 1]
                        sub = sub.replace(f'(symbol "{parent_name}_', f'(symbol "{child_name}_', 1)
                        out.append(sub)
                        pos = j + 1
                        break
    return "\n\t\t".join(out)


def _extract_balanced_tag(text: str, tag: str) -> str | None:
    """Extract a complete balanced S-expression starting with `({tag}`."""
    needle = f"({tag}"
    idx = text.find(needle)
    if idx < 0:
        return None
    depth = 0
    in_str = False
    esc = False
    for j in range(idx, len(text)):
        c = text[j]
        if in_str:
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
        else:
            if c == '"':
                in_str = True
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
                if depth == 0:
                    return text[idx : j + 1]
    return None


def embed_std_symbol(lib: str, name: str) -> str:
    """Return a KiCad lib_symbols entry flattened (resolving `extends` if present)."""
    text = _load_lib(lib)
    blk = _extract_symbol_block(text, name)
    m = re.search(r'\(extends "([^"]+)"\)', blk)
    if m:
        parent_name = m.group(1)
        parent_blk = _extract_symbol_block(text, parent_name)
        subs = _extract_sub_symbols(parent_blk, parent_name, name)
        blk = re.sub(r'\s*\(extends "[^"]+"\)', "", blk, count=1)
        for tag in (
            "pin_numbers",
            "pin_names",
            "exclude_from_sim",
            "in_bom",
            "on_board",
            "in_pos_files",
            "duplicate_pin_numbers_are_jumpers",
        ):
            if f"({tag}" not in blk:
                extracted = _extract_balanced_tag(parent_blk, tag)
                if extracted:
                    blk = blk.replace(f'(symbol "{name}"', f'(symbol "{name}"\n\t\t{extracted}', 1)
        blk = blk[:-1].rstrip() + "\n\t\t" + subs + "\n\t)"
    blk = blk.replace(f'(symbol "{name}"', f'(symbol "{lib}:{name}"', 1)
    lines = ["\t\t" + ln if ln.strip() else "" for ln in blk.splitlines()]
    return "\n".join(lines)


def build_xiao_esp32s3_symbol() -> str:
    """Custom clean 14-pin symbol for Seeed Studio XIAO ESP32-S3."""
    # Left pins 1..7 at x=-15.24, y=+7.62..-7.62 (step 2.54)
    # Right pins 14..8 at x=+15.24, y=+7.62..-7.62 (step 2.54)
    left_pins = [
        ("1", "D0/GPIO1/ADC0", "bidirectional", 7.62),
        ("2", "D1/GPIO2", "bidirectional", 5.08),
        ("3", "D2/GPIO3/STRAP", "bidirectional", 2.54),
        ("4", "D3/GPIO4", "bidirectional", 0.0),
        ("5", "D4/GPIO5", "bidirectional", -2.54),
        ("6", "D5/GPIO6", "bidirectional", -5.08),
        ("7", "D6/GPIO43/TX", "bidirectional", -7.62),
    ]
    right_pins = [
        ("14", "5V_VBUS", "power_out", 7.62),
        ("13", "GND", "power_in", 5.08),
        ("12", "3V3_OUT", "power_out", 2.54),
        ("11", "D10/GPIO9", "bidirectional", 0.0),
        ("10", "D9/GPIO8", "bidirectional", -2.54),
        ("9", "D8/GPIO7", "bidirectional", -5.08),
        ("8", "D7/GPIO44/RX", "bidirectional", -7.62),
    ]
    pin_lines = []
    for num, pname, ptype, y in left_pins:
        pin_lines.append(
            f'\t\t\t\t(pin {ptype} line (at -17.78 {y:.2f} 0) (length 2.54)\n'
            f'\t\t\t\t\t(name "{pname}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t\t(number "{num}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t)'
        )
    for num, pname, ptype, y in right_pins:
        pin_lines.append(
            f'\t\t\t\t(pin {ptype} line (at 17.78 {y:.2f} 180) (length 2.54)\n'
            f'\t\t\t\t\t(name "{pname}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t\t(number "{num}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t)'
        )
    pins_s = "\n".join(pin_lines)
    return f'''\t\t(symbol "eczas:XIAO_ESP32S3"
\t\t\t(pin_names (offset 1.016))
\t\t\t(exclude_from_sim no)
\t\t\t(in_bom yes)
\t\t\t(on_board yes)
\t\t\t(property "Reference" "U" (at 0 11.43 0) (effects (font (size 1.27 1.27))))
\t\t\t(property "Value" "XIAO_ESP32S3" (at 0 -11.43 0) (effects (font (size 1.27 1.27))))
\t\t\t(property "Footprint" "eczas:Seeed_XIAO_ESP32S3" (at 0 -13.97 0) (effects (font (size 1.27 1.27)) (hide yes)))
\t\t\t(property "Datasheet" "https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))
\t\t\t(symbol "XIAO_ESP32S3_0_1"
\t\t\t\t(rectangle (start -15.24 10.16) (end 15.24 -10.16) (stroke (width 0.254) (type default)) (fill (type background)))
\t\t\t)
\t\t\t(symbol "XIAO_ESP32S3_1_1"
{pins_s}
\t\t\t)
\t\t)'''


def build_power_5v_head_symbol() -> str:
    """Custom power symbol eczas:+5V_HEAD based on power:+5V."""
    blk = embed_std_symbol("power", "+5V")
    blk = blk.replace('"power:+5V"', '"eczas:+5V_HEAD"')
    blk = blk.replace('"+5V_0_1"', '"+5V_HEAD_0_1"')
    blk = blk.replace('"+5V_1_1"', '"+5V_HEAD_1_1"')
    blk = blk.replace('(property "Value" "+5V"', '(property "Value" "+5V_HEAD"')
    blk = blk.replace('(name "+5V"', '(name "+5V_HEAD"')
    return blk


def build_eczas_mcp6022_symbol() -> str:
    """Flattened local copy of MCP6022 (dual rail-to-rail op-amp) so KiCad ERC gives 0 warnings."""
    blk = embed_std_symbol("Amplifier_Operational", "MCP6022")
    return blk.replace('"Amplifier_Operational:MCP6022"', '"eczas:MCP6022"', 1)


def write_eczas_sym_lib() -> None:
    """Write local symbol library lib/eczas.kicad_sym and sym-lib-table for head & main."""
    lib_dir = HERE / "lib"
    lib_dir.mkdir(parents=True, exist_ok=True)
    xiao = build_xiao_esp32s3_symbol().replace('"eczas:XIAO_ESP32S3"', '"XIAO_ESP32S3"', 1)
    p5vh = build_power_5v_head_symbol().replace('"eczas:+5V_HEAD"', '"+5V_HEAD"', 1)
    mcp = build_eczas_mcp6022_symbol().replace('"eczas:MCP6022"', '"MCP6022"', 1)
    # Unindent one tab for top-level kicad_symbol_lib
    def dedent1(s: str) -> str:
        return "\n".join(ln[1:] if ln.startswith("\t") else ln for ln in s.splitlines())

    sym_lib = (
        '(kicad_symbol_lib\n'
        '\t(version 20241209)\n'
        '\t(generator "eczas_gen_schematics")\n'
        '\t(generator_version "2.0")\n'
        f'{dedent1(xiao)}\n'
        f'{dedent1(p5vh)}\n'
        f'{dedent1(mcp)}\n'
        ')\n'
    )
    (lib_dir / "eczas.kicad_sym").write_text(sym_lib, encoding="utf-8", newline="\n")
    sym_table = (
        '(sym_lib_table\n'
        '  (version 7)\n'
        '  (lib (name "eczas")(type "KiCad")(uri "${KIPRJMOD}/../lib/eczas.kicad_sym")(options "")(descr "e-CzasPL 225 kHz local symbols"))\n'
        ')\n'
    )
    for sub in ("head", "main"):
        d = HERE / sub
        d.mkdir(parents=True, exist_ok=True)
        (d / "sym-lib-table").write_text(sym_table, encoding="utf-8", newline="\n")


# Exact pin local coordinates (in symbol space, +Y UP) per lib_id + unit
PIN_LOCAL: dict[tuple[str, int], dict[str, tuple[float, float]]] = {
    ("Device:R", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:C", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:C_Polarized", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:C_Variable", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:L", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:FerriteBead", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:LED", 1): {"1": (-3.81, 0), "2": (3.81, 0)},
    ("Device:R_Potentiometer_Trim", 1): {"1": (0, 3.81), "2": (3.81, 0), "3": (0, -3.81)},
    ("Device:Q_NJFET_DSG", 1): {"1": (2.54, 5.08), "2": (2.54, -5.08), "3": (-5.08, 0)},
    ("eczas:MCP6022", 1): {"1": (7.62, 0), "2": (-7.62, -2.54), "3": (-7.62, 2.54)},
    ("eczas:MCP6022", 2): {"7": (7.62, 0), "6": (-7.62, -2.54), "5": (-7.62, 2.54)},
    ("eczas:MCP6022", 3): {"8": (-2.54, 7.62), "4": (-2.54, -7.62)},
    ("Analog_Switch:CD4053B", 1): {
        "1": (12.7, -5.08), "2": (12.7, -2.54), "3": (12.7, -12.7), "4": (-12.7, -10.16),
        "5": (12.7, -10.16), "6": (-12.7, -12.7), "7": (-2.54, -17.78), "8": (0, -17.78),
        "9": (-12.7, 7.62), "10": (-12.7, 10.16), "11": (-12.7, 12.7), "12": (12.7, 5.08),
        "13": (12.7, 2.54), "14": (-12.7, 5.08), "15": (-12.7, -2.54), "16": (2.54, 17.78),
    },
    ("Regulator_Linear:XC6206PxxxMR", 1): {"1": (0, -7.62), "2": (7.62, 0), "3": (-7.62, 0)},
    ("Connector_Generic:Conn_01x02", 1): {"1": (-5.08, 0), "2": (-5.08, -2.54)},
    ("Connector_Generic:Conn_01x03", 1): {"1": (-5.08, 2.54), "2": (-5.08, 0), "3": (-5.08, -2.54)},
    ("Connector_Generic:Conn_01x04", 1): {"1": (-5.08, 2.54), "2": (-5.08, 0), "3": (-5.08, -2.54), "4": (-5.08, -5.08)},
    ("Connector:TestPoint", 1): {"1": (0, 0)},
    ("Mechanical:MountingHole", 1): {},
    ("power:GND", 1): {"1": (0, 0)},
    ("power:+5V", 1): {"1": (0, 0)},
    ("power:+3.3VA", 1): {"1": (0, 0)},
    ("eczas:+5V_HEAD", 1): {"1": (0, 0)},
    ("power:PWR_FLAG", 1): {"1": (0, 0)},
    ("eczas:XIAO_ESP32S3", 1): {
        "1": (-17.78, 7.62), "2": (-17.78, 5.08), "3": (-17.78, 2.54), "4": (-17.78, 0.0),
        "5": (-17.78, -2.54), "6": (-17.78, -5.08), "7": (-17.78, -7.62),
        "14": (17.78, 7.62), "13": (17.78, 5.08), "12": (17.78, 2.54), "11": (17.78, 0.0),
        "10": (17.78, -2.54), "9": (17.78, -5.08), "8": (17.78, -7.62),
    },
}


def xform(sx: float, sy: float, px: float, py: float, rot: int = 0, mirror: str = "") -> tuple[float, float]:
    """Transform symbol-local (px, py, +Y up) into sheet coordinates (+Y down)."""
    if mirror == "x":
        py = -py
    elif mirror == "y":
        px = -px
    r = rot % 360
    if r == 0:
        dx, dy = px, -py
    elif r == 90:
        dx, dy = -py, -px
    elif r == 180:
        dx, dy = -px, py
    elif r == 270:
        dx, dy = py, px
    else:
        raise ValueError(f"Unsupported angle {rot}")
    return (round(sx + dx, 2), round(sy + dy, 2))


@dataclass
class SymInst:
    lib_id: str
    ref: str
    value: str
    footprint: str
    x: float
    y: float
    rot: int = 0
    mirror: str = ""
    unit: int = 1
    in_bom: bool = True
    on_board: bool = True
    ref_pos: tuple[float, float, str] | None = None
    val_pos: tuple[float, float, str] | None = None
    hide_ref: bool = False
    hide_val: bool = False
    dnp: bool = False
    key: str = ""

    def pin(self, num: str) -> tuple[float, float]:
        px, py = PIN_LOCAL[(self.lib_id, self.unit)][str(num)]
        return xform(self.x, self.y, px, py, self.rot, self.mirror)


class SchematicBuilder:
    def __init__(self, project_name: str, paper: str, title: str, comment1: str, comment2: str):
        self.project_name = project_name
        self.paper = paper
        self.title = title
        self.comment1 = comment1
        self.comment2 = comment2
        self.sheet_uuid = uid(f"sheet:{project_name}")
        self.syms: list[SymInst] = []
        self.sym_by_key: dict[str, SymInst] = {}
        self.wires: list[tuple[tuple[float, float], tuple[float, float]]] = []
        self.labels: list[tuple[str, float, float, int, str]] = []  # text, x, y, ang, just
        self.no_connects: list[tuple[float, float]] = []
        self.texts: list[tuple[str, float, float, float, bool]] = []  # text, x, y, size, bold
        self.rects: list[tuple[float, float, float, float, str]] = []  # x1, y1, x2, y2, title
        self.pwr_idx = 0

    def add_sym(self, inst: SymInst) -> SymInst:
        k = inst.key or f"{inst.ref}_u{inst.unit}"
        inst.key = k
        self.syms.append(inst)
        self.sym_by_key[k] = inst
        return inst

    def add_power(self, net: str, x: float, y: float, rot: int = 0) -> SymInst:
        self.pwr_idx += 1
        ref = f"#PWR{self.pwr_idx:02d}"
        lib_id = "eczas:+5V_HEAD" if net == "+5V_HEAD" else f"power:{net}"
        # Place value cleanly away from wire
        if net == "GND":
            vpos = (x, y + 3.2, "center")
        elif rot == 180:
            vpos = (x, y + 3.5, "center")
        else:
            vpos = (x, y - 3.2, "center")
        return self.add_sym(
            SymInst(
                lib_id=lib_id,
                ref=ref,
                value=net,
                footprint="",
                x=x,
                y=y,
                rot=rot,
                in_bom=False,
                on_board=False,
                hide_ref=True,
                val_pos=vpos,
                key=ref,
            )
        )

    def add_pwr_flag(self, x: float, y: float, rot: int = 0) -> SymInst:
        self.pwr_idx += 1
        ref = f"#FLG{self.pwr_idx:02d}"
        vpos = (x + 2.54, y - 1.27, "left") if rot == 0 else (x + 2.54, y + 1.27, "left")
        return self.add_sym(
            SymInst(
                lib_id="power:PWR_FLAG",
                ref=ref,
                value="PWR_FLAG",
                footprint="",
                x=x,
                y=y,
                rot=rot,
                in_bom=False,
                on_board=False,
                hide_ref=True,
                val_pos=vpos,
                key=ref,
            )
        )

    def wire(self, p1: tuple[float, float], p2: tuple[float, float]) -> None:
        a = (round(p1[0], 2), round(p1[1], 2))
        b = (round(p2[0], 2), round(p2[1], 2))
        if a != b:
            self.wires.append((a, b))

    def poly(self, pts: list[tuple[float, float]]) -> None:
        for a, b in zip(pts, pts[1:]):
            self.wire(a, b)

    def label(self, text: str, x: float, y: float, ang: int = 0, just: str = "left") -> None:
        self.labels.append((text, round(x, 2), round(y, 2), ang, just))

    def nc(self, pt: tuple[float, float]) -> None:
        self.no_connects.append((round(pt[0], 2), round(pt[1], 2)))

    def text(self, s: str, x: float, y: float, size: float = 1.4, bold: bool = False) -> None:
        self.texts.append((s, round(x, 2), round(y, 2), size, bold))

    def box(self, x1: float, y1: float, x2: float, y2: float, title: str) -> None:
        self.rects.append((round(x1, 2), round(y1, 2), round(x2, 2), round(y2, 2), title))

    def _compute_junctions(self) -> list[tuple[float, float]]:
        """Auto-place junctions at every T-junction or 3+/4-way wire intersection."""
        ep_count: dict[tuple[float, float], int] = {}
        for a, b in self.wires:
            ep_count[a] = ep_count.get(a, 0) + 1
            ep_count[b] = ep_count.get(b, 0) + 1
        juncs: set[tuple[float, float]] = {pt for pt, c in ep_count.items() if c >= 3}
        # Also any endpoint lying strictly inside another orthogonal segment
        all_eps = set(ep_count.keys())
        for a, b in self.wires:
            if a[0] == b[0]:
                x = a[0]
                lo, hi = min(a[1], b[1]), max(a[1], b[1])
                for pt in all_eps:
                    if pt[0] == x and lo < pt[1] < hi:
                        juncs.add(pt)
            elif a[1] == b[1]:
                y = a[1]
                lo, hi = min(a[0], b[0]), max(a[0], b[0])
                for pt in all_eps:
                    if pt[1] == y and lo < pt[0] < hi:
                        juncs.add(pt)
        return sorted(juncs)

    def _default_label_pos(self, s: SymInst) -> tuple[tuple[float, float, str], tuple[float, float, str]]:
        if s.rot in (90, 270):
            # Horizontal passive: capacitors & ferrite beads have taller graphics
            if s.lib_id in ("Device:C", "Device:C_Polarized", "Device:C_Variable"):
                return (s.x, s.y - 3.3, "center"), (s.x, s.y + 3.6, "center")
            if s.lib_id == "Device:FerriteBead":
                return (s.x, s.y - 2.6, "center"), (s.x, s.y + 3.2, "center")
            return (s.x, s.y - 2.3, "center"), (s.x, s.y + 2.5, "center")
        # Vertical passive
        return (s.x + 2.4, s.y - 1.1, "left"), (s.x + 2.4, s.y + 1.2, "left")

    def render(self) -> str:
        # Collect unique lib_ids in stable order
        seen_libs: list[str] = []
        for s in self.syms:
            if s.lib_id not in seen_libs:
                seen_libs.append(s.lib_id)

        lib_blocks = []
        for lid in seen_libs:
            if lid == "eczas:XIAO_ESP32S3":
                lib_blocks.append(build_xiao_esp32s3_symbol())
            elif lid == "eczas:+5V_HEAD":
                lib_blocks.append(build_power_5v_head_symbol())
            elif lid == "eczas:MCP6022":
                lib_blocks.append(build_eczas_mcp6022_symbol())
            else:
                lib, name = lid.split(":", 1)
                lib_blocks.append(embed_std_symbol(lib, name))

        parts = [
            '(kicad_sch',
            '\t(version 20250114)',
            '\t(generator "eczas_gen_schematics")',
            '\t(generator_version "2.0")',
            f'\t(uuid "{self.sheet_uuid}")',
            f'\t(paper "{self.paper}")',
            '\t(title_block',
            f'\t\t(title "{self.title}")',
            f'\t\t(date "{DATE}")',
            f'\t\t(rev "{REV}")',
            '\t\t(company "e-CzasPL 225 kHz Receiver")',
            f'\t\t(comment 1 "{self.comment1}")',
            f'\t\t(comment 2 "{self.comment2}")',
            '\t)',
            '\t(lib_symbols',
            "\n".join(lib_blocks),
            '\t)',
        ]

        # Section boxes
        for idx, (x1, y1, x2, y2, title) in enumerate(self.rects):
            parts.append(
                f'\t(rectangle (start {x1:.2f} {y1:.2f}) (end {x2:.2f} {y2:.2f})\n'
                f'\t\t(stroke (width 0.18) (type dash) (color 40 90 160 1))\n'
                f'\t\t(fill (type none))\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:box:{idx}")}")\n'
                f'\t)'
            )
            parts.append(
                f'\t(text "{title}" (exclude_from_sim no) (at {x1 + 2.0:.2f} {y1 + 3.2:.2f} 0)\n'
                f'\t\t(effects (font (size 2.0 2.0) (bold yes) (color 30 70 140 1)) (justify left))\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:boxt:{idx}")}")\n'
                f'\t)'
            )

        # Notes / texts
        for idx, (txt, x, y, sz, bold) in enumerate(self.texts):
            esc = txt.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
            bstr = " (bold yes)" if bold else ""
            parts.append(
                f'\t(text "{esc}" (exclude_from_sim no) (at {x:.2f} {y:.2f} 0)\n'
                f'\t\t(effects (font (size {sz:.2f} {sz:.2f}){bstr}) (justify left top))\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:txt:{idx}")}")\n'
                f'\t)'
            )

        # Junctions (crisp schematic green)
        for idx, (jx, jy) in enumerate(self._compute_junctions()):
            parts.append(
                f'\t(junction (at {jx:.2f} {jy:.2f}) (diameter 0.9) (color 0 115 0 1)\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:junc:{idx}:{jx}:{jy}")}")\n'
                f'\t)'
            )

        # No-connects
        for idx, (nx, ny) in enumerate(self.no_connects):
            parts.append(
                f'\t(no_connect (at {nx:.2f} {ny:.2f})\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:nc:{idx}:{nx}:{ny}")}")\n'
                f'\t)'
            )

        # Wires (crisp schematic green)
        for idx, (a, b) in enumerate(self.wires):
            parts.append(
                f'\t(wire (pts (xy {a[0]:.2f} {a[1]:.2f}) (xy {b[0]:.2f} {b[1]:.2f}))\n'
                f'\t\t(stroke (width 0.254) (type default) (color 0 115 0 1))\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:wire:{idx}:{a}:{b}")}")\n'
                f'\t)'
            )

        # Local labels
        for idx, (ltxt, lx, ly, lang, ljust) in enumerate(self.labels):
            j = f" (justify {ljust})" if ljust != "center" else ""
            parts.append(
                f'\t(label "{ltxt}" (at {lx:.2f} {ly:.2f} {lang})\n'
                f'\t\t(effects (font (size 1.27 1.27)){j})\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:lbl:{idx}:{ltxt}:{lx}:{ly}")}")\n'
                f'\t)'
            )

        # Symbol instances
        for s in self.syms:
            rp_def, vp_def = self._default_label_pos(s)
            rp = s.ref_pos or rp_def
            vp = s.val_pos or vp_def
            # KiCad 10 composes symbol rotation with property angle in file version 20250114;
            # keep horizontal passives readable horizontally by cancelling 90/270 deg rotation.
            txt_ang = 90 if s.rot in (90, 270) else 0
            mirror_s = f"\n\t\t(mirror {s.mirror})" if s.mirror else ""
            r_hide = " (hide yes)" if s.hide_ref else ""
            v_hide = " (hide yes)" if s.hide_val else ""
            r_just = f" (justify {rp[2]})" if rp[2] != "center" else ""
            v_just = f" (justify {vp[2]})" if vp[2] != "center" else ""
            pins_dict = PIN_LOCAL[(s.lib_id, s.unit)]
            pin_uuids = "\n".join(
                f'\t\t(pin "{pnum}" (uuid "{uid(f"{self.project_name}:pin:{s.key}:{pnum}")}"))'
                for pnum in pins_dict.keys()
            )
            parts.append(
                f'\t(symbol\n'
                f'\t\t(lib_id "{s.lib_id}")\n'
                f'\t\t(at {s.x:.2f} {s.y:.2f} {s.rot}){mirror_s}\n'
                f'\t\t(unit {s.unit})\n'
                f'\t\t(exclude_from_sim no)\n'
                f'\t\t(in_bom {"yes" if s.in_bom else "no"})\n'
                f'\t\t(on_board {"yes" if s.on_board else "no"})\n'
                f'\t\t(dnp {"yes" if s.dnp else "no"})\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:sym:{s.key}")}")\n'
                f'\t\t(property "Reference" "{s.ref}" (at {rp[0]:.2f} {rp[1]:.2f} {txt_ang})\n'
                f'\t\t\t(effects (font (size 1.27 1.27)){r_just}{r_hide})\n'
                f'\t\t)\n'
                f'\t\t(property "Value" "{s.value}" (at {vp[0]:.2f} {vp[1]:.2f} {txt_ang})\n'
                f'\t\t\t(effects (font (size 1.27 1.27)){v_just}{v_hide})\n'
                f'\t\t)\n'
                f'\t\t(property "Footprint" "{s.footprint}" (at {s.x:.2f} {s.y + 4.0:.2f} 0)\n'
                f'\t\t\t(effects (font (size 1.27 1.27)) (hide yes))\n'
                f'\t\t)\n'
                f'\t\t(property "Datasheet" "~" (at {s.x:.2f} {s.y:.2f} 0)\n'
                f'\t\t\t(effects (font (size 1.27 1.27)) (hide yes))\n'
                f'\t\t)\n'
                f'{pin_uuids}\n'
                f'\t\t(instances\n'
                f'\t\t\t(project "{self.project_name}"\n'
                f'\t\t\t\t(path "/{self.sheet_uuid}"\n'
                f'\t\t\t\t\t(reference "{s.ref}")\n'
                f'\t\t\t\t\t(unit {s.unit})\n'
                f'\t\t\t\t)\n'
                f'\t\t\t)\n'
                f'\t\t)\n'
                f'\t)'
            )

        parts.append('\t(sheet_instances\n\t\t(path "/" (page "1"))\n\t)')
        parts.append(')')
        return "\n".join(parts) + "\n"


def write_kicad_pro(path: Path, name: str) -> None:
    pro = {
        "board": {
            "design_settings": {
                "defaults": {"board_outline_line_width": 0.1, "copper_line_width": 0.25},
                "rules": {
                    "min_clearance": 0.2,
                    "min_track_width": 0.2,
                    "min_via_annular_width": 0.15,
                    "min_via_diameter": 0.6,
                    "min_through_hole_diameter": 0.3,
                },
            }
        },
        "meta": {"filename": f"{name}.kicad_pro", "version": 1},
        "net_settings": {
            "classes": [
                {
                    "clearance": 0.2,
                    "name": "Default",
                    "track_width": 0.25,
                    "via_diameter": 0.6,
                    "via_drill": 0.3,
                },
                {
                    "clearance": 0.25,
                    "name": "Power",
                    "track_width": 0.5,
                    "via_diameter": 0.8,
                    "via_drill": 0.4,
                },
            ]
        },
        "schematic": {
            "legacy_lib_dir": "",
            "meta": {"version": 1},
        },
    }
    path.write_text(json.dumps(pro, indent=2) + "\n", encoding="utf-8")


# ---------------------------------------------------------------------------
# 1. HEAD PROJECT (A4: 297 x 210 mm)
# ---------------------------------------------------------------------------
def build_head() -> SchematicBuilder:
    sch = SchematicBuilder(
        project_name="eczas_head",
        paper="A4",
        title="e-CzasPL 225 kHz Active Ferrite Head (HEAD)",
        comment1="225 kHz ferrite tank + MMBFJ310 source follower (JLCPCB PCBA ready)",
        comment2="No copper pour under L1. J1 -> MAIN J2: 1=+5V_HEAD 2=OUT 3=GND",
    )

    # Section boxes
    sch.box(22.86, 20.32, 114.30, 127.00, "1. 225 kHz FERRITE TANK")
    sch.box(119.38, 20.32, 223.52, 127.00, "2. MMBFJ310 SOURCE FOLLOWER & SUPPLY FILTER")
    sch.box(228.60, 20.32, 279.40, 127.00, "3. CABLE TO MAIN")

    # Tank components (parallel between y_top=55.88 and y_gnd=96.52)
    y_tank_top = 55.88
    y_tank_mid = 76.20
    y_tank_bot = 96.52

    L1 = sch.add_sym(SymInst("Device:L", "L1", "DCF ~1.5mH", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical", 35.56, y_tank_mid))
    C1 = sch.add_sym(SymInst("Device:C", "C1", "270p C0G", "Capacitor_SMD:C_0805_2012Metric", 58.42, y_tank_mid))
    C2 = sch.add_sym(SymInst("Device:C", "C2", "47p C0G", "Capacitor_SMD:C_0805_2012Metric", 81.28, y_tank_mid))
    CT1 = sch.add_sym(SymInst("Device:C_Variable", "CT1", "5-30p (DNP)", "Capacitor_SMD:C_Trimmer_Murata_TZB4-A", 104.14, y_tank_mid, dnp=True))

    # Q1 MMBFJ310 (Device:Q_NJFET_DSG): 1=D at (+2.54, +5.08 -> y-5.08), 2=S at (+2.54, -5.08 -> y+5.08), 3=G at (-5.08, 0)
    # Place Q1 so G is at y = 55.88 (aligned with ANT_HOT!)
    Q1 = sch.add_sym(SymInst(
        "Device:Q_NJFET_DSG", "Q1", "MMBFJ310", "Package_TO_SOT_SMD:SOT-23",
        139.70, y_tank_top,
        ref_pos=(145.5, y_tank_top - 1.5, "left"),
        val_pos=(145.5, y_tank_top + 1.5, "left"),
    ))

    # Drain supply filter: R2 (horizontal) from +5V_HEAD rail (y=43.18) -> HEAD_VD (x=142.24)
    y_vd = 43.18
    C3 = sch.add_sym(SymInst("Device:C", "C3", "100n", "Capacitor_SMD:C_0805_2012Metric", 160.02, 55.88))
    C4 = sch.add_sym(SymInst("Device:C", "C4", "10u", "Capacitor_SMD:C_0805_2012Metric", 180.34, 55.88))
    R2 = sch.add_sym(SymInst("Device:R", "R2", "100R", "Resistor_SMD:R_0805_2012Metric", 203.20, y_vd, rot=90))

    # Source bias R1 (vertical below Q1.S at x=142.24), C5 (horizontal coupling) -> R3 (vertical) -> J1.2
    y_src = 76.20
    R1 = sch.add_sym(SymInst("Device:R", "R1", "2k2", "Resistor_SMD:R_0805_2012Metric", 142.24, 91.44))
    C5 = sch.add_sym(SymInst("Device:C", "C5", "100n", "Capacitor_SMD:C_0805_2012Metric", 167.64, y_src, rot=90))
    R3 = sch.add_sym(SymInst("Device:R", "R3", "100k", "Resistor_SMD:R_0805_2012Metric", 190.50, 91.44))

    # Cable connector J1 (pins on left: pin 1 at y-2.54, pin 2 at y, pin 3 at y+2.54)
    # Place J1 so pin 2 = y_src (76.20)
    J1 = sch.add_sym(SymInst(
        "Connector_Generic:Conn_01x03", "J1", "HEAD_CABLE", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
        251.46, y_src,
        ref_pos=(256.5, y_src - 2.0, "left"),
        val_pos=(256.5, y_src + 1.5, "left"),
    ))

    # Mounting holes H1, H2
    sch.add_sym(SymInst("Mechanical:MountingHole", "H1", "M3", "MountingHole:MountingHole_3.2mm_M3", 243.84, 111.76, in_bom=False, ref_pos=(247.0, 110.5, "left"), val_pos=(247.0, 113.0, "left")))
    sch.add_sym(SymInst("Mechanical:MountingHole", "H2", "M3", "MountingHole:MountingHole_3.2mm_M3", 264.16, 111.76, in_bom=False, ref_pos=(267.3, 110.5, "left"), val_pos=(267.3, 113.0, "left")))

    # --- Real wires: Tank parallel bus ---
    sch.wire((L1.pin("1")[0], y_tank_top), Q1.pin("3"))
    sch.label("ANT_HOT", 118.11, y_tank_top, 0, "left")
    for part in (L1, C1, C2, CT1):
        sch.wire(part.pin("1"), (part.pin("1")[0], y_tank_top))
        sch.wire(part.pin("2"), (part.pin("2")[0], y_tank_bot))
    sch.wire((L1.pin("2")[0], y_tank_bot), (CT1.pin("2")[0], y_tank_bot))
    sch.wire((68.58, y_tank_bot), (68.58, 104.14))
    sch.add_power("GND", 68.58, 104.14)

    # --- Real wires: Drain filter (HEAD_VD -> R2 -> +5V_HEAD -> J1.1) ---
    qd = Q1.pin("1")
    sch.wire(qd, (qd[0], y_vd))
    sch.wire((qd[0], y_vd), R2.pin("1"))
    sch.label("HEAD_VD", 147.32, y_vd, 0, "left")
    for cap in (C3, C4):
        sch.wire(cap.pin("1"), (cap.pin("1")[0], y_vd))
        sch.wire(cap.pin("2"), (cap.pin("2")[0], 66.04))
        sch.add_power("GND", cap.pin("2")[0], 66.04)

    # +5V_HEAD from R2.pin("2") right to J1.pin("1")
    j1_1 = J1.pin("1")
    sch.poly([R2.pin("2"), (236.22, y_vd), (236.22, j1_1[1]), j1_1])
    sch.add_power("+5V_HEAD", 236.22, 33.02)
    sch.wire((236.22, 33.02), (236.22, y_vd))
    sch.wire((236.22, 38.10), (241.30, 38.10))
    sch.add_pwr_flag(241.30, 38.10)

    # --- Real wires: Source follower output (Q1.S -> R1 / C5 -> R3 -> J1.2) ---
    qs = Q1.pin("2")
    sch.wire(qs, (qs[0], y_src))
    sch.wire((qs[0], y_src), R1.pin("1"))
    sch.wire((qs[0], y_src), C5.pin("1"))
    sch.label("HEAD_SRC", 147.32, y_src, 0, "left")
    sch.wire(R1.pin("2"), (R1.pin("2")[0], 104.14))
    sch.add_power("GND", R1.pin("2")[0], 104.14)

    # C5.pin("2") -> R3.pin("1") -> J1.pin("2")
    j1_2 = J1.pin("2")
    sch.wire(C5.pin("2"), j1_2)
    sch.wire((R3.pin("1")[0], y_src), R3.pin("1"))
    sch.label("HEAD_OUT", 200.66, y_src, 0, "left")
    sch.wire(R3.pin("2"), (R3.pin("2")[0], 104.14))
    sch.add_power("GND", R3.pin("2")[0], 104.14)

    # J1.pin("3") -> GND + PWR_FLAG on GND (via 5.08 mm stub so pin terminates wire cleanly)
    j1_3 = J1.pin("3")
    sch.poly([j1_3, (236.22, j1_3[1]), (236.22, 91.44)])
    sch.add_power("GND", 236.22, 91.44)
    sch.wire((236.22, 86.36), (241.30, 86.36))
    sch.add_pwr_flag(241.30, 86.36)

    # Concise engineering notes at bottom (plenty of room: y=134..185)
    sch.text(
        "HEAD BUILD & TUNING NOTES (Rev 2.1 — 225 kHz Solec Kujawski, JLCPCB PCBA ready):\n"
        "1. Keep HEAD 0.5-2.0 m from MAIN / ESP32 and switching supplies. Use 3-wire shielded cable (shield = GND at both ends).\n"
        "2. Ferrite tank (L1 ~ 1.5 mH): C1(270p) + C2(47p) + ~15p stray = ~332p (~225.4 kHz out of the box!). CT1 is DNP/optional for non-standard L1.\n"
        "3. Q1 MMBFJ310 (onsemi MMBFJ310LT1G, LCSC C33416, SOT-23): pin 1=D, 2=S, 3=G (matches Device:Q_NJFET_DSG 1:1; D and S interchangeable).\n"
        "4. PCB rule: keep copper ground pour AWAY from L1 ferrite rod (keepout zone x=0..13.5 mm) so coil Q is not damped.\n"
        "5. C1, C2 must be C0G/NP0. Home assembly: solder only L1 (2 coil leads) and J1 (3-pin cable); all SMD parts assembled by JLCPCB.",
        25.40, 134.62, size=1.45,
    )

    return sch


# ---------------------------------------------------------------------------
# 2. MAIN PROJECT (A3: 420 x 297 mm)
# ---------------------------------------------------------------------------
def build_main() -> SchematicBuilder:
    sch = SchematicBuilder(
        project_name="eczas_main",
        paper="A3",
        title="e-CzasPL 225 kHz Main Board — XIAO ESP32-S3 (MAIN)",
        comment1="U1 RF x11/INV -> U2 74HC4053D -> U3 MFB/RV1 -> XIAO ESP32-S3",
        comment2="USB 5V -> FB1 -> XC6206P332MR (+3.3VA) & VREF. JLCPCB PCBA ready.",
    )

    # Clean 6-block A3 layout (top row: RF, MIX, AF; bottom row: PWR, MCU, OUT)
    sch.box(15.24, 15.24, 157.48, 127.00, "1. RF FRONT-END (U1A x11, U1B INV)")
    sch.box(162.56, 15.24, 241.30, 127.00, "2. 3.3V POLARITY MIXER (74HC4053D)")
    sch.box(246.38, 15.24, 403.86, 127.00, "3. 15.6 kHz MFB LOW-PASS & GAIN (U3A/U3B)")

    sch.box(15.24, 134.62, 187.96, 236.22, "4. ANALOG POWER (+5V_F, +5V_HEAD, +3.3VA, VREF) & IC DECOUPLING")
    sch.box(193.04, 134.62, 297.18, 236.22, "5. MCU — SEEED STUDIO XIAO ESP32-S3")
    sch.box(302.26, 134.62, 403.86, 236.22, "6. STATUS LEDS, 1PPS/NMEA & AUDIO OUT (J6)")

    # =====================================================================
    # BLOCK 1: RF FRONT-END (J2 -> C10/R10 -> U1A x11 -> U1B x-1)
    # =====================================================================
    y_rf = 55.88
    J2 = sch.add_sym(SymInst(
        "Connector_Generic:Conn_01x03", "J2", "FROM_HEAD", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
        30.48, y_rf, mirror="y",  # pins face RIGHT: pin1=(+5.08, y-2.54 TOP), pin2=(+5.08, y), pin3=(+5.08, y+2.54 BOT)
        ref_pos=(25.40, y_rf - 6.5, "center"),
        val_pos=(25.40, y_rf + 6.8, "center"),
    ))
    C10 = sch.add_sym(SymInst("Device:C", "C10", "100n", "Capacitor_SMD:C_0805_2012Metric", 48.26, y_rf, rot=90))
    R10 = sch.add_sym(SymInst("Device:R", "R10", "100k", "Resistor_SMD:R_0805_2012Metric", 60.96, 73.66))

    # U1A (MCP6022 unit 1): + at (-7.62, -2.54 -> y-2.54), - at (-7.62, +2.54 -> y+2.54), OUT at (+7.62, 0)
    # Align U1A pin 3 (+) with y_rf = 55.88 -> U1A center y = 58.42
    U1A = sch.add_sym(SymInst(
        "eczas:MCP6022", "U1", "MCP6022", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        78.74, 58.42, unit=1, key="U1A",
        ref_pos=(78.74, 50.80, "center"),
        val_pos=(78.74, 67.31, "center"),
    ))
    # Feedback loop under U1A: R11 (horizontal) from U1A_INM (pin 2) to RF_AMP (pin 1), R12 + C11 down to GND
    R11 = sch.add_sym(SymInst("Device:R", "R11", "10k", "Resistor_SMD:R_0805_2012Metric", 78.74, 78.74, rot=90))
    R12 = sch.add_sym(SymInst("Device:R", "R12", "1k", "Resistor_SMD:R_0805_2012Metric", 68.58, 91.44))
    C11 = sch.add_sym(SymInst("Device:C", "C11", "1u", "Capacitor_SMD:C_0805_2012Metric", 68.58, 106.68))

    TP1 = sch.add_sym(SymInst(
        "Connector:TestPoint", "TP1", "TP_RF", "TestPoint:TestPoint_Pad_D1.5mm",
        96.52, 43.18,
        ref_pos=(99.5, 41.5, "left"),
        val_pos=(99.5, 44.0, "left"),
    ))

    # U1B (MCP6022 unit 2, mirror x so pin 6 (-) is on TOP at y-2.54 and pin 5 (+) on BOTTOM at y+2.54!)
    # Place U1B center at (134.62, 60.96) -> pin 6 (-) at (127.00, 58.42) aligned with U1A.out (58.42)!
    R13 = sch.add_sym(SymInst("Device:R", "R13", "10k", "Resistor_SMD:R_0805_2012Metric", 114.30, 58.42, rot=90))
    U1B = sch.add_sym(SymInst(
        "eczas:MCP6022", "U1", "MCP6022", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        134.62, 60.96, mirror="x", unit=2, key="U1B",
        ref_pos=(134.62, 53.34, "center"),
        val_pos=(134.62, 69.85, "center"),
    ))
    R14 = sch.add_sym(SymInst("Device:R", "R14", "10k", "Resistor_SMD:R_0805_2012Metric", 134.62, 43.18, rot=90))

    # --- Wires Block 1 ---
    # J2.1 (+5V_HEAD, TOP), J2.2 (SIG_IN -> C10), J2.3 (GND, BOTTOM)
    j2_1, j2_2, j2_3 = J2.pin("1"), J2.pin("2"), J2.pin("3")
    sch.poly([j2_1, (38.10, j2_1[1]), (38.10, 40.64)])
    sch.add_power("+5V_HEAD", 38.10, 40.64)
    sch.wire(j2_2, C10.pin("1"))
    sch.label("SIG_IN", 36.83, y_rf, 0, "left")
    sch.poly([j2_3, (38.10, j2_3[1]), (38.10, 71.12)])
    sch.add_power("GND", 38.10, 71.12)

    # C10.2 -> U1A(+) and R10 -> VREF
    sch.wire(C10.pin("2"), U1A.pin("3"))
    sch.wire((R10.pin("1")[0], y_rf), R10.pin("1"))
    sch.wire(R10.pin("2"), (R10.pin("2")[0], 83.82))
    sch.label("VREF", R10.pin("2")[0], 83.82, 0, "left")

    # U1A feedback
    u1a_m = U1A.pin("2")
    u1a_o = U1A.pin("1")
    sch.poly([u1a_m, (68.58, u1a_m[1]), (68.58, 78.74), R11.pin("1")])
    sch.wire((68.58, 78.74), R12.pin("1"))
    sch.wire(R12.pin("2"), C11.pin("1"))
    sch.wire(C11.pin("2"), (68.58, 116.84))
    sch.add_power("GND", 68.58, 116.84)
    sch.poly([R11.pin("2"), (96.52, 78.74), (96.52, u1a_o[1])])

    # U1A.out -> TP1, R13, and RF_AMP label
    sch.wire(u1a_o, R13.pin("1"))
    sch.wire((96.52, u1a_o[1]), TP1.pin("1"))
    sch.label("RF_AMP", 99.06, u1a_o[1], 0, "left")

    # U1B inverter
    u1b_m = U1B.pin("6")
    u1b_p = U1B.pin("5")
    u1b_o = U1B.pin("7")
    sch.wire(R13.pin("2"), u1b_m)
    sch.poly([(124.46, u1b_m[1]), (124.46, 43.18), R14.pin("1")])
    sch.poly([R14.pin("2"), (147.32, 43.18), (147.32, u1b_o[1]), u1b_o])
    sch.wire(u1b_p, (121.92, u1b_p[1]))
    sch.wire((121.92, u1b_p[1]), (121.92, 76.20))
    sch.label("VREF", 114.30, 76.20, 0, "left")
    sch.wire((114.30, 76.20), (121.92, 76.20))
    sch.wire((147.32, u1b_o[1]), (154.94, u1b_o[1]))
    sch.label("RF_INV", 154.94, u1b_o[1], 0, "right")

    # =====================================================================
    # BLOCK 2: MIXER (74HC4053D — Nexperia SO-16, 2.0-9.0V, LCSC C547012)
    # =====================================================================
    # Mirror Y so A0(12)/A1(13) face LEFT (toward RF!) and A(14)/S1(11) face RIGHT (toward MFB)!
    U2 = sch.add_sym(SymInst(
        "Analog_Switch:CD4053B", "U2", "74HC4053D", "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm",
        198.12, 66.04, mirror="y", key="U2",
        ref_pos=(208.28, 93.5, "center"),
        val_pos=(208.28, 96.5, "center"),
    ))
    C29 = sch.add_sym(SymInst("Device:C", "C29", "100n", "Capacitor_SMD:C_0805_2012Metric", 177.80, 99.06))
    R15 = sch.add_sym(SymInst("Device:R", "R15", "100R", "Resistor_SMD:R_0805_2012Metric", 226.06, 40.64, rot=90))
    TP2 = sch.add_sym(SymInst(
        "Connector:TestPoint", "TP2", "TP_LO", "TestPoint:TestPoint_Pad_D1.5mm",
        215.90, 33.02,
        ref_pos=(218.5, 31.5, "left"),
        val_pos=(218.5, 34.0, "left"),
    ))

    # Connect RF_AMP -> U2.12 (A0) and RF_INV -> U2.13 (A1) with real labels/wires
    u2_12, u2_13 = U2.pin("12"), U2.pin("13")
    sch.wire((170.18, u2_12[1]), u2_12)
    sch.label("RF_AMP", 170.18, u2_12[1], 0, "left")
    sch.wire((170.18, u2_13[1]), u2_13)
    sch.label("RF_INV", 170.18, u2_13[1], 0, "left")

    # Unused switches B/C (pins 1, 2, 3, 5 on left; pins 4, 15 on right) tied to VREF -> 0 ERC warnings & clean analog bias!
    for pnum in ("2", "1", "5", "3"):
        p = U2.pin(pnum)
        sch.wire((177.80, p[1]), p)
    sch.wire((177.80, U2.pin("2")[1]), (177.80, U2.pin("3")[1]))
    sch.wire((170.18, U2.pin("3")[1]), (177.80, U2.pin("3")[1]))
    sch.label("VREF", 170.18, U2.pin("3")[1], 0, "left")

    for pnum in ("15", "4"):
        p = U2.pin(pnum)
        sch.wire(p, (218.44, p[1]))
    sch.wire((218.44, U2.pin("15")[1]), (218.44, U2.pin("4")[1]))
    sch.wire((218.44, U2.pin("4")[1]), (226.06, U2.pin("4")[1]))
    sch.label("VREF", 226.06, U2.pin("4")[1], 0, "right")

    # Unused control inputs S2(10), S3(9), INH(6) -> GND
    for pnum in ("10", "9"):
        p = U2.pin(pnum)
        sch.wire(p, (223.52, p[1]))
    sch.poly([(223.52, U2.pin("10")[1]), (223.52, 83.82), (223.52, 91.44)])
    sch.wire(U2.pin("6"), (223.52, U2.pin("6")[1]))
    sch.add_power("GND", 223.52, 91.44)

    # Supply VDD(16) -> +3.3VA, VEE(7) & VSS(8) -> GND
    u2_16 = U2.pin("16")
    sch.wire(u2_16, (u2_16[0], 38.10))
    sch.add_power("+3.3VA", u2_16[0], 38.10)
    u2_7, u2_8 = U2.pin("7"), U2.pin("8")
    sch.wire(u2_7, (u2_7[0], 88.90))
    sch.wire(u2_8, (u2_8[0], 88.90))
    sch.wire((u2_7[0], 88.90), (u2_8[0], 88.90))
    sch.wire((u2_8[0], 88.90), (u2_8[0], 106.68))
    sch.add_power("GND", u2_8[0], 106.68)

    # C29 decoupling next to U2
    sch.wire(C29.pin("1"), (C29.pin("1")[0], 88.90))
    sch.add_power("+3.3VA", C29.pin("1")[0], 88.90)
    sch.wire(C29.pin("2"), (C29.pin("2")[0], 109.22))
    sch.add_power("GND", C29.pin("2")[0], 109.22)

    # LO_ESP -> R15 -> LO -> TP2 & U2.11 (S1)
    u2_11 = U2.pin("11")
    sch.poly([u2_11, (215.90, u2_11[1]), (215.90, 40.64), R15.pin("1")])
    sch.wire((215.90, 40.64), TP2.pin("1"))
    sch.label("LO", 217.17, 40.64, 0, "left")
    sch.wire(R15.pin("2"), (238.76, 40.64))
    sch.label("LO_ESP", 238.76, 40.64, 0, "right")

    # U2.14 (A = MIX_OUT) straight right into Block 3 MFB!
    u2_14 = U2.pin("14")

    # =====================================================================
    # BLOCK 3: 15.6 kHz MFB LOW-PASS (U3A) & WIDEBAND GAIN (U3B + RV1) -> ADC
    # =====================================================================
    # U3A mirrored X so pin 2 (-) is on TOP (y = 60.96) and pin 3 (+) on BOTTOM (y = 66.04).
    # Rev 2.2 2nd-order MFB LPF (100% JLCPCB Basic parts!):
    #   R17=1k (MIX_OUT->N1), C14=10n (N1->VREF), R19=2k2 (N1->U3A-),
    #   R18=10k (N1->LP_OUT), C13=470p (U3A-->LP_OUT)
    #   -> f0 = 15.65 kHz, Q = 0.664, Av = -9.3x (passes both 989 Hz narrowband
    #      and 9.95 +/- 4.5 kHz Polskie Radio Jedynka AM flatly, rejects >20 kHz Nyquist!).
    y_mfb = u2_14[1]  # 60.96
    R17 = sch.add_sym(SymInst("Device:R", "R17", "1k", "Resistor_SMD:R_0805_2012Metric", 261.62, y_mfb, rot=90))
    C14 = sch.add_sym(SymInst("Device:C", "C14", "10n", "Capacitor_SMD:C_0805_2012Metric", 271.78, 78.74))
    R19 = sch.add_sym(SymInst("Device:R", "R19", "2k2", "Resistor_SMD:R_0805_2012Metric", 281.94, y_mfb, rot=90))
    U3A = sch.add_sym(SymInst(
        "eczas:MCP6022", "U3", "MCP6022", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        302.26, 63.50, mirror="x", unit=1, key="U3A",
        ref_pos=(302.26, 55.88, "center"),
        val_pos=(302.26, 72.39, "center"),
    ))
    R18 = sch.add_sym(SymInst("Device:R", "R18", "10k", "Resistor_SMD:R_0805_2012Metric", 302.26, 43.18, rot=90))
    C13 = sch.add_sym(SymInst("Device:C", "C13", "470p", "Capacitor_SMD:C_0805_2012Metric", 302.26, 30.48, rot=90))

    # U3B (non-inverting: + pin 5 on TOP aligned with U3A.out y=63.50 -> U3B center y=66.04)
    U3B = sch.add_sym(SymInst(
        "eczas:MCP6022", "U3", "MCP6022", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        345.44, 66.04, unit=2, key="U3B",
        ref_pos=(345.44, 58.42, "center"),
        val_pos=(345.44, 74.93, "center"),
    ))
    # U3B feedback below U3B: R23 (from U3B_INM to VREF), R24 + RV1 (SMD Bourns TC33X) || C15 (47p C0G wideband)
    R23 = sch.add_sym(SymInst("Device:R", "R23", "4k7", "Resistor_SMD:R_0805_2012Metric", 332.74, 96.52))
    R24 = sch.add_sym(SymInst("Device:R", "R24", "2k2", "Resistor_SMD:R_0805_2012Metric", 342.90, 86.36, rot=90))
    RV1 = sch.add_sym(SymInst(
        "Device:R_Potentiometer_Trim", "RV1", "100k", "Potentiometer_SMD:Potentiometer_Bourns_TC33X_Vertical",
        360.68, 86.36, rot=90,
        ref_pos=(360.68, 90.0, "center"),
        val_pos=(360.68, 92.2, "center"),
    ))
    C15 = sch.add_sym(SymInst("Device:C", "C15", "47p C0G", "Capacitor_SMD:C_0805_2012Metric", 353.06, 104.14, rot=90))

    # Output RC filter to ADC: TP3, R25 (1k), C16 (10n)
    TP3 = sch.add_sym(SymInst(
        "Connector:TestPoint", "TP3", "TP_AF", "TestPoint:TestPoint_Pad_D1.5mm",
        373.38, 50.80,
        ref_pos=(376.0, 49.5, "left"),
        val_pos=(376.0, 52.0, "left"),
    ))
    R25 = sch.add_sym(SymInst("Device:R", "R25", "1k", "Resistor_SMD:R_0805_2012Metric", 383.54, 66.04, rot=90))
    C16 = sch.add_sym(SymInst("Device:C", "C16", "10n", "Capacitor_SMD:C_0805_2012Metric", 393.70, 81.28))

    # --- Wires Block 3 ---
    sch.wire(u2_14, R17.pin("1"))
    sch.label("MIX_OUT", 228.60, y_mfb, 0, "left")

    # LP_N1 junction (R17.2 -> R19.1, C14 -> VREF, R18 -> LP_OUT)
    sch.wire(R17.pin("2"), R19.pin("1"))
    sch.wire((271.78, y_mfb), C14.pin("1"))
    sch.wire(C14.pin("2"), (271.78, 88.90))
    sch.label("VREF", 271.78, 88.90, 0, "left")

    # R19 -> U3A(-), C13 feedback (U3A- -> LP_OUT), R18 feedback (LP_N1 -> LP_OUT)
    u3a_m, u3a_p, u3a_o = U3A.pin("2"), U3A.pin("3"), U3A.pin("1")
    sch.wire(R19.pin("2"), u3a_m)
    sch.poly([(271.78, y_mfb), (271.78, 43.18), R18.pin("1")])
    sch.poly([R18.pin("2"), (317.50, 43.18), (317.50, u3a_o[1]), u3a_o])
    sch.poly([(289.56, y_mfb), (289.56, 30.48), C13.pin("1")])
    sch.poly([C13.pin("2"), (317.50, 30.48), (317.50, 43.18)])
    sch.poly([u3a_p, (289.56, u3a_p[1]), (289.56, 78.74)])
    sch.label("VREF", 281.94, 78.74, 0, "left")
    sch.wire((281.94, 78.74), (289.56, 78.74))

    # LP_OUT -> U3B(+)
    u3b_p, u3b_m, u3b_o = U3B.pin("5"), U3B.pin("6"), U3B.pin("7")
    sch.wire(u3a_o, u3b_p)
    sch.label("LP_OUT", 320.04, u3a_o[1], 0, "left")

    # U3B feedback (R23 to VREF; R24 -> RV1 rheostat (pin 2 tied to pin 3) || C15 -> AF_OUT)
    # Route C15.1 via x=337.82 (clear of R23 at x=332.74!) so R23 is NOT shorted across VREF.
    sch.poly([u3b_m, (332.74, u3b_m[1]), (332.74, 86.36), R24.pin("1")])
    sch.wire((332.74, 86.36), R23.pin("1"))
    sch.wire(R23.pin("2"), (332.74, 109.22))
    sch.label("VREF", 332.74, 109.22, 0, "left")
    sch.wire(R24.pin("2"), RV1.pin("1"))
    # Tie RV1 wiper (pin 2, top) to RV1 end (pin 3, right) -> AF_OUT
    sch.poly([RV1.pin("2"), (368.30, RV1.pin("2")[1]), (368.30, 86.36), RV1.pin("3")])
    sch.poly([(368.30, 86.36), (373.38, 86.36), (373.38, u3b_o[1])])
    # C15 in parallel from U3B_INM (tap at x=337.82, y=86.36) to AF_OUT
    sch.poly([(337.82, 86.36), (337.82, 104.14), C15.pin("1")])
    sch.poly([C15.pin("2"), (373.38, 104.14), (373.38, 86.36)])

    # AF_OUT -> TP3 -> R25 -> C16 & ADC_IN
    sch.wire(u3b_o, R25.pin("1"))
    sch.wire((373.38, u3b_o[1]), TP3.pin("1"))
    sch.label("AF_OUT", 360.68, u3b_o[1], 0, "left")
    sch.wire(R25.pin("2"), (401.32, u3b_o[1]))
    sch.wire((393.70, u3b_o[1]), C16.pin("1"))
    sch.wire(C16.pin("2"), (393.70, 93.98))
    sch.add_power("GND", 393.70, 93.98)
    sch.label("ADC_IN", 401.32, u3b_o[1], 0, "right")

    # =====================================================================
    # BLOCK 4: POWER (+5V -> FB1 -> +5V_F -> U4 XC6206P332MR -> +3.3VA -> VREF)
    # =====================================================================
    y_5v = 152.40
    FB1 = sch.add_sym(SymInst("Device:FerriteBead", "FB1", "600R@100MHz", "Inductor_SMD:L_0805_2012Metric", 35.56, y_5v, rot=90))
    C20 = sch.add_sym(SymInst("Device:C_Polarized", "C20", "100u/16V", "Capacitor_SMD:CP_Elec_6.3x5.4", 53.34, 167.64))
    C21 = sch.add_sym(SymInst("Device:C", "C21", "100n", "Capacitor_SMD:C_0805_2012Metric", 68.58, 167.64))
    C23 = sch.add_sym(SymInst("Device:C", "C23", "1u", "Capacitor_SMD:C_0805_2012Metric", 81.28, 167.64))

    # Head +5V_HEAD branch (R20 + C22)
    R20 = sch.add_sym(SymInst("Device:R", "R20", "47R", "Resistor_SMD:R_0805_2012Metric", 96.52, y_5v, rot=90))
    C22 = sch.add_sym(SymInst("Device:C_Polarized", "C22", "100u/16V", "Capacitor_SMD:CP_Elec_6.3x5.4", 111.76, 167.64))

    # U4 XC6206P332MR (JLCPCB Basic C5446; VI left -7.62, VO right +7.62, GND bottom y+7.62; drop-in MCP1700-3302E/TT)
    y_3v3 = 195.58
    U4 = sch.add_sym(SymInst(
        "Regulator_Linear:XC6206PxxxMR",
        "U4", "XC6206P332MR", "Package_TO_SOT_SMD:SOT-23",
        50.80, y_3v3,
        ref_pos=(50.80, y_3v3 - 6.8, "center"),
        val_pos=(50.80, y_3v3 - 4.8, "center"),
    ))
    C24 = sch.add_sym(SymInst("Device:C", "C24", "1u", "Capacitor_SMD:C_0805_2012Metric", 71.12, 210.82))
    C25 = sch.add_sym(SymInst("Device:C", "C25", "10u", "Capacitor_SMD:C_0805_2012Metric", 83.82, 210.82))

    # VREF divider (R21, R22, C26, C27)
    R21 = sch.add_sym(SymInst("Device:R", "R21", "10k", "Resistor_SMD:R_0805_2012Metric", 104.14, 203.20))
    R22 = sch.add_sym(SymInst("Device:R", "R22", "10k", "Resistor_SMD:R_0805_2012Metric", 104.14, 218.44))
    C26 = sch.add_sym(SymInst("Device:C", "C26", "10u", "Capacitor_SMD:C_0805_2012Metric", 119.38, 218.44))
    C27 = sch.add_sym(SymInst("Device:C", "C27", "100n", "Capacitor_SMD:C_0805_2012Metric", 132.08, 218.44))

    # Op-amp power units U1C, U3C + decoupling C28, C30 + TP4 (GND)
    U1C = sch.add_sym(SymInst(
        "eczas:MCP6022", "U1", "MCP6022", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        152.40, 165.10, unit=3, key="U1C",
        ref_pos=(154.0, 163.5, "left"),
        val_pos=(154.0, 166.5, "left"),
    ))
    C28 = sch.add_sym(SymInst("Device:C", "C28", "100n", "Capacitor_SMD:C_0805_2012Metric", 172.72, 165.10))

    U3C = sch.add_sym(SymInst(
        "eczas:MCP6022", "U3", "MCP6022", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        152.40, 208.28, unit=3, key="U3C",
        ref_pos=(154.0, 206.7, "left"),
        val_pos=(154.0, 209.7, "left"),
    ))
    C30 = sch.add_sym(SymInst("Device:C", "C30", "100n", "Capacitor_SMD:C_0805_2012Metric", 172.72, 208.28))

    TP4 = sch.add_sym(SymInst(
        "Connector:TestPoint", "TP4", "TP_GND", "TestPoint:TestPoint_Pad_D1.5mm",
        25.40, 218.44,
        ref_pos=(28.0, 217.0, "left"),
        val_pos=(28.0, 219.5, "left"),
    ))

    # --- Wires Block 4 ---
    sch.wire((22.86, y_5v), FB1.pin("1"))
    sch.add_power("+5V", 22.86, 144.78)
    sch.wire((22.86, 144.78), (22.86, y_5v))

    sch.wire(FB1.pin("2"), R20.pin("1"))
    sch.label("+5V_F", 43.18, y_5v, 0, "left")
    sch.add_pwr_flag(43.18, 147.32)
    sch.wire((43.18, 147.32), (43.18, y_5v))
    for cap in (C20, C21, C23):
        sch.wire(cap.pin("1"), (cap.pin("1")[0], y_5v))
        sch.wire(cap.pin("2"), (cap.pin("2")[0], 177.80))
        sch.add_power("GND", cap.pin("2")[0], 177.80)

    # +5V_HEAD rail (fed via passive R20 -> PWR_FLAG drives ERC power check)
    sch.wire(R20.pin("2"), (121.92, y_5v))
    sch.wire((C22.pin("1")[0], y_5v), C22.pin("1"))
    sch.wire(C22.pin("2"), (C22.pin("2")[0], 177.80))
    sch.add_power("GND", C22.pin("2")[0], 177.80)
    sch.add_power("+5V_HEAD", 121.92, 144.78)
    sch.wire((121.92, 144.78), (121.92, y_5v))
    sch.wire((114.30, 147.32), (114.30, y_5v))
    sch.add_pwr_flag(114.30, 147.32)

    # +5V_F -> U4.VI -> +3.3VA -> C24/C25 & R21
    sch.poly([(35.56, 195.58), U4.pin("3")])
    sch.label("+5V_F", 25.40, 195.58, 0, "left")
    sch.wire((25.40, 195.58), (35.56, 195.58))
    sch.wire(U4.pin("1"), (U4.pin("1")[0], 226.06))
    sch.add_power("GND", U4.pin("1")[0], 226.06)

    sch.wire(U4.pin("2"), (104.14, y_3v3))
    sch.add_power("+3.3VA", 63.50, 187.96)
    sch.wire((63.50, 187.96), (63.50, y_3v3))
    for cap in (C24, C25):
        sch.wire(cap.pin("1"), (cap.pin("1")[0], y_3v3))
        sch.wire(cap.pin("2"), (cap.pin("2")[0], 226.06))
        sch.add_power("GND", cap.pin("2")[0], 226.06)

    # VREF divider
    sch.wire((104.14, y_3v3), R21.pin("1"))
    sch.wire(R21.pin("2"), R22.pin("1"))
    y_vref = 210.82
    sch.wire((104.14, y_vref), (139.70, y_vref))
    sch.label("VREF", 139.70, y_vref, 0, "right")
    sch.wire(R22.pin("2"), (104.14, 226.06))
    sch.add_power("GND", 104.14, 226.06)
    for cap in (C26, C27):
        sch.wire((cap.pin("1")[0], y_vref), cap.pin("1"))
        sch.wire(cap.pin("2"), (cap.pin("2")[0], 226.06))
        sch.add_power("GND", cap.pin("2")[0], 226.06)

    # U1C, C28, U3C, C30 power decoupling
    for ic, cap, yt, yb in ((U1C, C28, 152.40, 177.80), (U3C, C30, 195.58, 223.52)):
        p8, p4 = ic.pin("8"), ic.pin("4")
        sch.wire(p8, (p8[0], yt))
        sch.wire((p8[0], yt), (cap.pin("1")[0], yt))
        sch.wire((cap.pin("1")[0], yt), cap.pin("1"))
        sch.add_power("+3.3VA", (p8[0] + cap.pin("1")[0]) / 2, yt - 5.08)
        sch.wire(((p8[0] + cap.pin("1")[0]) / 2, yt - 5.08), ((p8[0] + cap.pin("1")[0]) / 2, yt))
        sch.wire(p4, (p4[0], yb))
        sch.wire((p4[0], yb), (cap.pin("2")[0], yb))
        sch.wire((cap.pin("2")[0], yb), cap.pin("2"))
        sch.add_power("GND", p4[0], yb)

    # TP4 GND
    sch.wire(TP4.pin("1"), (25.40, 226.06))
    sch.add_power("GND", 25.40, 226.06)

    # =====================================================================
    # BLOCK 5: MCU — SEEED STUDIO XIAO ESP32-S3 (U5)
    # =====================================================================
    U5 = sch.add_sym(SymInst(
        "eczas:XIAO_ESP32S3", "U5", "XIAO_ESP32S3", "eczas:Seeed_XIAO_ESP32S3",
        243.84, 180.34, key="U5",
        ref_pos=(243.84, 166.37, "center"),
        val_pos=(243.84, 194.31, "center"),
    ))
    # Left pins 1..7: D0=ADC_IN, D1=LED_FRM, D2=AUDIO_PWM, D3=LED_DCD, D4=LED_FIX, D5=LED_PPS, D6=NMEA_TX
    left_map = {
        "1": "ADC_IN",
        "2": "LED_FRM",
        "3": "AUDIO_PWM",  # D2/GPIO3 -> R34/C31/C32 -> J6 AUDIO_OUT (AC-coupled, strapping-safe)
        "4": "LED_DCD",
        "5": "LED_FIX",
        "6": "LED_PPS",
        "7": "NMEA_TX",
    }
    for pnum, net in left_map.items():
        pt = U5.pin(pnum)
        if net is None:
            sch.nc(pt)
        else:
            sch.wire((pt[0] - 15.24, pt[1]), pt)
            sch.label(net, pt[0] - 15.24, pt[1], 0, "left")

    # Right pins 14..8: 14=5V, 13=GND, 12=3V3(NC), 11=LO_ESP, 10=NC, 9=PPS_ESP, 8=NMEA_RX
    p14 = U5.pin("14")
    sch.poly([p14, (p14[0] + 10.16, p14[1]), (p14[0] + 10.16, p14[1] - 10.16)])
    sch.add_power("+5V", p14[0] + 10.16, p14[1] - 10.16)

    p13 = U5.pin("13")
    sch.poly([p13, (p13[0] + 17.78, p13[1]), (p13[0] + 17.78, p13[1] + 27.94)])
    sch.add_power("GND", p13[0] + 17.78, p13[1] + 27.94)
    sch.wire((p13[0] + 17.78, p13[1] + 20.32), (p13[0] + 22.86, p13[1] + 20.32))
    sch.add_pwr_flag(p13[0] + 22.86, p13[1] + 20.32)

    sch.nc(U5.pin("12"))  # 3V3_OUT intentionally NC (isolated from +3.3VA)
    sch.nc(U5.pin("10"))  # D9/GPIO8 spare NC

    for pnum, net in (("11", "LO_ESP"), ("9", "PPS_ESP"), ("8", "NMEA_RX")):
        pt = U5.pin(pnum)
        sch.wire(pt, (pt[0] + 15.24, pt[1]))
        sch.label(net, pt[0] + 15.24, pt[1], 0, "right")

    sch.text(
        "USB-C on XIAO = 5V power + native USB-Serial/JTAG\n"
        "console (STS/FRM/EVT/CFG/AUD). Wi-Fi & BLE off.\n"
        "D2 (GPIO3) = 312.5 kHz PWM audio -> J6. 3V3 NC.",
        198.12, 213.36, size=1.35,
    )

    # =====================================================================
    # BLOCK 6: STATUS LEDS (100% JLCPCB Basic 0805) + 1PPS/NMEA CONNECTOR J5 + MOUNTING HOLES
    # =====================================================================
    led_specs = [
        ("R30", "470R", "LED_FRM", "D1", "red (FRM)",    152.40),
        ("R31", "100R", "LED_DCD", "D2", "white (DCD)",  167.64),
        ("R32", "470R", "LED_FIX", "D3", "green (FIX)",  182.88),
        ("R33", "470R", "LED_PPS", "D4", "yellow (PPS)", 198.12),
    ]
    for r_ref, r_val, net, d_ref, d_val, y in led_specs:
        r = sch.add_sym(SymInst("Device:R", r_ref, r_val, "Resistor_SMD:R_0805_2012Metric", 327.66, y, rot=90))
        # LED rot=180: A (pin 2) on LEFT (x-3.81), K (pin 1) on RIGHT (x+3.81)
        d = sch.add_sym(SymInst(
            "Device:LED", d_ref, d_val, "LED_SMD:LED_0805_2012Metric",
            347.98, y, rot=180,
            ref_pos=(347.98, y - 2.6, "center"),
            val_pos=(347.98, y + 3.0, "center"),
        ))
        sch.wire((309.88, y), r.pin("1"))
        sch.label(net, 309.88, y, 0, "left")
        sch.wire(r.pin("2"), d.pin("2"))
        sch.wire(d.pin("1"), (358.14, y))

    # Common GND rail for all 4 LEDs
    sch.wire((358.14, 152.40), (358.14, 200.66))
    sch.add_power("GND", 358.14, 200.66)

    # 1PPS series resistor R26 + output header J5 (1=GND, 2=NMEA_TX, 3=PPS_OUT, 4=NMEA_RX)
    J5 = sch.add_sym(SymInst(
        "Connector_Generic:Conn_01x04", "J5", "PPS_NMEA", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
        393.70, 175.26,
        ref_pos=(393.70, 165.10, "center"),
        val_pos=(393.70, 186.69, "center"),
    ))
    j5_1, j5_2, j5_3, j5_4 = J5.pin("1"), J5.pin("2"), J5.pin("3"), J5.pin("4")
    sch.poly([j5_1, (383.54, j5_1[1]), (383.54, 157.48)])
    sch.add_power("GND", 383.54, 157.48)

    # Fan out NMEA_TX slightly UP and NMEA_RX slightly DOWN so R26 & labels have clean air
    sch.poly([(363.22, j5_2[1] - 5.08), (381.00, j5_2[1] - 5.08), (381.00, j5_2[1]), j5_2])
    sch.label("NMEA_TX", 363.22, j5_2[1] - 5.08, 0, "left")

    R26 = sch.add_sym(SymInst("Device:R", "R26", "100R", "Resistor_SMD:R_0805_2012Metric", 378.46, j5_3[1], rot=90))
    sch.wire((363.22, j5_3[1]), R26.pin("1"))
    sch.label("PPS_ESP", 363.22, j5_3[1], 0, "left")
    sch.wire(R26.pin("2"), j5_3)

    sch.poly([(363.22, j5_4[1] + 5.08), (383.54, j5_4[1] + 5.08), (383.54, j5_4[1]), j5_4])
    sch.label("NMEA_RX", 363.22, j5_4[1] + 5.08, 0, "left")

    # Rev 2.2 Hardware AM Audio Output: AUDIO_PWM (D2/GPIO3) -> R34 (1k) -> C31 (10n->GND) -> C32 (10u AC) -> J6 (AUDIO_OUT)
    y_aud = 210.82
    R34 = sch.add_sym(SymInst("Device:R", "R34", "1k", "Resistor_SMD:R_0805_2012Metric", 363.22, y_aud, rot=90))
    C31 = sch.add_sym(SymInst("Device:C", "C31", "10n", "Capacitor_SMD:C_0805_2012Metric", 373.38, 220.98))
    C32 = sch.add_sym(SymInst("Device:C", "C32", "10u", "Capacitor_SMD:C_0805_2012Metric", 386.08, y_aud, rot=90))
    J6 = sch.add_sym(SymInst(
        "Connector_Generic:Conn_01x02", "J6", "AUDIO_OUT", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
        398.78, y_aud,
        ref_pos=(398.78, y_aud - 5.0, "center"),
        val_pos=(398.78, y_aud + 7.2, "center"),
    ))
    sch.wire((347.98, y_aud), R34.pin("1"))
    sch.label("AUDIO_PWM", 347.98, y_aud, 0, "left")
    sch.wire(R34.pin("2"), C32.pin("1"))
    sch.wire((373.38, y_aud), C31.pin("1"))
    sch.label("AUDIO_FILT", 373.38, y_aud, 0, "center")
    sch.wire(C31.pin("2"), (373.38, 231.14))
    sch.add_power("GND", 373.38, 231.14)
    sch.wire(C32.pin("2"), J6.pin("1"))
    j6_2 = J6.pin("2")
    sch.poly([j6_2, (391.16, j6_2[1]), (391.16, 231.14)])
    sch.add_power("GND", 391.16, 231.14)

    # Mounting holes H1..H4
    for idx, hx in enumerate((307.34, 320.04, 332.74, 345.44), start=1):
        sch.add_sym(SymInst(
            "Mechanical:MountingHole", f"H{idx}", "M3", "MountingHole:MountingHole_3.2mm_M3",
            hx, 226.06, in_bom=False,
            ref_pos=(hx + 2.8, 224.8, "left"),
            val_pos=(hx + 2.8, 227.3, "left"),
        ))

    # Clean, concise engineering summary at bottom of A3 (y = 243..282)
    sch.text(
        "MAIN BOARD ENGINEERING NOTES (Rev 2.2 — Seeed Studio XIAO ESP32-S3, Simultaneous Radio AM + Atomic Clock, JLCPCB PCBA Ready):\n"
        "• RF stage: U1A (MCP6022, C57639) gain = 1 + 10k/1k = 11x (fit R11 = 0R for gain 1x if field > 100 dBuV/m). U1B gain = -1x. Both biased at VREF = 1.65 V.\n"
        "• Mixer: U2 = 74HC4053D (Nexperia SO-16, C547012). LO = 225,988.70 Hz (TIME mode, IF=989 Hz) or 215,053.76 Hz (RADIO+TIME mode, IF=9.95 kHz, 0 frac jitter).\n"
        "• AF stage: U3A broadband MFB LPF f0 = 15.65 kHz, Q = 0.66, Av = -9.3x (100% JLCPCB Basic: R17=1k, R19=2k2, R18=10k, C14=10n, C13=470p). U3B gain = 1.47x..22.7x (C15=47p C0G).\n"
        "• Hardware audio: U5 D2/GPIO3 (312.5 kHz 8-bit LEDC PWM) -> R34 (1k) + C31 (10n, fc=15.9 kHz) -> C32 (10u AC) -> J6 AUDIO_OUT (line/amp/headphone amp, pin 1=AUD, 2=GND).\n"
        "• Power & GND: Feed USB-C on XIAO only. U4 = XC6206P332MR (Basic C5446; drop-in MCP1700-3302E/TT). Home assembly = J2, J5, J6, U5 (XIAO) only.",
        17.78, 243.84, size=1.45,
    )

    return sch


def main() -> None:
    write_eczas_sym_lib()
    head_dir = HERE / "head"
    main_dir = HERE / "main"
    head_dir.mkdir(parents=True, exist_ok=True)
    main_dir.mkdir(parents=True, exist_ok=True)

    head_sch = build_head()
    (head_dir / "eczas_head.kicad_sch").write_text(head_sch.render(), encoding="utf-8", newline="\n")
    write_kicad_pro(head_dir / "eczas_head.kicad_pro", "eczas_head")

    main_sch = build_main()
    (main_dir / "eczas_main.kicad_sch").write_text(main_sch.render(), encoding="utf-8", newline="\n")
    write_kicad_pro(main_dir / "eczas_main.kicad_pro", "eczas_main")

    print("Generated:")
    print(f"  {head_dir / 'eczas_head.kicad_sch'}")
    print(f"  {main_dir / 'eczas_main.kicad_sch'}")


if __name__ == "__main__":
    main()
