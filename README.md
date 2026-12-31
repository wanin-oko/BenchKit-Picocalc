# BenchKit Lyra

BenchKit rewritten for a ClockworkPi PicoCalc with a Luckfox Lyra (RK3506G2) inside. The Cardputer version was ESP32 firmware. This one is a single static Linux program that draws on the PicoCalc's 320x320 screen and reads its keyboard. It runs on Calculinux, LyraCalc OS, the Luckfox/hisptoot Buildroot images and the Ubuntu images.


## Feature tour

The screenshots below come from the desktop preview harness in `tools/preview/` (BenchKit 2.5.0). That harness has no hardware attached, so input pins read flat LOW, captures are empty and the IP and battery values are placeholders. On the PicoCalc the same screens show live data from the header pins.

### Home screen

![Home screen with tiles, status card and the Pin I/O side panel](docs/img/home.png)

- Eight category tiles in three columns. Arrow keys move, Enter or `1`-`8` opens a category, and Esc opens the Power menu.
- The status card shows the IP address, battery level (a `+` means charging), SoC temperature, the number of probe pins, the sampler mode (`mmap fast` when running as root) and the web remote state. The link icon in the status bar lights up when the USB network link has an address.
- The **Pin I/O** panel on the right shows every probe pin live. Each row has the pin name, its mode, a level LED and a trace of about the last 5 seconds. The header strip below it shows all pins at once, and the top line counts the pins that toggled recently. While the home screen is open the pins are held as plain inputs (no pull-ups, nothing driven), and they are released before any tool opens. A pin the kernel already uses shows as `busy`.
- Battery and temperature are read in the background every few seconds. On the PicoCalc the battery gauge is behind the same I2C link as the keyboard, so reading it on every frame used to make keys lag.

### Scope/IO tools

![Scope/IO category menu](docs/img/scope-io-menu.png)

Every category opens a list like this one. The line at the bottom describes the selected tool. The Scope/IO category has the oscilloscope, Header pins, Pin matrix, Pin monitor and GPIO explorer.

### Logic scope

![Logic scope with two labelled lanes and the measurement card](docs/img/logic-scope.png)

- **Lanes:** up to four, each with its own colour. The label box shows the pin name in large text, with the channel and header position underneath (for example `CH1 J703-2`), so you can see which wire is which. The lanes split the plot height between them.
- **Status line:** the time per division, the trigger (lane, pin and edge) and a RUN / AUTO / STOP badge. AUTO means the trigger did not fire, so the scope is free-running instead of freezing.
- **Controls:** Left/Right change the timebase from 1 us to 50 ms per division. `t` picks the trigger lane (or free run), `e` picks rising, falling or any edge, `a` auto-sets the timebase to about four periods, and `s` takes a single capture. `c` turns on two cursors that show the time between them (ΔT) and 1/ΔT; `,`/`.` move cursor A and `<`/`>` move cursor B. With the scope stopped and the cursors off, `,`/`.` pan through the capture. `v` saves a VCD file with the pin names.
- **Measurement card:** frequency, duty cycle, high and low widths, edge count and the shortest pulse, for the lane selected with Up/Down.
- **Short pulses:** a pulse shorter than one pixel is drawn as a full bar, so it doesn't disappear at slow timebases.
- **Performance:** the sampler runs on its own core at real-time priority. It reads the raw GPIO registers through `/dev/mem`, timestamps edges with the ARM hardware counter (it falls back to `clock_gettime`), and sets the CPU to full speed during a capture.

#### Built-in test signal

![Single-lane logic scope with the 1 kHz test signal on GP5](docs/img/logic-scope-test-signal.png)

Press `g` to output a test signal: 1 kHz, 100 Hz or 5 kHz at 50 % duty, 1 kHz at 25 %, or 50 Hz at 10 %. You pick any header pin that isn't a scope lane, then jumper it to a lane, like the calibration output on a bench scope. While it runs, `GEN <pin>` appears under the plot and the card shows the signal and pin. It is software PWM, so expect some jitter, and 5 kHz is its practical limit. It is meant for checking the scope and your wiring, not as a precise reference.

The analog scope (IIO ADC channels) has a volt axis with labels, the time and volts per division, a dashed trigger-level line, the sample rate actually achieved (including a MAX setting), and min / max / p-p / average / RMS / frequency readouts. You can name channels in `~/benchkit/adc.conf`, for example `saradc ch2 Battery divider`.

### Header pins

![Header pins tool with two outputs driven HIGH](docs/img/header-pins.png)

- Each header pin gets a row with its mode (input, pull-up, pull-down, out LOW, out HIGH or soft PWM) and a direction arrow, a level LED, a live trace and a HI/LO badge. Left/Right change the mode and Space toggles an output.
- The detail card shows a 12-second trace of the selected pin with an edge count (`z` resets it). In PWM mode it shows the waveform with frequency, period, and high and low times; `f` and `d` set the frequency and duty.
- The header diagram at the bottom shows every pin's level and direction at once. Outputs point down and inputs point up.
- The Pin monitor uses the same traces with kernel-timestamped edge counts.

### Pin matrix

![Pin matrix safety prompt](docs/img/pin-matrix-confirm.png)

Pin matrix drives each probe pin in turn, HIGH against pull-downs and then LOW against pull-ups, and reads all the others. The result is a grid showing pins that are connected, pins linked at one level only, and stuck pins, plus a plain-text list of every link found. It asks first, because it briefly drives every pin. Long messages in dialogs wrap to fit the box.

### Power

![Power menu](docs/img/power-menu.png)

