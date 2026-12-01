#!/usr/bin/env python3
"""Generate verified turnkey JLCPCB PCBA manufacturing packages for HEAD and MAIN.

For each board (`head`, `main`) this script creates `<board>/jlcpcb/` containing:
  1. `eczas_<board>_gerbers.zip` — deterministic ZIP of all 8 Gerber/Excellon files
  2. `bom_jlcpcb.csv`            — exact JLCPCB BOM (`Comment,Designator,Footprint,LCSC Part #`)
  3. `cpl_jlcpcb.csv`            — exact JLCPCB CPL (`Designator,Mid X,Mid Y,Layer,Rotation`)

Every LCSC part number and EasyEDA/JLCPCB rotation offset in this script was
verified against live JLCPCB SMT stock, manufacturer datasheets, and native
EasyEDA footprint pad coordinates.

Pure Python stdlib only — no external packages or KiCad runtime needed.
"""

from __future__ import annotations

import csv
import pathlib
import re
import zipfile
from dataclasses import dataclass


HW_DIR = pathlib.Path(__file__).resolve().parent
FIXED_ZIP_DATE = (2026, 1, 1, 0, 0, 0)


@dataclass(frozen=True)
class JlcPart:
    lcsc: str
    part_class: str  # "Basic" or "Extended"
    rot_offset_deg: int  # Added to KiCad F.Cu CCW rotation (mod 360)
    easyeda_pkg: str  # Verified native EasyEDA/JLCPCB package token


