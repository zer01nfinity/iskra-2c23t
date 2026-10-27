# Remote control over USB

With OpenScope running, the meter enumerates as a composite USB device: the
usual storage drive plus a virtual serial port ("OpenScope Remote", VID 0x2E3C,
PID 0x5720, serial number `OS0…`). On macOS the port is
`/dev/cu.usbmodemOS0…`; the baud rate is ignored.

Clients in this repository:

- `tools/openscope.py` — command-line tool (`idn`, `meas --watch --log`,
  `stream`, `mode`, `stats`, `gen`, `screen`, `screenshot`, `wave`, `bode`,
  `log`, `key`, `raw`, `shell`).
- `apps/desktop` — Electron app (multimeter readout, trend, logging, screenshots).
- `scripts/flash_macos.py` — sends `BOOTLOADER CONFIRM` before flashing.

## Framing

- One command per line, ended by `\n` or `\r`. Lines are limited to 95 bytes
  (`ERR line too long`). Names are case-insensitive.
- One reply line per command. `HELP` is the only multi-line reply; it ends
  with a line `OK`. An empty line gets no reply.
- Every error reply starts with `ERR`.
- Binary replies are SCPI definite-length blocks: `#`, one digit `n`, `n`
  digits of length, the bytes, then `\n`. Example: `#6153666<153666 bytes>\n`.
  If a block cannot be produced, a single `ERR …` line is sent instead of `#`.
- The device answers commands in order, so a client may pipeline. The only
  unsolicited lines are `MEAS:STREAM` readings; they start with `=` and never
  interrupt a reply. Opening or closing the port (DTR change) drops queued
  data in both directions and turns the stream off.
- Remote activity keeps the meter awake like a key press.

## Commands

| Command | Reply |
|---|---|
| `*IDN?` | `OpenScope,F2C23T,<hw>,<version>` e.g. `OpenScope,F2C23T,HW4.0,v2026.10.1-u6` |
| `HELP` | command summary, last line `OK` |
| `SYS?` | `LOAD=37 PEAK=52 RENDER=12.3 FRAME=45.0 BATT=3950 PCT=80 CHG=0` — main-loop load %, last render and scope frame interval in ms, battery |
| `SCREEN?` | `DMM`, `SCOPE`, `GEN`, `MENU` or `SETTINGS` |
| `SCREEN <name>` | `OK` |
| `MEAS?` | `<value>[ <unit>] <mode>[ HOLD][ REL][ LOCK]` or `NONE` |
| `MEAS:ALL?` | `value;unit;mode;flags;min;avg;max;statunit;count;DMM\|OTHER` |
| `MEAS:RAW?` | live chip reading `<value>[ <unit>]` or `NONE` |
| `MEAS:STREAM ON\|OFF` | `OK`; then every new reading arrives as `=` + the `MEAS:ALL?` fields |
| `MEAS:STREAM?` | `1` or `0` |
| `MEAS:MODE?` | current function |
| `MEAS:MODE <mode>` | `OK` — `AUTO DCV ACV RES DIODE CAP LIVE TEMP AC10A DC10A ACMA DCMA` |
| `MEAS:HOLD\|REL\|LOCK ON\|OFF` | `OK` or `ERR not available now` |
| `MEAS:STAT?` | `<min> <avg> <max> <unit> <count>` or `NONE` |
| `MEAS:STAT:RESET` | `OK` |
| `GEN?` | `WAVE=SINE FREQ=1000 DUTY=50 AMP=3.3 OUT=OFF SWEEP=0 FM=0` |
| `GEN:WAVE <name>` | `SINE SQUARE SAW HALF FULL STEPUP STEPDN EXPUP EXPDN DC MULTI SINK LORENTZ TRI NOISE ARB` |
| `GEN:FREQ <f>` | `1000`, `2.5k`, `1.5M`, `440Hz` |
| `GEN:DUTY <p>` | `1`…`100`, `%` allowed |
| `GEN:AMP <v>` | `0.1`…`3.3`, `V` allowed, `500m` |
| `GEN:OUT ON\|OFF` | `OK` |
| `SCOPE:RUN`, `SCOPE:STOP` | `OK` (oscilloscope screen only) |
| `SCOPE:RUN?` | `1` or `0` |
| `WAVE?` | CSV block of the last captured frame (oscilloscope screen) |
| `SCREENSHOT?` | 320×240 16-bit (RGB565) BMP block (153666 bytes) |
| `SCREENSHOT:RLE?` | the same picture run-length coded (typically 10–40 KB), see below |
| `BODE?` | CSV block of the last Bode sweep (`freq_hz,gain_db,phase_deg`) |
| `LOG?` | `REC=0\|1 INT=<s> N=<samples> FILES=<n>` |
| `LOG:START [s]` | `OK` — multimeter logger, one sample every `s` seconds (1…3600, default 1) |
| `LOG:STOP` | `OK` after saving `LOG_nn.CSV`, or `ERR storage (drive busy or full)` |
| `KEY <key> [LONG]` | `MENU OK UP DOWN LEFT RIGHT F1 F2 F3 F4 AUTO SAVE CH1 CH2` |
| `BOOTLOADER CONFIRM` | `OK entering bootloader`, then the meter re-enumerates as the FNIRSI IAP drive |

