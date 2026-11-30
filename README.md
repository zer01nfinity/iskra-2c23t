# Iskra — OpenScope mod for the FNIRSI 2C23T

**Iskra** (Ukrainian *іскра*, "spark") is a mod of the OpenScope custom firmware for the FNIRSI
2C23T handheld multimeter, oscilloscope and signal generator: a reworked engineering UI on the
meter, seven languages, USB remote control, and the **OpenScope desktop app** for macOS, Windows
and Linux — connect the meter with a USB cable and control everything from the computer.

![OpenScope desktop app — multimeter](docs/img/app_dmm_en.png)

## Download

Get the latest build from the [**Releases**](../../releases/latest) page:

| | |
|---|---|
| **macOS 11+** (Apple Silicon + Intel) | `OpenScope_*_universal.dmg` — drag to Applications; first launch: right-click → **Open** (the app is not notarized) |
| **Windows 10 / 11** | `OpenScope_*_x64-setup.exe` or `OpenScope_*_x64_en-US.msi` — no driver needed |
| **Linux** | `OpenScope_*_amd64.AppImage` or `.deb`; copy `60-openscope.rules` to `/etc/udev/rules.d/` for serial access without root |
| **Firmware** | `F2C23T-*-HW4.0-08007000.bin` (HW4.0, factory firmware 2.1.0) or `F2C23T-*-08008000.bin` (older hardware) |

## User manual

| Language | PDF |
|---|---|
| English | [OpenScope-F2C23T-manual-en.pdf](docs/OpenScope-F2C23T-manual-en.pdf) |
| Українська | [OpenScope-F2C23T-manual-uk.pdf](docs/OpenScope-F2C23T-manual-uk.pdf) |
| Български | [OpenScope-F2C23T-manual-bg.pdf](docs/OpenScope-F2C23T-manual-bg.pdf) |
| Français | [OpenScope-F2C23T-manual-fr.pdf](docs/OpenScope-F2C23T-manual-fr.pdf) |
| Italiano | [OpenScope-F2C23T-manual-it.pdf](docs/OpenScope-F2C23T-manual-it.pdf) |
| Español | [OpenScope-F2C23T-manual-es.pdf](docs/OpenScope-F2C23T-manual-es.pdf) |
| Bahasa Indonesia | [OpenScope-F2C23T-manual-id.pdf](docs/OpenScope-F2C23T-manual-id.pdf) |

Installation and flashing, every screen of the meter, the desktop app, USB remote control,
test scripts, the local API and troubleshooting. Sources: `docs/manual/manual*.html`
(`make manual` rebuilds the PDFs).

## The desktop app

The meter shows up as a USB serial port next to its drive; the app finds it by itself (no
driver, no setup) and reconnects whenever it is switched on. Without a meter, turn on the
built-in **demo meter**.

| | |
|---|---|
| ![Multimeter](docs/img/app_dmm_en.png) | ![Oscilloscope](docs/img/app_scope_en.png) |
| **Multimeter**: big reading, every function, HOLD / REL / range, statistics, trend, histogram, Allan deviation, component sorting, alarms, CSV recorder, battery discharge test | **Oscilloscope**: live capture, measurements, FFT, Bode, XY / V-I curve tracer, CH1×CH2 power, pass/fail mask, references, CSV / LTspice PWL export |
| ![Bus decoder](docs/img/app_decoder_en.png) | ![Generator](docs/img/app_gen_en.png) |
| **Decoders**: UART, I²C, SPI over the captured frame | **Generator**: 16 waveforms, presets, LTspice PWL / CSV → arbitrary waveform, servo tester |
| ![Front panel](docs/img/app_panel_en.png) | ![System](docs/img/app_system_en.png) |
| **Front panel**: the meter's screen live and all its keys (also from the keyboard) | **System**: meter info, its data logger, **firmware flashing**, HTTP API, SCPI server (PyVISA), MQTT |
| ![Tests](docs/img/app_tests_en.png) | ![Tray widget](docs/img/app_widget_en.png) |
| **Test scripts**: steps, limits, PASS/FAIL table, CSV report | **Tray widget**: the reading in the menu bar / notification area and quick controls |

Seven languages (English, Українська, Български, Français, Italiano, Español, Bahasa Indonesia).
Build it yourself with `make app` (Rust via rustup and Node.js); `make test-app` runs its tests.

## The firmware

| | | |
|---|---|---|
| ![Multimeter](docs/img/dmm_en.png) | ![Oscilloscope](docs/img/scope_en.png) | ![Generator](docs/img/gen_en.png) |