# ---------------------------------------------------------------------------
# Verified JLCPCB SMT Component Mapping: (Value, KiCad Footprint short name)
#
# Rotation offset derivation (all Top / F.Cu, CCW positive):
#   jlc_rot = (kicad_rot + rot_offset_deg) % 360
#
# Verified directly against EasyEDA native pad geometry (`easyeda.com/api/products/<LCSC>`):
#   - 0805 R/C/L:                           +0 deg (symmetric)
#   - 0805 LEDs (LED0805-RD / -R-RD):       +0 deg (EasyEDA K on left = KiCad pad 1 K on left)
#   - C37308 100uF (CAP-SMD_...-FD):        +0 deg (EasyEDA -FD: + on left = KiCad pad 1 + on left)
#   - SOT-23 (SOT-23-3_...-BR):           +180 deg (EasyEDA pin 1 BR -> KiCad pin 1 TL)
#   - SOIC-8 (SOIC-8_...-BL):             +270 deg (EasyEDA pin 1 BL -> KiCad pin 1 TL)
#   - SOIC-16 (SO-16_...-BL):             +270 deg (EasyEDA pin 1 BL -> KiCad pin 1 TL)
#   - C719186 TC33X (RES-ADJ-SMD_TC33X):  +270 deg (EasyEDA pads 1(-0.95,+1.6),3(+0.95,+1.6),2(0,-1.6)
#                                                   rotated +270 CCW -> 1(-1.6,-0.95),3(-1.6,+0.95),2(+1.6,0),
#                                                   matching KiCad Potentiometer_Bourns_TC33X_Vertical)
# ---------------------------------------------------------------------------
LCSC_MAP: dict[tuple[str, str], JlcPart] = {
    # --- Resistors (100% JLCPCB Basic, 0805 1%) ---
    ("47R", "R_0805_2012Metric"):   JlcPart("C17714",  "Basic",    0,   "R0805"),
    ("100R", "R_0805_2012Metric"):  JlcPart("C17408",  "Basic",    0,   "R0805"),
    ("470R", "R_0805_2012Metric"):  JlcPart("C17710",  "Basic",    0,   "R0805"),
    ("1k", "R_0805_2012Metric"):    JlcPart("C17513",  "Basic",    0,   "R0805"),
    ("2k2", "R_0805_2012Metric"):   JlcPart("C17520",  "Basic",    0,   "R0805"),
    ("4k7", "R_0805_2012Metric"):   JlcPart("C17673",  "Basic",    0,   "R0805"),
    ("5k1", "R_0805_2012Metric"):   JlcPart("C27834",  "Basic",    0,   "R0805"),
    ("10k", "R_0805_2012Metric"):   JlcPart("C17414",  "Basic",    0,   "R0805"),
    ("100k", "R_0805_2012Metric"):  JlcPart("C149504", "Basic",    0,   "R0805"),

    # --- Capacitors (0805 & 6.3x5.4mm SMD) ---
    ("47p C0G", "C_0805_2012Metric"):  JlcPart("C14857",  "Basic",    0, "C0805"),
    ("270p C0G", "C_0805_2012Metric"): JlcPart("C113828", "Extended", 0, "C0805"),
    ("470p", "C_0805_2012Metric"):     JlcPart("C1743",   "Basic",    0, "C0805"),
    ("10n C0G", "C_0805_2012Metric"):  JlcPart("C527201", "Extended", 0, "C0805"),
    ("10n", "C_0805_2012Metric"):      JlcPart("C1710",   "Basic",    0, "C0805"),
    ("100n", "C_0805_2012Metric"):     JlcPart("C49678",  "Basic",    0, "C0805"),
    ("1u", "C_0805_2012Metric"):       JlcPart("C28323",  "Basic",    0, "C0805"),
    ("10u", "C_0805_2012Metric"):      JlcPart("C15850",  "Basic",    0, "C0805"),
    ("100u/16V", "CP_Elec_6.3x5.4"):   JlcPart("C37308",  "Extended", 0, "CAP-SMD_BD6.3-L6.6-W6.6-LS7.2-FD"),

    # --- Ferrite Bead (JLCPCB Basic) ---
    ("600R@100MHz", "L_0805_2012Metric"): JlcPart("C1017", "Basic", 0, "L0805"),

    # --- Status LEDs (100% JLCPCB Basic, 0805, all -RD = K on left) ---
    ("red (FRM)", "LED_0805_2012Metric"):    JlcPart("C84256", "Basic", 0, "LED0805-RD"),
    ("white (DCD)", "LED_0805_2012Metric"):  JlcPart("C34499", "Basic", 0, "LED0805-R-RD"),
    ("green (FIX)", "LED_0805_2012Metric"):  JlcPart("C2297",  "Basic", 0, "LED0805-R-RD"),
    ("yellow (PPS)", "LED_0805_2012Metric"): JlcPart("C2296",  "Basic", 0, "LED0805-R-RD"),

    # --- Semiconductors & SMD Trimmer ---
    ("MMBFJ310", "SOT-23"):                                 JlcPart("C33416",  "Extended", 180, "SOT-23-3_L2.9-W1.6-P1.90-LS2.8-BR"),
    ("XC6206P332MR", "SOT-23"):                             JlcPart("C5446",   "Basic",    180, "SOT-23-3_L2.9-W1.6-P1.90-LS2.8-BR"),
    ("MCP6022", "SOIC-8_3.9x4.9mm_P1.27mm"):                JlcPart("C57639",  "Extended", 270, "SOIC-8_L4.9-W3.9-P1.27-LS6.0-BL"),
    ("74HC4053D", "SOIC-16_3.9x9.9mm_P1.27mm"):             JlcPart("C547012", "Extended", 270, "SO-16_L9.9-W3.9-P1.27-LS6.0-BL"),
    ("100k", "Potentiometer_Bourns_TC33X_Vertical"):        JlcPart("C719186", "Extended", 270, "RES-ADJ-SMD_TC33X-2-104E"),
}

# Footprints explicitly excluded from JLCPCB SMT PCBA (THT home-assembly / DNP / mechanical)
EXCLUDED_FOOTPRINT_PREFIXES = (
    "PinHeader_",
    "Seeed_XIAO_",
    "TestPoint_",
    "MountingHole_",
)


def parse_sexp(text: str):
    tokens = re.findall(r'"(?:\\.|[^"\\])*"|\(|\)|[^\s()]+', text)
    stack: list = [[]]
    for tok in tokens:
        if tok == "(":
            lst: list = []
            stack[-1].append(lst)
            stack.append(lst)
        elif tok == ")":
            if len(stack) == 1:
                raise ValueError("Unmatched ')' in S-expression")
            stack.pop()
        else:
            if tok.startswith('"') and tok.endswith('"'):
                tok = tok[1:-1].replace('\\"', '"').replace("\\\\", "\\")
            stack[-1].append(tok)
    if len(stack) != 1:
        raise ValueError("Unclosed '(' in S-expression")
    return stack[0][0]


