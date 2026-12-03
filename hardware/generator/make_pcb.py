import sys, math, heapq
import numpy as np
import pcbnew
from design import COMP, BOARD_W, BOARD_H, POWER_NETS, KEEPOUT

OX, OY = 100.0, 100.0          # board origin on the KiCad sheet
G = 0.25                        # router grid (mm)
CLR = 0.2                       # copper clearance
MARGIN = 0.05                   # extra safety on top of clearance
W_SIG, W_PWR = 0.3, 0.5
VIA_D, VIA_DRILL = 0.8, 0.4
ANT = KEEPOUT
FPDIR = '/usr/share/kicad/footprints/'

def mm(v): return pcbnew.FromMM(v)
def P(x, y): return pcbnew.VECTOR2I(mm(OX + x), mm(OY + y))
def bx(v): return pcbnew.ToMM(v) - OX
def by(v): return pcbnew.ToMM(v) - OY

board = pcbnew.BOARD()
ds = board.GetDesignSettings()
ds.SetCopperLayerCount(2)
ds.m_TrackMinWidth = mm(0.2); ds.m_MinClearance = mm(CLR); ds.m_ViasMinSize = mm(0.6)
nc = ds.m_NetSettings.m_DefaultNetClass
nc.SetClearance(mm(CLR)); nc.SetTrackWidth(mm(W_SIG)); nc.SetViaDiameter(mm(VIA_D)); nc.SetViaDrill(mm(VIA_DRILL))

# ---------------------------------------------------------------- outline
pts = [(0, 0), (BOARD_W, 0), (BOARD_W, BOARD_H), (0, BOARD_H)]
for i in range(4):
    s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(P(*pts[i])); s.SetEnd(P(*pts[(i + 1) % 4])); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
    board.Add(s)

# ---------------------------------------------------------------- nets
nets = {}
for ref, (_, _, _, pinmap, _) in COMP.items():
    for n in pinmap.values():
        if n not in nets:
            ni = pcbnew.NETINFO_ITEM(board, n); board.Add(ni); nets[n] = ni

# ---------------------------------------------------------------- footprints
def load(fpid):
    lib, name = fpid.split(':')
    path = '../kicad/synth.pretty' if lib == 'synth' else FPDIR + lib + '.pretty'
    fp = pcbnew.FootprintLoad(path, name)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp

def padpos(fp, num):
    for p in fp.Pads():
        if p.GetNumber() == str(num): return bx(p.GetPosition().x), by(p.GetPosition().y)

fps = {}
for ref, (libid, value, fpid, pinmap, place) in COMP.items():
    fp = load(fpid)
    for gi in list(fp.GraphicalItems()):
        if gi.GetLayer() == pcbnew.Edge_Cuts: fp.Remove(gi)
    board.Add(fp)
    fp.SetReference(ref); fp.SetValue(value)
    if place[0] in ('at', 'rot'):
        fp.SetPosition(P(place[1], place[2])); fp.SetOrientationDegrees(place[3])
    elif place[0] == 'pico':
        fp.SetPosition(P(place[1], place[2]))
        for ang in (90, 270):
            fp.SetOrientationDegrees(ang)
            if padpos(fp, 1)[0] > place[1] + 20: break      # USB (pin 1 end) at the right edge
    elif place[0] == 'pads':
        (x1, y1), (x2, y2) = place[1], place[2]
        for ang in (0, 90, 180, 270):
            fp.SetOrientationDegrees(ang); fp.SetPosition(P(x1, y1))
            # pad 1 may not be at the origin: shift so pad 1 lands on target
            px, py = padpos(fp, 1); fp.SetPosition(P(x1 + (x1 - px), y1 + (y1 - py)))
            qx, qy = padpos(fp, 2)
            if abs(qx - x2) < 0.05 and abs(qy - y2) < 0.05: break
        else:
            sys.exit(f'{ref}: cannot orient pads to {place}')
    for p in fp.Pads():
        n = pinmap.get(p.GetNumber()) or pinmap.get(int(p.GetNumber()) if p.GetNumber().isdigit() else None)
        if n: p.SetNet(nets[n])
    fps[ref] = fp

# ---------------------------------------------------------------- router
NX, NY = int(round(BOARD_W / G)) + 1, int(round(BOARD_H / G)) + 1
XS = np.arange(NX) * G; YS = np.arange(NY) * G
LAYERS = [pcbnew.F_Cu, pcbnew.B_Cu]

