#!/usr/bin/env python3
"""Verify consistency across BOM, netlist spec, KiCad schematics, and ESP32 firmware.

Uses only the Python 3 standard library (no KiCad installation required) and
can be run from any working directory (repo root, ESP32/, or ESP32/hardware/).

Checks performed:
  1. BOM validation (bom.csv): designator expansion (singles, lists, ranges),
     Qty agreement, duplicate detection, non-empty required columns.
  2. Netlist spec validation (netlist_spec.csv): every ref exists in BOM (and
     every BOM ref appears in netlist_spec.csv), no duplicate/conflicting
     (ref, pin) assignments, no stale/removed refs or nets.
  3. KiCad schematics <-> BOM consistency (kicad/*.kicad_sch): top-level placed
     symbol instances (ignoring lib_symbols and #PWR/#FLG power symbols,
     properly handling multi-unit ICs), Value/Footprint agreement with BOM,
     and absence of stale references/nets across all sheets.
  4. Firmware <-> Hardware GPIO pinout cross-check (hal_esp32.c + hal.h <->
     netlist_spec.csv): every firmware GPIO macro, led_gpio[] entry, and
     gpio_setup() pin matches its ESP32-DevKitC V4 header pin and net name,
     and no unmapped firmware GPIO macros or orphaned MCU header signals exist.
"""

from __future__ import annotations

import csv
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ESP32_DIR = HERE.parent
BOM_CSV = HERE / "bom.csv"
NETLIST_CSV = HERE / "netlist_spec.csv"
KICAD_DIR = HERE / "kicad"
HAL_C = ESP32_DIR / "firmware" / "src" / "hal_esp32.c"
HAL_H = ESP32_DIR / "app" / "include" / "eczas_app" / "hal.h"

# Removed in T10-Z08 (duplicate power LED D5, R34, LED_PWR_A, +3V3D).
STALE_REFS = frozenset({"D5", "R34"})
STALE_NETS = frozenset({"+3V3D", "LED_PWR_A"})
STALE_TOKENS = STALE_REFS | STALE_NETS

REF_RE = re.compile(r"^([A-Z]+)([0-9]+)$")
RANGE_RE = re.compile(r"^([A-Z]+)([0-9]+)-([A-Z]+)([0-9]+)$")

# ESP32-DevKitC V4 pinout (Espressif user guide).
# Schematic J3 = Espressif J2 (left header); schematic J4 = Espressif J3 (right header).
# Values are either an integer GPIO number or a non-GPIO pin label ("3V3", "EN", "GND", "+5V").
DEVKIT_PINOUT: dict[tuple[str, str], int | str] = {
    ("J3", "1"): "3V3",
    ("J3", "2"): "EN",
    ("J3", "3"): 36,
    ("J3", "4"): 39,
    ("J3", "5"): 34,
    ("J3", "6"): 35,
    ("J3", "7"): 32,
    ("J3", "8"): 33,
    ("J3", "9"): 25,
    ("J3", "10"): 26,
    ("J3", "11"): 27,
    ("J3", "12"): 14,
    ("J3", "13"): 12,
    ("J3", "14"): "GND",
    ("J3", "15"): 13,
    ("J3", "16"): 9,
    ("J3", "17"): 10,
    ("J3", "18"): 11,
    ("J3", "19"): "+5V",
    ("J4", "1"): "GND",
    ("J4", "2"): 23,
    ("J4", "3"): 22,
    ("J4", "4"): 1,
    ("J4", "5"): 3,
    ("J4", "6"): 21,
    ("J4", "7"): "GND",
    ("J4", "8"): 19,
    ("J4", "9"): 18,
    ("J4", "10"): 5,
    ("J4", "11"): 17,
    ("J4", "12"): 16,
    ("J4", "13"): 4,
    ("J4", "14"): 0,
    ("J4", "15"): 2,
    ("J4", "16"): 15,
    ("J4", "17"): 8,
    ("J4", "18"): 7,
    ("J4", "19"): 6,
}

GPIO_TO_HEADER_PIN: dict[int, tuple[str, str]] = {
    val: key for key, val in DEVKIT_PINOUT.items() if isinstance(val, int)
}

