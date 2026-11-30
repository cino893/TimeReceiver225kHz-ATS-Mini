#!/usr/bin/env python3
"""Generate the KiCad 8 schematic for the e-CzasPL ferrite receiver.

The netlist is plan section 5.8. Symbols come from the KiCad 8 standard
library and are embedded in lib_symbols. ESP32-DevKitC V4 is two
Conn_01x19 headers (schematic J3 = Espressif J2, J4 = Espressif J3).
"""

from __future__ import annotations

import json
import re
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
KICAD = HERE / "kicad"
SYM_DIR = Path("/usr/share/kicad/symbols")
PROJECT = "esp32_eczas_ferrite"
NS = uuid.UUID("c0ffee00-ec2a-45b0-9a11-225000000001")
STUB = 5.08

LIBS = {
    "Device": SYM_DIR / "Device.kicad_sym",
    "Connector": SYM_DIR / "Connector.kicad_sym",
    "Connector_Generic": SYM_DIR / "Connector_Generic.kicad_sym",
    "Analog_Switch": SYM_DIR / "Analog_Switch.kicad_sym",
    "Amplifier_Operational": SYM_DIR / "Amplifier_Operational.kicad_sym",
    "Transistor_FET": SYM_DIR / "Transistor_FET.kicad_sym",
    "Regulator_Linear": SYM_DIR / "Regulator_Linear.kicad_sym",
    "power": SYM_DIR / "power.kicad_sym",
}

FP_R = "Resistor_SMD:R_0805_2012Metric"
FP_C = "Capacitor_SMD:C_0805_2012Metric"
FP_CP10 = "Capacitor_SMD:CP_Elec_6.3x5.4"
FP_CP100 = "Capacitor_SMD:CP_Elec_10x10"
FP_L = "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical"
FP_FB = "Inductor_SMD:L_0805_2012Metric"
FP_CT = "Capacitor_SMD:C_Trimmer_Murata_TZC3"
FP_SOT = "Package_TO_SOT_SMD:SOT-23"
FP_SO8 = "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm"
FP_SO16 = "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm"
FP_LED = "LED_SMD:LED_0805_2012Metric"
FP_RV = "Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical"
FP_J3 = "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical"
FP_J4 = "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical"
FP_J19 = "Connector_PinHeader_2.54mm:PinHeader_1x19_P2.54mm_Vertical"
FP_TP = "TestPoint:TestPoint_Pad_D1.5mm"

# Espressif user guide (header tables J2 and J3). Pin 1 is the antenna end.
# https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html
DEVKIT_J2 = [
    (1, "3V3", "+3V3D"),
    (2, "EN", None),
    (3, "VP/GPIO36", None),
    (4, "VN/GPIO39", None),
    (5, "IO34", "ADC_IN"),
    (6, "IO35", None),
    (7, "IO32", None),
    (8, "IO33", None),
    (9, "IO25", None),
    (10, "IO26", "LED_PPS"),
    (11, "IO27", None),
    (12, "IO14", None),
    (13, "IO12", None),
    (14, "GND", "GND"),
    (15, "IO13", None),
    (16, "D2/GPIO9", None),
    (17, "D3/GPIO10", None),
    (18, "CMD/GPIO11", None),
    (19, "5V", "+5V"),
]
DEVKIT_J3 = [
    (1, "GND", "GND"),
    (2, "IO23", "PPS_ESP"),
    (3, "IO22", "LED_DCD"),
    (4, "TX/GPIO1", None),
    (5, "RX/GPIO3", None),
    (6, "IO21", "LED_FRM"),
    (7, "GND", "GND"),
    (8, "IO19", "LED_FIX"),
    (9, "IO18", "LO_ESP"),
    (10, "IO5", None),
    (11, "IO17", "NMEA_TX"),
    (12, "IO16", "NMEA_RX"),
    (13, "IO4", None),
    (14, "IO0", None),
    (15, "IO2", None),
    (16, "IO15", None),
    (17, "D1/GPIO8", None),
    (18, "D0/GPIO7", None),
    (19, "CLK/GPIO6", None),
]

PAPER_MM = {
    "A4": (297.0, 210.0),
    "A3": (420.0, 297.0),
    "A2": (594.0, 420.0),
    "A1": (841.0, 594.0),
    "A0": (1189.0, 841.0),
}
SHEET_PAPER = {"ROOT": "A2", "HEAD": "A2", "MAIN": "A0"}

# Symbol Y is up, sheet Y is down. KiCad angle is a CCW rotation in symbol
# space followed by the Y flip. Measured with kicad-cli 8.0.9 on Device:R
# (pins on Y) and Device:LED (pins on X). x' = a*x + b*y, y' = c*x + d*y.
MAT = {
    0: (1, 0, 0, -1),
    90: (0, -1, -1, 0),
    180: (-1, 0, 0, 1),
    270: (0, 1, 1, 0),
}
ANGLE_VEC = {0: (1, 0), 90: (0, 1), 180: (-1, 0), 270: (0, -1)}
UNIT_RE = re.compile(r"^(.*)_(\d+)_(\d+)$")

