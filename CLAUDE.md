# The_SynthNES — project context

A hardware synth module that emulates the NES 2A03 sound chip. Raspberry Pi Pico 2 W + GY-PCM5102 I2S DAC board,
MIDI in over a 3.5 mm TRS jack, USB and BLE, three off-board knobs.

## Layout of this repo
- `firmware/The_SynthNES/The_SynthNES.ino` — Arduino sketch (earlephilhower Arduino-Pico core, board "Raspberry Pi Pico 2W", 150 MHz).
- `hardware/kicad/` — KiCad 7 project (opens in 7/8/9): schematic, PCB, project symbol + footprint libs, BOM, schematic PDF.
- `hardware/gerbers/` — fab outputs for rev 2 (JLCPCB/PCBWay ready).
- `hardware/generator/` — Python that GENERATES the schematic and PCB. `design.py` is the single source of truth
  (parts, nets, placement). Edit it, then regenerate; don't hand-edit the generated files unless you stop using the generator.
- `tools/host_sim/` — compiles the sketch (with `usb_audio.cpp` and `bt_audio.cpp`) on a PC with stubbed Arduino/I2S/serial/TinyUSB/A2DP,
  feeds scripted MIDI, writes `out.wav` (32-bit).
  Build: `g++ -O2 -std=c++20 -I. main.cpp ../../firmware/The_SynthNES/bt_audio.cpp -o sim` in that folder. `./sim volume` runs a CC7 and master
  volume test and prints the peak level of each step. `./sim usb` checks the USB audio descriptor and class driver, then streams
  20 s at three clock offsets (synth vs computer, ±300 ppm) and checks the stream has no gaps or dropouts. `./sim resample`
  measures the 48→44.1 kHz resampler with tones. `./sim bt` checks reconnect at power-on, that the headphones get exactly the
  DAC's samples resampled, no underflow at ±300 ppm, and BOOTSEL pairing (with all notes stopped after it). `./sim ble` checks
  the BLE MIDI packet decoder (timestamps, running status, sysex over two packets, full ring) and BLE MIDI through `loop()`;
  the sim stands in for `ble_midi.cpp` itself, so it isn't compiled there.

## Firmware
- Core 0: MIDI parser (jack, USB and BLE) + optional knob reading. Core 1: audio only (48 kHz, 32-bit I2S frames carrying 24-bit samples, blocking writes).
- APU emulation: 2 pulse (4 duties, 4-bit vol, hardware envelope at 240 Hz), triangle (32-step, no volume), noise
  (15-bit LFSR, 16 NTSC periods, long/short mode). Real 11-bit timer quantization, NES nonlinear mixer tables,
  output filters HP 90 Hz, HP 440 Hz, LP 14 kHz. APU stepped per APU cycle and box-averaged per sample (anti-aliasing).
- MIDI map: ch1 = both pulses (DUO_MODE 1, 2-voice) or ch1/ch2 = pulse 1/2 (DUO_MODE 0); ch3 = triangle; ch4 = noise
  (notes 36-51 long mode, 52-67 short mode, higher note = faster). CC1/CC77 vib depth, CC70 duty, CC75 decay
  (top = sustain), CC76 vib rate, CC120/123 all off, pitch bend ±2. CC7 = that channel's volume (square law, 127 at power-on),
  applied to the channel's 0..15 level before the nonlinear mixer, so the triangle can be turned down too.
  Master volume: Universal SysEx `F0 7F <dev> 04 01 <lsb> <msb> F7`, applied after the filters. Both default to full.
- USB: needs Tools > USB Stack > "Adafruit TinyUSB" (the Pico SDK stack has no free hook for an audio class). The device is
  serial + USB MIDI (`Adafruit_USBD_MIDI`) + a USB sound input, all named "The_SynthNES". Jack and USB MIDI each have their own parser.
- USB audio (`usb_audio.cpp`): USB Audio Class 1, driverless; one line input, mono, 24-bit, 48 kHz, async isochronous IN endpoint.
  Own small class driver via `usbd_app_driver_get_cb`. Core 1 pushes every sample into a ring; the USB IRQ on core 0 sends
  47/48/49 samples per 1 ms frame to hold the ring near 4 ms (core 1 renders in 64-sample bursts, one I2S DMA buffer).
  The configuration descriptor is over the library's 256-byte default, so `usbAudioBegin()` gives it a 512-byte buffer.
- Bluetooth audio (`bt_audio.cpp`, `BT_AUDIO` in `bt_audio.h`, default 1): A2DP source to headphones/speaker, needs
  Tools > IP/Bluetooth Stack > "IPv4 + Bluetooth". The library only offers 44.1 kHz (its 48 kHz setting doesn't change what it
  offers headphones), so loop() resamples 48→44.1 kHz (`resample.h`: polyphase windowed sinc, 147 phases x 48 taps, flat to
  19 kHz, images > 85 dB down) into the library's 1024-frame buffer, prefilled half full on connect; below 1/4 full it repeats
  one sample per 10 ms at most. Pairing: BOOTSEL (polled every 50 ms) → `a2dp.connect()` forgets old keys, scans ~5 s, connects
  to the first sink; MIDI goes unread meanwhile, so all voices are stopped after. Reconnect: 3 s after power-on, then every 20 s
  while disconnected, to the one stored link key. Headphones keep their own volume (AVRCP), so nothing is scaled here.
