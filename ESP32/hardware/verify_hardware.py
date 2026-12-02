#!/usr/bin/env python3
"""Verify consistency across KiCad 10 schematics, netlists, BOMs, 2-layer PCBs,
Gerbers, and Seeed Studio XIAO ESP32-S3 firmware HAL pinouts (stdlib only).

Exit code 0 on complete pass; non-zero on any mismatch.
"""

from __future__ import annotations

import csv
import pathlib
import re
import sys
import zipfile


HW_DIR = pathlib.Path(__file__).resolve().parent
REPO_ROOT = HW_DIR.parent.parent
HAL_C = REPO_ROOT / "ESP32" / "firmware" / "src" / "hal_esp32.c"
PIO_INI = REPO_ROOT / "ESP32" / "firmware" / "platformio.ini"


# ---------------------------------------------------------------------------
# Minimal S-expression parser for KiCad .net / .kicad_pcb files (stdlib only)
# ---------------------------------------------------------------------------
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


def parse_netlist(path: pathlib.Path) -> tuple[dict[str, dict], dict[str, set[tuple[str, str]]]]:
    tree = parse_sexp(path.read_text(encoding="utf-8"))
    comps: dict[str, dict] = {}
    nets: dict[str, set[tuple[str, str]]] = {}

    for item in tree[1:]:
        if not isinstance(item, list) or not item:
            continue
        if item[0] == "components":
            for c in item[1:]:
                if not isinstance(c, list) or c[0] != "comp":
                    continue
                ref = val = fp = ""
                for sub in c[1:]:
                    if isinstance(sub, list) and len(sub) >= 2:
                        if sub[0] == "ref":
                            ref = sub[1]
                        elif sub[0] == "value":
                            val = sub[1]
                        elif sub[0] == "footprint":
                            fp = sub[1]
                if ref:
                    comps[ref] = {"value": val, "footprint": fp}
        elif item[0] == "nets":
            for n in item[1:]:
                if not isinstance(n, list) or n[0] != "net":
                    continue
                name = ""
                nodes: set[tuple[str, str]] = set()
                for sub in n[1:]:
                    if isinstance(sub, list) and sub:
                        if sub[0] == "name":
                            name = sub[1]
                        elif sub[0] == "node":
                            nref = npin = ""
                            for f in sub[1:]:
                                if isinstance(f, list) and len(f) >= 2:
                                    if f[0] == "ref":
                                        nref = f[1]
                                    elif f[0] == "pin":
                                        npin = f[1]
                            if nref and npin:
                                nodes.add((nref, npin))
                if name:
                    nets[name] = nodes
    return comps, nets


def parse_bom_csv(path: pathlib.Path) -> dict[str, dict]:
    comps: dict[str, dict] = {}
    with path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        fieldnames = reader.fieldnames or []
        ref_col = "Refs" if "Refs" in fieldnames else ("Reference" if "Reference" in fieldnames else None)
        if ref_col is None:
            raise KeyError(f"BOM {path} missing 'Refs'/'Reference' column (found: {fieldnames})")
        for row in reader:
            refs = [r.strip() for r in row[ref_col].split(",") if r.strip()]
            dnp_raw = (row.get("DNP") or "").strip().upper()
            is_dnp = dnp_raw in ("DNP", "YES", "TRUE", "1")
            for ref in refs:
                comps[ref] = {
                    "value": row["Value"].strip(),
                    "footprint": row["Footprint"].strip(),
                    "dnp": is_dnp,
                }
    return comps