NOTES = [
    "e-CzasPL 225 kHz receiver, variant A. Sheets HEAD and MAIN.",
    "Blocks: HEAD, RF, MIX, AF, PWR, MCU, OUT.",
    "Values, references and net names are plan section 5.8. This drawing does not redesign the circuit.",
    "",
    "R11 = 0 ohm above 100 dBuV/m",
    "",
    "Layout rules (plan 5.9):",
    "1. Head >= 0.5 m from the ESP32 and from power supplies. Shielded 3-wire cable; shield = GND at both ends.",
    "2. Continuous ground (bottom side or a rail). Analog ground star at U4. LED and ESP32 current do not",
    "   return through the ground of U1-U3.",
    "3. LO path (GPIO18 -> R15 -> U2 pin 11) as short as possible, away from U1 and SIG_IN. R15 at the ESP32.",
    "4. Each IC has 100 nF next to its supply pins. Decouple VREF at U1 and at U3.",
    "5. C1, C2, C13, C14 in C0G/NP0 (or film or mica).",
    "6. Wi-Fi and Bluetooth on the ESP32 are off in firmware (no TX bursts near the analog path).",
    "7. Above 100 dBuV/m: R11 = 0 ohm.",
    "8. Rod perpendicular to the bearing of Solec Kujawski. No metal parts along the rod.",
    "",
    "L to C (plan 5.2). C_tot = 1/((2*pi*225 kHz)^2*L). Stray about 10 pF.",
    "Fixed C is C1+C2 with the trimmer centered (~15 pF) and 10 pF of stray.",
    "L mH | C_tot pF | C fixed (C1+C2)",
    "1.0   | 500.4    | 475 (for example 470p + 4.7p)",
    "1.2   | 417.0    | 392 (390p)",
    "1.5   | 333.6    | 309 (270p + 39p)   nominal, C1=270p and C2=39p",
    "1.8   | 278.0    | 253 (220p + 33p)",
    "2.2   | 227.4    | 202 (180p + 22p)",
    "L = 1.5 mH example: 270 + 39 + (5 to 30) + 10 pF = 324 to 349 pF, tune 228.3 to 220.0 kHz.",
    "Tune CT1 for maximum adc_rms or cnr_dB on the STS line, or for a 225 kHz peak on TP1 (RF_AMP).",
    "",
    "Expected levels (plan 5.7). Rod ~0.8 cm^2, mu_rod ~30, N ~180, h_eff ~1.9 mm, Q = 60.",
    "Point                     | 70 dBuV/m   | 78 dBuV/m   | 90 dBuV/m",
    "Induced EMF               | 6.0 uV      | 15 uV       | 60 uV",
    "LC tank (x Q)             | 0.36 mV rms | 0.90 mV     | 3.6 mV",
    "Head output (x 0.85)      | 0.31 mV     | 0.77 mV     | 3.0 mV",
    "RF_AMP (x 11)             | 3.4 mV      | 8.4 mV      | 33 mV",
    "IF after mixer (x 0.637)  | 2.1 mV      | 5.4 mV      | 21 mV",
    "After MFB (x 10.5)        | 22 mV       | 56 mV       | 222 mV",
    "U3B gain for 280 mV rms   | 12.7        | 5.0         | 1.26",
    "RV1 spans about 1.47 to 23.7 and covers that range. Antenna numbers are +/- 6 dB.",
    "Set RV1 for 0.8 V peak-to-peak (about 280 mV rms) at the ADC, using STS adc_min / adc_max.",
    "",
    "ESP32-DevKitC V4 is two Conn_01x19 headers, not a custom MCU symbol.",
    "J3 = Espressif header J2 (pin 1 = 3V3). J4 = Espressif header J3 (pin 1 = GND).",
    "Pin 1 is the antenna end. The USB connector is at the other end.",
    "User guide: https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html",
]

REQUIRED_NETS = {
    "ANT_HOT", "GND", "HEAD_VD", "HEAD_SRC", "HEAD_OUT", "+5V_HEAD",
    "+5V", "+5V_F", "SIG_IN", "+3V3A", "+3V3D", "VREF",
    "U1A_INP", "U1A_INM", "RF_AMP", "RF_G", "U1B_INM", "RF_INV",
    "LO", "LO_ESP", "MIX_OUT",
    "BP_N1", "BP_INM", "BP_OUT", "U3B_INM", "AF_FB", "AF_OUT", "ADC_IN",
    "PPS_ESP", "PPS_OUT", "NMEA_TX", "NMEA_RX",
    "LED_FRM", "LED_DCD", "LED_FIX", "LED_PPS",
    "LED_FRM_A", "LED_DCD_A", "LED_FIX_A", "LED_PPS_A", "LED_PWR_A",
}
EXPECTED_REFS = """
L1 C1 C2 CT1 Q1 R1 R2 C3 C4 C5 R3 J1
J2 FB1 C20 C21 R20 C22 U4 C23 C24 C25 R21 R22 C26 C27
C10 R10 U1 R11 R12 C11 R13 R14 C28 U2 C29 R15
U3 R17 R19 C13 C14 R18 R23 R24 RV1 C15 C30 R25 C16
J3 J4 R26 J5 R30 D1 R31 D2 R32 D3 R33 D4 R34 D5
TP1 TP2 TP3 TP4
""".split()


class Q(str):
    """A string that was quoted in a KiCad s-expression."""


def uid(key: str) -> str:
    return str(uuid.uuid5(NS, "esp32-eczas-ferrite:" + key))


ROOT_UUID = uid("root-file")
HEAD_FILE = uid("file-head")
MAIN_FILE = uid("file-main")
HEAD_SHEET = uid("sheet-head")
MAIN_SHEET = uid("sheet-main")
SHEET_UUID = {"HEAD": HEAD_SHEET, "MAIN": MAIN_SHEET}


def G(n: float) -> float:
    return round(float(n) * 1.27, 2)


def fmt(n: float) -> str:
    value = round(float(n), 2)
    if abs(value) < 0.001:
        return "0"
    if abs(value - round(value)) < 0.001:
        return str(int(round(value)))
    text = f"{value:.2f}"
    if text.endswith("0"):
        text = text[:-1]
    return text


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
            buf: list[str] = []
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
            raise SystemExit("s-expression: expected '('")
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
        raise SystemExit("s-expression: trailing tokens")
    return tree


def emit_atom(node) -> str:
    if isinstance(node, Q):
        text = str(node).replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
        return f'"{text}"'
    return str(node)


def dumps(node, indent: int = 0) -> str:
    pad = "\t" * indent
    if not isinstance(node, list):
        return pad + emit_atom(node)
    nested = any(isinstance(child, list) for child in node)
    if not nested:
        inner = " ".join(emit_atom(child) for child in node)
        return f"{pad}({inner})"
    lines = [f"{pad}({emit_atom(node[0])}"]
    for child in node[1:]:
        if isinstance(child, list):
            lines.append(dumps(child, indent + 1))
        else:
            lines.append(f"{pad}\t{emit_atom(child)}")
    lines.append(f"{pad})")
    return "\n".join(lines)


def extract_symbol(path: Path, name: str) -> str:
    data = path.read_text(encoding="utf-8")
    needle = f'\n\t(symbol "{name}"'
    start = data.find(needle)
    if start < 0:
        raise SystemExit(f"symbol {name} not found in {path}")
    paren = data.find("(", start)
    depth = 0
    i = paren
    while i < len(data):
        c = data[i]
        if c == '"':
            i += 1
            while i < len(data):
                if data[i] == "\\":
                    i += 2
                    continue
                if data[i] == '"':
                    i += 1
                    break
                i += 1
            continue
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return data[paren : i + 1]
        i += 1
    raise SystemExit(f"unbalanced symbol {name}")


