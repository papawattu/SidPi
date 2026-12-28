SidPi v1
==========

A Raspberry Pi driver for the MOS 6581 SID chip used in the Commodore 64.  There are three components to the driver, a kernel driver that uses the same protocol as the hardsid driver.  A network listener that implements the netsid protocol used by ACID64, and a proxy is required to forward requests from a PC running ACID64 to a Raspberry Pi where the listener is running.

The GPIO connections and schematic can be found in the schematic folder which includes a simple implementation of the hardware required.  Any implementation of this design is at your own risk !  Do not blame me for any blown up Pi's or SID's or anything for that matter.

Build instructions to follow as I'm trying to automate it all, however if you wish to know before that then feel free to contact me at papawattu@gmail.com.

There are two ways to drive the SID, and only one can run at a time as they use the same pins: the kernel module for players running on the Pi, or sidpiserver for players on another machine.

Both support the Pi 1, 2, 3, 4, 5 and Zero, and detect the model themselves. There are two settings:

* The board: `b` for the original board and Rev b, or `d` for Rev d. You can leave this out: a Rev d with its HAT ID written (see ROUTING.md) is detected, and anything else is taken as `b`. Set it for a Rev d without an ID.
* The SID clock: `pal` for 50Hz tunes (985248Hz, the default) or `ntsc` for 60Hz tunes (1022727Hz). This sets both pitch and tempo.

The SID uses pins that are shared with I2C, SPI and, on Rev d, the serial port. Turn these off in raspi-config, including the serial login console.

1) module - Raspberry Pi Kernel Module

Install the kernel headers which match your kernel version (raspberrypi-kernel-headers or linux-headers-rpi-*, depending on your OS version), then in the module dir

    make
    sudo insmod sidpi.ko clock=pal

Add `board=b` or `board=d` to choose the board yourself. Check dmesg to see if the driver has loaded, or cat /proc/sidpi for its settings. It creates /dev/sid. If your player looks for /dev/sid0, link it with `sudo ln -s sid /dev/sid0`. By default only root can use it. To let everyone in the audio group play, copy the udev rule before loading the module

    sudo cp 99-sidpi.rules /etc/udev/rules.d/

When the last program using /dev/sid closes it, the driver plays what is still queued and then silences the SID. If the program was killed, it silences the SID straight away.

At that point you should be able to use sidplay2 with the --hardsid parameter to play some rockin Sid tunes.

2) sidpiserver - Network listener for ACID 64 - listens on port 6581

In the sidpiserver dir

    make
    sudo ./sidpiserver -c pal

Add `-b b` or `-b d` to choose the board yourself. The client can switch between PAL and NTSC while connected. `make check` runs the tests, which do not need a Pi, and `./sidpiserver -n` prints SID writes instead of using the hardware. The server serves one client at a time and does not authenticate: anyone who can reach port 6581 can play sounds or reset the SID, so keep it on a network you trust.

3) Timing

On Pis with more than one core, both the module and sidpiserver play from the last core. For the steadiest timing keep everything else off it by adding `isolcpus=3` to the end of the line in /boot/firmware/cmdline.txt (/boot/cmdline.txt on older OS versions) and rebooting. This is for the 4 core models, and leaves 3 cores for everything else.

sidpiserver also holds the CPU at full speed while it runs, and restores the previous setting when stopped with Ctrl-C or kill. For the module, run `echo performance | sudo tee /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor` yourself, which lasts until you reboot.

To setup a proxy to forward the ACID64 traffic you can use (on Windows)..

netsh interface portproxy add v4tov4 listenport=6581 listenaddress=127.0.0.1 connectport=6581 connectaddress=<IP of your PI>

4) Ordering the board

The current board is Rev d, a Raspberry Pi HAT that takes a 6581 or an 8580. **It has not been built or tested yet, so order a small batch first.** These steps are for PCBWay with turnkey assembly, where they supply and fit the parts. You supply the SID.

1. Download the three files from the `manufacturing` folder: `sidpi-revd-gerbers.zip` (leave it zipped), `BOM.csv` (parts list) and `CPL.csv` (part positions). Always take all three from the same version.
2. Log in at https://www.pcbway.com, as uploading files needs an account, and start a PCB quote with assembly.
3. Choose the board options:

   | Option | Value |
   |---|---|
   | Size | 65 x 56 mm, single pieces |
   | Quantity | 5 (the minimum) |
   | Layers | 2 |
   | Material and thickness | FR-4, 1.6 mm |
   | Copper | 1 oz |
   | Finish | HASL lead-free |
   | Solder mask and silkscreen | Any colour, silkscreen on both sides |

4. Choose the assembly options: turnkey, and how many of the boards to assemble. Each board has 31 surface mount parts, all on the top, and 5 through-hole parts. One of those, SK1, fits on the bottom.
5. Upload the three files, and paste in the assembly notes from [ROUTING.md](ROUTING.md#ordering-from-pcbway-turnkey-assembly). They matter: without them you could get the header on the wrong side.
6. Submit it for review. PCBWay checks the files and prices the parts, so the full price comes later, and shipping and import tax may be extra. Do not accept a substitute for a part the notes say must not change.
7. Before paying, check their preview against `schematic/sidpi-revd-top.png` and `schematic/sidpi-revd-bottom.png`. The notch in the left edge and the slot are meant to be there. Ask them to confirm which way round U2, U4, Q1, Q2, D1 and J2 go, and that J2 fits its pads.

When the boards arrive, follow [ROUTING.md](ROUTING.md#setting-the-sid-type) **before fitting a SID**: set the jumpers for your chip, measure the supply voltages, and write the HAT ID. The wrong jumper setting can destroy an 8580.

An earlier board, without these changes, is at https://oshpark.com/shared_projects/vRw7mWuD

More to come soon!