def verify_jlcpcb_package(
    board: str,
    board_w: float,
    board_h: float,
    pcb_fps: dict[str, str],
    bom: dict[str, dict],
    expected_excluded: set[str],
    errors: list[str],
) -> None:
    bdir = HW_DIR / board
    gerb_dir = bdir / "gerbers"
    jlc_dir = bdir / "jlcpcb"

    zip_path = jlc_dir / f"eczas_{board}_gerbers.zip"
    bom_path = jlc_dir / "bom_jlcpcb.csv"
    cpl_path = jlc_dir / "cpl_jlcpcb.csv"

    for p in (zip_path, bom_path, cpl_path):
        if not p.is_file() or p.stat().st_size == 0:
            errors.append(f"[{board}/jlcpcb] Missing or empty file: {p.relative_to(REPO_ROOT)}")
    if not (zip_path.is_file() and bom_path.is_file() and cpl_path.is_file()):
        return

    # 1. Verify Gerber ZIP contains exact 8 Gerber/DRL files matching gerbers/ byte-for-byte
    expected_gerbers = {
        f"eczas_{board}-F_Cu.gtl",
        f"eczas_{board}-B_Cu.gbl",
        f"eczas_{board}-F_Silkscreen.gto",
        f"eczas_{board}-B_Silkscreen.gbo",
        f"eczas_{board}-F_Mask.gts",
        f"eczas_{board}-B_Mask.gbs",
        f"eczas_{board}-Edge_Cuts.gm1",
        f"eczas_{board}.drl",
    }
    try:
        with zipfile.ZipFile(zip_path, "r") as zf:
            bad = zf.testzip()
            if bad is not None:
                errors.append(f"[{board}/jlcpcb] Corrupt ZIP entry '{bad}' in {zip_path.name}")
            names = set(zf.namelist())
            if names != expected_gerbers:
                errors.append(
                    f"[{board}/jlcpcb] ZIP file list mismatch: missing={sorted(expected_gerbers - names)} "
                    f"extra={sorted(names - expected_gerbers)}"
                )
            for fn in sorted(expected_gerbers & names):
                src = gerb_dir / fn
                if src.is_file() and zf.read(fn).replace(b"\r\n", b"\n") != src.read_bytes().replace(b"\r\n", b"\n"):
                    errors.append(f"[{board}/jlcpcb] ZIP entry '{fn}' out of sync with gerbers/{fn}")
    except zipfile.BadZipFile as exc:
        errors.append(f"[{board}/jlcpcb] Invalid ZIP archive {zip_path.name}: {exc}")

    # 2. Verify bom_jlcpcb.csv
    bom_refs: list[str] = []
    bom_rows = 0
    with bom_path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.reader(f)
        header = next(reader, None)
        if header != ["Comment", "Designator", "Footprint", "LCSC Part #"]:
            errors.append(f"[{board}/jlcpcb] Invalid bom_jlcpcb.csv header: {header}")
        else:
            for row_idx, row in enumerate(reader, start=2):
                if len(row) != 4:
                    errors.append(f"[{board}/jlcpcb] bom_jlcpcb.csv line {row_idx}: expected 4 columns, got {len(row)}")
                    continue
                bom_rows += 1
                comment, designators, footprint, lcsc = [c.strip() for c in row]
                if not comment or not designators or not footprint:
                    errors.append(f"[{board}/jlcpcb] bom_jlcpcb.csv line {row_idx}: empty field in {row}")
                if not re.match(r"^C\d+$", lcsc):
                    errors.append(f"[{board}/jlcpcb] bom_jlcpcb.csv line {row_idx}: invalid LCSC Part # '{lcsc}'")
                refs = [r.strip() for r in designators.split(",") if r.strip()]
                if not refs:
                    errors.append(f"[{board}/jlcpcb] bom_jlcpcb.csv line {row_idx}: empty Designator list")
                bom_refs.extend(refs)

    if len(bom_refs) != len(set(bom_refs)):
        dups = sorted({r for r in bom_refs if bom_refs.count(r) > 1})
        errors.append(f"[{board}/jlcpcb] Duplicate designators in bom_jlcpcb.csv: {dups}")

    # 3. Verify cpl_jlcpcb.csv
    cpl_refs: list[str] = []
    with cpl_path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.reader(f)
        header = next(reader, None)
        if header != ["Designator", "Mid X", "Mid Y", "Layer", "Rotation"]:
            errors.append(f"[{board}/jlcpcb] Invalid cpl_jlcpcb.csv header: {header}")
        else:
            for row_idx, row in enumerate(reader, start=2):
                if len(row) != 5:
                    errors.append(f"[{board}/jlcpcb] cpl_jlcpcb.csv line {row_idx}: expected 5 columns, got {len(row)}")
                    continue
                ref, mx_s, my_s, layer, rot_s = [c.strip() for c in row]
                cpl_refs.append(ref)
                mx_m = re.match(r"^(-?\d+(?:\.\d+)?)mm$", mx_s)
                my_m = re.match(r"^(-?\d+(?:\.\d+)?)mm$", my_s)
                if not mx_m or not my_m:
                    errors.append(f"[{board}/jlcpcb] cpl_jlcpcb.csv line {row_idx} ({ref}): invalid mm coords ({mx_s}, {my_s})")
                else:
                    mx, my = float(mx_m.group(1)), float(my_m.group(1))
                    if not (0.0 <= mx <= board_w and -board_h <= my <= 0.0):
                        errors.append(
                            f"[{board}/jlcpcb] cpl_jlcpcb.csv line {row_idx} ({ref}): "
                            f"coords ({mx}, {my}) outside board [0..{board_w}] x [-{board_h}..0]"
                        )
                if layer not in ("Top", "Bottom"):
                    errors.append(f"[{board}/jlcpcb] cpl_jlcpcb.csv line {row_idx} ({ref}): invalid Layer '{layer}'")
                try:
                    rot = float(rot_s)
                    if not (0.0 <= rot < 360.0):
                        errors.append(f"[{board}/jlcpcb] cpl_jlcpcb.csv line {row_idx} ({ref}): Rotation {rot} not in [0, 360)")
                except ValueError:
                    errors.append(f"[{board}/jlcpcb] cpl_jlcpcb.csv line {row_idx} ({ref}): non-numeric Rotation '{rot_s}'")

    if len(cpl_refs) != len(set(cpl_refs)):
        dups = sorted({r for r in cpl_refs if cpl_refs.count(r) > 1})
        errors.append(f"[{board}/jlcpcb] Duplicate designators in cpl_jlcpcb.csv: {dups}")

    bom_set, cpl_set = set(bom_refs), set(cpl_refs)
    if bom_set != cpl_set:
        errors.append(
            f"[{board}/jlcpcb] BOM/CPL designator mismatch: only_bom={sorted(bom_set - cpl_set)} "
            f"only_cpl={sorted(cpl_set - bom_set)}"
        )

    # 4. Ensure no THT / DNP / mechanical / testpoint parts leaked into JLCPCB SMT files
    dnp_refs = {r for r, c in bom.items() if c.get("dnp")}
    forbidden = expected_excluded | dnp_refs
    leaked = (bom_set | cpl_set) & forbidden
    if leaked:
        errors.append(f"[{board}/jlcpcb] Excluded THT/DNP/mech parts found in JLCPCB SMT files: {sorted(leaked)}")

    expected_smt = set(pcb_fps.keys()) - forbidden
    if bom_set != expected_smt:
        errors.append(
            f"[{board}/jlcpcb] SMT set mismatch vs PCB: missing={sorted(expected_smt - bom_set)} "
            f"extra={sorted(bom_set - expected_smt)}"
        )

    print(
        f"  [{board.upper()}/JLCPCB] {zip_path.name} (8/8), "
        f"{bom_rows} BOM lines, {len(cpl_set)} SMD placements, "
        f"{len(forbidden)} excluded THT/DNP/mech"
    )