_FLAT: dict[tuple[str, str], list] = {}


def _child(node, name: str):
    for item in node:
        if isinstance(item, list) and item and str(item[0]) == name:
            return item
    return None


def get_flat(lib: str, name: str) -> list:
    key = (lib, name)
    if key in _FLAT:
        return _FLAT[key]
    raw = parse(extract_symbol(LIBS[lib], name))
    extends = _child(raw, "extends")
    if extends is None:
        _FLAT[key] = raw
        return raw
    parent = get_flat(lib, str(extends[1]))
    parent_name = str(parent[1])
    merged = _merge(parent, raw, parent_name, name)
    _FLAT[key] = merged
    return merged


def _merge(parent: list, child: list, parent_name: str, child_name: str) -> list:
    import copy

    parent = copy.deepcopy(parent)
    props: dict[str, list] = {}
    order: list[str] = []
    others = []
    subs = []
    for item in parent[2:]:
        if isinstance(item, list) and item and str(item[0]) == "property":
            props[str(item[1])] = item
            order.append(str(item[1]))
        elif isinstance(item, list) and item and str(item[0]) == "symbol":
            subs.append(item)
        elif isinstance(item, list) and item and str(item[0]) == "extends":
            continue
        else:
            others.append(item)
    child_props: dict[str, list] = {}
    for item in child[2:]:
        if isinstance(item, list) and item and str(item[0]) == "property":
            child_props[str(item[1])] = item
    new: list = ["symbol", Q(child_name)]
    new.extend(others)
    for prop_name in order:
        new.append(child_props.get(prop_name, props[prop_name]))
    for prop_name, node in child_props.items():
        if prop_name not in props:
            new.append(node)
    for sub in subs:
        sub = copy.deepcopy(sub)
        label = str(sub[1])
        prefix = parent_name + "_"
        if not label.startswith(prefix):
            raise SystemExit(f"subsymbol {label} does not belong to {parent_name}")
        sub[1] = Q(child_name + label[len(parent_name) :])
        new.append(sub)
    return new


def load_symbol(lib_id: str) -> list:
    import copy

    lib, name = lib_id.split(":", 1)
    symbol = copy.deepcopy(get_flat(lib, name))
    # PWR_FLAG keeps the library (power) attribute. KiCad treats that name
    # as a flag and does not rename the net to PWR_FLAG. Rewriting the
    # symbol makes ERC report that the library copy was modified.
    symbol[1] = Q(lib_id)
    return symbol


def symbol_pins(symbol: list) -> list[dict]:
    found: list[dict] = []

    def walk(node, unit: int) -> None:
        if isinstance(node, list) and node and str(node[0]) == "pin":
            found.append(_parse_pin(node, unit))
            return
        next_unit = unit
        if isinstance(node, list) and node and str(node[0]) == "symbol" and len(node) > 1:
            match = UNIT_RE.match(str(node[1]))
            if match:
                next_unit = int(match.group(2))
        if isinstance(node, list):
            for child in node:
                if isinstance(child, list):
                    walk(child, next_unit)

    walk(symbol, 0)
    return found


def _parse_pin(node: list, unit: int) -> dict:
    at = _child(node, "at")
    number = _child(node, "number")
    name = _child(node, "name")
    if at is None or number is None:
        raise SystemExit(f"pin without at/number: {node[:4]}")
    return {
        "unit": unit,
        "num": str(number[1]),
        "name": "" if name is None else str(name[1]),
        "x": float(at[1]),
        "y": float(at[2]),
        "ang": float(at[3]),
        "etype": str(node[1]),
    }


def pins_for_unit(pins: list[dict], unit: int) -> list[dict]:
    return [pin for pin in pins if pin["unit"] == unit or (pin["unit"] == 0 and unit > 0)]


def symbol_units(pins: list[dict]) -> list[int]:
    units = sorted({pin["unit"] for pin in pins if pin["unit"] > 0})
    return units or [1]


def xform(x: float, y: float, rot: int) -> tuple[float, float]:
    a, b, c, d = MAT[rot]
    return (a * x + b * y, c * x + d * y)


def pin_world(origin: tuple[float, float], rot: int, pin: dict) -> tuple[float, float]:
    dx, dy = xform(pin["x"], pin["y"], rot)
    return (round(origin[0] + dx, 2), round(origin[1] + dy, 2))


def outward(rot: int, angle: float) -> tuple[int, int]:
    ix, iy = ANGLE_VEC[int(round(angle)) % 360]
    ox, oy = xform(-ix, -iy, rot)
    result = (int(round(ox)), int(round(oy)))
    if result not in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        raise SystemExit(f"outward {result} rot {rot} angle {angle}")
    return result


def self_check_transform() -> None:
    pin1 = {"x": 0.0, "y": 3.81, "ang": 270.0}
    pin2 = {"x": 0.0, "y": -3.81, "ang": 90.0}
    if pin_world((100, 100), 0, pin1) != (100.0, 96.19):
        raise SystemExit("transform rot 0 pin 1")
    if pin_world((100, 100), 0, pin2) != (100.0, 103.81):
        raise SystemExit("transform rot 0 pin 2")
    if pin_world((100, 100), 90, pin1) != (96.19, 100.0):
        raise SystemExit("transform rot 90 pin 1")
    if pin_world((100, 100), 270, pin1) != (103.81, 100.0):
        raise SystemExit("transform rot 270 pin 1")
    # LED pin 1 is the cathode, on the symbol's -X side. At rot 90 it is below.
    cathode = {"x": -3.81, "y": 0.0, "ang": 0.0}
    if pin_world((100, 100), 90, cathode) != (100.0, 103.81):
        raise SystemExit("transform rot 90 LED cathode")
    if outward(0, 270) != (0, -1):
        raise SystemExit("outward resistor pin 1")
    if outward(90, 180) != (0, -1):
        raise SystemExit("outward LED anode")
    if outward(90, 0) != (0, 1):
        raise SystemExit("outward LED cathode")


def part(ref, lib_id, value, fp, sheet, g, pins, rot=0, notes=None, bom=True, fields=None):
    return {
        "ref": ref,
        "id": lib_id,
        "value": value,
        "fp": fp,
        "sheet": sheet,
        "bom": bom,
        "fields": fields,
        "notes": notes or {},
        "units": [{
            "u": 1,
            "g": g,
            "rot": rot,
            "pins": {str(key): net for key, net in pins.items()},
        }],
    }


