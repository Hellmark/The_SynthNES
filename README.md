# The_SynthNES

NES-style (2A03) synth on a Raspberry Pi Pico 2 W with a PCM5102A DAC and TRS MIDI input.
See [`docs/development.md`](docs/development.md) for the full design notes, pin map and open items.
The ESP32-S3 version, with USB host for a keyboard, is a separate project: Progestertone.

- Firmware: `firmware/The_SynthNES/` (Arduino-Pico core)
- PCB (KiCad): `hardware/kicad/` · milling and fab files: `hardware/gerbers/` · milling and assembly: `hardware/README.md`
- PC test harness: `tools/host_sim/`