def natural_ref_key(ref: str) -> tuple[str, int, str]:
    m = re.match(r"^([A-Za-z_]+)(\d+)(.*)$", ref)
    if m:
        return (m.group(1), int(m.group(2)), m.group(3))
    return (ref, 0, "")


def parse_dnp_refs(bom_csv: pathlib.Path) -> set[str]:
    dnp_refs: set[str] = set()
    with bom_csv.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        fieldnames = reader.fieldnames or []
        ref_col = "Refs" if "Refs" in fieldnames else "Reference"
        for row in reader:
            dnp_val = (row.get("DNP") or "").strip().upper()
            if dnp_val in ("DNP", "YES", "TRUE", "1"):
                for r in row[ref_col].split(","):
                    if r.strip():
                        dnp_refs.add(r.strip())
    return dnp_refs


def parse_pcb_components(pcb_path: pathlib.Path) -> list[dict]:
    tree = parse_sexp(pcb_path.read_text(encoding="utf-8"))
    out: list[dict] = []
    for item in tree[1:]:
        if not isinstance(item, list) or not item or item[0] != "footprint":
            continue
        fp_full = item[1]
        fp_short = fp_full.split(":")[-1]
        ref = val = layer = ""
        x = y = rot = 0.0
        for sub in item[2:]:
            if not isinstance(sub, list) or not sub:
                continue
            tag = sub[0]
            if tag == "layer" and len(sub) >= 2:
                layer = sub[1]
            elif tag == "at" and len(sub) >= 3:
                x = float(sub[1])
                y = float(sub[2])
                rot = float(sub[3]) if len(sub) >= 4 else 0.0
            elif tag == "property" and len(sub) >= 3:
                if sub[1] == "Reference":
                    ref = sub[2]
                elif sub[1] == "Value":
                    val = sub[2]
            elif tag == "fp_text" and len(sub) >= 3:
                if sub[1] == "reference" and not ref:
                    ref = sub[2]
                elif sub[1] == "value" and not val:
                    val = sub[2]
        if ref:
            out.append({
                "ref": ref,
                "value": val,
                "footprint": fp_short,
                "layer": layer,
                "x": x,
                "y": y,
                "rot": rot,
            })
    return out


def is_excluded(comp: dict, dnp_refs: set[str]) -> bool:
    if comp["ref"] in dnp_refs:
        return True
    if any(comp["footprint"].startswith(pfx) for pfx in EXCLUDED_FOOTPRINT_PREFIXES):
        return True
    return False


def build_gerber_zip(board: str, gerber_dir: pathlib.Path, out_zip: pathlib.Path) -> list[str]:
    expected = [
        f"eczas_{board}-B_Cu.gbl",
        f"eczas_{board}-B_Mask.gbs",
        f"eczas_{board}-B_Silkscreen.gbo",
        f"eczas_{board}-Edge_Cuts.gm1",
        f"eczas_{board}-F_Cu.gtl",
        f"eczas_{board}-F_Mask.gts",
        f"eczas_{board}-F_Silkscreen.gto",
        f"eczas_{board}.drl",
    ]
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for fn in expected:
            src = gerber_dir / fn
            if not src.is_file() or src.stat().st_size == 0:
                raise FileNotFoundError(f"Missing required Gerber/drill file: {src}")
            zi = zipfile.ZipInfo(filename=fn, date_time=FIXED_ZIP_DATE)
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o100644 << 16
            # Normalize CRLF -> LF so Gerber ZIPs are deterministic across Windows and Linux
            zf.writestr(zi, src.read_bytes().replace(b"\r\n", b"\n"))
    return expected


