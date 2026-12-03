# Changelog

## 2026-12-02

The firmware now compiles for the Pico 2 W. The sketch used `SerialPIO::NOPIN`, but Arduino-Pico defines plain `NOPIN`, so it could not build. The PC simulator's stand-in for the serial port had the same mistake, which hid the problem, and it now matches the real package.

Noise now runs at the right speed. Its timer waits one step more than the number it is given, so every noise setting was too slow, and the fastest ran at two thirds of its real NES speed. In the simulator, the four fastest settings now match the NES rates.

All notes off and all sound off (CC 123 and CC 120) now silence only the channel they are sent on. Before, sending either one on any of the synth's channels stopped every voice.