### Readings

`MEAS?` and the first fields of `MEAS:ALL?` report what the screen shows: the
held value under HOLD, the difference under REL, `OL` beyond a locked range.
`MEAS:RAW?` always gives the live chip reading.

Values are numbers (`12.345`, `-0.004`) or status words (`OPEN` for overload
or an open circuit, `OL` beyond a locked range, `L1UE` in live-wire mode,
`AUTO` while the meter is choosing a function). The unit field is empty unless
the value is a number.

Unit tokens: `V MV A MA UA OHM KOHM MOHM F MF UF NF DEG`. `MF` is millifarad
and `MOHM` is megaohm.

`MEAS:ALL?` flags: `H` hold, `R` relative, `L` range locked, `W` voltage at
or above 30 V, `D` dangerous voltage (DC ≥ 60 V or AC ≥ 30 V). Example:

```
12.345;V;DCV;RL;1.000;1.500;2.000;V;42;DMM
```

The last field is `OTHER` when the meter is on another screen or a menu is open.

### Errors

| Reply | Meaning |
|---|---|
| `ERR unknown command, try HELP` | |
| `ERR bad number` | not a number, or the wrong unit for the command |
| `ERR out of range` | outside what the hardware supports |
| `ERR not available now` | not possible on the current screen or in this mode |
| `ERR busy (Bode sweep running)` | the generator belongs to a Bode sweep |
| `ERR storage (drive busy or full)` | a log file could not be written |
| `ERR not supported on this hardware` | `BOOTLOADER` outside HW4.0 |

### Streaming

```
> MEAS:STREAM ON
< OK
< =12.345;V;DCV;;;;;;0;DMM
< =12.346;V;DCV;;;;;;0;DMM
> MEAS:STREAM OFF
< OK
```

Stream lines come only between replies, one per new multimeter reading
(about 3 per second); readings missed while a long reply was sent are not
queued. A client reads lines, handles those starting with `=` as readings and
matches the rest to its commands in order.

### Compressed screenshot

`SCREENSHOT:RLE?` returns a block whose payload is `R565`, the width and the
height as little-endian 16-bit numbers, then the 76 800 pixels of the screen,
top row first, as little-endian RGB565 in PackBits form: a header byte
`h < 0x80` repeats the following pixel `h + 1` times; `h ≥ 0x80` is followed by
`h − 0x7F` pixels. Decoders: `apps/desktop/renderer/src/protocol/rle.js`,
`tools/openscope_proto.py`.

### Data logger

The logger samples the value the multimeter shows (HOLD, REL and range lock
apply) and writes `LOG_nn.CSV` to the internal drive whenever 384 samples are
collected and when it stops; recording then continues into the next file.

```
# OpenScope F2C23T DMM log v2026.10.1-u8, mode DCV, interval 1 s
index,time_s,value,unit
0,0,12.345,V
1,1,OPEN,
```

On the meter: hold CH1 on the multimeter screen to start or stop (a red `REC`
tag shows while recording). Leaving the multimeter stops and saves. The meter
does not go to sleep while recording.

## Entering the bootloader

`BOOTLOADER CONFIRM` erases the first application page (so the stock
bootloader stays in upgrade mode), restores the clocks and peripherals to
their power-on state while keeping the power latch, and jumps to the
bootloader. Flash a new image with `scripts/flash_macos.py`. HW4.0 only.
