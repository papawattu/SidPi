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

Add `-b b` or `-b d` to choose the board yourself. The client can switch between PAL and NTSC while connected. `make check` runs the tests, which do not need a Pi, and `./sidpiserver -n` prints SID writes instead of using the hardware.

3) Timing

On Pis with more than one core, both the module and sidpiserver play from the last core. For the steadiest timing keep everything else off it by adding `isolcpus=3` to the end of the line in /boot/firmware/cmdline.txt (/boot/cmdline.txt on older OS versions) and rebooting. This is for the 4 core models, and leaves 3 cores for everything else.

sidpiserver also holds the CPU at full speed while it runs, and restores the previous setting when stopped with Ctrl-C or kill. For the module, run `echo performance | sudo tee /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor` yourself, which lasts until you reboot.

To setup a proxy to forward the ACID64 traffic you can use (on Windows)..

netsh interface portproxy add v4tov4 listenport=6581 listenaddress=127.0.0.1 connectport=6581 connectaddress=<IP of your PI>

You can order the PCB from here https://oshpark.com/shared_projects/vRw7mWuD

More to come soon!