# ESP32 ADC1 channel -> GPIO mapping.
ESP32_ADC1_CH_TO_GPIO: dict[int, int] = {
    0: 36,
    3: 39,
    4: 32,
    5: 33,
    6: 34,
    7: 35,
}

# Strapping pins (0, 2, 5, 12, 15) and SPI flash pins (6..11) must stay NC.
FORBIDDEN_MCU_GPIOS = frozenset({0, 2, 5, 6, 7, 8, 9, 10, 11, 12, 15})

# Expected mapping of firmware #define GPIO macros -> hardware net name.
EXPECTED_FW_MACROS: dict[str, str] = {
    "LO_GPIO": "LO_ESP",
    "PIN_ADC": "ADC_IN",
    "PIN_PPS": "PPS_ESP",
    "PIN_LED4": "LED_PPS",
    "PIN_NMEA_TX": "NMEA_TX",
    "PIN_NMEA_RX": "NMEA_RX",
}

# Expected mapping of ECZAS_LED_* enum names -> hardware net name.
EXPECTED_LED_NETS: dict[str, str] = {
    "ECZAS_LED_FRM": "LED_FRM",
    "ECZAS_LED_DCD": "LED_DCD",
    "ECZAS_LED_FIX": "LED_FIX",
    "ECZAS_LED_PPS": "LED_PPS",
}


class Q(str):
    """A quoted string token from a KiCad s-expression."""


def tokenize_sexp(text: str) -> list[str | Q]:
    tokens: list[str | Q] = []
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
            buf: list[str] = []
            while i < n:
                ch = text[i]
                if ch == "\\":
                    i += 1
                    if i >= n:
                        raise ValueError("unterminated escape in string")
                    esc = text[i]
                    buf.append({"n": "\n", "t": "\t", '"': '"', "\\": "\\"}.get(esc, esc))
                    i += 1
                    continue
                if ch == '"':
                    i += 1
                    break
                buf.append(ch)
                i += 1
            tokens.append(Q("".join(buf)))
            continue
        j = i
        while i < n and not text[i].isspace() and text[i] not in "()":
            i += 1
        tokens.append(text[j:i])
    return tokens


def parse_sexp(text: str) -> list:
    tokens = tokenize_sexp(text)
    if not tokens or tokens[0] != "(":
        raise ValueError("expected '(' at start of s-expression")
    stack: list[list] = []
    root: list | None = None
    for tok in tokens:
        if tok == "(":
            node: list = []
            if stack:
                stack[-1].append(node)
            else:
                if root is not None:
                    raise ValueError("multiple top-level s-expressions")
                root = node
            stack.append(node)
        elif tok == ")":
            if not stack:
                raise ValueError("unmatched ')'")
            stack.pop()
        else:
            if not stack:
                raise ValueError(f"unexpected atom outside list: {tok!r}")
            stack[-1].append(tok)
    if stack:
        raise ValueError("unterminated '(' in s-expression")
    assert root is not None
    return root


def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def expand_bom_refs(spec: str, row_num: int, errors: list[str]) -> list[str]:
    refs: list[str] = []
    for raw_part in spec.split(","):
        part = raw_part.strip()
        if not part:
            errors.append(f"bom.csv row {row_num}: empty designator in {spec!r}")
            continue
        m_range = RANGE_RE.match(part)
        if m_range:
            p1, s1, p2, s2 = m_range.groups()
            n1, n2 = int(s1), int(s2)
            if p1 != p2:
                errors.append(f"bom.csv row {row_num}: mismatched range prefix {part!r}")
                continue
            if n1 > n2:
                errors.append(f"bom.csv row {row_num}: descending range {part!r}")
                continue
            for num in range(n1, n2 + 1):
                refs.append(f"{p1}{num}")
            continue
        if not REF_RE.match(part):
            errors.append(f"bom.csv row {row_num}: invalid designator {part!r}")
            continue
        refs.append(part)
    return refs