def multi(ref, lib_id, value, fp, sheet, units, fields=None):
    return {
        "ref": ref,
        "id": lib_id,
        "value": value,
        "fp": fp,
        "sheet": sheet,
        "bom": True,
        "fields": fields,
        "notes": {},
        "units": [{
            "u": unit,
            "g": g,
            "rot": rot,
            "pins": {str(key): net for key, net in pins.items()},
        } for unit, g, rot, pins in units],
    }


def devkit(ref, value, g, rows):
    pins = {str(number): net for number, _name, net in rows}
    notes = {str(number): name for number, name, _net in rows}
    return part(ref, "Connector_Generic:Conn_01x19", value, FP_J19, "MAIN", g, pins, notes=notes)


def build_parts() -> list[dict]:
    r = lambda ref, value, sheet, g, a, b: part(ref, "Device:R", value, FP_R, sheet, g, {"1": a, "2": b})
    c = lambda ref, value, sheet, g, a, b: part(ref, "Device:C", value, FP_C, sheet, g, {"1": a, "2": b})
    cp10 = lambda ref, value, sheet, g, a, b: part(
        ref, "Device:C_Polarized", value, FP_CP10, sheet, g, {"1": a, "2": b}
    )
    cp100 = lambda ref, value, sheet, g, a, b: part(
        ref, "Device:C_Polarized", value, FP_CP100, sheet, g, {"1": a, "2": b}
    )
    parts = [
        part("L1", "Device:L", "DCF ~1.5mH", FP_L, "HEAD", (24, 55), {"1": "ANT_HOT", "2": "GND"}),
        c("C1", "270p C0G", "HEAD", (48, 55), "ANT_HOT", "GND"),
        c("C2", "39p C0G", "HEAD", (72, 55), "ANT_HOT", "GND"),
        part("CT1", "Device:C_Variable", "5-30p", FP_CT, "HEAD", (96, 55), {"1": "ANT_HOT", "2": "GND"}),
        part("Q1", "Transistor_FET:BF545A", "BF545A", FP_SOT, "HEAD", (130, 75),
             {"1": "HEAD_SRC", "2": "HEAD_VD", "3": "ANT_HOT"}),
        r("R2", "100R", "HEAD", (164, 48), "+5V_HEAD", "HEAD_VD"),
        c("C3", "100n", "HEAD", (190, 48), "HEAD_VD", "GND"),
        cp10("C4", "10u", "HEAD", (216, 48), "HEAD_VD", "GND"),
        r("R1", "2k2", "HEAD", (164, 108), "HEAD_SRC", "GND"),
        c("C5", "100n", "HEAD", (194, 108), "HEAD_SRC", "HEAD_OUT"),
        r("R3", "100k", "HEAD", (224, 108), "HEAD_OUT", "GND"),
        part("J1", "Connector_Generic:Conn_01x03", "1x3", FP_J3, "HEAD", (270, 80),
             {"1": "+5V_HEAD", "2": "HEAD_OUT", "3": "GND"}),
        part("J2", "Connector_Generic:Conn_01x03", "1x3", FP_J3, "MAIN", (28, 42),
             {"1": "+5V_HEAD", "2": "SIG_IN", "3": "GND"}),
        part("FB1", "Device:FerriteBead", "600R@100MHz", FP_FB, "MAIN", (58, 36), {"1": "+5V", "2": "+5V_F"}),
        cp100("C20", "100u/10V", "MAIN", (84, 36), "+5V_F", "GND"),
        c("C21", "100n", "MAIN", (110, 36), "+5V_F", "GND"),
        c("C23", "1u", "MAIN", (136, 36), "+5V_F", "GND"),
        r("R20", "47R", "MAIN", (166, 36), "+5V_F", "+5V_HEAD"),
        cp100("C22", "100u/10V", "MAIN", (166, 82), "+5V_HEAD", "GND"),
        part("U4", "Regulator_Linear:MCP1700x-330xxTT", "MCP1700-3302E", FP_SOT, "MAIN", (72, 108),
             {"1": "GND", "2": "+3V3A", "3": "+5V_F"}, fields="above"),
        c("C24", "1u", "MAIN", (118, 96), "+3V3A", "GND"),
        cp10("C25", "10u", "MAIN", (144, 96), "+3V3A", "GND"),
        r("R21", "10k", "MAIN", (58, 156), "+3V3A", "VREF"),
        r("R22", "10k", "MAIN", (84, 156), "VREF", "GND"),
        cp10("C26", "10u", "MAIN", (112, 156), "VREF", "GND"),
        c("C27", "100n", "MAIN", (140, 156), "VREF", "GND"),
        part("#FLG1", "power:PWR_FLAG", "PWR_FLAG", "", "MAIN", (28, 100), {"1": "+5V_F"}, bom=False),
        part("#FLG2", "power:PWR_FLAG", "PWR_FLAG", "", "MAIN", (28, 140), {"1": "GND"}, bom=False),
        c("C10", "100n", "MAIN", (230, 42), "SIG_IN", "U1A_INP"),
        r("R10", "100k", "MAIN", (258, 42), "U1A_INP", "VREF"),
        multi("U1", "Amplifier_Operational:MCP6022", "MCP6022", FP_SO8, "MAIN", [
            (1, (322, 60), 0, {"1": "RF_AMP", "2": "U1A_INM", "3": "U1A_INP"}),
            (2, (322, 128), 0, {"5": "VREF", "6": "U1B_INM", "7": "RF_INV"}),
            (3, (322, 180), 0, {"8": "+3V3A", "4": "GND"}),
        ]),
        r("R11", "10k", "MAIN", (378, 42), "RF_AMP", "U1A_INM"),
        r("R12", "1k", "MAIN", (404, 42), "U1A_INM", "RF_G"),
        c("C11", "1u", "MAIN", (404, 84), "RF_G", "GND"),
        r("R13", "10k", "MAIN", (378, 116), "RF_AMP", "U1B_INM"),
        r("R14", "10k", "MAIN", (404, 116), "U1B_INM", "RF_INV"),
        c("C28", "100n", "MAIN", (378, 172), "+3V3A", "GND"),
        part("TP1", "Connector:TestPoint", "testpoint", FP_TP, "MAIN", (404, 150), {"1": "RF_AMP"}),
        part("U2", "Analog_Switch:CD4053B", "74HC4053", FP_SO16, "MAIN", (500, 100), {
            "1": "GND", "2": "GND", "3": "GND", "4": "GND", "5": "GND",
            "6": "GND", "7": "GND", "8": "GND", "9": "GND", "10": "GND",
            "11": "LO", "12": "RF_AMP", "13": "RF_INV", "14": "MIX_OUT",
            "15": "GND", "16": "+3V3A",
        }, fields="below"),
        r("R15", "100R", "MAIN", (590, 55), "LO_ESP", "LO"),
        c("C29", "100n", "MAIN", (590, 100), "+3V3A", "GND"),
        part("TP2", "Connector:TestPoint", "testpoint", FP_TP, "MAIN", (590, 145), {"1": "LO"}),
        multi("U3", "Amplifier_Operational:MCP6022", "MCP6022", FP_SO8, "MAIN", [
            (1, (55, 250), 0, {"1": "BP_OUT", "2": "BP_INM", "3": "VREF"}),
            (2, (240, 260), 0, {"5": "BP_OUT", "6": "U3B_INM", "7": "AF_OUT"}),
            (3, (55, 340), 0, {"8": "+3V3A", "4": "GND"}),
        ]),
        r("R17", "3k9", "MAIN", (120, 230), "MIX_OUT", "BP_N1"),
        r("R19", "16k", "MAIN", (148, 230), "BP_N1", "VREF"),
        c("C13", "10n C0G", "MAIN", (120, 272), "BP_N1", "BP_INM"),
        c("C14", "10n C0G", "MAIN", (148, 272), "BP_N1", "BP_OUT"),
        r("R18", "82k", "MAIN", (180, 255), "BP_OUT", "BP_INM"),
        r("R23", "4k7", "MAIN", (300, 236), "U3B_INM", "VREF"),
        r("R24", "2k2", "MAIN", (328, 236), "U3B_INM", "AF_FB"),
        part("RV1", "Device:R_Potentiometer", "100k", FP_RV, "MAIN", (328, 286),
             {"1": "AF_FB", "2": "AF_OUT", "3": "AF_OUT"}, fields="above"),
        c("C15", "470p", "MAIN", (300, 286), "U3B_INM", "AF_OUT"),
        r("R25", "1k", "MAIN", (370, 260), "AF_OUT", "ADC_IN"),
        c("C16", "10n", "MAIN", (370, 306), "ADC_IN", "GND"),
        c("C30", "100n", "MAIN", (120, 340), "+3V3A", "GND"),
        part("TP3", "Connector:TestPoint", "testpoint", FP_TP, "MAIN", (180, 320), {"1": "AF_OUT"}),
        part("TP4", "Connector:TestPoint", "testpoint", FP_TP, "MAIN", (55, 390), {"1": "GND"}),
        devkit("J3", "DevKitC J2", (470, 350), DEVKIT_J2),
        devkit("J4", "DevKitC J3", (575, 350), DEVKIT_J3),
        r("R26", "100R", "MAIN", (680, 250), "PPS_ESP", "PPS_OUT"),
        part("J5", "Connector_Generic:Conn_01x04", "1x4", FP_J4, "MAIN", (760, 250),
             {"1": "GND", "2": "NMEA_TX", "3": "PPS_OUT", "4": "NMEA_RX"}),
        r("R30", "470R", "MAIN", (680, 300), "LED_FRM", "LED_FRM_A"),
        part("D1", "Device:LED", "orange", FP_LED, "MAIN", (740, 300),
             {"1": "GND", "2": "LED_FRM_A"}, rot=90),
        r("R31", "100R", "MAIN", (680, 334), "LED_DCD", "LED_DCD_A"),
        part("D2", "Device:LED", "blue", FP_LED, "MAIN", (740, 334),
             {"1": "GND", "2": "LED_DCD_A"}, rot=90),
        r("R32", "470R", "MAIN", (680, 368), "LED_FIX", "LED_FIX_A"),
        part("D3", "Device:LED", "green", FP_LED, "MAIN", (740, 368),
             {"1": "GND", "2": "LED_FIX_A"}, rot=90),
        r("R33", "470R", "MAIN", (680, 402), "LED_PPS", "LED_PPS_A"),
        part("D4", "Device:LED", "yellow", FP_LED, "MAIN", (740, 402),
             {"1": "GND", "2": "LED_PPS_A"}, rot=90),
        r("R34", "1k", "MAIN", (680, 436), "+3V3D", "LED_PWR_A"),
        part("D5", "Device:LED", "red", FP_LED, "MAIN", (740, 436),
             {"1": "GND", "2": "LED_PWR_A"}, rot=90),
    ]
    return parts