**New in u9:** oscilloscope screen in the same engineering-panel style as the multimeter
(header, theme graticule, softkey chips, Ukrainian labels, units like `500µs` / `20mV`);
multimeter extras: deviation from REL in %, component sorting with a tolerance (LEFT/RIGHT with
REL on: `PASS` / `LOW` / `HIGH` and a beep), nearest E24/E96 value with colour bands, an
intermittent-continuity break counter; arbitrary waveforms uploaded over USB (`ARB:LOAD`…,
`tools/openscope.py arb file.csv`); bootloader hand-over now gates the clocks and detaches USB.

**New in u8:** multimeter data logger on the meter (hold CH1 → `LOG_nn.CSV`, 1–3600 s),
pushed readings (`MEAS:STREAM`), compressed screenshots (`SCREENSHOT:RLE?`, 5–15× smaller),
Bode results as CSV (`BODE?`, `BOD_nn.CSV`), low-battery warning, MATH/Bode menu in Ukrainian.

Branch `engineering-ui`, based on upstream v2026.10.1. Every screen is reworked:

- **Engineering-panel look** with anti-aliased PT Mono fonts (Latin-1 + Cyrillic, SIL OFL);
  seven languages selectable in Settings and stored in flash — English, Українська, Български,
  Français, Italiano, Español, Bahasa Indonesia. The firmware and the desktop app share one set of
  translation tables in [`i18n/`](i18n/README.md) (CSV; `make i18n` generates the code), so adding
  a language is a new column.
- **Multimeter**
  - shows exactly the digits the meter chip reports (no stock-style `.0` / zero padding);
  - **CH1 locks the range** (unit and decimals fixed, `OL` beyond it), **CH2 resets** MIN/AVG/MAX;
  - statistics follow the chip through mV/V autoranging instead of restarting;
  - **dBV / dBu** in AC voltage; continuity turns the panel green; diode test names the junction
    (Schottky / silicon / two junctions / LED) and chirps with a different pitch per type;
  - returns to the last used function (never to a current range).
- **Generator**: digit editors auto-repeat with a three-stage acceleration ramp; the DDS is
  updated once the value settles. Frequency and settings persist across power cycles.
- **Scope data export**: long SAVE in the oscilloscope stores `IMG_nn.BMP` and `WAV_nn.CSV`
  (`index,time_us,ch1_mV,ch2_mV`, 2048 samples).
- **Settings** list with BEEP, BRIGHTNESS, START, AUTO SLEEP, LANGUAGE, BOOTLOADER export, FIRMWARE.
- **USB remote control**: a virtual serial port next to the drive (protocol in
  [docs/REMOTE.md](docs/REMOTE.md)): readings, statistics, function, HOLD/REL/LOCK, generator,
  keys, screenshots, waveform CSV, system load and battery, and `BOOTLOADER CONFIRM` to enter the
  upgrade mode without buttons (HW4.0).
- **Desktop app** ([apps/openscope](apps/openscope), Rust + Tauri/Vue): every instrument of the
  meter on macOS, Linux and Windows and a tray widget; `cargo test` covers the protocol, link,
  session, analysis, servers and the flasher.
- **Flash budget** (HW4.0): FPGA bitstream stored as raw DEFLATE (115 KB → 14 KB), glyphs cropped
  to their ink box, `-Oz` for UI-only units → 171 KB used, ~53 KB free.

Code layout: the UI is split into `src/ui*.c` modules (core, keys, persist, dmm, gen, scope,
scope_ctl, scope_draw, math, views, export, remote) around `src/ui_internal.h`; pure logic
with host tests lives in `meter.c`, `input.c` (keys), `text.c`, `cdc_ring.h`, `remote.c`
and `boot_entry.c`. Names shared by the UI and the protocol come from X-macro lists
(`dmm_modes.h`, `siggen.h`, `ui.h`).

Tooling: `make check` runs everything — `make test` (23 firmware host test runs),
`make test-tools` (Python host tools) and `make test-app` (the desktop app: cargo tests, clippy, UI type check and build).
`python3 tools/size_report.py build/hw4.0/f2c23t_hello.map` shows flash/RAM per object,
`make -C tools/preview` renders every redesigned screen to PNG (`shots`: the complete UI incl. the oscilloscope, for the manual), `python3 tools/gen_font.py`
builds the fonts, `python3 tools/openscope.py` talks to the meter from a terminal, and
`python3 scripts/flash_macos.py <image>` flashes through the stock bootloader from macOS
(asks a running meter to enter it; sudo / Touch ID for the raw write). Known-good images for
rollback live in `dist/rollback/`.

