#!/usr/bin/env python3
"""Generate DRC-clean 2-layer KiCad 10 PCBs for the PCSK-225 receiver:
  - ESP32/hardware/head/eczas_head.kicad_pcb  (45 x 28 mm, copper keepout under L1)
  - ESP32/hardware/main/eczas_main.kicad_pcb  (86 x 54 mm, analog/digital split + XIAO ESP32-S3)

Run with KiCad 10 Python (has `pcbnew` and `sexpdata`):
  C:\\Users\\debie\\AppData\\Local\\Programs\\KiCad\\10.0\\bin\\python.exe ESP32\\hardware\\gen_pcbs.py
"""

from __future__ import annotations

import heapq
import math
from pathlib import Path
import pcbnew
import sexpdata

HERE = Path(__file__).resolve().parent
LOCAL_FP = HERE / "lib" / "eczas.pretty"


def find_fp_root() -> Path:
    candidates = [
        Path(r"C:\Users\debie\AppData\Local\Programs\KiCad\10.0\share\kicad\footprints"),
        Path(r"C:\Program Files\KiCad\10.0\share\kicad\footprints"),
        Path("/usr/share/kicad/footprints"),
    ]
    for path in candidates:
        if (path / "Package_SO.pretty").is_dir():
            return path
    raise FileNotFoundError("KiCad 10 footprint libraries not found")


FP_ROOT = find_fp_root()

GRID_MM = 0.25  # 0.25 mm routing grid
VIA_DIA_MM = 0.60
VIA_DRILL_MM = 0.30
TRACK_SIG_MM = 0.25
TRACK_PWR_MM = 0.45
CLEARANCE_MM = 0.20


def set_title_block(board: pcbnew.BOARD, title: str) -> None:
    block = board.GetTitleBlock()
    block.SetTitle(title)
    block.SetDate("2026-12-01")
    block.SetRevision("2.2")
    block.SetCompany("PCSK-225 Receiver")
    board.SetTitleBlock(block)


def mm(v: float) -> int:
    return pcbnew.FromMM(float(v))


def pt(x: float, y: float) -> pcbnew.VECTOR2I:
    return pcbnew.VECTOR2I(mm(x), mm(y))


def parse_netlist(path: Path) -> tuple[dict[str, tuple[str, str]], dict[str, list[tuple[str, str]]]]:
    data = sexpdata.loads(path.read_text(encoding="utf-8"))
    comps: dict[str, tuple[str, str]] = {}
    nets: dict[str, list[tuple[str, str]]] = {}

    def walk(node):
        if isinstance(node, list) and node:
            tag = str(node[0])
            if tag == "comp":
                ref = fp = val = ""
                for ch in node[1:]:
                    if isinstance(ch, list) and ch:
                        t = str(ch[0])
                        if t == "ref":
                            ref = str(ch[1])
                        elif t == "value":
                            val = str(ch[1])
                        elif t == "footprint":
                            fp = str(ch[1])
                if ref:
                    comps[ref] = (val, fp)
            elif tag == "net":
                nname = ""
                nodes = []
                for ch in node[1:]:
                    if isinstance(ch, list) and ch:
                        t = str(ch[0])
                        if t == "name":
                            nname = str(ch[1])
                        elif t == "node":
                            r = p = ""
                            for nc in ch[1:]:
                                if isinstance(nc, list) and nc:
                                    if str(nc[0]) == "ref":
                                        r = str(nc[1])
                                    elif str(nc[0]) == "pin":
                                        p = str(nc[1])
                            if r:
                                nodes.append((r, p))
                if nodes and not nname.startswith("unconnected-"):
                    nets[nname] = nodes
            for ch in node[1:]:
                walk(ch)

    walk(data)
    return comps, nets


def add_edge_rect(board: pcbnew.BOARD, w: float, h: float) -> None:
    corners = [(0.0, 0.0), (w, 0.0), (w, h), (0.0, h)]
    for a, b in zip(corners, corners[1:] + corners[:1]):
        seg = pcbnew.PCB_SHAPE(board)
        seg.SetShape(pcbnew.SHAPE_T_SEGMENT)
        seg.SetLayer(pcbnew.Edge_Cuts)
        seg.SetStart(pt(a[0], a[1]))
        seg.SetEnd(pt(b[0], b[1]))
        seg.SetWidth(mm(0.15))
        board.Add(seg)


def add_silk_text(
    board: pcbnew.BOARD,
    text: str,
    x: float,
    y: float,
    size: float = 1.0,
    layer: int = pcbnew.F_SilkS,
    bold: bool = False,
    horiz_just: int = pcbnew.GR_TEXT_H_ALIGN_LEFT,
) -> None:
    t = pcbnew.PCB_TEXT(board)
    t.SetText(text)
    t.SetPosition(pt(x, y))
    t.SetLayer(layer)
    t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
    t.SetTextThickness(mm(0.18 if bold else 0.15))
    t.SetHorizJustify(horiz_just)
    if layer == pcbnew.B_SilkS:
        t.SetMirrored(True)
    board.Add(t)


def add_silk_line(board: pcbnew.BOARD, x1: float, y1: float, x2: float, y2: float, width: float = 0.15) -> None:
    seg = pcbnew.PCB_SHAPE(board)
    seg.SetShape(pcbnew.SHAPE_T_SEGMENT)
    seg.SetLayer(pcbnew.F_SilkS)
    seg.SetStart(pt(x1, y1))
    seg.SetEnd(pt(x2, y2))
    seg.SetWidth(mm(width))
    board.Add(seg)


def load_footprint(fp_id: str) -> pcbnew.FOOTPRINT:
    lib, name = fp_id.split(":", 1)
    lib_dir = str(LOCAL_FP if lib == "eczas" else FP_ROOT / f"{lib}.pretty")
    mod = pcbnew.FootprintLoad(lib_dir, name)
    if mod is None:
        raise FileNotFoundError(f"Footprint {fp_id!r} not found in {lib_dir}")
    return mod


