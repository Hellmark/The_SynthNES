import uuid, math
from sexpr import parse, dump, find, unq, libsym, pins
from design import COMP, PICO_PINS, PCM_PINS

def U(): return str(uuid.uuid4())
ROOT = U()
F = '(effects (font (size 1.27 1.27)))'
FH = '(effects (font (size 1.27 1.27)) hide)'

# ------------------------------------------------------------ project symbol library
def pin_s(typ, x, y, rot, name, num, length=5.08):
    return (f'(pin {typ} line (at {x:.2f} {y:.2f} {rot}) (length {length}) (name "{name}" {F}) (number "{num}" {F}))')

def pico_type(n):
    nm = PICO_PINS[n]
    if nm in ('GND', 'AGND'): return 'power_in'
    if nm in ('3V3_OUT', 'VSYS'): return 'power_out'
    if nm.startswith('GP'): return 'bidirectional'
    return 'passive'

pico_pins = []
for n in range(1, 21):  pico_pins.append(pin_s(pico_type(n), -15.24, 24.13 - (n - 1) * 2.54, 0, PICO_PINS[n], n))
for n in range(21, 41): pico_pins.append(pin_s(pico_type(n), 15.24, -24.13 + (n - 21) * 2.54, 180, PICO_PINS[n], n))
pcm_types = {1: 'input', 2: 'input', 3: 'input', 4: 'input', 5: 'power_in', 6: 'power_in'}
pcm_pins = [pin_s(pcm_types[n], -10.16, 6.35 - (n - 1) * 2.54, 0, PCM_PINS[n], n) for n in range(1, 7)]

def symdef(name, ref, value, fp, ds, rect, pinlist, refy, valy):
    return (f'(symbol "{name}" (pin_names (offset 1.016)) (in_bom yes) (on_board yes)'
            f' (property "Reference" "{ref}" (at 0 {refy} 0) {F}) (property "Value" "{value}" (at 0 {valy} 0) {F})'
            f' (property "Footprint" "{fp}" (at 0 0 0) {FH}) (property "Datasheet" "{ds}" (at 0 0 0) {FH})'
            f' (symbol "{name}_0_1" (rectangle (start {rect[0]} {rect[1]}) (end {rect[2]} {rect[3]}) (stroke (width 0.254) (type default)) (fill (type background))))'
            f' (symbol "{name}_1_1" {" ".join(pinlist)}))')

LOCAL = {
 'Pico2W': symdef('Pico2W', 'U', 'Pico 2 W', 'synth:RaspberryPi_Pico2W_Socket',
                  'https://datasheets.raspberrypi.com/pico/pico-2-w-datasheet.pdf', (-10.16, 26.67, 10.16, -26.67), pico_pins, 29.21, -29.21),
 'GY-PCM5102': symdef('GY-PCM5102', 'J', 'GY-PCM5102', 'synth:GY-PCM5102_Socket',
                      'https://www.ti.com/lit/ds/symlink/pcm5102a.pdf', (-5.08, 8.89, 5.08, -8.89), pcm_pins, 11.43, -11.43),
}
open('../kicad/synth.kicad_sym', 'w').write('(kicad_symbol_lib (version 20220914) (generator kicad_symbol_editor)\n  '
                                       + '\n  '.join(LOCAL.values()) + '\n)\n')

def get_sym(lib_id):
    lib, name = lib_id.split(':')
    if lib == 'synth': return parse(LOCAL[name])[0]
    return libsym(lib, name)

# ------------------------------------------------------------ schematic placement (mm, A4 landscape, y down)
POS = {
 'U1': (101.6, 96.52),
 'J2': (210.82, 63.5), 'C2': (175.26, 63.5),
 'J1': (27.94, 157.48), 'R1': (55.88, 152.4), 'D1': (68.58, 165.1),
 'U2': (101.6, 160.02), 'C1': (124.46, 165.1), 'R2': (134.62, 149.86),
 'J3': (190.5, 124.46),
}
STUB = 2.54
POWER_SYMS = {'GND': 'power:GND', '+3V3': 'power:+3V3'}

out = []          # schematic body items
used = {}         # lib_id -> symbol sexpr
pwr_n = [0]

def add_symbol(lib_id, ref, value, fp, x, y, pinnums, rot=0, valpos=None):
    sym = get_sym(lib_id); used[lib_id] = sym
    props = []
    for p in find(sym, 'property'):
        key = unq(p[1]); at = find(p, 'at')[0]
        if key.startswith('ki_'): continue
        val = {'Reference': ref, 'Value': value, 'Footprint': fp}.get(key, unq(p[2]))
        eff = find(p, 'effects'); eff = dump(eff[0]) if eff else F
        px_, py_ = x + float(at[1]), y - float(at[2])
        if valpos and key == 'Value':
            px_, py_, just = valpos
            eff = FH if just == 'hide' else (f'(effects (font (size 1.27 1.27)) (justify {just}))' if just else F)
        elif valpos:
            px_, py_ = x, y
        ang = (rot if rot in (90, 270) else 0) if valpos else (at[3] if len(at) > 3 else 0)
        props.append(f'(property "{key}" "{val}" (at {px_:.2f} {py_:.2f} {ang}) {eff})')
    pin_s_ = ' '.join(f'(pin "{n}" (uuid {U()}))' for n in pinnums)
    out.append(f'(symbol (lib_id "{lib_id}") (at {x:.2f} {y:.2f} {rot}) (unit 1) (in_bom yes) (on_board yes) (dnp no)'
               f' (uuid {U()}) {" ".join(props)} {pin_s_}'
               f' (instances (project "The_SynthNES" (path "/{ROOT}" (reference "{ref}") (unit 1)))))')