def load_all(parts: list[dict]) -> dict[str, dict]:
    symbols = {}
    for item in parts:
        lib_id = item["id"]
        if lib_id in symbols:
            continue
        symbol = load_symbol(lib_id)
        pins = symbol_pins(symbol)
        symbols[lib_id] = {"sexp": symbol, "pins": pins, "units": symbol_units(pins)}
    return symbols


def placements(parts: list[dict], symbols: dict[str, dict]) -> list[dict]:
    records = []
    for item in parts:
        info = symbols[item["id"]]
        placed = {unit["u"] for unit in item["units"]}
        if placed != set(info["units"]):
            raise SystemExit(f"{item['ref']} units {sorted(placed)} != symbol {info['units']}")
        for unit in item["units"]:
            origin = (G(unit["g"][0]), G(unit["g"][1]))
            expected = {pin["num"] for pin in pins_for_unit(info["pins"], unit["u"])}
            if expected != set(unit["pins"]):
                raise SystemExit(
                    f"{item['ref']} unit {unit['u']} pins {sorted(expected)} != {sorted(unit['pins'])}"
                )
            drawn = []
            for pin in pins_for_unit(info["pins"], unit["u"]):
                world = pin_world(origin, unit["rot"], pin)
                direction = outward(unit["rot"], pin["ang"])
                end = (
                    round(world[0] + direction[0] * STUB, 2),
                    round(world[1] + direction[1] * STUB, 2),
                )
                drawn.append({
                    "num": pin["num"],
                    "name": pin["name"],
                    "world": world,
                    "out": direction,
                    "end": end,
                    "net": unit["pins"][pin["num"]],
                })
            records.append({"part": item, "unit": unit, "origin": origin, "pins": drawn})
    return records