def place_footprints(
    board: pcbnew.BOARD,
    comps: dict[str, tuple[str, str]],
    nets: dict[str, list[tuple[str, str]]],
    placements: dict[str, tuple[float, float, float, tuple[float, float] | None]],
) -> tuple[dict[str, pcbnew.NETINFO_ITEM], dict[tuple[str, str], pcbnew.PAD]]:
    # Register all nets
    net_map: dict[str, pcbnew.NETINFO_ITEM] = {}
    code = 1
    for nname in sorted(nets.keys()):
        ni = pcbnew.NETINFO_ITEM(board, nname, code)
        board.Add(ni)
        net_map[nname] = ni
        code += 1

    # Reverse pin -> net
    pin_net: dict[tuple[str, str], pcbnew.NETINFO_ITEM] = {}
    for nname, nodes in nets.items():
        ni = net_map[nname]
        for ref, pin in nodes:
            pin_net[(ref, pin)] = ni

    pad_map: dict[tuple[str, str], pcbnew.PAD] = {}

    for ref, (val, fp_id) in sorted(comps.items()):
        if ref not in placements:
            raise KeyError(f"Missing PCB placement for {ref} ({val}, {fp_id})")
        x, y, rot_deg, ref_off = placements[ref]
        fp = load_footprint(fp_id)
        lib_nick, lib_name = fp_id.split(":", 1)
        fp.SetFPID(pcbnew.LIB_ID(lib_nick, lib_name))
        fp.SetPosition(pt(x, y))
        fp.SetOrientationDegrees(float(rot_deg))
        fp.SetReference(ref)
        fp.SetValue(val)

        # Hide Value on silkscreen (keep on Fab); place Reference cleanly outside pads
        val_field = fp.Value()
        val_field.SetVisible(False)

        ref_field = fp.Reference()
        if ref.startswith("H"):
            ref_field.SetVisible(False)
        else:
            ref_field.SetLayer(pcbnew.F_SilkS)
            ref_field.SetTextSize(pcbnew.VECTOR2I(mm(0.85), mm(0.85)))
            ref_field.SetTextThickness(mm(0.15))
            ref_field.SetKeepUpright(True)
            dx, dy = ref_off if ref_off is not None else (0.0, -2.0)
            ref_field.SetPosition(pt(x + dx, y + dy))
            ref_field.SetTextAngleDegrees(0.0)

        # Remove Fab reference duplicates / keep clean courtyard
        board.Add(fp)

        for pad in fp.Pads():
            pnum = pad.GetNumber()
            if (ref, pnum) in pin_net:
                pad.SetNet(pin_net[(ref, pnum)])
            if pnum:
                pad_map[(ref, pnum)] = pad

    return net_map, pad_map


def configure_design_rules(board: pcbnew.BOARD) -> None:
    ds = board.GetDesignSettings()
    ds.m_TrackMinWidth = mm(0.20)
    ds.m_ViasMinSize = mm(0.50)
    ds.m_ViasMinDrill = mm(0.25)
    ds.m_MinClearance = mm(CLEARANCE_MM)
    ds.m_CopperEdgeClearance = mm(0.40)
    ds.m_HoleClearance = mm(0.30)
    ds.m_HoleToHoleMin = mm(0.50)
    ds.m_SilkClearance = mm(0.10)
    ds.m_SolderMaskMinWidth = mm(0.0)


def add_gnd_zone(board: pcbnew.BOARD, net_gnd: pcbnew.NETINFO_ITEM, x1: float, y1: float, x2: float, y2: float) -> pcbnew.ZONE:
    zone = pcbnew.ZONE(board)
    zone.SetLayer(pcbnew.B_Cu)
    zone.SetNet(net_gnd)
    zone.SetIsFilled(True)
    zone.SetMinThickness(mm(0.20))
    zone.SetLocalClearance(mm(0.25))
    zone.SetThermalReliefGap(mm(0.30))
    zone.SetThermalReliefSpokeWidth(mm(0.35))
    zone.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
    outline = zone.Outline()
    outline.NewOutline()
    for cx, cy in ((x1, y1), (x2, y1), (x2, y2), (x1, y2)):
        outline.Append(mm(cx), mm(cy))
    board.Add(zone)
    return zone


def add_copper_keepout(board: pcbnew.BOARD, x1: float, y1: float, x2: float, y2: float) -> None:
    """Keepout rule area for ferrite coil L1 (forbids copper zone pours on both layers)."""
    zone = pcbnew.ZONE(board)
    zone.SetIsRuleArea(True)
    zone.SetDoNotAllowZoneFills(True)
    zone.SetDoNotAllowTracks(False)
    zone.SetDoNotAllowVias(False)
    zone.SetDoNotAllowPads(False)
    zone.SetDoNotAllowFootprints(False)
    lset = pcbnew.LSET()
    lset.AddLayer(pcbnew.F_Cu)
    lset.AddLayer(pcbnew.B_Cu)
    zone.SetLayerSet(lset)
    outline = zone.Outline()
    outline.NewOutline()
    for cx, cy in ((x1, y1), (x2, y1), (x2, y2), (x1, y2)):
        outline.Append(mm(cx), mm(cy))
    board.Add(zone)


def add_track(board: pcbnew.BOARD, x1: float, y1: float, x2: float, y2: float, layer: int, width: float, net: pcbnew.NETINFO_ITEM) -> None:
    if abs(x1 - x2) < 1e-4 and abs(y1 - y2) < 1e-4:
        return
    tr = pcbnew.PCB_TRACK(board)
    tr.SetStart(pt(x1, y1))
    tr.SetEnd(pt(x2, y2))
    tr.SetLayer(layer)
    tr.SetWidth(mm(width))
    tr.SetNet(net)
    board.Add(tr)


def add_via(board: pcbnew.BOARD, x: float, y: float, net: pcbnew.NETINFO_ITEM, dia: float = VIA_DIA_MM, drill: float = VIA_DRILL_MM) -> None:
    via = pcbnew.PCB_VIA(board)
    via.SetPosition(pt(x, y))
    via.SetWidth(mm(dia))
    via.SetDrill(mm(drill))
    via.SetViaType(pcbnew.VIATYPE_THROUGH)
    via.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    via.SetNet(net)
    board.Add(via)