padtag = {}
items = []   # (net, layers(set of 0/1), kind, geom)
for fp in fps.values():
    for p in fp.Pads():
        bb = p.GetBoundingBox()
        x0, y0, x1, y1 = bx(bb.GetX()), by(bb.GetY()), bx(bb.GetRight()), by(bb.GetBottom())
        circ = p.GetShape() == pcbnew.PAD_SHAPE_CIRCLE
        items.append((p.GetNetname() or f'_nc_{id(p)}', {0, 1}, 'circle' if circ else 'rect', (x0, y0, x1, y1)))
        padtag[len(items) - 1] = (fp.GetReference(), p.GetNumber())
        if p.GetDrillSizeX() > 0:   # hole clearance for unplated mounting holes, too
            pass

def dist_field(kind, g, ix0, ix1, iy0, iy1):
    X, Y = np.meshgrid(XS[ix0:ix1], YS[iy0:iy1], indexing='ij')
    if kind == 'circle':
        x0, y0, x1, y1 = g; cx, cy, r = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2
        return np.hypot(X - cx, Y - cy) - r
    if kind == 'rect':
        x0, y0, x1, y1 = g
        dx = np.maximum(np.maximum(x0 - X, X - x1), 0); dy = np.maximum(np.maximum(y0 - Y, Y - y1), 0)
        return np.hypot(dx, dy)
    if kind == 'seg':
        (ax, ay, bx_, by_, w) = g
        vx, vy = bx_ - ax, by_ - ay; L2 = vx * vx + vy * vy or 1e-9
        t = np.clip(((X - ax) * vx + (Y - ay) * vy) / L2, 0, 1)
        return np.hypot(X - (ax + t * vx), Y - (ay + t * vy)) - w / 2
    if kind == 'via':
        cx, cy, d = g
        return np.hypot(X - cx, Y - cy) - d / 2

def item_bbox(kind, g, infl):
    if kind in ('circle', 'rect'): x0, y0, x1, y1 = g
    elif kind == 'seg': x0, x1 = sorted((g[0], g[2])); y0, y1 = sorted((g[1], g[3])); infl += g[4]
    else: x0, x1, y0, y1 = g[0], g[0], g[1], g[1]; infl += g[2]
    ix0 = max(0, int((x0 - infl) / G) - 1); ix1 = min(NX, int((x1 + infl) / G) + 2)
    iy0 = max(0, int((y0 - infl) / G) - 1); iy1 = min(NY, int((y1 + infl) / G) + 2)
    return ix0, ix1, iy0, iy1

def blocked_for(net, infl):
    B = np.zeros((2, NX, NY), bool)
    # board edge
    kx0, ky0, kx1, ky1 = KEEPOUT
    B[:, :int((kx1 + infl) / G) + 1, :int((ky1 + infl) / G) + 1] = True
    e = int(math.ceil((0.5 + infl - CLR) / G))
    B[:, :e, :] = B[:, -e:, :] = True; B[:, :, :e] = B[:, :, -e:] = True
    for (n, lays, kind, g) in items:
        if n == net: continue
        ix0, ix1, iy0, iy1 = item_bbox(kind, g, infl)
        m = dist_field(kind, g, ix0, ix1, iy0, iy1) < infl
        for l in lays: B[l, ix0:ix1, iy0:iy1] |= m
    return B

def own_cells(net, only=None):
    """cells (l,ix,iy) on the centre of own copper usable as connection points, per item"""
    groups = []
    for idx, (n, lays, kind, g) in enumerate(items):
        if n != net: continue
        if only is not None and padtag.get(idx) not in only: continue
        cells = set()
        if kind in ('circle', 'rect'):
            x0, y0, x1, y1 = g; cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
            r = min(x1 - x0, y1 - y0) / 2 - 0.2
            for ix in range(int((cx - r) / G), int((cx + r) / G) + 2):
                for iy in range(int((cy - r) / G), int((cy + r) / G) + 2):
                    if abs(ix * G - cx) <= r and abs(iy * G - cy) <= r:
                        for l in lays: cells.add((l, ix, iy))
        groups.append((idx, cells))
    return groups

ant_pen = np.ones((NX, NY))
LAYER_COST = [1.0, 1.6]          # keep the bottom layer mostly for the ground plane
VIA_COST = 12.0
DIRS = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)]