def check_bom(errors: list[str]) -> tuple[dict[str, tuple[str, str]], int]:
    """Validate bom.csv; return ({ref: (value, footprint)}, row_count)."""
    bom_map: dict[str, tuple[str, str]] = {}
    if not BOM_CSV.is_file():
        errors.append(f"missing BOM file: {BOM_CSV}")
        return bom_map, 0

    row_count = 0
    with BOM_CSV.open(newline="", encoding="utf-8") as handle:
        reader = csv.DictReader(handle)
        required = ("Reference", "Value", "Footprint", "Qty")
        if not reader.fieldnames or any(col not in reader.fieldnames for col in required):
            errors.append(
                f"bom.csv: missing required columns {required}, got {reader.fieldnames!r}"
            )
            return bom_map, 0

        for idx, row in enumerate(reader, start=2):
            row_count += 1
            ref_spec = (row.get("Reference") or "").strip()
            value = (row.get("Value") or "").strip()
            footprint = (row.get("Footprint") or "").strip()
            qty_str = (row.get("Qty") or "").strip()

            for col_name, col_val in (
                ("Reference", ref_spec),
                ("Value", value),
                ("Footprint", footprint),
                ("Qty", qty_str),
            ):
                if not col_val:
                    errors.append(f"bom.csv row {idx}: empty required column {col_name}")

            if not ref_spec:
                continue

            expanded = expand_bom_refs(ref_spec, idx, errors)
            try:
                qty = int(qty_str)
                if qty <= 0:
                    errors.append(f"bom.csv row {idx}: Qty must be positive, got {qty}")
                elif qty != len(expanded):
                    errors.append(
                        f"bom.csv row {idx} ({ref_spec}): Qty={qty} != expanded count {len(expanded)}"
                    )
            except ValueError:
                errors.append(f"bom.csv row {idx} ({ref_spec}): non-integer Qty {qty_str!r}")

            for ref in expanded:
                if ref in STALE_REFS:
                    errors.append(f"bom.csv row {idx}: stale/removed designator {ref!r}")
                if ref in bom_map:
                    errors.append(f"bom.csv row {idx}: duplicate designator {ref!r}")
                else:
                    bom_map[ref] = (value, footprint)

    return bom_map, row_count


def check_netlist(
    bom_map: dict[str, tuple[str, str]], errors: list[str]
) -> tuple[dict[tuple[str, str], str], int]:
    """Validate netlist_spec.csv; return ({(ref, pin): net}, unique_net_count)."""
    pin_nets: dict[tuple[str, str], str] = {}
    if not NETLIST_CSV.is_file():
        errors.append(f"missing netlist spec: {NETLIST_CSV}")
        return pin_nets, 0

    refs_seen: set[str] = set()
    nets_seen: set[str] = set()

    with NETLIST_CSV.open(newline="", encoding="utf-8") as handle:
        reader = csv.reader(handle)
        header = next(reader, None)
        if header is None or [h.strip().lower() for h in header] != ["ref", "pin", "net"]:
            errors.append(f"netlist_spec.csv: expected header ['ref','pin','net'], got {header!r}")
            return pin_nets, 0

        for idx, row in enumerate(reader, start=2):
            if not row or all(not c.strip() for c in row):
                continue
            if len(row) != 3:
                errors.append(f"netlist_spec.csv row {idx}: expected 3 columns, got {row!r}")
                continue
            ref, pin, net = row[0].strip(), row[1].strip(), row[2].strip()
            if not ref or not pin or not net:
                errors.append(f"netlist_spec.csv row {idx}: empty field in {row!r}")
                continue

            if ref in STALE_REFS:
                errors.append(f"netlist_spec.csv row {idx}: stale/removed designator {ref!r}")
            if net in STALE_NETS:
                errors.append(f"netlist_spec.csv row {idx}: stale/removed net {net!r}")

            if bom_map and ref not in bom_map:
                errors.append(f"netlist_spec.csv row {idx}: ref {ref!r} not found in bom.csv")

            key = (ref, pin)
            if key in pin_nets:
                prev = pin_nets[key]
                if prev != net:
                    errors.append(
                        f"netlist_spec.csv row {idx}: conflicting net for {ref} pin {pin}: "
                        f"{prev!r} vs {net!r}"
                    )
                else:
                    errors.append(
                        f"netlist_spec.csv row {idx}: duplicate assignment for {ref} pin {pin} ({net!r})"
                    )
            else:
                pin_nets[key] = net

            refs_seen.add(ref)
            nets_seen.add(net)

    for ref in sorted(bom_map.keys() - refs_seen):
        errors.append(f"netlist_spec.csv: BOM component {ref!r} has no pins listed")

    return pin_nets, len(nets_seen)