def validate(parts: list[dict], records: list[dict]) -> None:
    refs = [item["ref"] for item in parts if item["bom"]]
    if sorted(refs) != sorted(EXPECTED_REFS) or len(refs) != len(set(refs)):
        missing = set(EXPECTED_REFS) - set(refs)
        extra = set(refs) - set(EXPECTED_REFS)
        raise SystemExit(f"refs missing {sorted(missing)} extra {sorted(extra)}")
    nets = set()
    occupied: dict[tuple[float, float], str] = {}
    for record in records:
        sheet = record["part"]["sheet"]
        width, height = PAPER_MM[SHEET_PAPER[sheet]]
        for pin in record["pins"]:
            if pin["net"]:
                nets.add(pin["net"])
            for point, kind in ((pin["world"], "pin"), (pin["end"], "label")):
                if point[0] < 2 or point[1] < 2 or point[0] > width - 2 or point[1] > height - 2:
                    raise SystemExit(f"{record['part']['ref']} {pin['num']} {kind} {point} off {sheet}")
                previous = occupied.get(point)
                label = f"{record['part']['ref']}.{pin['num']}"
                if previous and previous != label:
                    raise SystemExit(f"overlap {point}: {previous} and {label}")
                occupied[point] = label
    if nets != REQUIRED_NETS:
        raise SystemExit(f"nets missing {sorted(REQUIRED_NETS - nets)} extra {sorted(nets - REQUIRED_NETS)}")
    if "R11 = 0 ohm above 100 dBuV/m" not in NOTES:
        raise SystemExit("required sentence missing from notes")

    def net_of(ref: str, number: str) -> str | None:
        for item in parts:
            if item["ref"] != ref:
                continue
            for unit in item["units"]:
                if number in unit["pins"]:
                    return unit["pins"][number]
        raise SystemExit(f"no {ref} pin {number}")

    checks = {
        ("Q1", "3"): "ANT_HOT",
        ("Q1", "2"): "HEAD_VD",
        ("Q1", "1"): "HEAD_SRC",
        ("U4", "3"): "+5V_F",
        ("U4", "2"): "+3V3A",
        ("U4", "1"): "GND",
        ("U1", "1"): "RF_AMP",
        ("U1", "3"): "U1A_INP",
        ("U1", "5"): "VREF",
        ("U1", "7"): "RF_INV",
        ("U1", "8"): "+3V3A",
        ("U1", "4"): "GND",
        ("U2", "12"): "RF_AMP",
        ("U2", "13"): "RF_INV",
        ("U2", "14"): "MIX_OUT",
        ("U2", "11"): "LO",
        ("U2", "16"): "+3V3A",
        ("U2", "6"): "GND",
        ("U2", "9"): "GND",
        ("U3", "1"): "BP_OUT",
        ("U3", "3"): "VREF",
        ("U3", "5"): "BP_OUT",
        ("U3", "7"): "AF_OUT",
        ("J3", "5"): "ADC_IN",
        ("J3", "10"): "LED_PPS",
        ("J3", "19"): "+5V",
        ("J3", "1"): "+3V3D",
        ("J4", "9"): "LO_ESP",
        ("J4", "2"): "PPS_ESP",
        ("J4", "11"): "NMEA_TX",
        ("J4", "12"): "NMEA_RX",
        ("J4", "6"): "LED_FRM",
        ("D1", "2"): "LED_FRM_A",
        ("D1", "1"): "GND",
        ("D5", "2"): "LED_PWR_A",
        ("RV1", "1"): "AF_FB",
        ("RV1", "2"): "AF_OUT",
        ("RV1", "3"): "AF_OUT",
        ("R11", "1"): "RF_AMP",
        ("R15", "1"): "LO_ESP",
        ("J1", "2"): "HEAD_OUT",
        ("J2", "2"): "SIG_IN",
        ("J5", "3"): "PPS_OUT",
    }
    for (ref, number), net in checks.items():
        if net_of(ref, number) != net:
            raise SystemExit(f"plan check {ref}.{number} is {net_of(ref, number)} not {net}")


def field_mode(item: dict) -> str:
    if item.get("fields"):
        return item["fields"]
    if not item["bom"]:
        return "flag"
    if item["notes"]:
        return "ends"
    if item["ref"].startswith("U"):
        return "center"
    return "side"


def field_positions(origin, pins, mode: str):
    cx, cy = origin
    if mode == "center":
        return (cx - 1.27, cy - 2.54), (cx - 1.27, cy + 1.27)
    if mode == "ends":
        ys = [pin["world"][1] for pin in pins]
        return (cx, min(ys) - 3.81), (cx, max(ys) + 5.08)
    if mode == "above":
        return (cx, cy - 10.16), (cx, cy - 6.35)
    if mode == "below":
        bottom = max(pin["world"][1] for pin in pins)
        return (cx, bottom + 12.7), (cx, bottom + 16.5)
    if mode == "flag":
        return (cx, cy), (cx + 3.81, cy - 3.81)
    return (cx + 6.35, cy - 1.27), (cx + 6.35, cy + 2.54)


def prop(name: str, value: str, x: float, y: float, hide: bool = False) -> list:
    effects: list = ["effects", ["font", ["size", "1.27", "1.27"]]]
    if hide:
        effects.append(["hide", "yes"])
    else:
        effects.append(["justify", "left"])
    return ["property", Q(name), Q(value), ["at", fmt(x), fmt(y), "0"], effects]


def label_justify(direction: tuple[int, int]) -> tuple[int, str]:
    return {
        (1, 0): (0, "left"),
        (-1, 0): (180, "right"),
        (0, -1): (90, "left"),
        (0, 1): (270, "right"),
    }[direction]


