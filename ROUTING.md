# SidPi Rev d board

Two-layer, 65 x 56 mm HAT. The board is fully routed. The files are:

* `schematic/sidpi-revd.sch` and `.brd`: the Eagle design.
* `schematic/sidpi-revd.kicad_pcb`: the same board for KiCad 9. The Gerbers come from this file.
* `manufacturing/`: what to send to the board maker.

## What changed from the first Rev d draft

* The 74HCT245 level shifters (U2, U3) are gone. The draft joined both sides of each shifter together. The Pi drives the SID directly at 3.3V, as Rev b does. R/W is tied to GND, so the SID never drives the bus.
* A ferrite bead and capacitor (FB1, C8) filter the 12V supply before it reaches the SID.
* The audio jack is now surface mount.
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
* R2 and R3 set the 12V supply. Do not substitute other values.
* All surface mount parts are on the top. Positions are in mm from the bottom left corner of the board.

## Before fitting a SID

Power the board with the socket empty and measure between SID pins 28 (+) and 14 (GND). It should read about 12V. Then check pin 25 for 5V. Only fit the SID if both are right.

The supply is for a 6581. An 8580 needs 9V, and different filter capacitors, so do not fit one.

## Connections

| Signal | GPIO | Header pin | SID pin |
|---|---|---|---|
| RESET | 2 | 3 | 5 |
| Clock | 4 | 7 | 6 |
| /CS | 3 | 5 | 8 |
| A0-A4 | 8, 25, 23, 18, 14 | 24, 22, 16, 12, 8 | 9-13 |
| D0-D7 | 11, 9, 10, 24, 22, 27, 17, 15 | 23, 21, 19, 18, 15, 13, 11, 10 | 15-22 |

12V supply: 0.6V x (1 + 150k / 7.87k) = 12.04V.

## If you change the board

Regenerate the Gerbers, `BOM.csv` and `CPL.csv` together, and run the KiCad design rule check first.