## Screenshots

| | | |
|---|---|---|
| <img src="https://github.com/user-attachments/assets/17989306-4eee-4da2-8fed-e7fec0660791" width="320"/> | <img src="https://github.com/user-attachments/assets/371b7de3-4b3e-49d5-ad8f-349b1c0e128d" width="320"/> | <img src="https://github.com/user-attachments/assets/eeacebf9-699b-4f2b-977f-c0a2f7650e51" width="320"/> |
| <img src="https://github.com/user-attachments/assets/47e9052f-8960-4eac-9fb4-16ef131bd813" width="320"/> | <img src="https://github.com/user-attachments/assets/3981d5a3-6cb1-40ab-9c0e-28fe0b2cc03d" width="320"/> | <img src="https://github.com/user-attachments/assets/66c54716-2391-4c1f-9770-989d7f27e5eb" width="320"/> |
| <img src="https://github.com/user-attachments/files/29745784/img_01.bmp" width="320"/> | <img src="https://github.com/user-attachments/files/29745786/img_02.bmp" width="320"/> | <img src="https://github.com/user-attachments/files/29925826/img_05.bmp" width="320"/> |
| <img src="https://github.com/user-attachments/files/29925825/img_04.bmp" width="320"/> | | |


## What This Adds

In addition to the stock multimeter, oscilloscope, and signal generator functions, this firmware adds:

- **Extended signal-generator waveforms:** sine, square, triangle, sawtooth, half wave, full wave, noise, DC, positive/reverse step, exponential rise/fall, multi-audio, sinker pulse, Lorentz, and arbitrary CSV waveforms.
- **True RMS oscilloscope measurement** based on captured samples instead of the simplified stock-style approximation.
- **Oscilloscope Analytical / Math menu** opened by long-pressing `CH1`, with channel math, XY mode, trace hiding, FFT, and Bode plot tools.
- **FFT spectrum view** with selectable window functions plus normal, averaging, and max-hold displays.
- **Signal-generator sweep and FM menu** opened by long-pressing `CH1`, with linear/logarithmic sweeps and sine, triangle, or square frequency modulation.
- **Arbitrary waveform playback from CSV files** stored on the device's USB drive. See the ready-to-use [sine](examples/sine.csv) and [action-potential](https://github.com/user-attachments/files/29925821/HH.csv) examples.
- **Redesigned UI and control flow** for multimeter, oscilloscope, signal generator, menu, and settings screens.
- **Improved oscilloscope controls** with channel menus, trigger setup, move/cursor/measurement menus, rolling display, and clearer scale/readout handling.
- **Runtime USB mass storage** while the device is running.
- **In-app firmware update** by copying a matching `F2C23T*.bin` file to the exposed USB storage.
- **Screenshot capture** to the device storage.
- **Read-only bootloader export** from Settings, with hardware-specific backups and CRC32 metadata.
- **Configurable settings** for brightness, beep volume, sleep behavior, and startup screen.
- **Separate release binaries** for old and newer hardware revisions.

## FFT Spectrum

The oscilloscope includes an FFT spectrum view for inspecting the dominant frequency and harmonic content of the captured signal.

To open it:

1. Open `Oscilloscope` from the main menu.
2. Long-press `CH1` to open the `Analytical / Math` menu.
3. Use the up/down arrow keys to move through the menu items.
4. Use the left/right arrow keys to change the selected item.
5. Set `FFT MODE` to `CH1 ENABLED` or `CH2 ENABLED`.
6. Press the center `OK/HOLD` button or `MENU` to close the menu.

Use the regular oscilloscope channel, voltage/div, and time/div controls to adjust the captured signal before viewing the spectrum.

Screenshots of the FFT view can be added here.

## Signal Generator Sweep and FM

Long-press `CH1` while the signal generator is open to access the `Sweep and Modulation` menu. It provides linear and logarithmic frequency sweeps as well as sine, triangle, and square frequency modulation.

Use the up/down arrow keys to select a setting and the left/right arrow keys to change it. Press the center `OK/HOLD` button or `MENU` to close the menu.

## Arbitrary CSV Waveforms

The signal generator can load custom single-period waveforms from CSV files stored in the root directory of the device's USB drive. Directly usable examples are available for a [sine wave](examples/sine.csv) and a 1,024-point [action potential](https://github.com/user-attachments/files/29925821/HH.csv).

