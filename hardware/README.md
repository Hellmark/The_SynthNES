# The_SynthNES board

A 50 × 70 mm board for the Pico 2 W, the GY-PCM5102 DAC board, the TRS MIDI in jack with its H11L1 opto, and a header for three knobs. It is laid out for **milling on double-sided copper-clad**: everything is through-hole and soldered on the bottom, and the holes aren't plated. The same files can go to a board maker as they are.

| Top (GND plane) | Bottom (traces) |
|---|---|
| ![Top copper](kicad/pcb_top.png) | ![Bottom copper](kicad/pcb_bottom.png) |

Both pictures look down through the board from the top. The top one has the part outlines and labels (yellow); the bottom one is the copper alone.

## Before milling: check these on the real parts

| Check | Assumed in the design | If it's different |
|---|---|---|
| Which side pin of the MIDI jack is the tip | The right-hand one, seen from the top with the opening toward you | Swap the T and R pads in `kicad/synth.pretty/Jack_3.5mm_PJ-307_5pin.kicad_mod`, update the footprint on the board, fix the two traces |
| The jack's pin positions | The Amazon PJ-307-style 5-pin jack as measured: sleeve at the front center, tip and ring 5 mm back at ±5 mm, switch pins 10 mm back at ±2.5 mm | Edit the same footprint |
| The Pico 2 W's pin rows | 17.78 mm (700 mil) apart, the standard Pico spacing; the USB-C version has the same pinout | Move the second row in `kicad/synth.pretty/RaspberryPi_Pico2W_Socket.kicad_mod` |

## Milling

| Item | Value |
|---|---|
| Copper | Double-sided. Bottom: traces and pads. Top: one GND plane below the Pico, plus one 3V3 jumper trace. |
| Traces, gaps | 0.6 mm traces, 0.4 mm isolation; copper stays 0.6 mm in from the board edge |
| Pads | At least 2 mm |
| Drills | 0.8 mm (resistors, diode, capacitors, opto socket, vias), 1.0 mm (Pico and DAC sockets, knob header), 1.7 mm (jack), 3.2 mm (mounting holes) |
| Files | `gerbers/The_SynthNES-B_Cu.gbl`, `gerbers/The_SynthNES-F_Cu.gtl`, `gerbers/The_SynthNES-Edge_Cuts.gm1`, `gerbers/The_SynthNES.drl` |

- The bottom layer is drawn as seen from the top, as Gerbers always are; mirror it for milling the bottom (FlatCAM's double-sided tool does this).
- **Antenna area:** the top-left corner, 28.8 mm across and 26 mm down, must be bare on **both** sides, or the Bluetooth range suffers. The Gerbers have no copper there, but isolation milling alone leaves it: clear it with the mill, or score round it and peel the copper off.
- Copper areas that aren't connected to anything (between traces on the bottom) are left on purpose; isolation milling leaves them anyway, and they do no harm here.

## Assembly

Nothing is soldered on the top side except the wire vias. All positions are in mm from the board's top-left corner.

1. **Five wire vias.** Push a bit of wire (a resistor lead offcut) through each and solder both ends.
   - **3V3 jumper**, three vias joined by the trace on the top: (57.97, 24.4) below the Pico's 3V3 pin, (33.4, 27.8) above C1, and (28.6, 27.8) above R2. They carry 3V3 from the Pico over the I2S lines to C1, R2 and the opto. Without them the opto gets no power and MIDI in stays silent.
   - **GND**, two vias that tie the top plane to the bottom: (8.5, 31.0) beside the left mounting hole, and (57.0, 40.0) under the DAC board.
2. The low parts: the 1N4148 (band = cathode, on the square pad), the resistors and C1 standing upright, and C2.
3. The DIP-6 socket for the H11L1 (notch toward the top) and the knob header.
4. The two 1 × 20 female sockets for the Pico and the 1 × 6 socket for the DAC board. Plug the boards into them while soldering, so they line up.
5. The jack last.

The mounting hole at the top left (H1) is in the antenna area: use a nylon screw there.

## Parts

| Ref | Part | Notes |
|---|---|---|
| U1 | Raspberry Pi Pico 2 W | In two 1 × 20 female 2.54 mm sockets; USB at the board's right edge |
| J2 | GY-PCM5102 DAC board | In a 1 × 6 female socket; its jumpers FLT=L, DEMP=L, XSMT=H, FMT=L; its jack faces the bottom edge |
| U2 | H11L1 | In a DIP-6 socket |
| D1 | 1N4148 | Standing up |
| R1 | 220 Ω | Standing up |
| R2 | 1 kΩ | Standing up |
| C1 | 100 nF ceramic, 2.5 mm pitch | |
| C2 | 10 µF radial MLCC, 2.5 mm pitch | |
| J1 | 3.5 mm TRS jack, PJ-307-style 5-pin | MIDI IN (Type A) |
| J3 | 1 × 5 pin header | Knobs: DUTY, DECAY, VIB, 3V3, GND. Only needed with `USE_KNOBS` |
| — | Three 10 kΩ linear panel pots | Outer legs to 3V3 and GND, wipers to DUTY, DECAY, VIB |

`kicad/The_SynthNES_BOM.csv` has the same list.

## Firmware settings for this board

The firmware's defaults match: I2S DIN on GP20, BCK on GP21, LCK on GP22 (LCK must be BCK + 1), MIDI in on GP19, knobs on GP26 to GP28.

## Files

| Path | What it is |
|---|---|
| `kicad/` | The KiCad project: open `The_SynthNES.kicad_pro`. The board file is the design: after changing it, export the files again (File → Fabrication Outputs → Gerbers with F.Cu, B.Cu, the masks, the silkscreens and Edge.Cuts, then Drill Files) into `gerbers/`. |
| `gerbers/` | Milling and fab files |
| `kicad/synth_schematic.pdf`, `kicad/The_SynthNES_BOM.csv` | Schematic and parts list |
| `generator/` | The Python that made the first version of the board. Retired: the board has been edited by hand since, and running it would overwrite those edits. |