The Power menu opens from the PicoCalc power button, from Esc on the home screen, or from System → Power. It offers Power off, Reboot, Screen off (any key wakes the screen), Exit to console and Cancel. Power off and Reboot ask for confirmation, release the header pins, flush the SD card and hand over to systemd. A "Powering off" screen stays up so a halted system doesn't look frozen. If the keyboard firmware doesn't cut power on its own, hold the power button once that screen is showing.
## Build

```
.\build.ps1          # Windows, uses zig as cross compiler -> dist\benchkit (static armv7, musl)
./build.sh           # Linux/macOS with zig
NATIVE=1 ./build.sh  # on the Lyra itself (g++)
cmake -B b && cmake --build b   # Luckfox SDK / Yocto toolchain
```

## Install

```
scp dist/* root@<picocalc-ip>:/tmp/bk/
ssh root@<picocalc-ip> sh /tmp/bk/install.sh              # then run: benchkit
ssh root@<picocalc-ip> sh /tmp/bk/install.sh --autostart  # start on tty1 at boot
```

On Calculinux, root SSH login is disabled and the root filesystem is read-only. Copy the binary as `pico` instead, then install it with `su -`, `mount -o remount,rw /`, `install -m 755 /tmp/benchkit /usr/bin/benchkit` and `mount -o remount,ro /`.

Run it as root. Root is needed for the memory-mapped GPIO sampler and the ICMP socket used by Ping. Over SSH, use `benchkit --tty` to read keys from the terminal while drawing on the PicoCalc screen. `benchkit --list-pins` prints the pin map and how each pin resolved.

## Controls

- Arrow keys move, Enter opens or runs, Esc goes back, F1 or `?` opens help.
- Shift+Up/Down or PgUp/PgDn scroll log views. Home/End jump to the start or end.
- These work on every screen: F5 takes a screenshot, Ctrl `-`/`=` changes volume, Ctrl `[`/`]` changes brightness.
- On the home screen, `1`-`8` open a category directly and Esc opens the Power menu. The PicoCalc power button opens the Power menu from any screen.

## Probe pins

The defaults are the PicoCalc side header J703, as wired to the Lyra:

| J703 | Label | Lyra GPIO | Note |
|---|---|---|---|
| 2 | GP2 | gpio0 12 (RM_IO12) | boot strap, must float at power-on |
| 3 | GP3 | gpio0 13 (RM_IO13) | boot strap, must float at power-on |
| 4 | GP4 | gpio0 0 (RM_IO0) | used by the PWM audio mod on some images |
| 5 | GP5 | gpio0 1 (RM_IO1) | |
| 6 | GP21 | gpio1 11 (RM_IO26) | |
| 7 | GP28 | gpio1 9 (RM_IO24) | |

The map is stored in `~/benchkit/pins.conf` and you can edit it. The GPIO explorer can add any free line to it. All pins are 3.3 V logic only.

## What is new compared with the Cardputer version

- Capture engine: a sampler thread runs on its own Cortex-A7 core with real-time priority. As root it reads the GPIO input registers through `/dev/mem`. Captures can hold up to 4 million edges (the Cardputer held 6,000) and last for seconds instead of 120 ms. The logic analyzer has edge triggers, cursors, an in-place decoder, and exports VCD files that open in PulseView.
- Larger screen: layouts are redrawn for the 320x320 panel. There is a status bar with a clock, a battery gauge and a network-link indicator (lit when the USB network has an IP address), plus a status panel on the home screen.
- Kernel interfaces: I2C uses `/dev/i2c-*`, plus a bit-banged bus on GP2/GP3 that works without any device-tree changes. SPI uses spidev, UART uses any tty at any baud (termios2), PWM uses sysfs, ADC uses IIO, CAN uses SocketCAN, IR uses LIRC, 1-Wire uses w1, and pin activity uses kernel edge events with nanosecond timestamps.
- New tools: I2C register explorer, SPI flash ID and dump, network-to-UART bridge (raw TCP), USB device list, INA219/INA226 power meter with mWh/mAh, multi-source data logger, digital scope, GPIO explorer, CPU and process monitor, shell, and a script runner (`~/benchkit/scripts`).
- Network: the Lyra has no Wi-Fi or Bluetooth, so these tools use the USB network link (the USB-C gadget connection, `192.168.7.2` on Calculinux, which your PC sees as a network adapter). There is a LAN host and port scanner, a ping graph, a network-to-UART bridge (raw TCP), and a web remote at `http://192.168.7.2:8080`. The web remote shows a live mirror of the screen, takes keyboard input from your PC, and lets you download logs.

## Hardware notes

- The PicoCalc header has no ADC pin on the Lyra. The SARADC inputs sit on the 1.8 V audio nets. For voltage measurements, use an ADS1115 module on GP2/GP3. The voltmeter, ohmmeter, logger and scope support it.
- Without root, the sampler falls back to the GPIO character device at roughly 0.3 MS/s. The app shows which mode it is using.
- Hardware UART, I2C, SPI, PWM and CAN on header pins need a device-tree overlay that routes them through the RM_IO matrix. Until then, the software paths (bit-banged I2C, software PWM, and capture-based decoders) work on any pin.

## Layout

- `src/core/`: canvas, font, Arduino-style `String` helpers
- `src/hal.*`: framebuffer, evdev keyboard, battery, backlight, sound, storage, screenshots
- `src/io.*`: GPIO, I2C, SPI, UART, ADC, PWM
- `src/capture.*`: sampler and protocol decoders
- `src/ui.*`: theme, widgets, dialogs, charts
- `src/apps/*`: the tools. `src/main.cpp`: home screen and command line
- `src/pinviz.*`: pin traces, LEDs, PWM waveforms and the header diagram
- `tools/preview/`: Windows harness that renders UI screens to BMP files without hardware
- `docs/img/`: the screenshots used in this README