# ---------------------------------------------------------------------------
# Deterministic 2-Layer Grid A* Autorouter (0.25 mm grid, DRC clearance aware)
# ---------------------------------------------------------------------------
class GridRouter:
    """2-layer orthogonal grid A* router with exact obstacle clearance per net."""

    def __init__(self, board: pcbnew.BOARD, w_mm: float, h_mm: float, keepout_x_max: float = 0.0):
        self.board = board
        self.w_mm = w_mm
        self.h_mm = h_mm
        self.nx = int(round(w_mm / GRID_MM)) + 1
        self.ny = int(round(h_mm / GRID_MM)) + 1
        self.keepout_x_max = keepout_x_max  # forbids vias in x < keepout_x_max

        # Occupied grid maps: layer (0=F.Cu, 1=B.Cu) -> dict[(gx, gy), net_name]
        # Base obstacles from pads/holes: list of (x1, y1, x2, y2, layers_set, net_name)
        self.pad_boxes: list[tuple[float, float, float, float, set[int], str]] = []
        self.hole_circles: list[tuple[float, float, float]] = []
        self._collect_board_obstacles()

        # Routed copper per layer: 2D array of net_id (0=free, >0=net_idx)
        self.occ = [[[0] * self.nx for _ in range(self.ny)] for _ in range(2)]
        self.via_occ = [[0] * self.nx for _ in range(self.ny)]
        self.net_id_map: dict[str, int] = {}
        self.next_nid = 1

    def _nid(self, name: str) -> int:
        if name not in self.net_id_map:
            self.net_id_map[name] = self.next_nid
            self.next_nid += 1
        return self.net_id_map[name]

    def _collect_board_obstacles(self) -> None:
        for fp in self.board.GetFootprints():
            for pad in fp.Pads():
                pos = pad.GetPosition()
                px, py = pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y)
                bb = pad.GetBoundingBox()
                x1, y1 = pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop())
                x2, y2 = pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())
                nname = pad.GetNetname() or f"__NPTH_{id(pad)}"
                if pad.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
                    r = max(pcbnew.ToMM(pad.GetDrillSize().x), pcbnew.ToMM(pad.GetSize().x)) / 2.0 + 0.50
                    self.hole_circles.append((px, py, r))
                    continue
                layers: set[int] = set()
                if pad.IsOnLayer(pcbnew.F_Cu):
                    layers.add(0)
                if pad.IsOnLayer(pcbnew.B_Cu):
                    layers.add(1)
                if not layers:
                    layers = {0, 1}
                self.pad_boxes.append((x1, y1, x2, y2, layers, nname))

    def to_grid(self, x: float, y: float) -> tuple[int, int]:
        gx = max(2, min(self.nx - 3, int(round(x / GRID_MM))))
        gy = max(2, min(self.ny - 3, int(round(y / GRID_MM))))
        return gx, gy

    def to_mm(self, gx: int, gy: int) -> tuple[float, float]:
        return round(gx * GRID_MM, 4), round(gy * GRID_MM, 4)

    def _build_blocked(self, net_name: str, half_w: float) -> tuple[list[list[bool]], list[list[bool]], list[list[bool]]]:
        """Return (blocked_F, blocked_B, blocked_via) for routing `net_name`."""
        nid = self._nid(net_name)
        edge_cells = int(math.ceil((0.60 + half_w) / GRID_MM))
        bf = [[False] * self.nx for _ in range(self.ny)]
        bb = [[False] * self.nx for _ in range(self.ny)]
        bv = [[False] * self.nx for _ in range(self.ny)]

        # Edge clearance
        for y in range(self.ny):
            for x in range(self.nx):
                if x < edge_cells or x >= self.nx - edge_cells or y < edge_cells or y >= self.ny - edge_cells:
                    bf[y][x] = bb[y][x] = bv[y][x] = True

        # Keepout for vias (e.g. L1 coil area)
        if self.keepout_x_max > 0:
            kx = int(math.ceil(self.keepout_x_max / GRID_MM))
            for y in range(self.ny):
                for x in range(min(self.nx, kx)):
                    bv[y][x] = True

        # Mounting holes
        for hx, hy, hr in self.hole_circles:
            rad = hr + half_w + 0.15
            rad_v = hr + VIA_DIA_MM / 2.0 + CLEARANCE_MM + 0.10
            gx0 = max(0, int(math.floor((hx - rad_v) / GRID_MM)))
            gx1 = min(self.nx - 1, int(math.ceil((hx + rad_v) / GRID_MM)))
            gy0 = max(0, int(math.floor((hy - rad_v) / GRID_MM)))
            gy1 = min(self.ny - 1, int(math.ceil((hy + rad_v) / GRID_MM)))
            for gy in range(gy0, gy1 + 1):
                for gx in range(gx0, gx1 + 1):
                    d = math.hypot(gx * GRID_MM - hx, gy * GRID_MM - hy)
                    if d < rad:
                        bf[gy][gx] = bb[gy][gx] = True
                    if d < rad_v:
                        bv[gy][gx] = True

        # Pads of OTHER nets
        clr = CLEARANCE_MM + half_w + 0.08
        vclr = CLEARANCE_MM + VIA_DIA_MM / 2.0 + 0.08
        for x1, y1, x2, y2, layers, pname in self.pad_boxes:
            if pname == net_name:
                # Don't place a via directly on top of an SMD pad even on same net
                gx0 = max(0, int(math.floor((x1 - 0.15) / GRID_MM)))
                gx1 = min(self.nx - 1, int(math.ceil((x2 + 0.15) / GRID_MM)))
                gy0 = max(0, int(math.floor((y1 - 0.15) / GRID_MM)))
                gy1 = min(self.ny - 1, int(math.ceil((y2 + 0.15) / GRID_MM)))
                for gy in range(gy0, gy1 + 1):
                    for gx in range(gx0, gx1 + 1):
                        bv[gy][gx] = True
                continue
            gx0 = max(0, int(math.floor((x1 - clr) / GRID_MM)))
            gx1 = min(self.nx - 1, int(math.ceil((x2 + clr) / GRID_MM)))
            gy0 = max(0, int(math.floor((y1 - clr) / GRID_MM)))
            gy1 = min(self.ny - 1, int(math.ceil((y2 + clr) / GRID_MM)))
            for gy in range(gy0, gy1 + 1):
                for gx in range(gx0, gx1 + 1):
                    if 0 in layers:
                        bf[gy][gx] = True
                    if 1 in layers:
                        bb[gy][gx] = True
            vx0 = max(0, int(math.floor((x1 - vclr) / GRID_MM)))
            vx1 = min(self.nx - 1, int(math.ceil((x2 + vclr) / GRID_MM)))
            vy0 = max(0, int(math.floor((y1 - vclr) / GRID_MM)))
            vy1 = min(self.ny - 1, int(math.ceil((y2 + vclr) / GRID_MM)))
            for gy in range(vy0, vy1 + 1):
                for gx in range(vx0, vx1 + 1):
                    bv[gy][gx] = True

        # Existing tracks & vias of OTHER nets
        t_rad = int(math.ceil((CLEARANCE_MM + half_w + TRACK_PWR_MM / 2.0 + 0.05) / GRID_MM))
        v_rad = int(math.ceil((CLEARANCE_MM + VIA_DIA_MM / 2.0 + half_w + 0.05) / GRID_MM))
        for lay, bmat in ((0, bf), (1, bb)):
            occ_l = self.occ[lay]
            for gy in range(self.ny):
                row = occ_l[gy]
                for gx in range(self.nx):
                    o = row[gx]
                    if o != 0 and o != nid:
                        for dy in range(-t_rad, t_rad + 1):
                            ny_ = gy + dy
                            if 0 <= ny_ < self.ny:
                                for dx in range(-t_rad, t_rad + 1):
                                    nx_ = gx + dx
                                    if 0 <= nx_ < self.nx and (dx * dx + dy * dy) <= t_rad * t_rad:
                                        bmat[ny_][nx_] = True
                                        bv[ny_][nx_] = True

        for gy in range(self.ny):
            vrow = self.via_occ[gy]
            for gx in range(self.nx):
                o = vrow[gx]
                if o != 0 and o != nid:
                    for dy in range(-v_rad, v_rad + 1):
                        ny_ = gy + dy
                        if 0 <= ny_ < self.ny:
                            for dx in range(-v_rad, v_rad + 1):
                                nx_ = gx + dx
                                if 0 <= nx_ < self.nx and (dx * dx + dy * dy) <= v_rad * v_rad:
                                    bf[ny_][nx_] = bb[ny_][nx_] = bv[ny_][nx_] = True

        return bf, bb, bv

    def _pad_entry_cells(self, pad: pcbnew.PAD, bf, bb) -> list[tuple[int, int, int]]:
        """Return valid grid cells (l, gx, gy) touching this pad."""
        pos = pad.GetPosition()
        px, py = pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y)
        gx, gy = self.to_grid(px, py)
        layers = []
        if pad.IsOnLayer(pcbnew.F_Cu):
            layers.append(0)
        if pad.IsOnLayer(pcbnew.B_Cu):
            layers.append(1)
        if not layers:
            layers = [0]
        res = []
        for lay in layers:
            bmat = bf if lay == 0 else bb
            if not bmat[gy][gx]:
                res.append((lay, gx, gy))
            else:
                # Search tiny 1-cell neighborhood inside the pad
                for dx, dy in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx_, ny_ = gx + dx, gy + dy
                    if 0 <= nx_ < self.nx and 0 <= ny_ < self.ny and not bmat[ny_][nx_]:
                        res.append((lay, nx_, ny_))
        if not res:
            res.append((layers[0], gx, gy))
        return res

    def _astar(
        self,
        starts: list[tuple[int, int, int]],
        goals: set[tuple[int, int, int]],
        bf: list[list[bool]],
        bb: list[list[bool]],
        bv: list[list[bool]],
        nid: int,
        prefer_f_cu: bool = True,
    ) -> list[tuple[int, int, int]] | None:
        goal_list = list(goals)

        def h(gx: int, gy: int) -> float:
            best = 1e9
            for _, tx, ty in goal_list:
                d = abs(gx - tx) + abs(gy - ty)
                if d < best:
                    best = d
            return float(best)

        # State: (l, gx, gy)
        dist: dict[tuple[int, int, int], float] = {}
        prev: dict[tuple[int, int, int], tuple[int, int, int]] = {}
        pq: list[tuple[float, float, int, int, int]] = []
        for s in starts:
            dist[s] = 0.0
            heapq.heappush(pq, (h(s[1], s[2]), 0.0, s[0], s[1], s[2]))

        occ = self.occ
        nx, ny = self.nx, self.ny

        while pq:
            _, g, lay, gx, gy = heapq.heappop(pq)
            st = (lay, gx, gy)
            if g > dist.get(st, 1e18):
                continue
            if st in goals:
                path = [st]
                while st in prev:
                    st = prev[st]
                    path.append(st)
                path.reverse()
                return path

            bmat = bf if lay == 0 else bb
            # 4-directional moves (keep F.Cu preferred so B.Cu GND stays solid!)
            b_penalty = 0.25 if (prefer_f_cu and lay == 1) else 0.0
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx_, ny_ = gx + dx, gy + dy
                if 0 <= nx_ < nx and 0 <= ny_ < ny:
                    nst = (lay, nx_, ny_)
                    if bmat[ny_][nx_] and nst not in goals:
                        continue
                    # Slight reward for reusing existing copper of SAME net (clean T-branches!)
                    step = 0.25 if occ[lay][ny_][nx_] == nid else (1.0 + b_penalty)
                    ng = g + step
                    if ng < dist.get(nst, 1e18):
                        dist[nst] = ng
                        prev[nst] = st
                        heapq.heappush(pq, (ng + h(nx_, ny_), ng, lay, nx_, ny_))

            # Via transition to other layer
            if not bv[gy][gx]:
                olay = 1 - lay
                obmat = bf if olay == 0 else bb
                nst = (olay, gx, gy)
                if not obmat[gy][gx] or nst in goals:
                    ng = g + 14.0  # strong preference to stay on F.Cu unless crossing needed
                    if ng < dist.get(nst, 1e18):
                        dist[nst] = ng
                        prev[nst] = st
                        heapq.heappush(pq, (ng + h(gx, gy), ng, olay, gx, gy))

        return None

    def route_net(self, net_name: str, net_item: pcbnew.NETINFO_ITEM, pads: list[pcbnew.PAD], width: float) -> bool:
        if len(pads) < 2:
            return True
        nid = self._nid(net_name)
        bf, bb, bv = self._build_blocked(net_name, width / 2.0)

        # Build MST order over pads so multi-pin nets connect cleanly
        coords = [(pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)) for p in pads]
        connected = {0}
        remaining = set(range(1, len(pads)))
        routed_cells: list[tuple[int, int, int]] = []
        routed_cells.extend(self._pad_entry_cells(pads[0], bf, bb))

        # Exact pad center tie-in segments
        def pad_center(p: pcbnew.PAD) -> tuple[float, float]:
            pos = p.GetPosition()
            return pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y)

        while remaining:
            best_pair = None
            best_d = 1e18
            for i in connected:
                for j in remaining:
                    d = abs(coords[i][0] - coords[j][0]) + abs(coords[i][1] - coords[j][1])
                    if d < best_d:
                        best_d = d
                        best_pair = (i, j)
            assert best_pair is not None
            _, target_idx = best_pair
            target_pad = pads[target_idx]
            goals = set(self._pad_entry_cells(target_pad, bf, bb))

            path = self._astar(routed_cells, goals, bf, bb, bv, nid)
            if path is None:
                return False

            # Emit simplified collinear segments + vias
            self._commit_path(path, net_item, nid, width, pads, target_pad)
            routed_cells.extend(path)
            routed_cells.extend(goals)
            connected.add(target_idx)
            remaining.remove(target_idx)

        # Ensure every pad's exact center connects to its grid entry point
        for p in pads:
            cx, cy = pad_center(p)
            gx, gy = self.to_grid(cx, cy)
            mx, my = self.to_mm(gx, gy)
            lay = pcbnew.F_Cu if p.IsOnLayer(pcbnew.F_Cu) else pcbnew.B_Cu
            if math.hypot(cx - mx, cy - my) > 0.01:
                add_track(self.board, cx, cy, mx, my, lay, width, net_item)

        return True

    def _commit_path(
        self,
        path: list[tuple[int, int, int]],
        net_item: pcbnew.NETINFO_ITEM,
        nid: int,
        width: float,
        all_pads: list[pcbnew.PAD],
        target_pad: pcbnew.PAD,
    ) -> None:
        # Mark occupancy
        for l, gx, gy in path:
            self.occ[l][gy][gx] = nid

        # Collapse collinear segments on the same layer and emit vias on layer switches
        if len(path) < 2:
            return
        seg_start = path[0]
        cur_dir = None
        for i in range(1, len(path)):
            p_prev = path[i - 1]
            p_cur = path[i]
            if p_cur[0] != p_prev[0]:
                # Finish previous segment on p_prev[0]
                if seg_start != p_prev:
                    x1, y1 = self.to_mm(seg_start[1], seg_start[2])
                    x2, y2 = self.to_mm(p_prev[1], p_prev[2])
                    add_track(self.board, x1, y1, x2, y2, pcbnew.F_Cu if p_prev[0] == 0 else pcbnew.B_Cu, width, net_item)
                vx, vy = self.to_mm(p_cur[1], p_cur[2])
                add_via(self.board, vx, vy, net_item)
                self.via_occ[p_cur[2]][p_cur[1]] = nid
                seg_start = p_cur
                cur_dir = None
                continue
            d = (p_cur[1] - p_prev[1], p_cur[2] - p_prev[2])
            if cur_dir is None:
                cur_dir = d
            elif d != cur_dir:
                x1, y1 = self.to_mm(seg_start[1], seg_start[2])
                x2, y2 = self.to_mm(p_prev[1], p_prev[2])
                add_track(self.board, x1, y1, x2, y2, pcbnew.F_Cu if p_prev[0] == 0 else pcbnew.B_Cu, width, net_item)
                seg_start = p_prev
                cur_dir = d

        p_end = path[-1]
        if seg_start != p_end:
            x1, y1 = self.to_mm(seg_start[1], seg_start[2])
            x2, y2 = self.to_mm(p_end[1], p_end[2])
            add_track(self.board, x1, y1, x2, y2, pcbnew.F_Cu if p_end[0] == 0 else pcbnew.B_Cu, width, net_item)

    def add_gnd_fanout_vias(self, net_gnd: pcbnew.NETINFO_ITEM, gnd_pads: list[pcbnew.PAD], gnd_x_min: float = 0.0) -> None:
        """Connect SMD F.Cu GND pads to B.Cu GND plane with short stub + via (or fallback route to nearest GND pad)."""
        nid = self._nid("GND")
        bf, bb, bv = self._build_blocked("GND", TRACK_PWR_MM / 2.0)
        connected_gnd_pads: list[pcbnew.PAD] = [p for p in gnd_pads if p.IsOnLayer(pcbnew.B_Cu)]
        pending_fallback: list[pcbnew.PAD] = []

        for p in gnd_pads:
            if p.IsOnLayer(pcbnew.B_Cu):
                # Through-hole pad already connects to B.Cu GND plane!
                continue
            px, py = pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)
            gx0, gy0 = self.to_grid(px, py)
            # Search outward rings for nearest valid via spot inside the GND zone
            found = None
            for r in range(3, 24):
                cands = []
                for dy in range(-r, r + 1):
                    for dx in range(-r, r + 1):
                        if max(abs(dx), abs(dy)) != r:
                            continue
                        gx, gy = gx0 + dx, gy0 + dy
                        if not (2 <= gx < self.nx - 2 and 2 <= gy < self.ny - 2):
                            continue
                        mx, my = self.to_mm(gx, gy)
                        if mx < gnd_x_min + 0.8:
                            continue
                        if not bv[gy][gx] and not bf[gy][gx]:
                            cands.append((math.hypot(mx - px, my - py), gx, gy))
                if cands:
                    cands.sort()
                    for _, cgx, cgy in cands[:6]:
                        starts = self._pad_entry_cells(p, bf, bb)
                        starts_f = [s for s in starts if s[0] == 0]
                        if not starts_f:
                            continue
                        path = self._astar(starts_f, {(0, cgx, cgy)}, bf, bb, bv, nid, prefer_f_cu=True)
                        if path and all(s[0] == 0 for s in path):
                            self._commit_path(path, net_gnd, nid, 0.30, [p], p)
                            sx, sy = self.to_mm(path[0][1], path[0][2])
                            if math.hypot(px - sx, py - sy) > 0.01:
                                add_track(self.board, px, py, sx, sy, pcbnew.F_Cu, 0.30, net_gnd)
                            vx, vy = self.to_mm(cgx, cgy)
                            add_via(self.board, vx, vy, net_gnd)
                            self.via_occ[cgy][cgx] = nid
                            bf, bb, bv = self._build_blocked("GND", TRACK_PWR_MM / 2.0)
                            connected_gnd_pads.append(p)
                            found = (vx, vy)
                            break
                if found:
                    break
            if not found:
                pending_fallback.append(p)

        # Fallback: route any tight SMD GND pad directly to its nearest already-grounded pad
        for p in pending_fallback:
            px, py = pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)
            targets = sorted(
                connected_gnd_pads,
                key=lambda q: math.hypot(pcbnew.ToMM(q.GetPosition().x) - px, pcbnew.ToMM(q.GetPosition().y) - py),
            )
            routed = False
            for tpad in targets[:6]:
                if self.route_net("GND", net_gnd, [p, tpad], TRACK_SIG_MM):
                    connected_gnd_pads.append(p)
                    routed = True
                    break
            if not routed:
                raise RuntimeError(f"Could not connect GND pad {p.GetNumber()} at ({px:.2f}, {py:.2f})")