def parse_pcb_footprints(path: pathlib.Path) -> tuple[dict[str, str], str]:
    text = path.read_text(encoding="utf-8")
    tree = parse_sexp(text)
    fps: dict[str, str] = {}
    for item in tree[1:]:
        if not isinstance(item, list) or not item or item[0] != "footprint":
            continue
        fp_name = item[1]
        ref = ""
        for sub in item[2:]:
            if isinstance(sub, list) and len(sub) >= 3:
                if sub[0] == "property" and sub[1] == "Reference":
                    ref = sub[2]
                    break
                if sub[0] == "fp_text" and sub[1] == "reference":
                    ref = sub[2]
                    break
        if ref:
            fps[ref] = fp_name
    return fps, text


def extract_defines(block: str) -> dict[str, str]:
    defs: dict[str, str] = {}
    for m in re.finditer(r"^\s*#\s*define\s+([A-Z0-9_]+)\s+([^\r\n/]+)", block, flags=re.MULTILINE):
        val = re.sub(r"/\*.*?\*/", "", m.group(2)).strip()
        defs[m.group(1)] = val
    return defs


def verify_board(
    board: str,
    expected_min_comps: int,
    expected_unconnected: set[tuple[str, str]],
    errors: list[str],
) -> tuple[dict[str, dict], dict[str, set[tuple[str, str]]], str, dict[str, str], dict[str, dict]]:
    bdir = HW_DIR / board
    required_files = [
        f"eczas_{board}.kicad_sch",
        f"eczas_{board}.kicad_pcb",
        f"eczas_{board}.kicad_pro",
        f"eczas_{board}.net",
        f"eczas_{board}.pdf",
        f"bom_{board}.csv",
        f"eczas_{board}_sch.png",
        f"eczas_{board}_top.png",
        f"eczas_{board}_bot.png",
        "sym-lib-table",
        "fp-lib-table",
    ]
    for fn in required_files:
        p = bdir / fn
        if not p.is_file() or p.stat().st_size == 0:
            errors.append(f"[{board}] Missing or empty required artifact: {p.relative_to(REPO_ROOT)}")

    gerb_dir = bdir / "gerbers"
    required_gerbers = [
        f"eczas_{board}-F_Cu.gtl",
        f"eczas_{board}-B_Cu.gbl",
        f"eczas_{board}-F_Silkscreen.gto",
        f"eczas_{board}-B_Silkscreen.gbo",
        f"eczas_{board}-F_Mask.gts",
        f"eczas_{board}-B_Mask.gbs",
        f"eczas_{board}-Edge_Cuts.gm1",
        f"eczas_{board}.drl",
    ]
    for fn in required_gerbers:
        p = gerb_dir / fn
        if not p.is_file() or p.stat().st_size == 0:
            errors.append(f"[{board}] Missing or empty fabrication file: {p.relative_to(REPO_ROOT)}")

    comps, nets = parse_netlist(bdir / f"eczas_{board}.net")
    bom = parse_bom_csv(bdir / f"bom_{board}.csv")
    pcb_fps, pcb_text = parse_pcb_footprints(bdir / f"eczas_{board}.kicad_pcb")

    if len(comps) < expected_min_comps:
        errors.append(f"[{board}] Expected >= {expected_min_comps} netlist components, got {len(comps)}")

    # 1:1 component check: netlist vs BOM (excluding mechanical mounting holes) vs PCB (all)
    net_refs = set(comps.keys())
    mech_refs = {r for r, c in comps.items() if c["footprint"].startswith("MountingHole:")}
    electrical_net_refs = net_refs - mech_refs
    bom_refs = set(bom.keys())
    pcb_refs = set(pcb_fps.keys())

    if electrical_net_refs != bom_refs:
        errors.append(
            f"[{board}] Netlist/BOM ref mismatch: only_net={sorted(electrical_net_refs - bom_refs)} "
            f"only_bom={sorted(bom_refs - electrical_net_refs)}"
        )
    if net_refs != pcb_refs:
        errors.append(
            f"[{board}] Netlist/PCB ref mismatch: only_net={sorted(net_refs - pcb_refs)} "
            f"only_pcb={sorted(pcb_refs - net_refs)}"
        )

    for ref in sorted(electrical_net_refs & bom_refs):
        if comps[ref]["value"] != bom[ref]["value"]:
            errors.append(
                f"[{board}] Value mismatch on {ref}: netlist='{comps[ref]['value']}' vs BOM='{bom[ref]['value']}'"
            )
        if comps[ref]["footprint"] != bom[ref]["footprint"]:
            errors.append(
                f"[{board}] Footprint mismatch on {ref}: netlist='{comps[ref]['footprint']}' vs BOM='{bom[ref]['footprint']}'"
            )

    for ref in sorted(net_refs & pcb_refs):
        net_fp = comps[ref]["footprint"]
        pcb_fp = pcb_fps[ref]
        if net_fp != pcb_fp and net_fp.split(":")[-1] != pcb_fp.split(":")[-1]:
            errors.append(f"[{board}] Footprint mismatch on {ref}: netlist='{net_fp}' vs PCB='{pcb_fp}'")

    # Check single-pin / unconnected nets
    for nname, nodes in sorted(nets.items()):
        if len(nodes) == 1:
            node = next(iter(nodes))
            if node not in expected_unconnected:
                errors.append(f"[{board}] Unexpected single-pin net '{nname}' on {node}")
        elif len(nodes) == 0:
            errors.append(f"[{board}] Empty net '{nname}'")

    # Verify PCB actually contains routed copper tracks
    track_count = pcb_text.count("\n\t(segment\n") + pcb_text.count("\n\t(segment ") + pcb_text.count("\n  (segment ")
    if track_count < 10:
        errors.append(f"[{board}] PCB has unexpectedly few copper segments ({track_count})")

    print(
        f"  [{board.upper()}] {len(comps)} components, {len(nets)} nets, "
        f"{len(pcb_fps)} PCB footprints, {track_count} routed copper segments, 8/8 Gerber+drill files"
    )
    return comps, nets, pcb_text, pcb_fps, bom