def astar(starts, targets, B, BV):
    tl = list(targets)
    tx = np.array([t[1] for t in tl]); ty = np.array([t[2] for t in tl])
    def h(ix, iy): return float(np.min(np.maximum(np.abs(tx - ix), np.abs(ty - iy))))
    openh = []; gbest = {}; came = {}
    for s in starts:
        if B[s]: continue
        gbest[s] = 0; heapq.heappush(openh, (h(s[1], s[2]), 0.0, s, None))
    tset = set(targets)
    while openh:
        f, gc, s, d = heapq.heappop(openh)
        if gc > gbest.get(s, 1e18): continue
        if s in tset:
            path = [s]
            while path[-1] in came: path.append(came[path[-1]])
            return path[::-1]
        l, ix, iy = s
        for dx, dy, c in DIRS:
            nx_, ny_ = ix + dx, iy + dy
            if not (0 <= nx_ < NX and 0 <= ny_ < NY) or B[l, nx_, ny_]: continue
            if dx and dy and (B[l, ix + dx, iy] or B[l, ix, iy + dy]): continue
            ncst = gc + c * LAYER_COST[l] * ant_pen[nx_, ny_] + (0.3 if d and d != (dx, dy) else 0)
            ns = (l, nx_, ny_)
            if ncst < gbest.get(ns, 1e18):
                gbest[ns] = ncst; came[ns] = s
                heapq.heappush(openh, (ncst + h(nx_, ny_), ncst, ns, (dx, dy)))
        if not BV[ix, iy]:
            ns = (1 - l, ix, iy); ncst = gc + VIA_COST
            if not B[ns] and ncst < gbest.get(ns, 1e18):
                gbest[ns] = ncst; came[ns] = s
                heapq.heappush(openh, (ncst + h(ix, iy), ncst, ns, None))
    return None

def add_path(net, path, w):
    segs = []; vias = []
    i = 0
    while i < len(path) - 1:
        l, x, y = path[i]
        if path[i + 1][0] != l:
            vias.append((x * G, y * G)); i += 1; continue
        j = i + 1
        d = (path[j][1] - x, path[j][2] - y)
        while j + 1 < len(path) and path[j + 1][0] == l and (path[j + 1][1] - path[j][1], path[j + 1][2] - path[j][2]) == d:
            j += 1
        segs.append((l, x * G, y * G, path[j][1] * G, path[j][2] * G)); i = j
    for (l, x0, y0, x1, y1) in segs:
        t = pcbnew.PCB_TRACK(board); t.SetStart(P(x0, y0)); t.SetEnd(P(x1, y1)); t.SetWidth(mm(w))
        t.SetLayer(LAYERS[l]); t.SetNet(nets[net]); board.Add(t)
        items.append((net, {l}, 'seg', (x0, y0, x1, y1, w)))
    for (x, y) in vias:
        v = pcbnew.PCB_VIA(board); v.SetPosition(P(x, y)); v.SetWidth(mm(VIA_D)); v.SetDrill(mm(VIA_DRILL))
        v.SetNet(nets[net]); board.Add(v)
        items.append((net, {0, 1}, 'via', (x, y, VIA_D)))
    # centre-line cells become valid targets for later connections of this net
    return {(l, x, y) for (l, x, y) in path}

EXTRA = [('GND', {('U2', '5'), ('C1', '2')})]
ROUTE_ORDER = ['MIDI_A', 'MIDI_SINK', 'MIDI_SRC', 'MIDI_RX', 'I2S_BCK', 'I2S_LCK', 'I2S_DIN',
               'KNOB_DUTY', 'KNOB_DECAY', 'KNOB_VIB', '+3V3', 'VSYS']
failed = []
for job in ROUTE_ORDER + EXTRA:
    net, only = (job, None) if isinstance(job, str) else job
    w = W_PWR if net in POWER_NETS or net == 'GND' else W_SIG
    B = blocked_for(net, CLR + MARGIN + w / 2)
    BV = blocked_for(net, CLR + MARGIN + VIA_D / 2).any(axis=0)
    groups = own_cells(net, only)
    pads = [c for _, c in groups]
    # connect pads greedily: tree grows from the first pad
    tree = set(pads[0]); remaining = pads[1:]
    while remaining:
        # nearest remaining pad to the tree
        tl = np.array([(c[1], c[2]) for c in tree])
        def dmin(cs):
            a = np.array([(c[1], c[2]) for c in cs]); return np.min(np.abs(a[:, None, :] - tl[None, :, :]).sum(-1))
        remaining.sort(key=dmin)
        src = remaining.pop(0)
        path = astar(src, tree, B, BV)
        if path is None:
            failed.append(net); print('FAILED', net); break
        tree |= add_path(net, path, w) | src
        B = blocked_for(net, CLR + MARGIN + w / 2)
        BV = blocked_for(net, CLR + MARGIN + VIA_D / 2).any(axis=0)
    print('routed', net)