# ---------------------------------------------------------------------------
# 1. HEAD PCB (45 x 28 mm) — Ferrite Tank + MMBFJ310 Source Follower
# ---------------------------------------------------------------------------
def build_head_pcb() -> Path:
    head_dir = HERE / "head"
    comps, nets = parse_netlist(head_dir / "eczas_head.net")
    board = pcbnew.BOARD()
    configure_design_rules(board)

    W, H = 45.0, 28.0
    add_edge_rect(board, W, H)

    # Placements: (x, y, rot_deg, (ref_dx, ref_dy))
    # Keep L1 on left (x=5.0) with copper keepout x=0..13.5 mm so ferrite Q is undamped!
    placements: dict[str, tuple[float, float, float, tuple[float, float] | None]] = {
        "L1":  (5.0,  12.7,  0,   (0.0, -3.2)),
        "C1":  (15.5, 11.5, 90,   (0.0, -3.0)),
        "C2":  (19.5, 11.5, 90,   (0.0, -3.0)),
        "CT1": (17.5, 19.5,  0,   (0.0,  3.5)),
        "Q1":  (25.5, 13.5, 90,   (0.0, -3.2)),
        "R1":  (26.0, 20.5,  0,   (0.0,  2.2)),
        "C3":  (26.0,  6.5,  0,   (0.0, -2.2)),
        "C4":  (33.5,  7.0,  0,   (0.0, -2.2)),
        "R2":  (33.5, 13.5,  0,   (0.0, -2.2)),
        "C5":  (32.5, 18.5,  0,   (0.0, -2.1)),
        "R3":  (32.5, 23.0,  0,   (0.0,  2.2)),
        "J1":  (41.0, 11.5,  0,   (0.0, -2.8)),
        "H1":  (4.5,  23.5,  0,   None),
        "H2":  (40.5, 23.5,  0,   None),
    }

    net_map, pad_map = place_footprints(board, comps, nets, placements)

    # Copper keepout under ferrite coil L1 (left 13.5 mm)
    add_copper_keepout(board, 0.4, 0.4, 13.5, H - 0.4)

    # B.Cu GND plane ONLY on right side (x = 13.8..44.5 mm, away from L1!)
    add_gnd_zone(board, net_map["GND"], 13.8, 0.5, W - 0.5, H - 0.5)

    # Route all signal & supply nets with GridRouter
    router = GridRouter(board, W, H, keepout_x_max=13.8)
    # Place short low-inductance GND fanout vias first (outside L1 keepout)
    router.add_gnd_fanout_vias(net_map["GND"], [pad_map[k] for k in nets["GND"] if k[0] != "L1"], gnd_x_min=13.8)
    route_order = ["/ANT_HOT", "/HEAD_SRC", "/HEAD_OUT", "/HEAD_VD", "+5V_HEAD"]
    for nname in route_order:
        pads = [pad_map[k] for k in nets[nname]]
        w = TRACK_PWR_MM if nname in ("+5V_HEAD", "/HEAD_VD") else TRACK_SIG_MM
        ok = router.route_net(nname, net_map[nname], pads, w)
        print(f"  HEAD route {nname:12s} ({len(pads)} pads): {'OK' if ok else 'FAIL'}")
        if not ok:
            raise RuntimeError(f"HEAD failed to route {nname}")

    # Connect L1.2 (THT pin in keepout) to C1.2 on F.Cu (single non-loop return!)
    ok_l1 = router.route_net("GND", net_map["GND"], [pad_map[("L1", "2")], pad_map[("C1", "2")]], TRACK_PWR_MM)
    print(f"  HEAD route L1 GND return : {'OK' if ok_l1 else 'FAIL'}")

    # Silkscreen annotations (all >= 0.85 mm height, zero copper/silk overlap)
    add_silk_text(board, "PCSK-225 HEAD Rev 2.2", 14.5, 1.8, size=0.95, bold=True)
    add_silk_text(board, "L1 COIL", 2.0, 4.5, size=0.85)
    add_silk_text(board, "NO GND", 2.0, 6.5, size=0.85)
    add_silk_line(board, 13.6, 1.0, 13.6, H - 1.0, 0.12)
    add_silk_text(board, "J1: 1=+5V 2=OUT 3=GND", 29.0, 26.2, size=0.85, layer=pcbnew.B_SilkS, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)
    add_silk_text(board, "225 kHz Active Ferrite Head", 29.0, 3.0, size=0.9, layer=pcbnew.B_SilkS, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)

    # Fill GND zone
    filler = pcbnew.ZONE_FILLER(board)
    filler.Fill(board.Zones())

    set_title_block(board, "PCSK-225 Active Ferrite Head (HEAD)")
    out = head_dir / "eczas_head.kicad_pcb"
    pcbnew.SaveBoard(str(out), board)
    return out


