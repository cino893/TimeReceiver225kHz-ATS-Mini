#!/usr/bin/env python3
"""Generate ATS-Mini V4 e-CzasPL 225 kHz hardware modification artifacts:
  - ats_mini_eczas_mod.kicad_sch  (KiCad 10 schematic, 0/0 ERC)
  - ats_mini_eczas_mod.kicad_pro  (KiCad 10 project)
  - ats_mini_eczas_mod.pdf / .svg (exported via kicad-cli)
  - ats_mini_v4_wiring_render.svg (2400x1500 annotated top-down PCB wiring guide)
  - ats_mini_v4_wiring_render.png (2400x1500 crisp HD raster render)

Verified pinouts (zero guesswork):
  - ESP32-S3-WROOM-1 (40 castellated pins + EPAD, top view, PCB antenna at top):
      Pin 1..14  (left, top->bot)  : GND, 3V3, EN, IO4, IO5, IO6, IO7, IO15, IO16, IO17, IO18, IO8, IO19(D-), IO20(D+)
      Pin 15..26 (bot, left->right): IO3, IO46, IO9, IO10, *IO11 (Pin 19 = ADC2_CH0)*, IO12, IO13, IO14, IO21, IO47, IO48, IO45
      Pin 27..40 (right, bot->top) : IO0, IO35, IO36, IO37, IO38, IO39, IO40, IO41, IO42, RXD0(44), TXD0(43), IO2, IO1, GND
  - SI4732-A10 (SOIC-16, top view, Pin 1 dot top-left):
      Pin 1 = LOUT/DFS (analog left audio out, ~1.2-1.6 V DC bias before coupling cap!)
      Pin 13 = RCLK (32.768 kHz clock -- DO NOT SOLDER HERE!)
      Pin 14 = VDD (3.3 V), Pin 15 = GND, Pin 16 = ROUT/DOUT
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import uuid
from dataclasses import dataclass
from pathlib import Path

HERE = Path(__file__).resolve().parent
HW_DIR = HERE.parent
DATE = "2026-12-01"
REV = "1.0"
NS = uuid.UUID("7f31b8e0-5c2a-4c11-9c01-22500000a750")


def uid(key: str) -> str:
    return str(uuid.uuid5(NS, key))


def find_kicad_sym_dir() -> Path:
    candidates = [
        Path(os.environ.get("KICAD_SYMBOL_DIR", "")),
        Path(r"C:\Users\debie\AppData\Local\Programs\KiCad\10.0\share\kicad\symbols"),
        Path(r"C:\Program Files\KiCad\10.0\share\kicad\symbols"),
        Path("/usr/share/kicad/symbols"),
    ]
    for p in candidates:
        if p and p.is_dir() and (p / "Device.kicad_sym").is_file():
            return p
    raise FileNotFoundError("KiCad symbols directory not found; set KICAD_SYMBOL_DIR")


def find_kicad_cli() -> Path | None:
    candidates = [
        Path(os.environ.get("KICAD_CLI", "")),
        Path(r"C:\Users\debie\AppData\Local\Programs\KiCad\10.0\bin\kicad-cli.exe"),
        Path(r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe"),
    ]
    for p in candidates:
        if p and p.is_file():
            return p
    found = shutil.which("kicad-cli")
    return Path(found) if found else None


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
    return "\n".join("\t\t" + ln if ln.strip() else "" for ln in blk.splitlines())


def build_esp32_mod_symbol() -> str:
    """Focused ESP32-S3-WROOM-1 symbol highlighting exact physical pins used by the mod."""
    pins = [
        ("2", "+3V3", "power_in", -17.78, 5.08, 0),
        ("19", "IO11/ADC2_CH0", "input", -17.78, 0.0, 0),
        ("1", "GND", "power_in", -17.78, -5.08, 0),
        ("18", "IO10 (AMP_EN)", "no_connect", 17.78, 5.08, 180),
        ("20", "IO12 (FREE)", "no_connect", 17.78, 0.0, 180),
        ("4", "IO4 (VBAT_MON)", "no_connect", 17.78, -5.08, 180),
    ]
    pin_lines = []
    for num, pname, ptype, x, y, ang in pins:
        pin_lines.append(
            f'\t\t\t\t(pin {ptype} line (at {x:.2f} {y:.2f} {ang}) (length 2.54)\n'
            f'\t\t\t\t\t(name "{pname}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t\t(number "{num}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t)'
        )
    pins_s = "\n".join(pin_lines)
    return f'''\t\t(symbol "ats_mini:ESP32_S3_WROOM1_MOD"
\t\t\t(pin_names (offset 1.016))
\t\t\t(exclude_from_sim no)
\t\t\t(in_bom yes)
\t\t\t(on_board yes)
\t\t\t(property "Reference" "U" (at 0 9.5 0) (effects (font (size 1.27 1.27))))
\t\t\t(property "Value" "ESP32-S3-WROOM-1" (at 0 -9.5 0) (effects (font (size 1.27 1.27))))
\t\t\t(property "Footprint" "RF_Module:ESP32-S3-WROOM-1" (at 0 -12.0 0) (effects (font (size 1.27 1.27)) (hide yes)))
\t\t\t(property "Datasheet" "https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))
\t\t\t(symbol "ESP32_S3_WROOM1_MOD_0_1"
\t\t\t\t(rectangle (start -15.24 7.62) (end 15.24 -7.62) (stroke (width 0.254) (type default)) (fill (type background)))
\t\t\t)
\t\t\t(symbol "ESP32_S3_WROOM1_MOD_1_1"
{pins_s}
\t\t\t)
\t\t)'''


def build_si4732_mod_symbol() -> str:
    """Focused SI4732-A10 (SOIC-16) symbol showing verified Pin 1=LOUT/DFS, Pin 14=VDD, Pin 15=GND, Pin 16=ROUT."""
    pins = [
        ("14", "VDD", "power_in", -15.24, 5.08, 0),
        ("8", "AMI (RF_IN)", "input", -15.24, 0.0, 0),
        ("15", "GND", "power_in", -15.24, -5.08, 0),
        ("1", "LOUT/DFS", "output", 15.24, 5.08, 180),
        ("16", "ROUT/DOUT", "output", 15.24, 0.0, 180),
        ("13", "RCLK (32kHz)", "no_connect", 15.24, -5.08, 180),
    ]
    pin_lines = []
    for num, pname, ptype, x, y, ang in pins:
        pin_lines.append(
            f'\t\t\t\t(pin {ptype} line (at {x:.2f} {y:.2f} {ang}) (length 2.54)\n'
            f'\t\t\t\t\t(name "{pname}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t\t(number "{num}" (effects (font (size 1.15 1.15))))\n'
            f'\t\t\t\t)'
        )
    pins_s = "\n".join(pin_lines)
    return f'''\t\t(symbol "ats_mini:SI4732_A10_SOIC16"
\t\t\t(pin_names (offset 1.016))
\t\t\t(exclude_from_sim no)
\t\t\t(in_bom yes)
\t\t\t(on_board yes)
\t\t\t(property "Reference" "U" (at 0 9.5 0) (effects (font (size 1.27 1.27))))
\t\t\t(property "Value" "SI4732-A10" (at 0 -9.5 0) (effects (font (size 1.27 1.27))))
\t\t\t(property "Footprint" "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm" (at 0 -12.0 0) (effects (font (size 1.27 1.27)) (hide yes)))
\t\t\t(property "Datasheet" "https://www.skyworksinc.com/Products/Audio-and-Radio/Si473x-AM-FM-SW-LW-Radio-Receivers" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))
\t\t\t(symbol "SI4732_A10_SOIC16_0_1"
\t\t\t\t(rectangle (start -12.70 7.62) (end 12.70 -7.62) (stroke (width 0.254) (type default)) (fill (type background)))
\t\t\t)
\t\t\t(symbol "SI4732_A10_SOIC16_1_1"
{pins_s}
\t\t\t)
\t\t)'''


PIN_LOCAL: dict[tuple[str, int], dict[str, tuple[float, float]]] = {
    ("Device:R", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:C", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:C_Variable", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Device:L", 1): {"1": (0, 3.81), "2": (0, -3.81)},
    ("Connector_Audio:AudioJack3", 1): {"S": (5.08, 2.54), "R": (5.08, 0.0), "T": (5.08, -2.54)},
    ("Connector:Conn_Coaxial", 1): {"1": (-5.08, 0.0), "2": (0.0, -5.08)},
    ("Connector_Generic:Conn_01x03", 1): {"1": (-5.08, 2.54), "2": (-5.08, 0.0), "3": (-5.08, -2.54)},
    ("power:GND", 1): {"1": (0, 0)},
    ("power:+3V3", 1): {"1": (0, 0)},
    ("power:PWR_FLAG", 1): {"1": (0, 0)},
    ("ats_mini:ESP32_S3_WROOM1_MOD", 1): {
        "2": (-17.78, 5.08),
        "19": (-17.78, 0.0),
        "1": (-17.78, -5.08),
        "18": (17.78, 5.08),
        "20": (17.78, 0.0),
        "4": (17.78, -5.08),
    },
    ("ats_mini:SI4732_A10_SOIC16", 1): {
        "14": (-15.24, 5.08),
        "8": (-15.24, 0.0),
        "15": (-15.24, -5.08),
        "1": (15.24, 5.08),
        "16": (15.24, 0.0),
        "13": (15.24, -5.08),
    },
}


def xform(sx: float, sy: float, px: float, py: float, rot: int = 0, mirror: str = "") -> tuple[float, float]:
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


class ModSchematic:
    def __init__(self) -> None:
        self.project_name = "ats_mini_eczas_mod"
        self.sheet_uuid = uid("sheet:ats_mini_eczas_mod")
        self.syms: list[SymInst] = []
        self.wires: list[tuple[tuple[float, float], tuple[float, float]]] = []
        self.labels: list[tuple[str, float, float, int, str]] = []
        self.no_connects: list[tuple[float, float]] = []
        self.texts: list[tuple[str, float, float, float, bool]] = []
        self.rects: list[tuple[float, float, float, float, str]] = []
        self.pwr_idx = 0

    def add_sym(self, inst: SymInst) -> SymInst:
        inst.key = inst.key or f"{inst.ref}_u{inst.unit}"
        self.syms.append(inst)
        return inst

    def add_power(self, net: str, x: float, y: float, rot: int = 0) -> SymInst:
        self.pwr_idx += 1
        ref = f"#PWR{self.pwr_idx:02d}"
        vpos = (x, y + 3.2, "center") if net == "GND" else (x, y - 3.2, "center")
        return self.add_sym(
            SymInst(
                lib_id=f"power:{net}",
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
                val_pos=(x + 2.54, y - 1.27, "left"),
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
        ep_count: dict[tuple[float, float], int] = {}
        for a, b in self.wires:
            ep_count[a] = ep_count.get(a, 0) + 1
            ep_count[b] = ep_count.get(b, 0) + 1
        juncs: set[tuple[float, float]] = {pt for pt, c in ep_count.items() if c >= 3}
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
            if s.lib_id in ("Device:C", "Device:C_Variable"):
                return (s.x, s.y - 3.3, "center"), (s.x, s.y + 3.6, "center")
            return (s.x, s.y - 2.3, "center"), (s.x, s.y + 2.5, "center")
        return (s.x + 2.4, s.y - 1.1, "left"), (s.x + 2.4, s.y + 1.2, "left")

    def render(self) -> str:
        seen_libs: list[str] = []
        for s in self.syms:
            if s.lib_id not in seen_libs:
                seen_libs.append(s.lib_id)

        lib_blocks = []
        for lid in seen_libs:
            if lid == "ats_mini:ESP32_S3_WROOM1_MOD":
                lib_blocks.append(build_esp32_mod_symbol())
            elif lid == "ats_mini:SI4732_A10_SOIC16":
                lib_blocks.append(build_si4732_mod_symbol())
            else:
                lib, name = lid.split(":", 1)
                lib_blocks.append(embed_std_symbol(lib, name))

        sym_blocks = []
        for s in self.syms:
            dref, dval = self._default_label_pos(s)
            rx, ry, rj = s.ref_pos or dref
            vx, vy, vj = s.val_pos or dval
            rjust = "" if rj == "center" else f" (justify {rj})"
            vjust = "" if vj == "center" else f" (justify {vj})"
            rhide = " (hide yes)" if s.hide_ref else ""
            vhide = " (hide yes)" if s.hide_val else ""
            mir = f"\n\t\t(mirror {s.mirror})" if s.mirror else ""
            dnp_s = "yes" if s.dnp else "no"
            pin_uuids = "\n".join(
                f'\t\t(pin "{p}" (uuid "{uid(f"{self.project_name}:{s.key}:pin:{p}")}"))'
                for p in PIN_LOCAL[(s.lib_id, s.unit)].keys()
            )
            sym_blocks.append(
                f'\t(symbol\n'
                f'\t\t(lib_id "{s.lib_id}")\n'
                f'\t\t(at {s.x:.2f} {s.y:.2f} {s.rot}){mir}\n'
                f'\t\t(unit {s.unit})\n'
                f'\t\t(exclude_from_sim no)\n'
                f'\t\t(in_bom {"yes" if s.in_bom else "no"})\n'
                f'\t\t(on_board {"yes" if s.on_board else "no"})\n'
                f'\t\t(dnp {dnp_s})\n'
                f'\t\t(uuid "{uid(f"{self.project_name}:sym:{s.key}")}")\n'
                f'\t\t(property "Reference" "{s.ref}" (at {rx:.2f} {ry:.2f} 0) (effects (font (size 1.27 1.27)){rjust}{rhide}))\n'
                f'\t\t(property "Value" "{s.value}" (at {vx:.2f} {vy:.2f} 0) (effects (font (size 1.27 1.27)){vjust}{vhide}))\n'
                f'\t\t(property "Footprint" "{s.footprint}" (at {s.x:.2f} {s.y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))\n'
                f'\t\t(property "Datasheet" "" (at {s.x:.2f} {s.y:.2f} 0) (effects (font (size 1.27 1.27)) (hide yes)))\n'
                f'{pin_uuids}\n'
                f'\t\t(instances (project "{self.project_name}" (path "/{self.sheet_uuid}" (reference "{s.ref}") (unit {s.unit}))))\n'
                f'\t)'
            )

        wire_blocks = [
            f'\t(wire (pts (xy {a[0]:.2f} {a[1]:.2f}) (xy {b[0]:.2f} {b[1]:.2f})) '
            f'(stroke (width 0) (type default)) (uuid "{uid(f"{self.project_name}:w:{i}")}"))'
            for i, (a, b) in enumerate(self.wires)
        ]
        junc_blocks = [
            f'\t(junction (at {x:.2f} {y:.2f}) (diameter 0) (color 0 0 0 0) '
            f'(uuid "{uid(f"{self.project_name}:j:{i}")}"))'
            for i, (x, y) in enumerate(self._compute_junctions())
        ]
        label_blocks = [
            f'\t(label "{t}" (at {x:.2f} {y:.2f} {ang}) '
            f'(effects (font (size 1.27 1.27)) (justify {just} bottom)) '
            f'(uuid "{uid(f"{self.project_name}:lbl:{i}")}"))'
            for i, (t, x, y, ang, just) in enumerate(self.labels)
        ]
        nc_blocks = [
            f'\t(no_connect (at {x:.2f} {y:.2f}) (uuid "{uid(f"{self.project_name}:nc:{i}")}"))'
            for i, (x, y) in enumerate(self.no_connects)
        ]
        rect_blocks = []
        for i, (x1, y1, x2, y2, ttl) in enumerate(self.rects):
            rect_blocks.append(
                f'\t(rectangle (start {x1:.2f} {y1:.2f}) (end {x2:.2f} {y2:.2f}) '
                f'(stroke (width 0.2) (type dash) (color 60 95 145 0.9)) (fill (type none)) '
                f'(uuid "{uid(f"{self.project_name}:box:{i}")}"))'
            )
            rect_blocks.append(
                f'\t(text "{ttl}" (at {x1 + 2.0:.2f} {y1 + 3.2:.2f} 0) '
                f'(effects (font (size 1.5 1.5) (bold yes)) (justify left)) '
                f'(uuid "{uid(f"{self.project_name}:boxt:{i}")}"))'
            )
        text_blocks = []
        for i, (txt, x, y, sz, bold) in enumerate(self.texts):
            esc_txt = txt.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
            bstr = " (bold yes)" if bold else ""
            text_blocks.append(
                f'\t(text "{esc_txt}" (at {x:.2f} {y:.2f} 0) '
                f'(effects (font (size {sz:.2f} {sz:.2f}){bstr}) (justify left)) '
                f'(uuid "{uid(f"{self.project_name}:txt:{i}")}"))'
            )

        body = "\n".join(rect_blocks + text_blocks + wire_blocks + junc_blocks + label_blocks + nc_blocks + sym_blocks)
        libs_s = "\n".join(lib_blocks)
        return (
            f'(kicad_sch\n'
            f'\t(version 20250114)\n'
            f'\t(generator "eczas_gen_ats_mini_mod")\n'
            f'\t(generator_version "{REV}")\n'
            f'\t(uuid "{self.sheet_uuid}")\n'
            f'\t(paper "A4")\n'
            f'\t(title_block\n'
            f'\t\t(title "ATS-Mini V4 — Mod audio->ADC2 dla e-CzasPL 225 kHz")\n'
            f'\t\t(date "{DATE}")\n'
            f'\t\t(rev "{REV}")\n'
            f'\t\t(company "e-CzasPL 225 kHz Open Hardware")\n'
            f'\t\t(comment 1 "Wariant A: gniazdo 3.5 mm -> 100nF + dzielnik 10k/10k + 1k -> ESP32-S3 Pin 19 (IO11 / ADC2_CH0)")\n'
            f'\t\t(comment 2 "Wariant B: SI4732-A10 Pin 1 (LOUT/DFS) -> 1k -> ESP32-S3 Pin 19 (IO11) | Antena ferrytowa 225 kHz na SMA")\n'
            f'\t)\n'
            f'\t(lib_symbols\n{libs_s}\n\t)\n'
            f'{body}\n'
            f'\t(sheet_instances (path "/" (page "1")))\n'
            f')\n'
        )


def build_ats_mini_schematic() -> ModSchematic:
    sc = ModSchematic()

    # Section boxes on A4 landscape (297 x 210 mm)
    sc.box(16, 18, 168, 86, "1. WARIANT A (ZALECANY) — Z GNIAZDA 3.5 mm (DUZE PADY, 4 ELEMENTY)")
    sc.box(16, 92, 168, 142, "2. WARIANT B (1 KABELEK) — BEZPOSREDNIO Z SI4732-A10 PIN 1 (LOUT)")
    sc.box(174, 18, 280, 142, "3. WEJSCIE ADC2 NA ESP32-S3-WROOM-1 (PIN 19 = IO11)")
    sc.box(16, 148, 168, 194, "4. ANTENA FERRYTOWA 225 kHz NA ZLACZE SMA")

    # ---- BLOCK 1: VARIANT A (3.5mm jack -> C1 100n -> R1/R2 10k bias -> R3 1k -> /VAR_A_OUT) ----
    j1 = sc.add_sym(SymInst(
        "Connector_Audio:AudioJack3", "J1", "3.5mm_Jack_ATS_Mini", "Connector_Audio:Jack_3.5mm_PJ320D_Horizontal",
        38.1, 55.88,
        ref_pos=(38.1, 45.0, "center"), val_pos=(38.1, 66.5, "center"),
    ))
    sc.add_power("GND", j1.pin("S")[0] + 5.08, j1.pin("S")[1] + 5.08)
    sc.poly([j1.pin("S"), (j1.pin("S")[0] + 5.08, j1.pin("S")[1]), (j1.pin("S")[0] + 5.08, j1.pin("S")[1] + 5.08)])
    sc.nc(j1.pin("R"))

    c1 = sc.add_sym(SymInst("Device:C", "C1", "100n", "Capacitor_SMD:C_0805_2012Metric", 66.04, 58.42, rot=90))
    sc.poly([j1.pin("T"), c1.pin("1")])

    # Bias divider node at x=88.90, y=58.42
    r1 = sc.add_sym(SymInst("Device:R", "R1", "10k", "Resistor_SMD:R_0805_2012Metric", 88.90, 45.72))
    r2 = sc.add_sym(SymInst("Device:R", "R2", "10k", "Resistor_SMD:R_0805_2012Metric", 88.90, 71.12))
    sc.add_power("+3V3", 88.90, 35.56)
    sc.add_pwr_flag(88.90, 35.56)
    sc.wire((88.90, 35.56), r1.pin("1"))
    sc.add_power("GND", 88.90, 81.28)
    sc.add_pwr_flag(88.90, 81.28)
    sc.wire(r2.pin("2"), (88.90, 81.28))

    r3 = sc.add_sym(SymInst("Device:R", "R3", "1k", "Resistor_SMD:R_0805_2012Metric", 116.84, 58.42, rot=90))
    sc.wire(c1.pin("2"), (88.90, 58.42))
    sc.wire(r1.pin("2"), (88.90, 58.42))
    sc.wire(r2.pin("1"), (88.90, 58.42))
    sc.wire((88.90, 58.42), r3.pin("1"))
    sc.wire(r3.pin("2"), (142.24, 58.42))
    sc.label("VAR_A_OUT", 142.24, 58.42, 0, "left")

    sc.text("Bias DC = 1.65 V (srodek zakresu ADC2 0..3.3 V)\nBrak lutowania na nozkach ukladu SI4732!", 22, 78, 1.25)

    # ---- BLOCK 2: VARIANT B (SI4732-A10 Pin 1 LOUT -> R4 1k -> /VAR_B_OUT) ----
    u2 = sc.add_sym(SymInst(
        "ats_mini:SI4732_A10_SOIC16", "U2", "SI4732-A10", "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm",
        63.50, 116.84,
        ref_pos=(63.50, 106.0, "center"), val_pos=(63.50, 128.0, "center"),
    ))
    sc.add_power("+3V3", 43.18, 106.68)
    sc.poly([u2.pin("14"), (43.18, u2.pin("14")[1]), (43.18, 106.68)])
    sc.add_power("GND", 43.18, 129.54)
    sc.poly([u2.pin("15"), (43.18, u2.pin("15")[1]), (43.18, 129.54)])
    sc.wire(u2.pin("8"), (30.48, u2.pin("8")[1]))
    sc.label("RF_AMI", 30.48, u2.pin("8")[1], 0, "left")
    sc.nc(u2.pin("16"))
    sc.nc(u2.pin("13"))

    r4 = sc.add_sym(SymInst("Device:R", "R4", "1k", "Resistor_SMD:R_0805_2012Metric", 116.84, 111.76, rot=90))
    sc.wire(u2.pin("1"), r4.pin("1"))
    sc.wire(r4.pin("2"), (142.24, 111.76))
    sc.label("VAR_B_OUT", 142.24, 111.76, 0, "left")

    sc.text("Pin 1 (LOUT/DFS) ma fabryczny bias ~1.3 V DC.\nUWAGA: Pin 13 to RCLK 32.768 kHz — NIE lutowac!", 22, 134, 1.25)

    # ---- BLOCK 3: VARIANT SELECTOR + ESP32-S3-WROOM-1 PIN 19 (IO11 / ADC2_CH0) ----
    jp1 = sc.add_sym(SymInst(
        "Connector_Generic:Conn_01x03", "JP1", "WYBOR_A_LUB_B", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
        198.12, 81.28,
        ref_pos=(198.12, 72.5, "center"), val_pos=(198.12, 91.0, "center"),
    ))
    sc.wire((182.88, jp1.pin("1")[1]), jp1.pin("1"))
    sc.label("VAR_A_OUT", 182.88, jp1.pin("1")[1], 0, "left")
    sc.wire((182.88, jp1.pin("3")[1]), jp1.pin("3"))
    sc.label("VAR_B_OUT", 182.88, jp1.pin("3")[1], 0, "left")

    u1 = sc.add_sym(SymInst(
        "ats_mini:ESP32_S3_WROOM1_MOD", "U1", "ESP32-S3-WROOM-1", "RF_Module:ESP32-S3-WROOM-1",
        243.84, 81.28,
        ref_pos=(243.84, 70.5, "center"), val_pos=(243.84, 92.5, "center"),
    ))
    sc.add_power("+3V3", 218.44, 68.58)
    sc.poly([u1.pin("2"), (218.44, u1.pin("2")[1]), (218.44, 68.58)])
    sc.add_power("GND", 218.44, 96.52)
    sc.poly([u1.pin("1"), (218.44, u1.pin("1")[1]), (218.44, 96.52)])

    # Connect JP1 pin 2 -> ESP32-S3 Pin 19 (IO11 / ADC2_CH0)
    sc.poly([jp1.pin("2"), (187.96, 81.28), (187.96, 104.14), (210.82, 104.14), (210.82, u1.pin("19")[1]), u1.pin("19")])
    sc.label("IO11_ADC2_CH0", 210.82, 81.28, 0, "left")

    sc.nc(u1.pin("18"))
    sc.nc(u1.pin("20"))
    sc.nc(u1.pin("4"))

    sc.text(
        "LUTUJ TYLKO JEDEN WARIANT (A albo B)!\n"
        "Pin 19 = IO11 (5. pad od lewej na dolnej\n"
        "krawedzi modulu ESP32-S3-WROOM-1).\n"
        "Sprawdz brak zwarcia z Pin 18 i Pin 20!",
        180, 114, 1.3,
    )

    # ---- BLOCK 4: 225 kHz FERRITE ANTENNA ON SMA ----
    l1 = sc.add_sym(SymInst("Device:L", "L1", "400uH_Ferryt", "Inductor_THT:L_Axial_L12.8mm_D5.8mm_P20.32mm_Horizontal_Fastron_HBCC", 45.72, 172.72))
    c2 = sc.add_sym(SymInst("Device:C", "C2", "1n2_C0G", "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm", 71.12, 172.72))
    ct1 = sc.add_sym(SymInst("Device:C_Variable", "CT1", "20-120pF", "Capacitor_SMD:C_Trimmer_Murata_TZB4-A", 96.52, 172.72, dnp=True))
    j2 = sc.add_sym(SymInst(
        "Connector:Conn_Coaxial", "J2", "SMA_225kHz", "Connector_Coaxial:SMA_Amphenol_132134_Vertical",
        134.62, 165.10,
        ref_pos=(142.0, 162.0, "left"), val_pos=(142.0, 166.0, "left"),
    ))
    top_y = 165.10
    bot_y = 182.88
    sc.poly([l1.pin("1"), (45.72, top_y), (129.54, top_y)])
    sc.wire(c2.pin("1"), (71.12, top_y))
    sc.wire(ct1.pin("1"), (96.52, top_y))
    sc.wire((129.54, top_y), j2.pin("1"))
    sc.label("RF_AMI", 114.30, top_y, 0, "left")

    sc.poly([l1.pin("2"), (45.72, bot_y), (134.62, bot_y), j2.pin("2")])
    sc.wire(c2.pin("2"), (71.12, bot_y))
    sc.wire(ct1.pin("2"), (96.52, bot_y))
    sc.add_power("GND", 96.52, 187.96)
    sc.wire((96.52, bot_y), (96.52, 187.96))

    sc.text("Pret ferrytowy 10x140 mm (~100 zw. 0.25 mm)\nRezonans 225 kHz: L1 ~ 400 uH || C2 ~ 1.2 nF", 180, 158, 1.3)
    sc.text("Firmware: [env:ats_mini_esp32s3] (40 kS/s ADC2_CH0)\nWeb Flasher: https://cino893.github.io/TimeReceiver225kHz-ESP32-source/", 180, 172, 1.25)

    return sc


def write_kicad_project(out_dir: Path) -> None:
    pro = (
        '{\n'
        '  "meta": {"filename": "ats_mini_eczas_mod.kicad_pro", "version": 1},\n'
        '  "schematic": {"legacy_lib_dir": "", "meta": {"version": 1}}\n'
        '}\n'
    )
    (out_dir / "ats_mini_eczas_mod.kicad_pro").write_text(pro, encoding="utf-8", newline="\n")

    sym_table = (
        '(sym_lib_table\n'
        '  (version 7)\n'
        '  (lib (name "ats_mini")(type "KiCad")(uri "${KIPRJMOD}/ats_mini.kicad_sym")(options "")(descr "ATS-Mini V4 mod symbols"))\n'
        ')\n'
    )
    (out_dir / "sym-lib-table").write_text(sym_table, encoding="utf-8", newline="\n")

    s_esp = build_esp32_mod_symbol().replace('(symbol "ats_mini:ESP32_S3_WROOM1_MOD"', '(symbol "ESP32_S3_WROOM1_MOD"', 1)
    s_si = build_si4732_mod_symbol().replace('(symbol "ats_mini:SI4732_A10_SOIC16"', '(symbol "SI4732_A10_SOIC16"', 1)
    lib_txt = (
        '(kicad_symbol_lib\n'
        '\t(version 20241209)\n'
        '\t(generator "eczas_gen_ats_mini_mod")\n'
        '\t(generator_version "1.0")\n'
        f'{s_esp}\n'
        f'{s_si}\n'
        ')\n'
    )
    (out_dir / "ats_mini.kicad_sym").write_text(lib_txt, encoding="utf-8", newline="\n")


def build_wiring_svg() -> str:
    left_pins = [
        (1, "GND"), (2, "3V3"), (3, "EN"), (4, "IO4"), (5, "IO5"), (6, "IO6"), (7, "IO7"),
        (8, "IO15"), (9, "IO16"), (10, "IO17"), (11, "IO18"), (12, "IO8"), (13, "IO19"), (14, "IO20"),
    ]
    bot_pins = [
        (15, "IO3"), (16, "IO46"), (17, "IO9"), (18, "IO10"), (19, "IO11"), (20, "IO12"),
        (21, "IO13"), (22, "IO14"), (23, "IO21"), (24, "IO47"), (25, "IO48"), (26, "IO45"),
    ]
    right_pins = [
        (27, "IO0"), (28, "IO35"), (29, "IO36"), (30, "IO37"), (31, "IO38"), (32, "IO39"),
        (33, "IO40"), (34, "IO41"), (35, "IO42"), (36, "RX44"), (37, "TX43"), (38, "IO2"),
        (39, "IO1"), (40, "GND"),
    ]
    si_left = [
        (1, "LOUT"), (2, "GPO3"), (3, "GPO2"), (4, "GPO1"),
        (5, "NC"), (6, "FMI"), (7, "RFGND"), (8, "AMI"),
    ]
    si_right = [
        (16, "ROUT"), (15, "GND"), (14, "VDD"), (13, "RCLK"),
        (12, "SDIO"), (11, "SCLK"), (10, "SENB"), (9, "RSTB"),
    ]

    mod_x, mod_y, mod_w, mod_h = 340, 385, 510, 610
    ant_h = 130

    parts: list[str] = []
    parts.append(f'''<svg xmlns="http://www.w3.org/2000/svg" width="2400" height="1500" viewBox="0 0 2400 1500">
  <defs>
    <linearGradient id="bgGrad" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#0b1120"/>
      <stop offset="100%" stop-color="#111c33"/>
    </linearGradient>
    <linearGradient id="pcbGrad" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#132620"/>
      <stop offset="100%" stop-color="#0d1c18"/>
    </linearGradient>
    <linearGradient id="shieldGrad" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#cbd5e1"/>
      <stop offset="50%" stop-color="#94a3b8"/>
      <stop offset="100%" stop-color="#64748b"/>
    </linearGradient>
    <linearGradient id="goldPad" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#fde047"/>
      <stop offset="100%" stop-color="#ca8a04"/>
    </linearGradient>
    <linearGradient id="hotPad" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#ff6b6b"/>
      <stop offset="100%" stop-color="#dc2626"/>
    </linearGradient>
    <linearGradient id="cyanPad" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#38bdf8"/>
      <stop offset="100%" stop-color="#0284c7"/>
    </linearGradient>
    <filter id="glowRed" x="-40%" y="-40%" width="180%" height="180%">
      <feGaussianBlur stdDeviation="6" result="blur"/>
      <feMerge><feMergeNode in="blur"/><feMergeNode in="SourceGraphic"/></feMerge>
    </filter>
    <filter id="glowCyan" x="-40%" y="-40%" width="180%" height="180%">
      <feGaussianBlur stdDeviation="5" result="blur"/>
      <feMerge><feMergeNode in="blur"/><feMergeNode in="SourceGraphic"/></feMerge>
    </filter>
    <filter id="shadow" x="-10%" y="-10%" width="120%" height="120%">
      <feDropShadow dx="0" dy="8" stdDeviation="12" flood-color="#000000" flood-opacity="0.45"/>
    </filter>
    <marker id="arrowRed" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="8" markerHeight="8" orient="auto-start-reverse">
      <path d="M 0 1 L 10 5 L 0 9 z" fill="#f87171"/>
    </marker>
    <marker id="arrowCyan" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="8" markerHeight="8" orient="auto-start-reverse">
      <path d="M 0 1 L 10 5 L 0 9 z" fill="#38bdf8"/>
    </marker>
    <marker id="arrowGold" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="8" markerHeight="8" orient="auto-start-reverse">
      <path d="M 0 1 L 10 5 L 0 9 z" fill="#fbbf24"/>
    </marker>
  </defs>

  <rect width="2400" height="1500" fill="url(#bgGrad)"/>

  <!-- Header bar -->
  <rect x="44" y="28" width="2312" height="114" rx="18" fill="#0f172a" stroke="#1e3a5f" stroke-width="2" filter="url(#shadow)"/>
  <circle cx="88" cy="72" r="14" fill="#38bdf8"/>
  <text x="118" y="80" fill="#f8fafc" font-family="Segoe UI, Arial, sans-serif" font-size="38" font-weight="700">
    ATS-Mini V4 — Mod 1-przewodowy Audio → ADC2 dla zegara atomowego e-CzasPL 225 kHz
  </text>
  <text x="118" y="120" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="22">
    Zweryfikowany rozkład wyprowadzeń (ESP32-S3-WROOM-1 + SI4732-A10 SOIC-16) • Wybierz Wariant A (gniazdo 3.5 mm — łatwy) LUB Wariant B (1 kabelek z SI4732 Pin 1)
  </text>
  <rect x="2050" y="54" width="276" height="58" rx="12" fill="#0ea5e9" fill-opacity="0.16" stroke="#38bdf8" stroke-width="2"/>
  <text x="2188" y="91" text-anchor="middle" fill="#7dd3fc" font-family="Consolas, monospace" font-size="24" font-weight="700">Pin 19 = IO11</text>

  <!-- Main PCB Container Frame -->
  <rect x="44" y="166" width="1364" height="1294" rx="20" fill="#0f172a" stroke="#1e293b" stroke-width="2" filter="url(#shadow)"/>
  <text x="74" y="206" fill="#e2e8f0" font-family="Segoe UI, Arial, sans-serif" font-size="24" font-weight="700">
    WIDOK PŁYTKI ATS-Mini V4 OD STRONY ELEMENTÓW (ESP32-S3-WROOM-1, ANTENA PCB U GÓRY)
  </text>

  <!-- Dark Matte PCB Silhouette -->
  <rect x="108" y="276" width="1240" height="1082" rx="34" fill="url(#pcbGrad)" stroke="#1f513f" stroke-width="4"/>
  <circle cx="152" cy="320" r="18" fill="#0b1120" stroke="#ca8a04" stroke-width="5"/>
  <circle cx="1304" cy="320" r="18" fill="#0b1120" stroke="#ca8a04" stroke-width="5"/>
  <circle cx="152" cy="1314" r="18" fill="#0b1120" stroke="#ca8a04" stroke-width="5"/>
  <circle cx="1304" cy="1314" r="18" fill="#0b1120" stroke="#ca8a04" stroke-width="5"/>

  <!-- SMA Antenna Connector (Top Left) -->
  <rect x="206" y="244" width="96" height="50" rx="6" fill="#d97706" stroke="#fde047" stroke-width="2.5"/>
  <rect x="224" y="224" width="60" height="22" rx="3" fill="#b45309" stroke="#fde047" stroke-width="2"/>
  <text x="322" y="264" fill="#fde047" font-family="Segoe UI, Arial, sans-serif" font-size="20" font-weight="700">Złącze SMA (Antena ferrytowa 225 kHz)</text>

  <!-- 3.5 mm TRS Audio Jack (Left Edge of PCB) -->
  <rect x="88" y="968" width="144" height="156" rx="10" fill="#1e293b" stroke="#64748b" stroke-width="3"/>
  <rect x="70" y="1008" width="22" height="76" rx="4" fill="#94a3b8" stroke="#cbd5e1" stroke-width="2"/>
  <text x="162" y="954" text-anchor="middle" fill="#fbbf24" font-family="Segoe UI, Arial, sans-serif" font-size="21" font-weight="700">Gniazdo 3.5 mm</text>
  <circle cx="208" cy="1002" r="13" fill="url(#goldPad)" stroke="#78350f" stroke-width="2.5"/>
  <text x="152" y="1009" text-anchor="middle" fill="#f8fafc" font-family="Consolas, monospace" font-size="18" font-weight="700">S (GND)</text>
  <circle cx="208" cy="1046" r="13" fill="url(#goldPad)" stroke="#78350f" stroke-width="2.5"/>
  <text x="152" y="1053" text-anchor="middle" fill="#cbd5e1" font-family="Consolas, monospace" font-size="18">R (Prawy)</text>
  <circle cx="208" cy="1090" r="15" fill="#fbbf24" stroke="#fffbeb" stroke-width="3" filter="url(#glowRed)"/>
  <text x="148" y="1097" text-anchor="middle" fill="#fde047" font-family="Consolas, monospace" font-size="19" font-weight="700">T (Lewy)</text>

  <!-- USB-C Port -->
  <rect x="646" y="1312" width="144" height="58" rx="10" fill="#64748b" stroke="#cbd5e1" stroke-width="2.5"/>
  <text x="718" y="1349" text-anchor="middle" fill="#0f172a" font-family="Consolas, monospace" font-size="22" font-weight="700">USB-C</text>
  <text x="718" y="1394" text-anchor="middle" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="19">IO19 / IO20 (Web Flasher + Monitor)</text>

  <!-- Rotary Encoder -->
  <rect x="1182" y="340" width="132" height="160" rx="14" fill="#334155" stroke="#94a3b8" stroke-width="3"/>
  <circle cx="1248" cy="420" r="46" fill="#475569" stroke="#cbd5e1" stroke-width="3"/>
  <circle cx="1248" cy="420" r="18" fill="#1e293b"/>
  <text x="1248" y="324" text-anchor="middle" fill="#cbd5e1" font-family="Segoe UI, Arial, sans-serif" font-size="20" font-weight="700">Enkoder</text>
  <text x="1248" y="526" text-anchor="middle" fill="#94a3b8" font-family="Consolas, monospace" font-size="18">IO1 / IO2 / IO21</text>

  <!-- LCD FPC header note -->
  <rect x="1136" y="1146" width="186" height="106" rx="10" fill="#1e293b" stroke="#475569" stroke-width="2"/>
  <text x="1229" y="1184" text-anchor="middle" fill="#e2e8f0" font-family="Segoe UI, Arial, sans-serif" font-size="19" font-weight="700">Ekran 320×170</text>
  <text x="1229" y="1212" text-anchor="middle" fill="#94a3b8" font-family="Consolas, monospace" font-size="15.5">ST7789 / GC9307</text>
  <text x="1229" y="1237" text-anchor="middle" fill="#64748b" font-family="Consolas, monospace" font-size="14.5">i80 8-bit (po 2. str.)</text>

  <!-- ===================== ESP32-S3-WROOM-1 MODULE ===================== -->
  <rect x="{mod_x}" y="{mod_y}" width="{mod_w}" height="{mod_h}" rx="8" fill="#18212f" stroke="#475569" stroke-width="3"/>
  <rect x="{mod_x + 12}" y="{mod_y + 10}" width="{mod_w - 24}" height="{ant_h - 14}" rx="4" fill="#111827" stroke="#334155" stroke-width="1.5"/>
  <path d="M {mod_x + 68} {mod_y + 110} L {mod_x + 68} {mod_y + 36} L {mod_x + 156} {mod_y + 36} L {mod_x + 156} {mod_y + 88} L {mod_x + 244} {mod_y + 88} L {mod_x + 244} {mod_y + 36} L {mod_x + 332} {mod_y + 36} L {mod_x + 332} {mod_y + 88} L {mod_x + 435} {mod_y + 88} L {mod_x + 435} {mod_y + 36}" fill="none" stroke="#ca8a04" stroke-width="8" stroke-linecap="round" stroke-linejoin="round" opacity="0.85"/>
  <text x="{mod_x + mod_w // 2}" y="{mod_y + 118}" text-anchor="middle" fill="#94a3b8" font-family="Consolas, monospace" font-size="17">ANTENA PCB (GÓRA MODUŁU)</text>
  <rect x="{mod_x + 26}" y="{mod_y + ant_h + 10}" width="{mod_w - 52}" height="{mod_h - ant_h - 34}" rx="12" fill="url(#shieldGrad)" stroke="#e2e8f0" stroke-width="2.5"/>
  <text x="{mod_x + mod_w // 2}" y="{mod_y + ant_h + 168}" text-anchor="middle" fill="#0f172a" font-family="Segoe UI, Arial, sans-serif" font-size="34" font-weight="800">ESP32-S3-WROOM-1</text>
  <text x="{mod_x + mod_w // 2}" y="{mod_y + ant_h + 210}" text-anchor="middle" fill="#1e293b" font-family="Consolas, monospace" font-size="22" font-weight="700">Wi-Fi / 240 MHz Dual-Core</text>
  <text x="{mod_x + mod_w // 2}" y="{mod_y + ant_h + 252}" text-anchor="middle" fill="#334155" font-family="Segoe UI, Arial, sans-serif" font-size="20">Widok z góry (40 padów krawędziowych)</text>
  <circle cx="{mod_x + 50}" cy="{mod_y + ant_h + 36}" r="8" fill="#0f172a"/>
  <text x="{mod_x + 68}" y="{mod_y + ant_h + 43}" fill="#0f172a" font-family="Consolas, monospace" font-size="18" font-weight="700">Pin 1</text>
''')

    left_y0 = mod_y + ant_h + 22
    left_dy = 32.0
    for idx, (pnum, plabel) in enumerate(left_pins):
        py = left_y0 + idx * left_dy
        txt_col = "#fde047" if pnum in (1, 2) else "#cbd5e1"
        parts.append(
            f'  <rect x="{mod_x - 16}" y="{py - 9:.1f}" width="24" height="18" rx="4" fill="url(#goldPad)" stroke="#78350f" stroke-width="1.5"/>'
            f'  <text x="{mod_x - 24}" y="{py + 6:.1f}" text-anchor="end" fill="{txt_col}" font-family="Consolas, monospace" font-size="16" font-weight="700">{pnum}: {plabel}</text>'
        )

    bot_x0 = mod_x + 44
    bot_dx = 38.0
    bot_y = mod_y + mod_h
    pin19_xy = (0.0, 0.0)
    for idx, (pnum, plabel) in enumerate(bot_pins):
        px = bot_x0 + idx * bot_dx
        if pnum == 19:
            pin19_xy = (px, bot_y + 10)
            parts.append(
                f'  <rect x="{px - 13:.1f}" y="{bot_y - 12}" width="26" height="34" rx="5" fill="url(#hotPad)" stroke="#fef2f2" stroke-width="3" filter="url(#glowRed)"/>'
                f'  <rect x="{px - 24:.1f}" y="{bot_y - 54}" width="48" height="36" rx="6" fill="#7f1d1d" stroke="#f87171" stroke-width="2"/>'
                f'  <text x="{px:.1f}" y="{bot_y - 38}" text-anchor="middle" fill="#fef2f2" font-family="Consolas, monospace" font-size="14" font-weight="800">19</text>'
                f'  <text x="{px:.1f}" y="{bot_y - 22}" text-anchor="middle" fill="#fecaca" font-family="Consolas, monospace" font-size="13" font-weight="800">IO11</text>'
            )
        else:
            lbl_col = "#fbbf24" if pnum in (18, 20) else "#94a3b8"
            parts.append(
                f'  <rect x="{px - 9:.1f}" y="{bot_y - 8}" width="18" height="24" rx="4" fill="url(#goldPad)" stroke="#78350f" stroke-width="1.5"/>'
                f'  <text x="{px:.1f}" y="{bot_y + 38}" text-anchor="middle" fill="{lbl_col}" font-family="Consolas, monospace" font-size="15" font-weight="700">{pnum}</text>'
                f'  <text x="{px:.1f}" y="{bot_y + 56}" text-anchor="middle" fill="{lbl_col}" font-family="Consolas, monospace" font-size="13">{plabel}</text>'
            )

    for idx, (pnum, plabel) in enumerate(right_pins):
        py = left_y0 + (13 - idx) * left_dy
        parts.append(
            f'  <rect x="{mod_x + mod_w - 8}" y="{py - 9:.1f}" width="24" height="18" rx="4" fill="url(#goldPad)" stroke="#78350f" stroke-width="1.5"/>'
            f'  <text x="{mod_x + mod_w + 22}" y="{py + 6:.1f}" text-anchor="start" fill="#94a3b8" font-family="Consolas, monospace" font-size="15">{pnum}: {plabel}</text>'
        )

    # ===================== SI4732-A10 (SOIC-16) =====================
    si_x, si_y, si_w, si_h = 1094, 640, 126, 286
    parts.append(f'''
  <rect x="{si_x}" y="{si_y}" width="{si_w}" height="{si_h}" rx="8" fill="#111827" stroke="#64748b" stroke-width="3"/>
  <circle cx="{si_x + 22}" cy="{si_y + 24}" r="8" fill="#f8fafc"/>
  <text x="{si_x + si_w // 2}" y="{si_y + si_h // 2 - 12}" text-anchor="middle" fill="#e2e8f0" font-family="Segoe UI, Arial, sans-serif" font-size="22" font-weight="800">SI4732</text>
  <text x="{si_x + si_w // 2}" y="{si_y + si_h // 2 + 16}" text-anchor="middle" fill="#94a3b8" font-family="Consolas, monospace" font-size="18">-A10</text>
  <text x="{si_x + si_w // 2}" y="{si_y + si_h // 2 + 42}" text-anchor="middle" fill="#64748b" font-family="Consolas, monospace" font-size="15">SOIC-16</text>
  <text x="{si_x + si_w // 2}" y="{si_y - 16}" text-anchor="middle" fill="#38bdf8" font-family="Segoe UI, Arial, sans-serif" font-size="21" font-weight="700">U2: SI4732-A10</text>
''')

    si_pin1_xy = (0.0, 0.0)
    si_dy = 32.0
    si_y0 = si_y + 30
    for idx, (pnum, plabel) in enumerate(si_left):
        py = si_y0 + idx * si_dy
        if pnum == 1:
            si_pin1_xy = (si_x - 28, py)
            parts.append(
                f'  <rect x="{si_x - 28}" y="{py - 10:.1f}" width="30" height="20" rx="3" fill="url(#cyanPad)" stroke="#e0f2fe" stroke-width="2.5" filter="url(#glowCyan)"/>'
                f'  <text x="{si_x - 32}" y="{py - 14:.1f}" text-anchor="end" fill="#7dd3fc" font-family="Consolas, monospace" font-size="17" font-weight="800">1: LOUT</text>'
            )
        else:
            parts.append(
                f'  <rect x="{si_x - 20}" y="{py - 7:.1f}" width="22" height="14" rx="2" fill="#cbd5e1" stroke="#475569" stroke-width="1"/>'
                f'  <text x="{si_x - 26}" y="{py + 5:.1f}" text-anchor="end" fill="#94a3b8" font-family="Consolas, monospace" font-size="14">{pnum}: {plabel}</text>'
            )
    for idx, (pnum, plabel) in enumerate(si_right):
        py = si_y0 + idx * si_dy
        col = "#f87171" if pnum == 13 else "#94a3b8"
        parts.append(
            f'  <rect x="{si_x + si_w - 2}" y="{py - 7:.1f}" width="22" height="14" rx="2" fill="#cbd5e1" stroke="#475569" stroke-width="1"/>'
            f'  <text x="{si_x + si_w + 24}" y="{py + 5:.1f}" text-anchor="start" fill="{col}" font-family="Consolas, monospace" font-size="14">{pnum}: {plabel}</text>'
        )

    p19x, p19y = pin19_xy
    s1x, s1y = si_pin1_xy

    parts.append(f'''
  <!-- WARIANT A ROUTE (Gold dashed) -->
  <path d="M 223 1090 L 268 1090 L 268 1190 L 298 1190" fill="none" stroke="#fbbf24" stroke-width="6" stroke-dasharray="14 8" stroke-linecap="round"/>
  <rect x="298" y="1156" width="178" height="68" rx="12" fill="#451a03" stroke="#fbbf24" stroke-width="3"/>
  <text x="387" y="1185" text-anchor="middle" fill="#fde68a" font-family="Consolas, monospace" font-size="16" font-weight="700">100nF + 10k/10k</text>
  <text x="387" y="1210" text-anchor="middle" fill="#fbbf24" font-family="Consolas, monospace" font-size="16" font-weight="700">+ 1 kΩ (Wariant A)</text>
  <path d="M 476 1190 L {p19x - 9:.1f} 1190 L {p19x - 9:.1f} {p19y + 22:.1f}" fill="none" stroke="#fbbf24" stroke-width="6" stroke-dasharray="14 8" stroke-linecap="round" marker-end="url(#arrowGold)"/>

  <!-- WARIANT B ROUTE (Cyan solid) -->
  <path d="M {s1x:.1f} {s1y:.1f} L 986 {s1y:.1f} L 986 1126 L 870 1126" fill="none" stroke="#38bdf8" stroke-width="6" stroke-linecap="round" stroke-linejoin="round"/>
  <rect x="706" y="1096" width="164" height="60" rx="12" fill="#082f49" stroke="#38bdf8" stroke-width="3"/>
  <text x="788" y="1123" text-anchor="middle" fill="#e0f2fe" font-family="Consolas, monospace" font-size="18" font-weight="700">R4 = 1 kΩ</text>
  <text x="788" y="1146" text-anchor="middle" fill="#7dd3fc" font-family="Segoe UI, Arial, sans-serif" font-size="15" font-weight="700">Wariant B (1 kabelek)</text>
  <path d="M 706 1126 L {p19x + 9:.1f} 1126 L {p19x + 9:.1f} {p19y + 22:.1f}" fill="none" stroke="#38bdf8" stroke-width="6" stroke-linecap="round" stroke-linejoin="round" marker-end="url(#arrowCyan)"/>

  <!-- Giant Callout Badge for Pin 19 = IO11 -->
  <rect x="128" y="1244" width="510" height="52" rx="12" fill="#7f1d1d" stroke="#f87171" stroke-width="2.5"/>
  <text x="383" y="1277" text-anchor="middle" fill="#fef2f2" font-family="Segoe UI, Arial, sans-serif" font-size="19.5" font-weight="800">
    CEL LUTOWANIA: Pin 19 = IO11 (5. pad od lewej!)
  </text>
  <path d="M 638 1270 L 664 1270 L 664 1084 L {p19x + 28:.1f} 1084 L {p19x + 18:.1f} {p19y + 38:.1f}" fill="none" stroke="#f87171" stroke-width="3.5" stroke-dasharray="7 5" marker-end="url(#arrowRed)"/>

  <!-- Warning badge on SI4732 Pin 13 -->
  <rect x="992" y="968" width="326" height="72" rx="12" fill="#450a0a" stroke="#ef4444" stroke-width="2"/>
  <text x="1155" y="998" text-anchor="middle" fill="#fecaca" font-family="Segoe UI, Arial, sans-serif" font-size="18" font-weight="700">UWAGA NA SI4732-A10:</text>
  <text x="1155" y="1024" text-anchor="middle" fill="#fca5a5" font-family="Consolas, monospace" font-size="16">Pin 1 = LOUT ✓  |  Pin 13 = RCLK ✗</text>

  <!-- ===================== RIGHT SIDE: 3 ZOOMED INSTRUCTION CARDS ===================== -->

  <!-- CARD 1: WARIANT A -->
  <rect x="1436" y="166" width="920" height="432" rx="20" fill="#0f172a" stroke="#d97706" stroke-width="3" filter="url(#shadow)"/>
  <rect x="1436" y="166" width="920" height="58" rx="18" fill="#451a03"/>
  <text x="1468" y="204" fill="#fde68a" font-family="Segoe UI, Arial, sans-serif" font-size="26" font-weight="800">
    WARIANT A (ZALECANY) — Z gniazda słuchawkowego 3.5 mm
  </text>
  <text x="1468" y="256" fill="#e2e8f0" font-family="Segoe UI, Arial, sans-serif" font-size="21">
    Najłatwiejszy montaż: duże pady THT na gnieździe 3.5 mm, zero lutowania przy nogach SI4732.
  </text>

  <rect x="1468" y="278" width="856" height="236" rx="14" fill="#09101d" stroke="#334155" stroke-width="2"/>
  <rect x="1492" y="366" width="144" height="60" rx="10" fill="#78350f" stroke="#fbbf24" stroke-width="2.5"/>
  <text x="1564" y="393" text-anchor="middle" fill="#fef3c7" font-family="Consolas, monospace" font-size="18" font-weight="700">Jack 3.5 mm</text>
  <text x="1564" y="416" text-anchor="middle" fill="#fde047" font-family="Consolas, monospace" font-size="17">Pin T (Lewy)</text>
  <line x1="1636" y1="396" x2="1700" y2="396" stroke="#fbbf24" stroke-width="4"/>
  <line x1="1700" y1="370" x2="1700" y2="422" stroke="#38bdf8" stroke-width="5"/>
  <line x1="1718" y1="370" x2="1718" y2="422" stroke="#38bdf8" stroke-width="5"/>
  <text x="1709" y="356" text-anchor="middle" fill="#7dd3fc" font-family="Consolas, monospace" font-size="18" font-weight="700">C1 100nF</text>
  <line x1="1718" y1="396" x2="1876" y2="396" stroke="#fbbf24" stroke-width="4"/>
  <circle cx="1876" cy="396" r="7" fill="#fbbf24"/>
  <line x1="1876" y1="396" x2="1876" y2="366" stroke="#f87171" stroke-width="3.5"/>
  <rect x="1862" y="320" width="28" height="46" rx="4" fill="#1e293b" stroke="#f87171" stroke-width="2.5"/>
  <line x1="1876" y1="320" x2="1876" y2="300" stroke="#f87171" stroke-width="3.5"/>
  <text x="1876" y="294" text-anchor="middle" fill="#fca5a5" font-family="Consolas, monospace" font-size="17" font-weight="700">+3.3V (Pin 2)</text>
  <text x="1904" y="349" fill="#fca5a5" font-family="Consolas, monospace" font-size="17" font-weight="700">R1 10kΩ</text>
  <line x1="1876" y1="396" x2="1876" y2="424" stroke="#94a3b8" stroke-width="3.5"/>
  <rect x="1862" y="424" width="28" height="46" rx="4" fill="#1e293b" stroke="#94a3b8" stroke-width="2.5"/>
  <line x1="1876" y1="470" x2="1876" y2="488" stroke="#94a3b8" stroke-width="3.5"/>
  <line x1="1858" y1="488" x2="1894" y2="488" stroke="#94a3b8" stroke-width="3.5"/>
  <text x="1876" y="507" text-anchor="middle" fill="#cbd5e1" font-family="Consolas, monospace" font-size="16">GND (Pin 1)</text>
  <text x="1904" y="454" fill="#cbd5e1" font-family="Consolas, monospace" font-size="17" font-weight="700">R2 10kΩ</text>
  <text x="1792" y="426" text-anchor="middle" fill="#fde047" font-family="Consolas, monospace" font-size="15">1.65 V DC</text>
  <line x1="1876" y1="396" x2="1986" y2="396" stroke="#fbbf24" stroke-width="4"/>
  <rect x="1986" y="382" width="76" height="28" rx="4" fill="#1e293b" stroke="#fbbf24" stroke-width="2.5"/>
  <text x="2024" y="370" text-anchor="middle" fill="#fde68a" font-family="Consolas, monospace" font-size="18" font-weight="700">R3 1kΩ</text>
  <line x1="2062" y1="396" x2="2132" y2="396" stroke="#f87171" stroke-width="4.5" marker-end="url(#arrowRed)"/>
  <rect x="2142" y="360" width="164" height="72" rx="10" fill="#7f1d1d" stroke="#f87171" stroke-width="3"/>
  <text x="2224" y="392" text-anchor="middle" fill="#fef2f2" font-family="Consolas, monospace" font-size="20" font-weight="800">ESP32 Pin 19</text>
  <text x="2224" y="418" text-anchor="middle" fill="#fecaca" font-family="Consolas, monospace" font-size="17">IO11 (ADC2_CH0)</text>

  <text x="1468" y="550" fill="#cbd5e1" font-family="Segoe UI, Arial, sans-serif" font-size="19">
    • Zasilanie +3.3V i GND pobierz z Pin 2 i Pin 1 ESP32-S3 (lub padów 3V3/GND płytki).
  </text>
  <text x="1468" y="580" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="19">
    • W tym wariancie nie wyciszaj wyjścia słuchawkowego (głośnik wewnętrzny możesz wyłączyć z menu).
  </text>

  <!-- CARD 2: WARIANT B -->
  <rect x="1436" y="622" width="920" height="346" rx="20" fill="#0f172a" stroke="#0284c7" stroke-width="3" filter="url(#shadow)"/>
  <rect x="1436" y="622" width="920" height="58" rx="18" fill="#082f49"/>
  <text x="1468" y="660" fill="#bae6fd" font-family="Segoe UI, Arial, sans-serif" font-size="26" font-weight="800">
    WARIANT B (1 kabelek + 1 kΩ) — Bezpośrednio z SI4732-A10
  </text>
  <text x="1468" y="712" fill="#e2e8f0" font-family="Segoe UI, Arial, sans-serif" font-size="21">
    Minimalna liczba elementów: wyjście LOUT (Pin 1) ma już fabryczny poziom DC ~1,3 V!
  </text>

  <rect x="1468" y="734" width="856" height="148" rx="14" fill="#09101d" stroke="#334155" stroke-width="2"/>
  <rect x="1496" y="772" width="218" height="72" rx="10" fill="#0c4a6e" stroke="#38bdf8" stroke-width="3"/>
  <text x="1605" y="803" text-anchor="middle" fill="#f0f9ff" font-family="Consolas, monospace" font-size="20" font-weight="800">SI4732-A10 Pin 1</text>
  <text x="1605" y="830" text-anchor="middle" fill="#7dd3fc" font-family="Consolas, monospace" font-size="17">LOUT (przy kropce!)</text>

  <line x1="1714" y1="808" x2="1844" y2="808" stroke="#38bdf8" stroke-width="5"/>
  <rect x="1844" y="790" width="112" height="36" rx="6" fill="#1e293b" stroke="#38bdf8" stroke-width="3"/>
  <text x="1900" y="815" text-anchor="middle" fill="#e0f2fe" font-family="Consolas, monospace" font-size="20" font-weight="800">1 kΩ</text>
  <text x="1900" y="776" text-anchor="middle" fill="#7dd3fc" font-family="Consolas, monospace" font-size="16">R4 (ochrona ADC)</text>
  <line x1="1956" y1="808" x2="2132" y2="808" stroke="#38bdf8" stroke-width="5" marker-end="url(#arrowCyan)"/>

  <rect x="2142" y="772" width="164" height="72" rx="10" fill="#7f1d1d" stroke="#f87171" stroke-width="3"/>
  <text x="2224" y="804" text-anchor="middle" fill="#fef2f2" font-family="Consolas, monospace" font-size="20" font-weight="800">ESP32 Pin 19</text>
  <text x="2224" y="830" text-anchor="middle" fill="#fecaca" font-family="Consolas, monospace" font-size="17">IO11 (ADC2_CH0)</text>

  <text x="1468" y="914" fill="#cbd5e1" font-family="Segoe UI, Arial, sans-serif" font-size="19">
    • Lutuj przed kondensatorem sprzęgającym (nóżka 1 układu SOIC-16 lub pierwszy pad ścieżki LOUT).
  </text>
  <text x="1468" y="944" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="19">
    • Pozwala całkowicie wyciszyć głośnik (IO10 = 0), gdy zegar dekoduje e-CzasPL po cichu w nocy!
  </text>

  <!-- CARD 3: CHECKLIST + ANTENA -->
  <rect x="1436" y="992" width="920" height="468" rx="20" fill="#0f172a" stroke="#22c55e" stroke-width="3" filter="url(#shadow)"/>
  <rect x="1436" y="992" width="920" height="58" rx="18" fill="#052e16"/>
  <text x="1468" y="1030" fill="#bbf7d0" font-family="Segoe UI, Arial, sans-serif" font-size="26" font-weight="800">
    LISTA KONTROLNA PRZED WŁĄCZENIEM + ANTENA 225 kHz
  </text>

  <text x="1468" y="1086" fill="#f8fafc" font-family="Segoe UI, Arial, sans-serif" font-size="21" font-weight="700">1. Odłącz zasilanie przed lutowaniem!</text>
  <text x="1496" y="1114" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="18">Odepnij kabel USB-C oraz akumulator LiPo (złącze JST) zanim przyłożysz grot do płytki.</text>

  <text x="1468" y="1156" fill="#f8fafc" font-family="Segoe UI, Arial, sans-serif" font-size="21" font-weight="700">2. Sprawdź sąsiednie pady Pin 18 (IO10) i Pin 20 (IO12)</text>
  <text x="1496" y="1184" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="18">Pin 19 (IO11) to dokładnie 5. pad od lewej na dolnej krawędzi modułu ESP32-S3-WROOM-1.</text>
  <text x="1496" y="1208" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="18">Przed podłączeniem baterii zmierz multimetrem brak zwarcia do sąsiednich padów 18 i 20.</text>

  <text x="1468" y="1250" fill="#f8fafc" font-family="Segoe UI, Arial, sans-serif" font-size="21" font-weight="700">3. Antena ferrytowa 225 kHz na złącze SMA (kluczowe!)</text>
  <text x="1496" y="1278" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="18">Krótki teleskop nie odbiera fal długich LW! Zwiń ~100 zw. drutu 0,25 mm na pręcie ferrytowym</text>
  <text x="1496" y="1302" fill="#94a3b8" font-family="Segoe UI, Arial, sans-serif" font-size="18">10×140 mm (L ≈ 400 µH) równolegle z 1,2 nF (NP0/C0G) i podłącz do SMA (prostopadle do Solca Kuj.).</text>

  <text x="1468" y="1344" fill="#f8fafc" font-family="Segoe UI, Arial, sans-serif" font-size="21" font-weight="700">4. Wgraj firmware i zweryfikuj poziom ADC na ekranie LCD</text>
  <text x="1496" y="1372" fill="#7dd3fc" font-family="Segoe UI, Arial, sans-serif" font-size="18">Przytrzymaj przycisk enkodera &gt;0,8 s → ekran diagnostyki pokaże ADC RMS oraz RSSI/SNR z SI4732.</text>

  <rect x="1468" y="1400" width="856" height="40" rx="8" fill="#1e293b"/>
  <text x="1896" y="1427" text-anchor="middle" fill="#cbd5e1" font-family="Consolas, monospace" font-size="17">
    Web Flasher (1 klik): https://cino893.github.io/TimeReceiver225kHz-ESP32-source/
  </text>
</svg>
''')
    return "\n".join(parts)


def render_svg_to_png(svg_path: Path, png_path: Path) -> None:
    edge_candidates = [
        Path(r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"),
        Path(r"C:\Program Files\Microsoft\Edge\Application\msedge.exe"),
        Path(r"C:\Program Files\Google\Chrome\Application\chrome.exe"),
    ]
    browser = next((p for p in edge_candidates if p.is_file()), None)
    if browser is None:
        for name in ("msedge", "google-chrome", "chromium", "chromium-browser"):
            found = shutil.which(name)
            if found:
                browser = Path(found)
                break
    if browser is None:
        raise RuntimeError("No headless Chromium/Edge browser found to rasterize SVG -> PNG")

    html_tmp = svg_path.with_suffix(".render.html")
    svg_text = svg_path.read_text(encoding="utf-8")
    html_tmp.write_text(
        f"<!doctype html><html><head><meta charset='utf-8'>"
        f"<style>html,body{{margin:0;padding:0;width:2400px;height:1500px;overflow:hidden;background:#0b1120;}}"
        f"svg{{display:block;width:2400px;height:1500px;}}</style></head>"
        f"<body>{svg_text}</body></html>",
        encoding="utf-8",
    )
    try:
        cmd = [
            str(browser),
            "--headless=new",
            "--disable-gpu",
            "--hide-scrollbars",
            "--force-device-scale-factor=1",
            "--window-size=2400,1500",
            f"--screenshot={png_path.resolve()}",
            html_tmp.resolve().as_uri(),
        ]
        res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        if res.returncode != 0 or not png_path.is_file() or png_path.stat().st_size < 20000:
            raise RuntimeError(f"Browser PNG render failed (rc={res.returncode}): {res.stdout}")
    finally:
        html_tmp.unlink(missing_ok=True)


def run_kicad_exports(sch_path: Path) -> None:
    kcli = find_kicad_cli()
    if kcli is None:
        print("WARN: kicad-cli not found; skipping ERC/PDF/SVG export", file=sys.stderr)
        return

    erc_rpt = sch_path.with_suffix(".erc.rpt")
    cmd_erc = [
        str(kcli), "sch", "erc",
        "--severity-all",
        "--exit-code-violations",
        "-o", str(erc_rpt),
        str(sch_path),
    ]
    res = subprocess.run(cmd_erc, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
    print(f"[ERC] rc={res.returncode}")
    if erc_rpt.is_file():
        rpt_txt = erc_rpt.read_text(encoding="utf-8", errors="replace")
        print(rpt_txt)
        erc_rpt.unlink(missing_ok=True)
    if res.returncode != 0:
        raise RuntimeError(f"KiCad ERC failed on {sch_path} (rc={res.returncode}): {res.stdout}")

    pdf_path = sch_path.with_suffix(".pdf")
    subprocess.run([str(kcli), "sch", "export", "pdf", "-o", str(pdf_path), str(sch_path)], check=True)
    svg_dir = sch_path.parent / "_svg_tmp"
    svg_dir.mkdir(exist_ok=True)
    try:
        subprocess.run([str(kcli), "sch", "export", "svg", "-o", str(svg_dir), str(sch_path)], check=True)
        exported_svg = svg_dir / f"{sch_path.stem}.svg"
        shutil.copy2(exported_svg, sch_path.with_suffix(".svg"))
    finally:
        shutil.rmtree(svg_dir, ignore_errors=True)
    print(f"[KiCad] Exported {pdf_path.name} and {sch_path.with_suffix('.svg').name} (0/0 ERC)")


def main() -> int:
    HERE.mkdir(parents=True, exist_ok=True)
    write_kicad_project(HERE)

    sch = build_ats_mini_schematic()
    sch_path = HERE / "ats_mini_eczas_mod.kicad_sch"
    sch_path.write_text(sch.render(), encoding="utf-8", newline="\n")
    print(f"[gen] Wrote {sch_path}")

    run_kicad_exports(sch_path)

    svg_render = HERE / "ats_mini_v4_wiring_render.svg"
    png_render = HERE / "ats_mini_v4_wiring_render.png"
    svg_render.write_text(build_wiring_svg(), encoding="utf-8", newline="\n")
    print(f"[gen] Wrote {svg_render}")

    render_svg_to_png(svg_render, png_render)
    print(f"[gen] Rendered {png_render} ({png_render.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
