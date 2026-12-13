# Changelog

## 2026-12-12

The ESP32-S3 version of the synth is a separate project, Progestertone. It uses the same sound engine, copied unchanged, and a check there plays the same MIDI through both copies to make sure they still sound identical. The firmware here also builds for the original Raspberry Pi Pico (RP2040) with Bluetooth turned off, though whether it keeps up with the audio on that chip is still to be measured.

## 2026-12-11

The board is now laid out for milling on double-sided copper-clad with unplated holes, so it can be made at home as well as by a board maker. Every trace runs on the bottom and every part is soldered on the bottom only, so nothing has to be soldered under a socket or the jack. The top is a ground plane, and it carries one short 3V3 trace that crosses over the DAC lines on its way from the Pico to the MIDI input's parts. That trace and the ground plane connect to the bottom through five wire vias, each a bit of wire soldered on both sides; the new `hardware/README.md` says where they are, along with the milling settings, the assembly order and the parts list. Traces are 0.6 mm with 0.4 mm gaps and the pads are at least 2 mm, which suits a mill. The Gerbers and the drill file were exported again from the KiCad board, which is now the design. The Python generator that first made the board is out of the repository, since running it would undo the hand edits; it is still in the history.

The DAC's three lines moved between the Pico's pins so that they reach the DAC board without crossing: DIN is now on GP20, BCK on GP21 and LCK on GP22. The firmware and the schematic match, so a board from the old rev 2 files needs the old pin settings. C1 moved 0.6 mm to the right to let the MIDI line pass beside it.

## 2026-12-09

The synth now has volume controls. CC 7 sets the volume of each of its MIDI channels, so the pulses, triangle, and noise can be balanced against each other, and the triangle can be turned down even though the NES itself could not. The volume scales each voice before the NES mixer, so the voices still blend the way they do on the console. A master volume, set with the standard MIDI master volume message (Universal SysEx), turns everything down together. Both start at full, so the synth sounds as loud as before until they are changed.

The sound now goes to the DAC as 24-bit samples instead of 16-bit, so turning the volume down no longer costs any detail. At full volume the output is the same as before. The PC simulator writes 32-bit WAV files to match, and running it as `sim volume` checks each volume step.

The synth is now also a USB sound input, so a DAW on a computer can record it straight over the USB cable, with no audio interface. It shows up as a line input named The_SynthNES next to its USB MIDI port and needs no drivers on Windows, macOS, Linux, iPad, or Android. The sound is the same mono 24-bit, 48 kHz signal the DAC gets. To build it, the Arduino setting Tools > USB Stack must now be Adafruit TinyUSB, because the default USB stack has no room for a sound device. The synth's clock and the computer's never run at quite the same speed, so the synth sends one sample more or less now and then to keep up, which no one can hear. Running the PC simulator as `sim usb` checks the USB sound device and plays 20 seconds of sound through it at three clock speeds, making sure nothing is lost or repeated.

The synth can now play through Bluetooth headphones or a Bluetooth speaker, with the short delay, about 150 to 200 milliseconds, that Bluetooth always has. To pair, put the headphones in pairing mode and press the BOOTSEL button on the Pico: the synth looks for about five seconds and connects to the first headphones or speaker it finds. After that it reconnects to them by itself when it is switched on, and whenever they come back. While it is pairing it can't read MIDI, so it stops all notes afterwards rather than leave one stuck. Bluetooth headphones only get 44.1 kHz sound from it, so the synth converts its 48 kHz sound for them, cleanly enough that the difference is far below hearing. Building it now also needs Tools > IP/Bluetooth Stack set to IPv4 + Bluetooth, or setting `BT_AUDIO` to 0 leaves Bluetooth out. In the PC simulator, `sim resample` measures the conversion, and `sim bt` checks pairing, reconnecting, and that the headphones get exactly the synth's sound.

The synth now takes MIDI over Bluetooth too, so a phone, tablet, or computer can play it without a cable. It uses the standard Bluetooth MIDI that macOS, iOS, Windows, and Android all know, and shows up as The_SynthNES in their Bluetooth MIDI settings, with no code to type. It works at the same time as the MIDI jack, USB MIDI, and Bluetooth headphones, and if the computer or phone disconnects, the synth stops its notes rather than leave them playing. Setting `BLE_MIDI` to 0 leaves it out. In the PC simulator, `sim ble` checks that Bluetooth MIDI messages come through right, including ones split across two Bluetooth packets.

## 2026-12-02

The firmware now compiles for the Pico 2 W. The sketch used `SerialPIO::NOPIN`, but Arduino-Pico defines plain `NOPIN`, so it could not build. The PC simulator's stand-in for the serial port had the same mistake, which hid the problem, and it now matches the real package.

Noise now runs at the right speed. Its timer waits one step more than the number it is given, so every noise setting was too slow, and the fastest ran at two thirds of its real NES speed. In the simulator, the four fastest settings now match the NES rates.

All notes off and all sound off (CC 123 and CC 120) now silence only the channel they are sent on. Before, sending either one on any of the synth's channels stopped every voice.

The synth is now also a USB MIDI device named The_SynthNES, so it can be played from a computer without the MIDI jack circuit. The jack and USB each keep track of their own messages, so one can't garble the other.

The knobs are now optional and off by default. Everything they did can be set with MIDI CCs, and with them off the knob pins can be left unconnected without random values changing the sound. Setting `USE_KNOBS` to 1 brings them back.

A speed test build was added. With `SPEED_TEST` set to 1, the synth plays all four voices by itself and prints, once a second over USB serial, how busy the audio core is, whether the sound ran dry, and how many MIDI messages have arrived.

The project is now called The_SynthNES everywhere, including the firmware folder and sketch, the KiCad project files, the schematic title, and the text on the back of the board. The shared part libraries keep the short name synth. The Gerbers, schematic PDF, and board pictures still show the old name until they are exported again from KiCad.