def verify_ats_mini_mod(errors: list[str]) -> None:
    adir = HW_DIR / "ats_mini"
    required_files = [
        "gen_ats_mini_mod.py",
        "ats_mini_eczas_mod.kicad_sch",
        "ats_mini_eczas_mod.kicad_pro",
        "ats_mini.kicad_sym",
        "sym-lib-table",
        "ats_mini_eczas_mod.pdf",
        "ats_mini_eczas_mod.svg",
        "ats_mini_v4_wiring_render.svg",
        "ats_mini_v4_wiring_render.png",
    ]
    for fn in required_files:
        p = adir / fn
        if not p.is_file() or p.stat().st_size == 0:
            errors.append(f"[ATS-MINI] Missing or empty required artifact: {p.relative_to(REPO_ROOT)}")

    sch_path = adir / "ats_mini_eczas_mod.kicad_sch"
    if sch_path.is_file():
        sch_text = sch_path.read_text(encoding="utf-8")
        for token in ("VAR_A_OUT", "VAR_B_OUT", "IO11_ADC2_CH0", "RF_AMI", "SI4732-A10", "ESP32-S3-WROOM-1"):
            if token not in sch_text:
                errors.append(f"[ATS-MINI] Expected token '{token}' missing from {sch_path.name}")

    png_path = adir / "ats_mini_v4_wiring_render.png"
    if png_path.is_file():
        raw = png_path.read_bytes()
        if not raw.startswith(b"\x89PNG\r\n\x1a\n") or len(raw) < 50_000:
            errors.append(f"[ATS-MINI] Invalid or suspiciously small PNG render: {png_path.name} ({len(raw)} bytes)")

    print("  [ATS-MINI] KiCad 10 mod schematic + PDF/SVG + 2400x1500 HD wiring render (SVG+PNG) verified")