def _child_val(node: list, tag: str) -> str | None:
    for child in node:
        if isinstance(child, list) and len(child) >= 2 and str(child[0]) == tag:
            return str(child[1])
    return None


def _symbol_props(node: list) -> dict[str, str]:
    props: dict[str, str] = {}
    for child in node:
        if isinstance(child, list) and len(child) >= 3 and str(child[0]) == "property":
            props[str(child[1])] = str(child[2])
    return props


def _iter_atoms(node: list):
    for item in node:
        if isinstance(item, list):
            yield from _iter_atoms(item)
        else:
            yield str(item)


def _contains_stale_token(text: str) -> str | None:
    for tok in STALE_TOKENS:
        if text == tok:
            return tok
        # Match standalone token inside notes/labels without matching substrings like D50.
        pattern = r"(?<![A-Za-z0-9_+])" + re.escape(tok) + r"(?![A-Za-z0-9_])"
        if re.search(pattern, text):
            return tok
    return None


def check_schematics(
    bom_map: dict[str, tuple[str, str]], errors: list[str]
) -> tuple[int, int, int]:
    """Validate kicad/*.kicad_sch against bom.csv.

    Returns (sheet_count, unique_non_power_refs, total_placed_units).
    """
    sch_files = sorted(KICAD_DIR.glob("*.kicad_sch"))
    if not sch_files:
        errors.append(f"no .kicad_sch files found in {KICAD_DIR}")
        return 0, 0, 0

    placed_units: dict[tuple[str, str], str] = {}
    sch_meta: dict[str, tuple[str, str, str]] = {}  # ref -> (value, footprint, sheet)
    total_units = 0

    for sch_path in sch_files:
        try:
            tree = parse_sexp(sch_path.read_text(encoding="utf-8"))
        except Exception as exc:
            errors.append(f"{sch_path.name}: failed to parse s-expression: {exc}")
            continue

        if not tree or str(tree[0]) != "kicad_sch":
            errors.append(f"{sch_path.name}: top-level form is not kicad_sch")
            continue

        # Check all non-lib_symbols top-level nodes for stale designators/nets.
        for child in tree[1:]:
            if not (isinstance(child, list) and child):
                continue
            tag = str(child[0])
            if tag == "lib_symbols":
                continue

            for atom in _iter_atoms(child):
                stale = _contains_stale_token(atom)
                if stale is not None:
                    errors.append(
                        f"{sch_path.name}: stale reference/net {stale!r} found in ({tag} ...): {atom!r}"
                    )

            if tag != "symbol":
                continue

            lib_id = _child_val(child, "lib_id")
            if lib_id is None:
                continue  # Not a placed symbol instance

            props = _symbol_props(child)
            ref = props.get("Reference", "").strip()
            val = props.get("Value", "").strip()
            fp = props.get("Footprint", "").strip()
            unit = _child_val(child, "unit") or "1"
            in_bom = _child_val(child, "in_bom")

            if not ref:
                errors.append(f"{sch_path.name}: placed symbol {lib_id!r} missing Reference")
                continue

            # Ignore power symbols (#PWR*, #FLG*) and non-BOM power flags.
            if ref.startswith("#"):
                continue
            if in_bom == "no":
                errors.append(
                    f"{sch_path.name}: non-power symbol {ref!r} ({lib_id}) has in_bom=no"
                )
                continue

            total_units += 1
            unit_key = (ref, unit)
            if unit_key in placed_units:
                errors.append(
                    f"{sch_path.name}: duplicate placed symbol unit {ref} unit {unit} "
                    f"(already in {placed_units[unit_key]})"
                )
            else:
                placed_units[unit_key] = sch_path.name

            if ref in sch_meta:
                prev_val, prev_fp, prev_sheet = sch_meta[ref]
                if (val, fp) != (prev_val, prev_fp):
                    errors.append(
                        f"{sch_path.name}: multi-unit symbol {ref} unit {unit} metadata "
                        f"({val!r}, {fp!r}) disagrees with {prev_sheet} ({prev_val!r}, {prev_fp!r})"
                    )
            else:
                sch_meta[ref] = (val, fp, sch_path.name)

    sch_refs = set(sch_meta.keys())
    bom_refs = set(bom_map.keys())

    for ref in sorted(bom_refs - sch_refs):
        errors.append(f"schematics: BOM component {ref!r} not placed in any .kicad_sch")
    for ref in sorted(sch_refs - bom_refs):
        errors.append(
            f"schematics: placed component {ref!r} ({sch_meta[ref][2]}) missing from bom.csv"
        )

    for ref in sorted(bom_refs & sch_refs):
        bom_val, bom_fp = bom_map[ref]
        sch_val, sch_fp, sch_sheet = sch_meta[ref]
        if sch_val != bom_val:
            errors.append(
                f"{sch_sheet}: {ref} Value {sch_val!r} != bom.csv {bom_val!r}"
            )
        if sch_fp != bom_fp:
            errors.append(
                f"{sch_sheet}: {ref} Footprint {sch_fp!r} != bom.csv {bom_fp!r}"
            )

    return len(sch_files), len(sch_refs), total_units