- BLE MIDI (`ble_midi.cpp`, `BLE_MIDI` in `ble_midi.h`, default 1): standard BLE MIDI service, peripheral, advertised as
  "The_SynthNES", no pairing code (Just Works / numeric comparison auto-confirmed), one host at a time. Uses BTstack directly
  (att_db_util + att_server + advertising), NOT the core's BLE library: `BLE.begin()` re-runs `l2cap_init()`/`sm_init()`,
  which wipes A2DP's L2CAP services, and A2DP's `connect()` then waits forever for a power-on event it missed. So
  `bleMidiBegin()` runs after `btAudioBegin()` and only adds the GATT server (with `BT_AUDIO` 0 it does the l2cap/sm/power-on
  itself). Writes arrive in the BT background context; `ble_midi_packet.h` strips header/timestamps into a byte ring (whole
  packets or nothing) and loop() feeds its own MidiParser. Asks for an 11.25-15 ms connection interval. On disconnect all
  voices stop and the BLE parser resets. Fits the core's limits: 2 HCI connections (headphones + BLE host), 512-byte ATT DB.
- Core 1 feeds USB and Bluetooth through `sample_ring.h` (SPSC ring, drops when full).
- `USE_KNOBS` (default 0): CC only, J3 can stay empty. `SPEED_TEST` (default 0): plays all four voices and prints core 1 load
  over USB serial once per second. Both can be set with `--build-property compiler.cpp.extra_flags=-DSPEED_TEST=1`.
- Knobs (via J3, only when `USE_KNOBS` is 1): GP26 duty, GP27 decay, GP28 vibrato rate. Smoothed; a knob only overrides MIDI CC once moved ("last moved wins").
- Rev 2 pins: I2S BCK GP20, LCK GP21 (must be BCK+1), DIN GP22. MIDI RX GP19 via `SerialPIO` (receive-only),
  because GP19 isn't a hardware UART RX pin. These pins were chosen to keep all traces out of the antenna zone.
- Compiles for the Pico 2 W with Arduino-Pico 6.4.0 (2026-12-02), but has not run on real hardware yet.
  Build: `arduino-cli compile --fqbn rp2040:rp2040:rpipico2w:freq=150,usbstack=tinyusb,ipbtstack=ipv4btcble firmware/The_SynthNES`.

## Hardware (rev 2, 50 x 70 mm, 2 layer, all through-hole)
- Pico in 2x20 female headers along the top, USB at the RIGHT board edge. Antenna end inboard at x≈18.5 mm.
- Antenna clear zone: x 0–28.8, y 0–26 mm (KEEPOUT in design.py) — no pour, tracks or vias. Pico GND pins 18 and 23
  are inside it and deliberately left unconnected (the module joins all GND pins).
- GY-PCM5102 (31.9 x 16.9 mm) stacked on a 1x6 socket along the bottom edge, header at left (x 38.9), its own audio
  jack exits the bottom long edge at the right end. Header order top→bottom: SCK BCK DIN LCK GND VIN.
  SCK→GND (internal PLL). VIN←VSYS. Board jumpers: FLT=L DEMP=L XSMT=H FMT=L.
- MIDI in: TRS Type A (Ring = source/DIN pin 4, Tip = sink/DIN pin 5, sleeve unconnected per MIDI spec).
  Ring → 220 Ω → H11L1 pin 1; Tip → H11L1 pin 2; 1N4148 reverse across the LED; H11L1 out (pin 4) → GP19 with 1k pull-up to 3V3;
  100 nF at H11L1 VCC.
- Jack J1 is the user's Amazon PJ-307-style 5-pin jack; custom footprint `synth:Jack_3.5mm_PJ-307_5pin` built from the
  user's measurements: S at front centre (1 mm behind body front), T/R 5 mm behind at ±5 mm, switches 10 mm behind at ±2.5 mm,
  drill 1.7 mm. ASSUMPTION: Tip is the right-hand pin (viewed from top, opening toward you). UNVERIFIED — user must confirm,
  and also check for locating pegs on the underside.
- J3 1x5 header: DUTY, DECAY, VIB, 3V3, GND → three 10k linear panel pots.
- Three M3 NPTH holes (H1 is in the antenna zone: nylon screw).
- Verification so far: KiCad DRC = 0 errors / 0 unconnected (remaining items are silkscreen warnings and "library not in
  global table" warnings from the generating machine). Schematic netlist == PCB nets (checked by script).
  KiCad 7 CLI has no ERC; run ERC in the KiCad GUI.

## Generator notes
- Needs KiCad 7 Python (`pcbnew`) and numpy. Run from `hardware/generator/`: `python3 make_pcb.py && python3 fill.py ../kicad/The_SynthNES.kicad_pcb && python3 make_sch.py`.
- make_pcb.py has a small built-in grid router (0.25 mm grid, 2 layers, A*, vias), then GND pours on both layers + stitching vias.
  Zone fill must run in a separate process (`fill.py`), since filling a freshly built board segfaults in KiCad 7.
- Tracks: 0.3 mm signal, 0.5 mm power/GND, clearance 0.2 mm.

## Open items / next steps
1. User confirms jack Tip side + any pegs → adjust footprint if needed.
2. Run the `SPEED_TEST` build on a bare Pico 2 W (check that core 1 keeps up with the audio), then test on a breadboard.
3. On hardware: check BLE MIDI connects from macOS/iOS/Windows/Android, and its latency while headphones stream and while
   the synth pages for absent headphones every 20 s (each try can take ~5 s of radio time). Check core 0 load with both on.
4. Optional: DMC channel, sweep unit, arpeggios.