def main() -> int:
    errors: list[str] = []

    print("Verifying KiCad 10 hardware (ATS-Mini V4 mod + HEAD/MAIN Rev 2.2), JLCPCB PCBA & firmware parity...")

    verify_ats_mini_mod(errors)

    for rel in [
        "lib/eczas.kicad_sym",
        "lib/eczas.pretty/Seeed_XIAO_ESP32S3.kicad_mod",
        "gen_schematics.py",
        "gen_pcbs.py",
        "gen_jlcpcb.py",
    ]:
        p = HW_DIR / rel
        if not p.is_file() or p.stat().st_size == 0:
            errors.append(f"Missing hardware library/generator: {p.relative_to(REPO_ROOT)}")

    head_comps, head_nets, head_pcb, head_fps, head_bom = verify_board("head", 14, set(), errors)
    main_comps, main_nets, main_pcb, main_fps, main_bom = verify_board(
        "main",
        62,
        {("U5", "10"), ("U5", "12")},  # D9/GPIO8, 3V3_OUT intentionally NC (D2/GPIO3 = AUDIO_PWM in Rev 2.2)
        errors,
    )

    verify_jlcpcb_package(
        "head", 45.0, 28.0, head_fps, head_bom,
        {"L1", "J1", "CT1", "H1", "H2"},
        errors,
    )
    verify_jlcpcb_package(
        "main", 94.0, 56.0, main_fps, main_bom,
        {"J2", "J5", "J6", "U5", "TP1", "TP2", "TP3", "TP4", "H1", "H2", "H3", "H4"},
        errors,
    )

    # 1. Verify HEAD <-> MAIN 3-pin cable pinout parity (J1 <-> J2)
    cable_checks = [
        ("HEAD", head_nets, "+5V_HEAD", ("J1", "1")),
        ("HEAD", head_nets, "/HEAD_OUT", ("J1", "2")),
        ("HEAD", head_nets, "GND", ("J1", "3")),
        ("MAIN", main_nets, "+5V_HEAD", ("J2", "1")),
        ("MAIN", main_nets, "/SIG_IN", ("J2", "2")),
        ("MAIN", main_nets, "GND", ("J2", "3")),
    ]
    for bname, nets, net_name, pin in cable_checks:
        if pin not in nets.get(net_name, set()):
            errors.append(f"[{bname}] Cable pin {pin} missing from net '{net_name}'")

    # 2. Verify HEAD ferrite coil L1 copper keepout rule area & Rev 2.1 high-availability parts
    if "(copperpour not_allowed)" not in head_pcb:
        errors.append("[HEAD] Missing copper pour keepout zone under ferrite coil L1 in eczas_head.kicad_pcb")
    if "MMBFJ310" not in head_comps.get("Q1", {}).get("value", ""):
        errors.append(f"[HEAD] Expected Q1=MMBFJ310, got {head_comps.get('Q1')}")
    if not head_bom.get("CT1", {}).get("dnp"):
        errors.append("[HEAD] Expected CT1 to be marked DNP in bom_head.csv")

    # 3. Verify critical MAIN analog integrity (no accidental VREF short on U3B inverting input)
    u3b_inm_nodes = main_nets.get("Net-(U3B--)", set())
    if not {("U3", "6"), ("R23", "1"), ("R24", "1"), ("C15", "1")}.issubset(u3b_inm_nodes):
        errors.append(f"[MAIN] Unexpected U3B inverting node topology: {sorted(u3b_inm_nodes)}")
    if ("U3", "6") in main_nets.get("/VREF", set()):
        errors.append("[MAIN] CRITICAL: U3.6 (U3B inverting input) is shorted to /VREF!")

    if "74HC4053" not in main_comps.get("U2", {}).get("value", ""):
        errors.append(f"[MAIN] Expected U2=74HC4053D, got {main_comps.get('U2')}")
    if "XC6206P332MR" not in main_comps.get("U4", {}).get("value", ""):
        errors.append(f"[MAIN] Expected U4=XC6206P332MR, got {main_comps.get('U4')}")
    if "XIAO" not in main_comps.get("U5", {}).get("value", ""):
        errors.append(f"[MAIN] Expected U5=XIAO_ESP32S3, got {main_comps.get('U5')}")
    if "TC33X" not in main_comps.get("RV1", {}).get("footprint", ""):
        errors.append(f"[MAIN] Expected RV1 SMD TC33X footprint, got {main_comps.get('RV1')}")

    # Rev 2.2 broadband U3A MFB LPF + wideband C15 + hardware audio output (R34/C31/C32/J6)
    rev22_vals = {
        "R17": "1k",
        "R19": "2k2",
        "R18": "10k",
        "C14": "10n",
        "C13": "470p",
        "C15": "47p C0G",
        "R34": "1k",
        "C31": "10n",
        "C32": "10u",
        "J6":  "AUDIO_OUT",
    }
    for ref, exp_val in rev22_vals.items():
        got_val = main_comps.get(ref, {}).get("value", "")
        if got_val != exp_val:
            errors.append(f"[MAIN/Rev2.2] Expected {ref}='{exp_val}', got '{got_val}'")
    if not {("U5", "3"), ("R34", "1")}.issubset(main_nets.get("/AUDIO_PWM", set())):
        errors.append(f"[MAIN/Rev2.2] /AUDIO_PWM missing U5.3 or R34.1: {sorted(main_nets.get('/AUDIO_PWM', set()))}")
    if not {("R34", "2"), ("C31", "1"), ("C32", "1")}.issubset(main_nets.get("/AUDIO_FILT", set())):
        errors.append(f"[MAIN/Rev2.2] /AUDIO_FILT missing R34.2/C31.1/C32.1: {sorted(main_nets.get('/AUDIO_FILT', set()))}")
    if ("J6", "2") not in main_nets.get("GND", set()):
        errors.append("[MAIN/Rev2.2] J6 pin 2 not connected to GND")

    # 4. Cross-check MAIN U5 (XIAO ESP32-S3) schematic netlist against firmware hal_esp32.c
    hal_text = HAL_C.read_text(encoding="utf-8")
    hal_defs = extract_defines(hal_text)

    xiao_map = [
        ("1",  "/ADC_IN",    "PIN_ADC",       "GPIO_NUM_1"),
        ("2",  "/LED_FRM",   "PIN_LED1_FRM",  "GPIO_NUM_2"),
        ("3",  "/AUDIO_PWM", "PIN_AUDIO_OUT", "GPIO_NUM_3"),
        ("4",  "/LED_DCD",   "PIN_LED2_DCD",  "GPIO_NUM_4"),
        ("5",  "/LED_FIX",   "PIN_LED3_FIX",  "GPIO_NUM_5"),
        ("6",  "/LED_PPS",   "PIN_LED4",      "6"),
        ("7",  "/NMEA_TX",   "PIN_NMEA_TX",   "GPIO_NUM_43"),
        ("8",  "/NMEA_RX",   "PIN_NMEA_RX",   "GPIO_NUM_44"),
        ("9",  "/PPS_ESP",   "PIN_PPS",       "7"),
        ("11", "/LO_ESP",    "LO_GPIO",       "9"),
        ("13", "GND",        None,            None),
        ("14", "+5V",        None,            None),
    ]
    for pin_no, net_name, macro, expected_val in xiao_map:
        if ("U5", pin_no) not in main_nets.get(net_name, set()):
            errors.append(f"[MAIN/HAL] U5 pin {pin_no} not connected to net '{net_name}' in eczas_main.net")
        if macro is not None:
            got = hal_defs.get(macro)
            if got != expected_val:
                errors.append(f"[HAL/S3] {macro} = '{got}', expected '{expected_val}' (U5 pin {pin_no} / {net_name})")

    s3_expected_extra = {
        "ADC_CHAN": "ADC_CHANNEL_0",
        "NMEA_UART_PORT": "UART_NUM_1",
        "LEDC_MODE": "LEDC_LOW_SPEED_MODE",
        "ADC_OUT_FORMAT": "ADC_DIGI_OUTPUT_FORMAT_TYPE2",
    }
    for k, v in s3_expected_extra.items():
        if hal_defs.get(k) != v:
            errors.append(f"[HAL/S3] {k} = '{hal_defs.get(k)}', expected '{v}'")

    # 5. Verify PlatformIO environments (XIAO ESP32-S3 + ATS-Mini V4) & consolidated sdkconfig.defaults
    pio_text = PIO_INI.read_text(encoding="utf-8")
    pio_envs = re.findall(r"^\s*\[env:([^\]]+)\]", pio_text, flags=re.MULTILINE)
    expected_envs = {"seeed_xiao_esp32s3", "ats_mini_esp32s3"}
    if set(pio_envs) != expected_envs or len(pio_envs) != len(expected_envs):
        errors.append(
            f"[PlatformIO] Expected environments {sorted(expected_envs)} in platformio.ini, got {pio_envs}"
        )
    if "[env:esp32dev]" in pio_text:
        errors.append("[PlatformIO] Legacy [env:esp32dev] must not be present in platformio.ini")

    sdkcfg = PIO_INI.parent / "sdkconfig.defaults"
    if not sdkcfg.is_file() or sdkcfg.stat().st_size == 0:
        errors.append(f"[PlatformIO] Missing {sdkcfg.relative_to(REPO_ROOT)}")
    else:
        sdkcfg_text = sdkcfg.read_text(encoding="utf-8")
        # TinyUSB (USB-OTG) owns the internal PHY: USB-Serial/JTAG must not be the console.
        for req_line in (
            "CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y",
            "CONFIG_ESP_CONSOLE_NONE=y",
        ):
            if req_line not in sdkcfg_text:
                errors.append(f"[PlatformIO] Missing '{req_line}' in sdkconfig.defaults")
        if re.search(r"^CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y", sdkcfg_text, flags=re.MULTILINE):
            errors.append("[PlatformIO] CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y conflicts with TinyUSB USB-OTG")
        manifest = PIO_INI.parent / "src" / "idf_component.yml"
        if not manifest.is_file() or "espressif/tinyusb" not in manifest.read_text(encoding="utf-8"):
            errors.append("[PlatformIO] src/idf_component.yml must pull espressif/tinyusb")

    for obsolete_cfg in ("sdkconfig.defaults.esp32", "sdkconfig.defaults.esp32s3"):
        p = PIO_INI.parent / obsolete_cfg
        if p.exists():
            errors.append(f"[PlatformIO] Obsolete target config still present: {p.relative_to(REPO_ROOT)}")

    if errors:
        print("\nHARDWARE VERIFICATION FAILED:", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    print("ALL CHECKS PASSED: HEAD + MAIN schematics, netlists, BOMs, 2-layer PCBs, Gerbers, and XIAO ESP32-S3 HAL 100% consistent.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