ROT = {'GND': {(1, 0): 90, (-1, 0): 270, (0, -1): 180, (0, 1): 0},
       '+3V3': {(1, 0): 270, (-1, 0): 90, (0, -1): 0, (0, 1): 180}}
def add_power(net, x, y, o=None):
    pwr_n[0] += 1
    rot, valpos = 0, None
    if o and net in ROT:
        rot = ROT[net][o]; d = 5.8 if o[0] else 4.3
        just = {1: 'left', -1: 'hide', 0: None}[o[0]]
        if net == 'GND' and o[0]: just = 'hide'
        valpos = (x + o[0] * d, y + o[1] * d + (0.5 if o[0] else (0.0 if o[1] > 0 else 0.0)), just)
        if net == '+3V3' and o[0] == -1: valpos = (x - 4.5, y - 1.6, None)
        if o[1] == 1: valpos = (x, y + 5.6, None)
        if o[1] == -1: valpos = (x, y - 5.2, None)
    add_symbol(POWER_SYMS.get(net, 'power:PWR_FLAG'), f'#PWR{pwr_n[0]:02d}', net if net in POWER_SYMS else 'PWR_FLAG', '', x, y, ['1'], rot, valpos)

def wire(x1, y1, x2, y2):
    out.append(f'(wire (pts (xy {x1:.2f} {y1:.2f}) (xy {x2:.2f} {y2:.2f})) (stroke (width 0) (type default)) (uuid {U()}))')

def label(net, x, y, ox, oy):
    ang = {(1, 0): 0, (-1, 0): 180, (0, -1): 90, (0, 1): 270}[(ox, oy)]
    just = 'left bottom' if ang in (0, 90) else 'right bottom'
    out.append(f'(label "{net}" (at {x:.2f} {y:.2f} {ang}) (effects (font (size 1.27 1.27)) (justify {just})) (uuid {U()}))')

def noconnect(x, y): out.append(f'(no_connect (at {x:.2f} {y:.2f}) (uuid {U()}))')

for ref, (lib_id, value, fp, pinmap, _) in COMP.items():
    if lib_id is None: continue
    x, y = POS[ref]
    sym = get_sym(lib_id); pl = pins(sym)
    add_symbol(lib_id, ref, value, fp, x, y, [p['num'] for p in pl])
    for p in pl:
        px, py = x + p['x'], y - p['y']
        r = math.radians(p['rot']); ox, oy = round(-math.cos(r)), round(math.sin(r))
        net = pinmap.get(p['num']) or (pinmap.get(int(p['num'])) if p['num'].isdigit() else None)
        if not net:
            if p['type'] != 'no_connect': noconnect(px, py)
            continue
        ex, ey = px + ox * STUB, py + oy * STUB
        wire(px, py, ex, ey)
        if net in POWER_SYMS:
            add_power(net, ex, ey, (ox, oy))
        else:
            label(net, ex, ey, ox, oy)

# power flags: GND has only power inputs, so mark it as driven
for (fx, fy) in [(30.48, 40.64)]:
    add_power('PWR_FLAG', fx, fy); wire(fx, fy, fx, fy + 5.08); add_power('GND', fx, fy + 5.08)

notes = [
 (20.32, 30.48, 'Power: USB 5V into the Pico. VSYS feeds the DAC board (its own regulators make clean 3.3V).'),
 (20.32, 34.29, 'Pico GND pins 18 and 23 are left open: they sit in the antenna clear zone (all Pico GND pins are joined on the module).'),
 (165.1, 40.64, 'GY-PCM5102 solder jumpers (back of board): FLT=L  DEMP=L  XSMT=H  FMT=L'),
 (165.1, 44.45, 'SCK tied to GND = internal PLL. Check the header order on your board before soldering.'),
 (20.32, 132.08, 'MIDI IN, TRS Type A: Ring = source (DIN pin 4), Tip = sink (DIN pin 5). Sleeve left open per MIDI spec.'),
 (165.1, 106.68, 'J3 -> panel pots (10k linear): outer legs to 3V3 and GND, wiper to DUTY / DECAY / VIB.'),
 (165.1, 110.49, 'Swap the outer legs if a knob runs backwards.'),
 (20.32, 135.89, 'Jack J1 is a PJ-307 style 5-pin part: confirm which side pin is Tip with a plug and a meter before soldering.'),
]
for (x, y, t) in notes:
    out.append(f'(text "{t}" (at {x} {y} 0) (effects (font (size 1.27 1.27)) (justify left bottom)) (uuid {U()}))')

# ------------------------------------------------------------ write
libs = []
for lib_id, sym in used.items():
    s = list(sym); s[1] = f'"{lib_id}"'
    libs.append(dump(s))
doc = (f'(kicad_sch (version 20230121) (generator eeschema) (uuid {ROOT}) (paper "A4")\n'
       f'  (title_block (title "The_SynthNES - Pico 2 W + PCM5102A + MIDI") (date "2026-12-02") (rev "2")'
       f' (comment 1 "50 x 70 mm, 2 layer, all through-hole, knobs off-board"))\n'
       f'  (lib_symbols\n    ' + '\n    '.join(libs) + '\n  )\n  '
       + '\n  '.join(out) +
       f'\n  (sheet_instances (path "/" (page "1")))\n)\n')
open('../kicad/The_SynthNES.kicad_sch', 'w').write(doc)
print('symbols placed:', sum(1 for o in out if o.startswith('(symbol')))
