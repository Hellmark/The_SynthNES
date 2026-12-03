# Changelog

## 2026-12-02

The firmware now compiles for the Pico 2 W. The sketch used `SerialPIO::NOPIN`, but Arduino-Pico defines plain `NOPIN`, so it could not build. The PC simulator's stand-in for the serial port had the same mistake, which hid the problem, and it now matches the real package.

Noise now runs at the right speed. Its timer waits one step more than the number it is given, so every noise setting was too slow, and the fastest ran at two thirds of its real NES speed. In the simulator, the four fastest settings now match the NES rates.

All notes off and all sound off (CC 123 and CC 120) now silence only the channel they are sent on. Before, sending either one on any of the synth's channels stopped every voice.

The synth is now also a USB MIDI device named The_SynthNES, so it can be played from a computer without the MIDI jack circuit. The jack and USB each keep track of their own messages, so one can't garble the other.

The knobs are now optional and off by default. Everything they did can be set with MIDI CCs, and with them off the knob pins can be left unconnected without random values changing the sound. Setting `USE_KNOBS` to 1 brings them back.

A speed test build was added. With `SPEED_TEST` set to 1, the synth plays all four voices by itself and prints, once a second over USB serial, how busy the audio core is, whether the sound ran dry, and how many MIDI messages have arrived.

The project is now called The_SynthNES everywhere, including the firmware folder and sketch, the KiCad project files, the schematic title, and the text on the back of the board. The shared part libraries keep the short name synth. The Gerbers, schematic PDF, and board pictures still show the old name until they are exported again from KiCad.
