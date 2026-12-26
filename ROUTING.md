# SidPi Rev d board

Two-layer, 65 x 56 mm, laid out to the Raspberry Pi HAT+ specification. It uses the official HAT outline, with the display and camera ribbon openings. The board is fully routed. The files are:

* `schematic/sidpi-revd.sch` and `.brd`: the Eagle design.
* `schematic/sidpi-revd.kicad_pcb`: the same board for KiCad 9. The Gerbers come from this file.
* `manufacturing/`: what to send to the board maker.
* `hat/`: the contents of the HAT ID chip.

## What changed from the first Rev d draft

* The 74HCT245 level shifters (U2, U3) are gone. The draft joined both sides of each shifter together. The Pi drives the SID directly at 3.3V, as Rev b does. R/W is tied to GND, so the SID never drives the bus.
* A ferrite bead and capacitor (FB1, C8) filter the 12V supply before it reaches the SID.
* The audio jack is now surface mount.
* An ID EEPROM (U2) on header pins 27 and 28 identifies the board to the Pi.
* C1 and C2 are 470pF. R3 is 7.87k.

## Ordering from PCBWay (turnkey assembly)

| Upload | File |
|---|---|
| Gerbers and drill files | `manufacturing/sidpi-revd-gerbers.zip` |
| Parts list | `manufacturing/BOM.csv` |
| Placement file | `manufacturing/CPL.csv` |

Board options: 2 layers, 65 x 56 mm, 1.6 mm thick, 1 oz copper. Assembly: turnkey. Put these notes on the order:

* U1: fit the 28-pin socket only, with its notch to the left. Do not supply a SID chip.
* SK1: the 2x20 female header fits on the bottom of the board and is soldered on the top.
* U2 is supplied blank. JP1 is two bare pads and stays open.
* R2 and R3 set the 12V supply. Do not substitute other values.
* All surface mount parts are on the top. Positions are in mm from the bottom left corner of the board.

## Before fitting a SID

Power the board with the socket empty and measure between SID pins 28 (+) and 14 (GND). It should read about 12V. Then check pin 25 for 5V. Only fit the SID if both are right.

The supply is for a 6581. An 8580 needs 9V, and different filter capacitors, so do not fit one.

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
| RESET | 2 | 3 | 5 |
| Clock | 4 | 7 | 6 |
| /CS | 3 | 5 | 8 |
| A0-A4 | 8, 25, 23, 18, 14 | 24, 22, 16, 12, 8 | 9-13 |
| D0-D7 | 11, 9, 10, 24, 22, 27, 17, 15 | 23, 21, 19, 18, 15, 13, 11, 10 | 15-22 |

12V supply: 0.6V x (1 + 150k / 7.87k) = 12.04V.

## If you change the board

Regenerate the Gerbers, `BOM.csv` and `CPL.csv` together, and run the KiCad design rule check first.