def _parse_gpio_expr(expr: str) -> int | None:
    expr = expr.strip()
    m_enum = re.fullmatch(r"GPIO_NUM_([0-9]+)", expr)
    if m_enum:
        return int(m_enum.group(1))
    m_int = re.fullmatch(r"([0-9]+)[uUlL]*", expr)
    if m_int:
        return int(m_int.group(1))
    return None


def check_firmware_pinout(
    pin_nets: dict[tuple[str, str], str], errors: list[str]
) -> int:
    """Cross-check hal_esp32.c & hal.h GPIO definitions against netlist_spec.csv.

    Returns count of verified firmware-to-hardware GPIO mappings.
    """
    if not HAL_C.is_file():
        errors.append(f"missing firmware HAL source: {HAL_C}")
        return 0
    if not HAL_H.is_file():
        errors.append(f"missing app HAL header: {HAL_H}")
        return 0

    hal_c = strip_c_comments(HAL_C.read_text(encoding="utf-8"))
    hal_h = strip_c_comments(HAL_H.read_text(encoding="utf-8"))

    # 1. Parse #define PIN_* and *_GPIO macros in hal_esp32.c.
    fw_macros: dict[str, int] = {}
    for m in re.finditer(
        r"^[ \t]*#[ \t]*define[ \t]+(PIN_[A-Z0-9_]+|[A-Z0-9_]+_GPIO)[ \t]+([^\r\n]+)",
        hal_c,
        flags=re.MULTILINE,
    ):
        name, raw_val = m.group(1), m.group(2).strip()
        gpio = _parse_gpio_expr(raw_val)
        if gpio is None:
            errors.append(f"hal_esp32.c: could not parse GPIO number for #define {name} {raw_val!r}")
            continue
        if name in fw_macros:
            errors.append(f"hal_esp32.c: duplicate #define {name}")
        fw_macros[name] = gpio

    for name in sorted(set(EXPECTED_FW_MACROS) - set(fw_macros)):
        errors.append(f"hal_esp32.c: missing expected GPIO macro {name}")
    for name in sorted(set(fw_macros) - set(EXPECTED_FW_MACROS)):
        errors.append(
            f"hal_esp32.c: unmapped GPIO macro {name}={fw_macros[name]} "
            "(update verify_hardware.py and hardware netlist)"
        )

    # 2. Parse ECZAS_LED_* enum values from hal.h and led_gpio[] from hal_esp32.c.
    led_enum: dict[str, int] = {}
    for m in re.finditer(r"\b(ECZAS_LED_[A-Z0-9_]+)\s*=\s*([0-9]+)\b", hal_h):
        led_enum[m.group(1)] = int(m.group(2))

    for led_name in sorted(set(EXPECTED_LED_NETS) - set(led_enum)):
        errors.append(f"hal.h: missing expected enum {led_name}")

    m_led_arr = re.search(
        r"static\s+const\s+gpio_num_t\s+led_gpio\s*\[\s*(\d+)\s*\]\s*=\s*\{([^}]*)\}",
        hal_c,
        flags=re.DOTALL,
    )
    led_gpios: dict[str, int] = {}
    if not m_led_arr:
        errors.append("hal_esp32.c: could not find led_gpio[] definition")
    else:
        arr_len = int(m_led_arr.group(1))
        entries = [e.strip() for e in m_led_arr.group(2).split(",") if e.strip()]
        if len(entries) != arr_len:
            errors.append(
                f"hal_esp32.c: led_gpio[{arr_len}] has {len(entries)} entries"
            )
        if entries and entries[0] != "GPIO_NUM_NC":
            errors.append(f"hal_esp32.c: led_gpio[0] expected GPIO_NUM_NC, got {entries[0]!r}")
        for led_name, idx in sorted(led_enum.items(), key=lambda kv: kv[1]):
            if led_name not in EXPECTED_LED_NETS:
                errors.append(f"hal.h: unmapped LED enum {led_name}={idx}")
                continue
            if idx < 0 or idx >= len(entries):
                errors.append(f"hal_esp32.c: led_gpio index {idx} ({led_name}) out of range")
                continue
            gpio = _parse_gpio_expr(entries[idx])
            if gpio is None:
                errors.append(
                    f"hal_esp32.c: could not parse led_gpio[{idx}] ({led_name}): {entries[idx]!r}"
                )
            else:
                led_gpios[led_name] = gpio

    # Verify PIN_LED4 agrees with led_gpio[ECZAS_LED_PPS].
    if "PIN_LED4" in fw_macros and "ECZAS_LED_PPS" in led_gpios:
        if fw_macros["PIN_LED4"] != led_gpios["ECZAS_LED_PPS"]:
            errors.append(
                f"hal_esp32.c: PIN_LED4 ({fw_macros['PIN_LED4']}) != "
                f"led_gpio[ECZAS_LED_PPS] ({led_gpios['ECZAS_LED_PPS']})"
            )

    # 3. Verify gpio_setup() configures exactly {LED1..LED4, PIN_PPS}.
    m_setup = re.search(
        r"static\s+void\s+gpio_setup\s*\(\s*void\s*\)\s*\{(.*?)\n\}",
        hal_c,
        flags=re.DOTALL,
    )
    if not m_setup:
        errors.append("hal_esp32.c: could not find gpio_setup()")
    else:
        setup_pins = {
            int(m.group(1))
            for m in re.finditer(r"pins\[\d+\]\s*=\s*GPIO_NUM_(\d+)\s*;", m_setup.group(1))
        }
        expected_out = set(led_gpios.values())
        if "PIN_PPS" in fw_macros:
            expected_out.add(fw_macros["PIN_PPS"])
        if setup_pins != expected_out:
            errors.append(
                f"hal_esp32.c: gpio_setup() pins {sorted(setup_pins)} != "
                f"expected output pins {sorted(expected_out)}"
            )

    # 4. Verify ADC_CHANNEL_N in hal_esp32.c matches PIN_ADC on ESP32 ADC1.
    adc_channels = {int(m.group(1)) for m in re.finditer(r"\bADC_CHANNEL_(\d+)\b", hal_c)}
    if len(adc_channels) != 1:
        errors.append(f"hal_esp32.c: expected exactly 1 ADC_CHANNEL_N, found {sorted(adc_channels)}")
    elif "PIN_ADC" in fw_macros:
        ch = next(iter(adc_channels))
        ch_gpio = ESP32_ADC1_CH_TO_GPIO.get(ch)
        if ch_gpio != fw_macros["PIN_ADC"]:
            errors.append(
                f"hal_esp32.c: ADC_CHANNEL_{ch} maps to GPIO{ch_gpio}, "
                f"but PIN_ADC is GPIO{fw_macros['PIN_ADC']}"
            )

    # 5. Cross-check every firmware signal against J3/J4 in netlist_spec.csv.
    fw_signals: list[tuple[str, int, str]] = []
    for name, expected_net in sorted(EXPECTED_FW_MACROS.items()):
        if name in fw_macros:
            fw_signals.append((name, fw_macros[name], expected_net))
    for led_name, expected_net in sorted(EXPECTED_LED_NETS.items()):
        if led_name in led_gpios:
            fw_signals.append((f"led_gpio[{led_name}]", led_gpios[led_name], expected_net))

    claimed_header_pins: set[tuple[str, str]] = set()
    for sig_label, gpio, expected_net in fw_signals:
        if gpio in FORBIDDEN_MCU_GPIOS:
            errors.append(
                f"firmware/hardware: {sig_label} uses forbidden strapping/flash GPIO{gpio}"
            )
        hdr_pin = GPIO_TO_HEADER_PIN.get(gpio)
        if hdr_pin is None:
            errors.append(
                f"firmware/hardware: {sig_label} GPIO{gpio} is not on ESP32-DevKitC J3/J4"
            )
            continue
        actual_net = pin_nets.get(hdr_pin)
        if actual_net is None:
            errors.append(
                f"firmware/hardware: {sig_label} (GPIO{gpio} = {hdr_pin[0]} pin {hdr_pin[1]}) "
                f"is unconnected in netlist_spec.csv (expected {expected_net!r})"
            )
            continue
        if actual_net != expected_net:
            errors.append(
                f"firmware/hardware: {sig_label} (GPIO{gpio} = {hdr_pin[0]} pin {hdr_pin[1]}) "
                f"connected to {actual_net!r} in netlist_spec.csv, expected {expected_net!r}"
            )
            continue
        claimed_header_pins.add(hdr_pin)

    # 6. Check all J3/J4 wired pins in netlist_spec.csv: power pins valid, no orphaned GPIOs.
    for (ref, pin), net in sorted(pin_nets.items()):
        if ref not in ("J3", "J4"):
            continue
        pin_role = DEVKIT_PINOUT.get((ref, pin))
        if pin_role is None:
            errors.append(f"netlist_spec.csv: unknown DevKit header pin {ref} pin {pin} ({net!r})")
            continue
        if isinstance(pin_role, str):
            # Power / EN / 3V3 pin
            if pin_role in ("GND", "+5V"):
                if net != pin_role:
                    errors.append(
                        f"netlist_spec.csv: {ref} pin {pin} is {pin_role} on DevKitC, "
                        f"but wired to {net!r}"
                    )
            else:
                errors.append(
                    f"netlist_spec.csv: DevKitC {ref} pin {pin} ({pin_role}) must remain NC, "
                    f"but is wired to {net!r}"
                )
        else:
            if pin_role in FORBIDDEN_MCU_GPIOS:
                errors.append(
                    f"netlist_spec.csv: forbidden strapping/flash GPIO{pin_role} "
                    f"({ref} pin {pin}) is wired to {net!r}"
                )
            if (ref, pin) not in claimed_header_pins:
                errors.append(
                    f"netlist_spec.csv: MCU GPIO{pin_role} ({ref} pin {pin}, net {net!r}) "
                    "is wired on hardware but not mapped in firmware hal_esp32.c"
                )

    return len(claimed_header_pins)


def main() -> int:
    errors: list[str] = []

    bom_map, bom_rows = check_bom(errors)
    pin_nets, net_count = check_netlist(bom_map, errors)
    sch_files, sch_refs, sch_units = check_schematics(bom_map, errors)
    gpio_count = check_firmware_pinout(pin_nets, errors)

    if errors:
        print(f"HARDWARE VERIFICATION FAILED ({len(errors)} error(s)):", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print("Hardware verification PASSED:")
    print(f"  BOM:        {len(bom_map)} components across {bom_rows} rows (bom.csv)")
    print(f"  Netlist:    {len(pin_nets)} pin connections across {net_count} nets (netlist_spec.csv)")
    print(
        f"  Schematics: {sch_refs} components ({sch_units} placed units) across "
        f"{sch_files} sheets (kicad/*.kicad_sch)"
    )
    print(
        f"  Firmware:   {gpio_count} MCU signal GPIOs cross-checked "
        "(hal_esp32.c + hal.h <-> J3/J4)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