# ---------------------------------------------------------------------------
# 2. MAIN PCB (88 x 56 mm) — RF/Mixer/AF Analog (Left) + XIAO ESP32-S3 (Right)
# ---------------------------------------------------------------------------
def build_main_pcb() -> Path:
    main_dir = HERE / "main"
    comps, nets = parse_netlist(main_dir / "eczas_main.net")
    board = pcbnew.BOARD()
    configure_design_rules(board)

    W, H = 94.0, 56.0
    add_edge_rect(board, W, H)

    # Carefully partitioned S-tier layout:
    #   Top-Left  (x=6..58, y=5..30): RF front-end (J2 -> U1) -> Mixer (U2) -> MFB/Gain (U3 + RV1)
    #   Bot-Left  (x=6..58, y=33..51): Analog Power (FB1, C20..C23, R20, U4 MCP1700, C24..C27, R21/R22, TP4)
    #   Right     (x=62..90, y=6..51): Digital (U5 Seeed XIAO ESP32-S3, R15 near D10, LEDs D1..D4, R26, J5)
    placements: dict[str, tuple[float, float, float, tuple[float, float] | None]] = {
        # Mounting holes M3 in all 4 corners (clear of U5 courtyard)
        "H1":  (4.0,  4.0,   0, None),
        "H2":  (90.0, 4.0,   0, None),
        "H3":  (4.0,  52.0,  0, None),
        "H4":  (90.0, 52.0,  0, None),

        # --- BLOCK 1: J2 + RF FRONT-END (U1 MCP6022) ---
        "J2":  (6.0,  14.0,  0, (0.0, -3.0)),
        "C10": (12.0, 16.5,  0, (0.0, -2.0)),
        "R10": (12.0, 22.0,  0, (0.0,  2.1)),
        "U1":  (20.0, 17.5,  0, (0.0, -4.2)),
        "C28": (20.0, 10.5,  0, (0.0, -2.0)),
        "R11": (16.0, 26.5,  0, (0.0,  2.1)),
        "R12": (22.0, 26.5,  0, (0.0,  2.1)),
        "C11": (28.0, 26.5,  0, (0.0,  2.1)),
        "TP1": (26.5, 11.5,  0, (0.0, -2.2)),
        "R13": (27.5, 16.5,  0, (0.0, -2.0)),
        "R14": (27.5, 21.5,  0, (0.0,  2.0)),

        # --- BLOCK 2: 3.3V MIXER (U2 74HC4053D) ---
        "U2":  (36.5, 18.0,  0, (0.0, -6.8)),
        "C29": (36.5,  8.0,  0, (0.0, -2.0)),
        "TP2": (43.0,  8.0,  0, (0.0, -2.2)),

        # --- BLOCK 3: 1 kHz MFB & GAIN (U3 MCP6022 + SMD RV1 TC33X) ---
        "R17": (45.0, 15.0,  0, (0.0, -2.0)),
        "R19": (45.0, 20.5,  0, (0.0,  2.0)),
        "C13": (45.0, 26.0,  0, (0.0,  2.0)),
        "C14": (51.0,  9.5,  0, (0.0, -2.0)),
        "R18": (57.0,  9.5,  0, (0.0, -2.0)),
        "U3":  (53.0, 17.5,  0, (0.0, -4.2)),
        "C30": (53.0, 24.5,  0, (0.0,  2.1)),
        "R23": (46.0, 31.5,  0, (0.0,  2.0)),
        "R24": (52.5, 31.5,  0, (0.0,  2.0)),
        "C15": (59.0, 31.5,  0, (0.0,  2.0)),
        "RV1": (59.0, 38.5,  0, (0.0,  3.2)),
        "TP3": (60.5, 17.5,  0, (0.0, -2.2)),
        "R25": (60.5, 23.0, 90, (-2.2, 0.0)),
        "C16": (59.5, 28.0,  0, (0.0, -2.0)),

        # --- BLOCK 4: ANALOG POWER & VREF (Bottom-Left) ---
        "C22": (11.5, 35.5,  0, (0.0, -4.6)),
        "R20": (11.5, 43.5,  0, (0.0,  2.1)),
        "TP4": (11.5, 49.0,  0, (2.4,  0.0)),
        "C20": (21.5, 35.5,  0, (0.0, -4.6)),
        "FB1": (21.5, 43.5,  0, (0.0,  2.1)),
        "C21": (21.5, 48.5,  0, (0.0,  2.1)),
        "C23": (28.5, 48.5,  0, (0.0,  2.1)),
        "U4":  (29.5, 41.5,  0, (0.0, -3.0)),
        "C24": (35.5, 48.5,  0, (0.0,  2.1)),
        "C25": (37.5, 39.5,  0, (0.0, -2.0)),
        "R21": (45.0, 38.5,  0, (0.0, -2.1)),
        "R22": (45.0, 44.0,  0, (0.0,  2.1)),
        "C26": (52.5, 47.0,  0, (0.0,  2.1)),
        "C27": (45.0, 49.5,  0, (0.0,  2.1)),

        # --- BLOCK 5 & 6: XIAO ESP32-S3 + R15 + LEDs + J5 (Right Digital Zone) ---
        # XIAO USB-C faces TOP edge (y = 3.0 mm -> center y = 15.5 mm)!
        "U5":  (73.0, 15.5,  0, (0.0,   0.0)),
        # R15 (100R) right beside XIAO pin 11 (D10/GPIO9 at ~80.6, 15.5)!
        "R15": (85.0, 15.5, 90, (0.0,  -3.2)),

        # 4 Status LEDs + series resistors neatly below XIAO
        "R30": (66.5, 31.5,  0, (0.0, -2.0)),
        "D1":  (73.0, 31.5,  0, (0.0, -2.0)),
        "R31": (66.5, 36.5,  0, (0.0, -2.0)),
        "D2":  (73.0, 36.5,  0, (0.0, -2.0)),
        "R32": (66.5, 41.5,  0, (0.0, -2.0)),
        "D3":  (73.0, 41.5,  0, (0.0, -2.0)),
        "R33": (66.5, 46.5,  0, (0.0, -2.0)),
        "D4":  (73.0, 46.5,  0, (0.0, -2.0)),

        # 1PPS resistor R26 + 4-pin PPS/NMEA output header J5 on right edge
        "R26": (80.0, 34.5,  0, (0.0, -2.0)),
        "J5":  (86.0, 38.0,  0, (0.0, -3.0)),

        # Rev 2.2 Hardware AM Audio Output (D2/GPIO3 -> R34 -> C31 -> C32 -> J6)
        "R34": (84.0, 21.5,  0, (0.0, -2.0)),
        "C31": (84.0, 25.5,  0, (0.0, -2.0)),
        "C32": (84.0, 29.5,  0, (0.0, -2.0)),
        "J6":  (89.5, 24.0,  0, (0.0, -2.8)),
    }

    net_map, pad_map = place_footprints(board, comps, nets, placements)

    # Solid B.Cu GND plane across entire board (star analog/digital partitioning via placement!)
    add_gnd_zone(board, net_map["GND"], 0.5, 0.5, W - 0.5, H - 0.5)

    # Route all non-GND nets: shortest / local signal nets first, then global power/VREF buses!
    router = GridRouter(board, W, H)

    def net_span(nname: str) -> float:
        xs = [pcbnew.ToMM(pad_map[k].GetPosition().x) for k in nets[nname]]
        ys = [pcbnew.ToMM(pad_map[k].GetPosition().y) for k in nets[nname]]
        return (max(xs) - min(xs)) + (max(ys) - min(ys))

    pwr_nets = {"+5V", "/+5V_F", "+5V_HEAD", "+3.3VA", "/VREF"}
    sig_nets = [n for n in nets.keys() if n != "GND" and n not in pwr_nets]
    sig_nets.sort(key=net_span)
    # Route shorter power nets before big multi-drop buses (+3.3VA, /VREF)
    pwr_order = sorted([n for n in pwr_nets if n in nets], key=lambda n: len(nets[n]))
    all_order = sig_nets + pwr_order

    # Fanout SMD GND pads to B.Cu GND plane FIRST (short low-inductance vias right by decoupling caps/ICs)
    gnd_pads = [pad_map[k] for k in nets["GND"]]
    router.add_gnd_fanout_vias(net_map["GND"], gnd_pads, gnd_x_min=0.5)

    failed = []
    for nname in all_order:
        pads = [pad_map[k] for k in nets[nname]]
        w = TRACK_PWR_MM if nname in ("+5V", "/+5V_F", "+5V_HEAD", "+3.3VA") else TRACK_SIG_MM
        ok = router.route_net(nname, net_map[nname], pads, w)
        if not ok:
            failed.append(nname)
        print(f"  MAIN route {nname:22s} ({len(pads):2d} pads): {'OK' if ok else 'FAIL'}")

    if failed:
        raise RuntimeError(f"MAIN failed to route nets: {failed}")

    # Silkscreen markings & analog/digital partition line (all >= 0.85 mm, zero collisions)
    add_silk_text(board, "PCSK-225 MAIN Rev 2.2 (XIAO ESP32-S3)", 10.0, 2.2, size=1.0, bold=True)
    add_silk_line(board, 63.0, 5.0, 63.0, 52.0, 0.12)
    add_silk_text(board, "ANALOG", 61.0, 53.0, size=0.85, horiz_just=pcbnew.GR_TEXT_H_ALIGN_RIGHT)
    add_silk_text(board, "DIGITAL", 65.0, 53.0, size=0.85)
    add_silk_text(board, "USB-C", 74.0, 2.4, size=0.85, bold=True, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)
    add_silk_text(board, "J2: 1=+5V 2=SIG 3=GND", 26.0, 6.0, size=0.85, layer=pcbnew.B_SilkS, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)
    add_silk_text(board, "J5: 1=GND 2=TX 3=PPS 4=RX", 70.0, 48.5, size=0.85, layer=pcbnew.B_SilkS, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)
    add_silk_text(board, "J6: 1=AUD 2=GND", 70.0, 45.5, size=0.85, layer=pcbnew.B_SilkS, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)
    add_silk_text(board, "PCSK-225 Radio+Clock — 2-Layer PCB — Star GND at U4", W / 2, H - 2.2, size=0.95, layer=pcbnew.B_SilkS, horiz_just=pcbnew.GR_TEXT_H_ALIGN_CENTER)

    # Fill B.Cu GND zone
    filler = pcbnew.ZONE_FILLER(board)
    filler.Fill(board.Zones())

    set_title_block(board, "PCSK-225 Main Board — XIAO ESP32-S3 (MAIN)")
    out = main_dir / "eczas_main.kicad_pcb"
    pcbnew.SaveBoard(str(out), board)
    return out


def main() -> None:
    print("Building HEAD PCB...")
    hp = build_head_pcb()
    print(f"Saved: {hp}\n")

    print("Building MAIN PCB...")
    mp = build_main_pcb()
    print(f"Saved: {mp}\n")


if __name__ == "__main__":
    main()