def generate_board_jlcpcb(board: str) -> None:
    bdir = HW_DIR / board
    pcb_path = bdir / f"eczas_{board}.kicad_pcb"
    bom_csv = bdir / f"bom_{board}.csv"
    gerber_dir = bdir / "gerbers"
    jlc_dir = bdir / "jlcpcb"
    jlc_dir.mkdir(parents=True, exist_ok=True)

    dnp_refs = parse_dnp_refs(bom_csv)
    all_comps = parse_pcb_components(pcb_path)

    smt_comps: list[tuple[dict, JlcPart]] = []
    excluded_refs: list[str] = []

    for comp in sorted(all_comps, key=lambda c: natural_ref_key(c["ref"])):
        if is_excluded(comp, dnp_refs):
            excluded_refs.append(comp["ref"])
            continue
        key = (comp["value"], comp["footprint"])
        if key not in LCSC_MAP:
            raise KeyError(
                f"[{board.upper()}] No verified LCSC mapping for {comp['ref']} "
                f"value={comp['value']!r} footprint={comp['footprint']!r}"
            )
        smt_comps.append((comp, LCSC_MAP[key]))

    # 1. Deterministic Gerber ZIP (exact 8 Gerber/Excellon files)
    zip_path = jlc_dir / f"eczas_{board}_gerbers.zip"
    zipped = build_gerber_zip(board, gerber_dir, zip_path)

    # 2. JLCPCB BOM CSV (`Comment,Designator,Footprint,LCSC Part #`)
    grouped: dict[tuple[str, str, str], list[str]] = {}
    for comp, part in smt_comps:
        gkey = (comp["value"], comp["footprint"], part.lcsc)
        grouped.setdefault(gkey, []).append(comp["ref"])

    bom_out = jlc_dir / "bom_jlcpcb.csv"
    with bom_out.open("w", encoding="utf-8", newline="\n") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        # Sort rows deterministically by first designator in each group
        sorted_groups = sorted(grouped.items(), key=lambda kv: natural_ref_key(kv[1][0]))
        for (comment, footprint, lcsc), refs in sorted_groups:
            writer.writerow([comment, ",".join(refs), footprint, lcsc])

    # 3. JLCPCB CPL CSV (`Designator,Mid X,Mid Y,Layer,Rotation`)
    cpl_out = jlc_dir / "cpl_jlcpcb.csv"
    with cpl_out.open("w", encoding="utf-8", newline="\n") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for comp, part in smt_comps:
            if comp["layer"] == "F.Cu":
                layer_name = "Top"
                jlc_rot = (comp["rot"] + part.rot_offset_deg) % 360.0
            elif comp["layer"] == "B.Cu":
                layer_name = "Bottom"
                jlc_rot = (180.0 - comp["rot"] + part.rot_offset_deg) % 360.0
            else:
                raise ValueError(f"Unsupported layer {comp['layer']!r} on {comp['ref']}")
            # Normalize -0.0 and format cleanly
            if abs(jlc_rot - round(jlc_rot)) < 1e-6:
                rot_str = str(int(round(jlc_rot)) % 360)
            else:
                rot_str = f"{jlc_rot:.2f}"
            # KiCad Gerber & .pos Y-axis is inverted relative to internal .kicad_pcb Y-down
            mid_x = f"{comp['x']:.4f}mm"
            mid_y = f"{-comp['y']:.4f}mm"
            writer.writerow([comp["ref"], mid_x, mid_y, layer_name, rot_str])

    basic_lines = sum(1 for _, p in {
        (k, LCSC_MAP[(c["value"], c["footprint"])]) for c, _ in smt_comps for k in [c["value"] + "|" + c["footprint"]]
    } if p.part_class == "Basic")
    ext_lines = len(grouped) - basic_lines
    print(
        f"[{board.upper()}] Generated {jlc_dir.relative_to(HW_DIR)}: "
        f"{len(zipped)} files in {zip_path.name}, "
        f"{len(smt_comps)} SMD placements ({len(grouped)} BOM lines: {basic_lines} Basic, {ext_lines} Extended), "
        f"{len(excluded_refs)} excluded ({', '.join(excluded_refs)})"
    )


def main() -> int:
    for board in ("head", "main"):
        generate_board_jlcpcb(board)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