CSV requirements:

- One to 2,048 integer samples representing one complete waveform period.
- Sample values from `0` (minimum output) to `255` (maximum output).
- One value per line is recommended; commas and other non-numeric separators are also accepted.
- Use a short filename with no more than eight characters before `.csv`, for example `sine.csv`.
- Store no more than eight waveform CSV files in the root directory.

After copying the file, select `ARBITRARY` as the generator waveform. The frequency field becomes the CSV file selector; use the up/down arrow keys to choose a file. The firmware interpolates the supplied samples across the FPGA's 2,048-sample waveform buffer.

From u9 a waveform can also be sent over USB without copying files: `python3 tools/openscope.py arb wave.csv [--points 1024] [--save]`
(CSV with one value or `time,value` per row, scaled to 0…255), or from the desktop app's generator section (also LTspice PWL).
`--save` stores it on the drive as `ARB_nn.CSV`.

## Build

The default build targets devices older than HW4.0:

```sh
make
```

Release builds create both hardware targets:

```sh
make release
```

Output files:

- `dist/F2C23T-v2026.10.1-08008000.bin`
- `dist/F2C23T-v2026.10.1-HW4.0-08007000.bin`

Run the host regression tests with Clang:

```sh
make test
```

These tests cover DMM decoding and UART framing, scope/FFT measurements, generator state transitions, both FPGA timing transports, bootloader read protection, and FAT backup export with mocked hardware and address/undefined-behavior sanitizers. They do not replace testing on a device.

## Bootloader Backup

Open `Settings`, select `BOOTLOADER / EXPORT`, and press `PLAY/OK`. If USB is connected to a computer, safely eject the drive before confirming with `PLAY/OK` again; the cable can stay connected. `MENU` cancels the confirmation. The drive temporarily disconnects during export and reconnects afterwards. Ejecting avoids pending host filesystem writes; no computer or USB connection is required to create the backup.

The export creates two files in the drive's root directory:

- Older hardware: `boot_old.bin` (32 KiB) and `boot_old.txt`.
- HW4.0: `boot_hw4.bin` (28 KiB) and `boot_hw4.txt`.

The `.bin` contains the internal flash from `0x08000000` up to, but not including, the application start address. The `.txt` records the build target, firmware version, address, size, and CRC32 checksum. Data is read back and verified before the files are published. Exporting again replaces the existing `.bin` and `.txt` backups under the same filenames.

This function never erases or programs the MCU's internal flash and never changes protection settings. It refuses protected regions or invalid bootloader vectors. It exports the bootloader currently present on the device, not the immutable MCU ROM DFU loader, and does not restore or repair it. Verification checks the copy, not the correctness of the bootloader. Use a working donor with the same hardware revision for recovery; do not flash an older-hardware bootloader onto HW4.0 without checking compatibility.

## Installation

Download the correct `.bin` file from the release assets:

- Use `F2C23T-v2026.10.1-08008000.bin` if your device did **not** already have firmware `2.1.0` installed.
- Use `F2C23T-v2026.10.1-HW4.0-08007000.bin` if your device already came with, or was already running, firmware `2.1.0`.

To flash the firmware with the built-in bootloader:

1. Turn the device off.
2. Hold the `MENU` button.
3. While holding `MENU`, press the power button.
4. Connect the device to your computer by USB.
5. A USB drive should appear.
6. Copy the selected `.bin` file to that drive.
7. Wait until the copy has finished and the device has flashed the firmware.
8. Restart the device.

The bootloader is not modified by this firmware. If the application firmware does not boot, you should still be able to enter bootloader mode again with `MENU` + power and flash another firmware file. In normal use this means there is no permanent brick risk from flashing the application firmware.

## Hardware Versions

There are at least two hardware variants:

- `<HW4.0`: older hardware, app start at `0x08008000`, old FPGA transport.
- `HW4.0`: newer hardware, app start at `0x08007000`, newer FPGA bitstream and GPIOC parallel FPGA transport.

The older hardware build is the primary tested target at the moment. The newer HW4.0 build exists, but still needs real-device testing to confirm that oscilloscope, signal generator, multimeter, storage, and firmware update behavior all work correctly.

## Project Status

The firmware already covers the core workflows, but there are certainly still things that can be improved, cleaned up, optimized, or made more accurate. Contributions, testing feedback, and hardware-specific findings are welcome.
