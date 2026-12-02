# HiBean ESP32 BLE Roaster Control for Skywalker v1

## What's new?
New shipments of the Skywalker v1 roaster may contain a new motherboard (aka v3.6), and as such the pulsePin() TX communication with these new roasters was failing.

With the kind help of [@matelbear](https://github.com/matelbear) the v1.3.0+ codebase now implements RMT for sending commands to the roaster with improved timings that are compatible with *both* new and old motherboards.

## What is this Community Edition firmware for?

The [HiBean](https://www.hibean.fun/en/) roasting team generously provides support for a "Community" version of the SkyWalker roaster controller, which is implemented in Arduino-style C++ code on various esp32 boards.

This code implements the Community Edition (Skywalker Comm) roaster controller for ESP32 series boards, and has been tested with Waveshare ESP32-S3-Zero and Espressif ESP32C6-devkitC, both connected to a Skywalker v1 roaster, and now both the prior V1 motherboard and the newer "v3.6" style motherboards.

This is NOT for v2 Skywalker.

Using the binaries hosted here under ["Releases"](https://github.com/MagnmCI/SkiBeanCommunity/releases), you ["flash"](https://web.esphome.io/) firmware binaries onto compatible esp32-based control boards which you then connect to your roaster.  When connected, this firmware then enables 2-way communication (over BLE) between the HiBean roasting software and the Skywalker Roaster.

Being open-source, if you are so inclined, you can clone this repository to your local development environment and build and flash your own binaries as you see fit.

This community version is open-source (GPLv3) and is freely available to fork and modify, or to use the pre-compiled binary versions which are provided with each release.

If you want to get involved, join the [HiBean discord server](https://discord.gg/pEM8MkY9).

## Available binaries (.bin's)

With every milestone featureset that's felt to be release-worthy, a [release](https://github.com/MagnmCI/SkiBeanCommunity/releases) is generated and pre-compiled binaries are automatically generated for the supported esp32 platforms.

Use these .bin's with your favorite [esp32 flash tool](https://web.esphome.io/), connect your ESP32 board to your roaster, open HiBean and add the roaster, and start roasting.

After the flash, the on-board LED should alternate red/blue until it pairs with a BLE client such as Hibean.  If you need to re-flash an existing single-USB port board package, you will need hold down the BOOT button as you unplug and re-plug the device into USB - that will bring it up in DFU mode wherein it's ready to take a new flash.

Please read the platformio.ini file for any board specific details when choosing a binary as the pin assignments and connection details are specific to each board.  Using a binary that is not *exactly* for the specific ESP32 package you have is not advised, and bug reports will be viewed dimly in that respect.

If your *specific* ESP32 board package does not appear to have a .bin compiled for it, you may open an issue here to request a bin for it.  But in doing so, you agree to provide at least two things:

1) You must provide the *exact* board package you have, preferrably a link to the specs page where you bought it from.  The USB pins utilized as well as some of the board-level capabilities are specific to the exact package that the manufacuturer has provided - ESP32 is just the processor and isn't enough information to add a bin.

2) You must agree to *test* the binary generated as the authors don't have access to every ESP32 board produced.  By testing it means you load the binary onto your package, connect it, and go through the basic functions (drum on/off, fan on/off, cool on/off, heater on/off), observe and confirm the on-board LED behavior and preferrably run an entire roast to ensure that it works under load.

Even with this, not all possible board packages are known to the developement environment this project uses, so no guarantees.

## About USB Cables
Unless otherwise noted in the platformio.ini file, all binaries here are built to utilize the board-package's on-board USB connector to commuincate with the roaster.  No soldering or break-out boards are required.

On devkit modules which have 2 USB-style connectors, the one used for roaster communication is usually marked "USB" and the other is marked "UART" - here you should also use the one marked USB.  (The UART one is useful for serial debugging while at the same time running the roaster.)

But why does cable quality matter?

If you have bought any cheap rechargable or USB powered device (ie. a security camera), it may have come with a *power-only* USB cable.  To save money, only the 2 wires for power are built into the cable to provide power, but the other 2 wires for data are left out.  You can usually tell because the cable itself is much thinner (half as much) as a standard USB cable.  If it's flat, even more reason to be suspcicous.  "But it works fine with my phone!!", you say - to charge it, sure.  But for data we need all 4 wires to communicate with the roaster and simply plugging the phone in and seeing the lightning bolt does not mean that it is a *data-quality* cable.

When selecting a cable to connect your ESP32, please ensure you are using a known good quality, tested, USB cable.  If you grabbed one randomly from a drawer, and it doesn't work, inspect it and maybe try another before opening an issue.

## IDE / Build Notes
This repository enables development with PlatformIO-style IDE extensions to VSCode. However, you must specifically utilize the ['pioarduino'](https://github.com/pioarduino) fork of PlatformIO since it has the most current board definitions for Arduino based development.

To set up your development environment, install VSCode and the pioarduino extension, and checkout this repo to a local directory.

Within pioarduino, "Open" an existing project and select the 'platform.ini' file included in this repo, and the rest of the development enviornment and required libs and toolchains will automatically be installed and configured - you're ready to build and flash.

## TC4 compatibility

This codebase tries as much as possible to follow the TC4 commands that many roasting tools packages use.  However the commands in this implemenation have only been tested with HiBean.

## Control Commands & Behavior (FYI only)
HiBean and this roaster control software loosely implement [TC4 commands](https://github.com/greencardigan/TC4-shield/blob/master/applications/Artisan/aArtisan/trunk/src/aArtisan/commands.txt) for the majority of roaster functions, and are enumerated below.


## **Available Commands (case-INsensitive)**


### **Utility Commands**
| **Command**     | **Description** |
|-----------------|----------------|
| `OT2;XX`        | Sets the vent power to **XX%**. |
| `OFF`           | Shuts down the system. |
| `ESTOP`         | Emergency stop: Sets heater to 0% and vent to 100%. |
| `DRUM;XX`       | Starts/stops the drum motor (1 = ON, 0 = OFF). |
| `FILTER;XX`     | Controls filter fan power (1 fastest - 4 slowest; 0 off). |
| `COOL;XX`       | Activates cooling function (0-100%). |
| `CHAN`          | Sends active channel configuration. |
| `UNITS;C/F`     | Sets temperature units to **Celsius (C)** or **Fahrenheit (F)**. |

### **PID Control Commands**
| **Command**     | **Description** |
|-----------------|----------------|
| `PID;ON`        | Enables PID control (automatic mode). |
| `PID;OFF`       | Disables PID control (switches to manual mode). |
| `PID;SV;XXX`    | Sets the PID **setpoint temperature** (XXX is in °C, e.g., `PID;SV;250` sets the target to 250°C). |
| `PID;T;PP.P;II.I;DD.D`   |  Apply provided tunings to the PID control (not persisted). |
| `PID;CT;XXXX`    | Temporarily sets PID cycle (sample) time to XXXX ms (not persisted). |
| `PID;PM;E`      | Temporarily change pMode: E = P_ON_E to M = P_ON_M(default), or reverse (not persisted). |
| `OT1;XX`        | Manually sets heater power to **XX%** when PID is off; sets the MAX heat power level when PID is on. |
| `READ`          | Retrieves current temperature, set temperature, heater, and vent power. |

## **Usage Example**

These commands can be issued manually via the HiBean developer terminal.  If you don't know what that is, please don't use these or it.

- Enable PID control:
  ```
  PID;ON
  ```
- Set target temperature to 250°C:
  ```
  PID;SV;250
  ```
- Manually set heater to 70% power, or PID max power limit (see OT1 above):
  ```
  OT1;70
  ```
- Read current system status:
  ```
  READ
  ```
Note that this release and those going forward expose PID controls via BLE and the details of which can be seen in the SkiBLE header file.  This change was primarly because TC4 doesn't support a complete set of PID commands, and there is no option to read current state over TC4, only write.

## Volunteer Efforts
This codebase is a volunteer effort, so please understand that you are on your own with this software.  You can log issues against this codebase and the developer may address them as they have time.

## License

This project is licensed under the GNU General Public License v3.0 (GPLv3).