def symbol_sexp(record: dict) -> list:
    item = record["part"]
    unit = record["unit"]["u"]
    origin = record["origin"]
    rot = record["unit"]["rot"]
    ref = item["ref"]
    sheet = item["sheet"]
    ref_at, val_at = field_positions(origin, record["pins"], field_mode(item))
    body = [
        "symbol",
        ["lib_id", Q(item["id"])],
        ["at", fmt(origin[0]), fmt(origin[1]), str(rot)],
        ["unit", str(unit)],
        ["exclude_from_sim", "no"],
        ["in_bom", "yes" if item["bom"] else "no"],
        ["on_board", "yes" if item["bom"] else "no"],
        ["dnp", "no"],
        ["uuid", Q(uid(f"sym:{sheet}:{ref}:{unit}"))],
        prop("Reference", ref, ref_at[0], ref_at[1], hide=not item["bom"]),
        prop("Value", item["value"], val_at[0], val_at[1], hide=False),
        prop("Footprint", item["fp"], origin[0], origin[1], hide=True),
        prop("Datasheet", "~", origin[0], origin[1], hide=True),
        prop("Description", "", origin[0], origin[1], hide=True),
    ]
    for pin in record["pins"]:
        body.append(["pin", Q(pin["num"]), ["uuid", Q(uid(f"pin:{sheet}:{ref}:{unit}:{pin['num']}"))]])
    path = f"/{ROOT_UUID}/{SHEET_UUID[sheet]}"
    body.append([
        "instances",
        ["project", Q(PROJECT), [
            "path", Q(path),
            ["reference", Q(ref)],
            ["unit", str(unit)],
        ]],
    ])
    return body


def wires_and_labels(record: dict) -> list:
    item = record["part"]
    unit = record["unit"]["u"]
    sheet = item["sheet"]
    ref = item["ref"]
    nodes = []
    for pin in record["pins"]:
        key = f"{sheet}:{ref}:{unit}:{pin['num']}"
        if pin["net"] is None:
            nodes.append(["no_connect", ["at", fmt(pin["world"][0]), fmt(pin["world"][1])],
                          ["uuid", Q(uid("nc:" + key))]])
            continue
        x1, y1 = pin["world"]
        x2, y2 = pin["end"]
        nodes.append([
            "wire",
            ["pts", ["xy", fmt(x1), fmt(y1)], ["xy", fmt(x2), fmt(y2)]],
            ["stroke", ["width", "0"], ["type", "solid"]],
            ["uuid", Q(uid("wire:" + key))],
        ])
        angle, justify = label_justify(pin["out"])
        nodes.append([
            "global_label", Q(pin["net"]),
            ["shape", "passive"],
            ["at", fmt(x2), fmt(y2), str(angle)],
            ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", justify]],
            ["uuid", Q(uid("lbl:" + key))],
            ["property", Q("Intersheetrefs"), Q("${INTERSHEET_REFS}"),
             ["at", fmt(x2), fmt(y2), "0"],
             ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
        ])
    return nodes


def pin_comments(record: dict) -> list:
    notes = record["part"]["notes"]
    if not notes:
        return []
    cx = record["origin"][0]
    nodes = []
    for pin in record["pins"]:
        text = notes.get(pin["num"])
        if not text:
            continue
        nodes.append(text_node(
            record["part"]["sheet"],
            f"pin-{record['part']['ref']}-{pin['num']}",
            cx + 8.89,
            pin["world"][1] - 0.6,
            text,
            1.016,
        ))
    return nodes


def text_node(sheet: str, key: str, x: float, y: float, text: str, size: float, bold: bool = False) -> list:
    font: list = ["font", ["size", fmt(size), fmt(size)]]
    if bold:
        font.append(["bold", "yes"])
    return [
        "text", Q(text),
        ["exclude_from_sim", "no"],
        ["at", fmt(x), fmt(y), "0"],
        ["effects", font, ["justify", "left", "top"]],
        ["uuid", Q(uid(f"text:{sheet}:{key}"))],
    ]


def rect_node(sheet: str, name: str, g1, g2) -> list:
    x1, y1 = G(g1[0]), G(g1[1])
    x2, y2 = G(g2[0]), G(g2[1])
    return [
        "rectangle",
        ["start", fmt(x1), fmt(y1)],
        ["end", fmt(x2), fmt(y2)],
        ["stroke", ["width", "0.3"], ["type", "dash"]],
        ["fill", ["type", "none"]],
        ["uuid", Q(uid(f"rect:{sheet}:{name}"))],
    ]


def note_nodes(sheet: str, x: float, y: float, size: float, step: float) -> list:
    nodes = []
    for index, line in enumerate(NOTES):
        if not line:
            continue
        nodes.append(text_node(
            sheet,
            f"note-{index}",
            x,
            y + index * step,
            line,
            size * 1.25 if line.startswith("R11 = 0 ohm") else size,
            bold=line.startswith("R11 = 0 ohm"),
        ))
    return nodes


def sheet_symbol(name: str, filename: str, sch_uuid: str, x: float, y: float, w: float, h: float, page: str) -> list:
    return [
        "sheet",
        ["at", fmt(x), fmt(y)],
        ["size", fmt(w), fmt(h)],
        ["stroke", ["width", "0.254"], ["type", "solid"]],
        ["fill", ["color", "0", "0", "0", "0"]],
        ["uuid", Q(sch_uuid)],
        ["property", Q("Sheetname"), Q(name),
         ["at", fmt(x), fmt(y - 1.27), "0"],
         ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "bottom"]]],
        ["property", Q("Sheetfile"), Q(filename),
         ["at", fmt(x), fmt(y + h + 0.64), "0"],
         ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "top"]]],
        ["instances",
         ["project", Q(PROJECT),
          ["path", Q(f"/{ROOT_UUID}"), ["page", Q(page)]]],
        ],
    ]


def sheet_document(file_uuid: str, paper: str, title: str, symbols: list, body: list,
                   instance_path: str, page: str) -> list:
    return [
        "kicad_sch",
        ["version", "20231120"],
        ["generator", Q("eeschema")],
        ["generator_version", Q("8.0")],
        ["uuid", Q(file_uuid)],
        ["paper", Q(paper)],
        ["title_block",
         ["title", Q(title)],
         ["date", Q("2026-11-30")],
         ["rev", Q("T07")],
         ["comment", "1", Q("Plan section 5.8. KiCad 8, generator gen_schematic.py.")]],
        ["lib_symbols", *symbols],
        *body,
        ["sheet_instances", ["path", Q(instance_path), ["page", Q(page)]]],
    ]


def write_text(path: Path, tree: list) -> None:
    text = dumps(tree) + "\n"
    path.write_bytes(text.encode("utf-8"))


