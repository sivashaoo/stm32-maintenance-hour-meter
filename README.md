# STM32 Preventive Maintenance Hour Meter

**Author: Sivasahoo** | NUCLEO-F410RB | Nonvolatile runtime tracking

A low-voltage, bench-scale maintenance indicator that accumulates runtime while a dry-contact input is closed. It stores lifetime runtime and the last service baseline in I2C FRAM, retains the totals across normal power cycles, and reports remaining runtime until a configurable service interval (8 hours for this example). Two alternating records with CRC32 and verified readback help recover from interrupted writes. No machine control is implemented.

## Components Required

| Qty | Component / model | Specification | Purpose |
|---:|---|---|---|
| 1 | ST NUCLEO-F410RB | STM32F410RB, 3.3 V I/O | Runtime measurement and status |
| 1 | Adafruit I2C Non-Volatile FRAM Breakout (256 Kbit / 32 KB) | 3.3 V supply and I2C; address 0x50 | Persistent runtime journal |
| 1 | Maintained SPST toggle switch | Passive dry contact, normally open | Simulated equipment-running signal |
| 1 | Momentary normally-open pushbutton | Passive dry contact | Commissioning/service acknowledgment |
| 1 | Solderless breadboard | 2.54 mm | Bench assembly |
| 1 set | Jumper wires | Insulated, breadboard-compatible | Signal and power wiring |
| 1 | USB A-to-Mini-B cable and USB-equipped computer | 5 V USB through ST-LINK | Power, upload and serial status |

The FRAM breakout includes I2C pull-ups; the switch inputs use internal pull-ups. The Nucleo onboard LD2 LED provides the service indication.

## Pin Connections

| Nucleo pin | Connect to |
|---|---|
| 3V3 | FRAM VIN |
| GND | FRAM GND and one terminal of both switches |
| D14 (PB9) | FRAM SDA |
| D15 (PB8) | FRAM SCL |
| D2 | Other terminal of maintained RUN switch |
| D3 | Other terminal of SERVICE button |

Leave FRAM address straps at their default (0x50); tie WP to GND for writes. Use only 3.3 V logic. Do not connect powered field signals directly to these pins.

## Arduino IDE setup

Install the STM32 MCU based boards package (STM32duino), select Nucleo-64 / NUCLEO-F410RB and use the onboard ST-LINK upload method. Open `MaintenanceHourMeter/MaintenanceHourMeter.ino`. The sketch uses the core Wire library only. Open the ST-LINK virtual COM port at 115200 baud.

## Operation

- On a new FRAM with no valid record, leave RUN open and hold SERVICE for 3 seconds after releasing it once. This explicitly initializes the history. If a previously used FRAM has no valid history, investigate recovery before commissioning.
- Closing RUN accumulates runtime; opening it stops the counter and requests a checkpoint. During operation a checkpoint is attempted every 10 seconds.
- Serial shows lifetime runtime, runtime since service and time remaining, as hours:minutes:seconds. LD2 is steady ON when service is due, OFF otherwise, and flashes for uninitialized history or a storage fault.
- After maintenance, open RUN and hold SERVICE for 3 seconds. A verified save resets only the service baseline, not lifetime runtime. A failed save is reported; a successful acknowledgment is printed.
- Adjust `SERVICE_INTERVAL_MS` for the desired demonstration interval. Keep the interval appropriate for the actual equipment manufacturer's maintenance schedule, not this example.

## Scope and limitations

This is a learning prototype with passive switches representing equipment state. It does not connect to mains, motors or industrial control wiring. No actual running time can be observed while the board is unpowered. An abrupt power loss can lose the interval since the last good checkpoint (normally up to about 10 seconds; longer during a storage fault). Timing depends on the MCU clock and polling; this is not a calibrated or certified meter. Physical hardware validation has not been performed.

Hardware references: [ST Nucleo-64 user manual](https://www.st.com/resource/en/user_manual/dm00105823-stm32-nucleo%20-64-boards-mb1136-stmicroelectronics.pdf) and [Adafruit FRAM pinout](https://learn.adafruit.com/adafruit-i2c-fram-breakout/pinouts).
