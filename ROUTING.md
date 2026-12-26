# SidPi Rev d board

Two-layer, 65 x 56 mm, laid out to the Raspberry Pi HAT+ specification. It uses the official HAT outline, with the display and camera ribbon openings. The board is fully routed. The files are:

* `schematic/sidpi-revd.sch` and `.brd`: the Eagle design.
* `schematic/sidpi-revd.kicad_pcb`: the same board for KiCad 9. The Gerbers come from this file.
* `manufacturing/`: what to send to the board maker.
* `hat/`: the contents of the HAT ID chip.

## What changed from the first Rev d draft

* The 74HCT245 level shifters (U2, U3) are gone. The draft joined both sides of each shifter together. The Pi drives the SID directly at 3.3V, as Rev b does. R/W is tied to GND, so the SID never drives the bus.
* A ferrite bead and capacitor (FB1, C8) filter the SID supply before it reaches the SID.
* The audio jack is now surface mount.
* An ID EEPROM (U2) on header pins 27 and 28 identifies the board to the Pi.
* Jumpers JP2, JP3 and JP4 set the board up for a 6581 or an 8580.
* The SID is only powered while the Pi is running. Q1 switches the board's 5V, and turns on when the Pi's 3.3V is up (Q2). Without it the SID would stay powered, and hot, after the Pi shuts down, because the header keeps its 5V. C12 makes Q1 turn on over a few milliseconds so the Pi's 5V does not dip.
* The boost converter and the SID's 5V pin have separate feeds from Q1, with a ferrite bead (FB2) in the SID's, so the converter's current pulses stay off the SID's 5V.
* SID pin 26 (EXT IN) goes to ground through C13. Left open it picks up noise. See "The EXT IN pin" below.
* The filter capacitors (C1, C2, C10, C11) are C0G (NP0). The value of an X7R part changes with voltage and temperature, which moves the filter and adds distortion.

## Ordering from PCBWay (turnkey assembly)

| Upload | File |
|---|---|
| Gerbers and drill files | `manufacturing/sidpi-revd-gerbers.zip` |
| Parts list | `manufacturing/BOM.csv` |
| Placement file | `manufacturing/CPL.csv` |

Board options: 2 layers, 65 x 56 mm, 1.6 mm thick, 1 oz copper. Assembly: turnkey. Put these notes on the order:

* U1: fit the 28-pin socket only, with its notch to the left. Do not supply a SID chip.
* SK1: the 2x20 female header fits on the bottom of the board and is soldered on the top.
* U2 is supplied blank. JP1 and JP5 are bare pads and stay open.
* C1, C2, C10 and C11 must be C0G (NP0). Do not substitute X7R.
* R2, R3 and R7 set the SID supply. Do not substitute other values.
* JP2, JP3 and JP4: fit the pin headers and leave them open. Supply the three jumper caps loose.
* All surface mount parts are on the top. Positions are in mm from the bottom left corner of the board.

## Setting the SID type

Set the jumpers with the power off and before fitting the SID. The settings are also printed on the board.

| SID | JP2 (voltage) | JP3 and JP4 (filter) | Supply | Filter capacitors |
|---|---|---|---|---|
| 6581 | on | off | 12V | 470pF |
| 8580 | off | on | 9V | 22nF |

**An 8580 can be damaged by 12V, so never fit one with JP2 on.** With no jumpers fitted the supply is 9V.

## Before fitting a SID

The SID supplies are off until the Pi's 3.3V is up, so do this on a running Pi. Power the board with the socket empty and measure between SID pins 28 (+) and 14 (GND). It should read about 12V for a 6581 (JP2 on), or 9V for an 8580 (JP2 off). Then check pin 25 for 5V. Only fit the SID if both are right.

R1, the 1k resistor on the audio output, must stay fitted: a 6581 can be destroyed without it.

## The EXT IN pin

EXT IN (SID pin 26) is not used. C13 connects it to ground for audio, which keeps noise out and suits both chips. JP5 is a pair of bare pads across C13, left open:

* 6581: joining JP5 with solder grounds the pin directly, the usual fix for 6581 background noise. Try it if the board is noisy.
* 8580: a resistor of about 330k across JP5 (an 0805 part fits the pads) makes sampled sounds louder. On an 8580 use the resistor, not a solder bridge.

## Writing the HAT ID

U2 arrives blank, and the board is not a HAT+ until it is written. Do this once per board, on a Pi, with `eepflash.sh` from the `eeptools` folder of https://github.com/raspberrypi/utils:

1. Join the two JP1 pads (solder or tweezers) to allow writing.
2. `sudo apt install i2c-tools`
3. `sudo dtoverlay i2c-gpio i2c_gpio_sda=0 i2c_gpio_scl=1 bus=9`
4. `sudo ./eepflash.sh -w -t=24c32 -d=9 -a=50 -f=sidpi.eep`
5. Separate the JP1 pads and reboot. `cat /proc/device-tree/hat/product` should print `SidPi`.

The SidPi driver and server then select Rev d by themselves. Until the ID is written, use `board=d` or `-b d`.

The ID names a device tree overlay, `papawattu-sidpi`, which has not been written yet. The SidPi module does not need it.

## Fitting it to a Pi

Use M2.5 spacers to match the header, about 11 mm with the standard one. To clear a Pi 5 Active Cooler, use a 2x20 stacking extender and 16 mm spacers.

## Connections

| Signal | GPIO | Header pin | SID pin |
|---|---|---|---|
| HAT ID (U2 only) | 0, 1 | 27, 28 | - |
| SID power on (Q2) | 3.3V | 1, 17 | - |
| RESET | 2 | 3 | 5 |
| Clock | 4 | 7 | 6 |
| /CS | 3 | 5 | 8 |
| A0-A4 | 8, 25, 23, 18, 14 | 24, 22, 16, 12, 8 | 9-13 |
| D0-D7 | 11, 9, 10, 24, 22, 27, 17, 15 | 23, 21, 19, 18, 15, 13, 11, 10 | 15-22 |

SID supply: 0.6V x (1 + 140k / 10k) = 9.0V. JP2 puts R7 (28k) across R3, which makes it 12.0V.

## If you change the board

Regenerate the Gerbers, `BOM.csv` and `CPL.csv` together, and run the KiCad design rule check first.