def graphics(parts_records: list[dict]) -> dict[str, list]:
    blocks = {
        "HEAD": [
            ("HEAD", (8, 8), (310, 160), "225 kHz tank and BF545A source follower"),
        ],
        "MAIN": [
            ("PWR", (8, 8), (200, 190), "USB 5 V, bead, MCP1700, VREF"),
            ("RF", (210, 8), (430, 200), "U1A x11 and U1B inverter"),
            ("MIX", (440, 8), (640, 190), "74HC4053 polarity mixer"),
            ("AF", (8, 210), (410, 450), "MFB bandpass and RV1 gain"),
            ("MCU", (420, 210), (640, 500), "ESP32-DevKitC V4 headers"),
            ("OUT", (650, 210), (820, 500), "1PPS, NMEA, LEDs"),
        ],
    }
    out = {"ROOT": [], "HEAD": [], "MAIN": []}
    out["ROOT"].append(text_node("ROOT", "title", 20, 12, "e-CzasPL ferrite receiver — sheets", 3.5, bold=True))
    out["ROOT"].append(sheet_symbol("HEAD", "head.kicad_sch", HEAD_SHEET, 20, 22, 80, 28, "2"))
    out["ROOT"].append(sheet_symbol("MAIN", "main.kicad_sch", MAIN_SHEET, 120, 22, 80, 28, "3"))
    out["ROOT"].extend(note_nodes("ROOT", 20, 62, 2.0, 4.2))
    for sheet, items in blocks.items():
        for name, g1, g2, subtitle in items:
            out[sheet].append(rect_node(sheet, name, g1, g2))
            x, y = G(g1[0]) + 2.54, G(g1[1]) + 1.27
            out[sheet].append(text_node(sheet, "blk-" + name, x, y, name, 3.2, bold=True))
            out[sheet].append(text_node(sheet, "sub-" + name, x, y + 5.2, subtitle, 1.5))
    out["HEAD"].append(text_node(
        "HEAD", "cable", 360, 70,
        "J1: pin 1 +5V_HEAD, pin 2 HEAD_OUT, pin 3 GND. Shield = GND, to J2.",
        1.5,
    ))
    out["HEAD"].extend(note_nodes("HEAD", 15, 230, 1.6, 3.3))
    out["MAIN"].extend([
        text_node("MAIN", "mcu-1", 545, 500, "J3 = Espressif J2. Pin 1 = 3V3, at the antenna end.", 1.5),
        text_node("MAIN", "mcu-2", 545, 506, "J4 = Espressif J3. Pin 1 = GND, at the antenna end.", 1.5),
        text_node("MAIN", "mcu-3", 545, 512, "USB is at the other end. Names on the right are the silkscreen.", 1.5),
        text_node("MAIN", "mcu-4", 545, 518, "Labels on the left are the nets. Pins marked X are not connected.", 1.5),
    ])
    out["MAIN"].extend(note_nodes("MAIN", 15, 655, 1.5, 3.2))
    for record in parts_records:
        out[record["part"]["sheet"]].extend(pin_comments(record))
    return out


def write_schematics(parts: list[dict], symbols: dict[str, dict], records: list[dict]) -> None:
    KICAD.mkdir(parents=True, exist_ok=True)
    by_sheet: dict[str, list] = {"HEAD": [], "MAIN": []}
    for record in records:
        by_sheet[record["part"]["sheet"]].append(record)
    decor = graphics(records)
    titles = {
        "ROOT": "e-CzasPL 225 kHz — notes",
        "HEAD": "HEAD — DCF ferrite antenna",
        "MAIN": "MAIN — RF, mixer, AF, power, ESP32-DevKitC",
    }
    files = {
        "ROOT": (KICAD / "esp32_eczas_ferrite.kicad_sch", ROOT_UUID, "/", "1"),
        "HEAD": (KICAD / "head.kicad_sch", HEAD_FILE, f"/{ROOT_UUID}/{HEAD_SHEET}", "2"),
        "MAIN": (KICAD / "main.kicad_sch", MAIN_FILE, f"/{ROOT_UUID}/{MAIN_SHEET}", "3"),
    }
    for sheet, (path, file_uuid, instance_path, page) in files.items():
        used = []
        seen = set()
        body: list = []
        if sheet in by_sheet:
            for record in by_sheet[sheet]:
                lib_id = record["part"]["id"]
                if lib_id not in seen:
                    seen.add(lib_id)
                    used.append(symbols[lib_id]["sexp"])
            for record in by_sheet[sheet]:
                body.append(symbol_sexp(record))
            for record in by_sheet[sheet]:
                body.extend(wires_and_labels(record))
        body = decor[sheet] + body
        document = sheet_document(
            file_uuid, SHEET_PAPER[sheet], titles[sheet], used, body, instance_path, page
        )
        write_text(path, document)


def write_csv(parts: list[dict]) -> None:
    rows = []
    for item in parts:
        if not item["bom"]:
            continue
        for unit in item["units"]:
            for pin, net in unit["pins"].items():
                if net is None:
                    continue
                rows.append((item["ref"], pin, net))

    def ref_key(ref: str):
        return [int(tok) if tok.isdigit() else tok for tok in re.findall(r"\d+|\D+", ref)]

    def pin_key(pin: str):
        return (0, int(pin)) if pin.isdigit() else (1, pin)

    rows.sort(key=lambda row: (ref_key(row[0]), pin_key(row[1]), row[2]))
    lines = ["ref,pin,net"]
    for ref, pin, net in rows:
        lines.append(f"{ref},{pin},{net}")
    (HERE / "netlist_spec.csv").write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_project() -> None:
    project = {
        "meta": {
            "filename": "esp32_eczas_ferrite.kicad_pro",
            "version": 1,
        },
        "sheets": [
            [ROOT_UUID, "Root"],
            [f"{ROOT_UUID}/{HEAD_SHEET}", "HEAD"],
            [f"{ROOT_UUID}/{MAIN_SHEET}", "MAIN"],
        ],
        "text_variables": {},
        "schematic": {
            "meta": {"version": 1},
        },
    }
    text = json.dumps(project, indent=2) + "\n"
    (KICAD / "esp32_eczas_ferrite.kicad_pro").write_text(text, encoding="utf-8")


def main() -> None:
    self_check_transform()
    parts = build_parts()
    symbols = load_all(parts)
    records = placements(parts, symbols)
    validate(parts, records)
    write_schematics(parts, symbols, records)
    write_csv(parts)
    write_project()


if __name__ == "__main__":
    main()