# ---------------------------------------------------------------- ground pours + antenna keep-out
def zone(layer, poly, net=None, keepout=False):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    if keepout:
        z.SetIsRuleArea(True); z.SetDoNotAllowCopperPour(True)
        z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        z.SetLayerSet(pcbnew.LSET(pcbnew.F_Cu).AddLayer(pcbnew.B_Cu))
    else:
        z.SetNet(nets[net]); z.SetLocalClearance(mm(0.3)); z.SetMinThickness(mm(0.25))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetThermalReliefGap(mm(0.4)); z.SetThermalReliefSpokeWidth(mm(0.5))
    ol = z.Outline(); ol.NewOutline()
    for (x, y) in poly: ol.Append(mm(OX + x), mm(OY + y))
    board.Add(z); return z

outline = [(0.3, 0.3), (BOARD_W - 0.3, 0.3), (BOARD_W - 0.3, BOARD_H - 0.3), (0.3, BOARD_H - 0.3)]
zones = [zone(pcbnew.F_Cu, outline, 'GND'), zone(pcbnew.B_Cu, outline, 'GND')]
zone(pcbnew.F_Cu, [(ANT[0], ANT[1]), (ANT[2], ANT[1]), (ANT[2], ANT[3]), (ANT[0], ANT[3])], keepout=True)

# stitching vias around the board (only where clear of everything else)
Bst = blocked_for(None, CLR + 0.3 + VIA_D / 2).any(axis=0)
stitch = []
for x in np.arange(2.0, BOARD_W - 1.5, 6.0):
    for y in np.arange(2.0, BOARD_H - 1.5, 6.0):
        if x <= ANT[2] + 2 and y <= ANT[3] + 2: continue
        ix, iy = int(round(x / G)), int(round(y / G))
        if not Bst[ix, iy]:
            v = pcbnew.PCB_VIA(board); v.SetPosition(P(ix * G, iy * G)); v.SetWidth(mm(VIA_D)); v.SetDrill(mm(VIA_DRILL))
            v.SetNet(nets['GND']); board.Add(v); stitch.append((x, y))
print('stitch vias', len(stitch))

# ---------------------------------------------------------------- silkscreen labels
def silk(t, x, y, size=1.0, layer=pcbnew.F_SilkS):
    tx = pcbnew.PCB_TEXT(board); tx.SetText(t); tx.SetPosition(P(x, y)); tx.SetLayer(layer)
    tx.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); tx.SetTextThickness(mm(size * 0.15)); tx.SetMirrored(layer == pcbnew.B_SilkS); board.Add(tx)
silk('MIDI IN (TRS-A)', 8.6, 33.6, 0.9)
silk('DUTY DECAY VIB 3V3 GND', 50.8, 30.2, 0.8)
silk('ANTENNA', 9.5, 11.5, 1.0)
silk('CLEAR ZONE', 9.5, 13.5, 1.0)
silk('no metal here', 9.5, 15.5, 0.8)
REF_POS = {'U1': (44.0, 12.0), 'U2': (22.3, 28.6), 'J1': (8.0, 41.0), 'D1': (24.4, 46.6), 'C1': (32.7, 28.3),
           'R2': (29.3, 28.3), 'C2': (32.6, 46.7), 'R1': (16.0, 44.8), 'J2': (54.0, 37.2), 'J3': (43.2, 27.5)}
for r, (x, y) in REF_POS.items():
    fps[r].Reference().SetPosition(P(x, y)); fps[r].Reference().SetTextAngleDegrees(0)
for h in ('H1', 'H2', 'H3'): fps[h].Reference().SetVisible(False)
for r, n in (('U2', '5'), ('J2', '1')):          # isolated by neighbours: give these GND pads a solid pour joint
    for p in fps[r].Pads():
        if p.GetNumber() == n: p.SetZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
silk('The_SynthNES v2', 52.0, 48.0, 1.0, pcbnew.B_SilkS)

pcbnew.SaveBoard('../kicad/The_SynthNES.kicad_pcb', board)
print('failed:', failed)
