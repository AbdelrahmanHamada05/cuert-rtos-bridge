# CUERT RTOS Command-to-Actuator Bridge

A command-driven embedded firmware demonstration built around an **ATmega32**, **FreeRTOS**, UART command reception, a queue-driven actuator task, and a communication watchdog.

The physical output in this project is an LED indicator on PC0–PC2. It represents a requested actuator output for demonstration purposes; it is **not a production vehicle controller or a safety-certified brake/steering system**.

## Hardware and configuration

| Item | Configuration |
|---|---|
| MCU | ATmega32 |
| CPU clock | 16 MHz (as configured in the firmware build) |
| UART | 9600 baud, 8 data bits, no parity, 1 stop bit |
| Output | PC0, PC1, PC2 driven together |
| PWM | Timer0 compare interrupt with a software PWM counter |
| RTOS | FreeRTOS |
| Serial terminal | Tera Term or another UART terminal |

The project assumes the ATmega32 clock source is configured to match the 16 MHz firmware setting. Verify the board's oscillator and fuse configuration before flashing. Exact LED wiring and programmer details should be documented to match the hardware setup actually used.

## Architecture

The firmware keeps four FreeRTOS tasks:

| Task | Priority | Responsibility |
|---|---:|---|
| COMMAND_RX | 4 | Reads bytes captured by the UART RX interrupt, assembles lines, validates commands, and sends them to the command queue |
| ACTUATE | 3 | Receives queued commands and processes the command/state transitions |
| WATCHDOG | 2 | Checks the time since the last processed valid command and activates/clears communication failsafe |
| STATUS | 1 | Prints last-command telemetry, active throttle/steering mode, brake state, failsafe state, and RX overflow count once per second |

The UART receive-complete ISR stores incoming bytes in a 32-entry ring buffer (31 usable entries because one slot distinguishes full from empty). If the buffer fills, the incoming byte is discarded and the overflow counter is incremented. The STATUS message reports this counter.

The command queue contains five `Command_t` entries. Commands are enqueued at the back so their order is preserved, including sequences such as `BRAKE 100` followed by `BRAKE 0`. If the queue is full, COMMAND_RX blocks until ACTUATE frees a slot; the UART RX ISR continues buffering bytes during that wait. A sufficiently long input burst can still overflow the 31-byte usable RX ring buffer, and those dropped bytes are counted. The current implementation uses FIFO order rather than a separate priority queue for brake commands.

UART text output from tasks is serialized by a small cooperative lock. Constant messages and format strings are stored in program flash and transmitted with flash-aware UART/stdio routines; dynamic messages remain in RAM. The lock is held only while the message is transmitted, and interrupts remain enabled during UART transmission.

## Serial commands

Send one command per line:

| Command | Valid range | Behavior |
|---|---:|---|
| `PING` | — | Refreshes the communication heartbeat; does not change actuator output or brake state |
| `THROTTLE n` | 0–100 | Sets the LED PWM output to `n%`, unless brake or communication failsafe is active |
| `STEER n` | -100–100 | Records steering and maps it to LED PWM using `(n + 100) / 2`, unless brake or communication failsafe is active |
| `BRAKE n` | 0–100 | Any non-zero value activates the brake lock and forces output to 0%; `BRAKE 0` releases the lock |

The command parser rejects values outside the documented ranges, extra non-whitespace trailing characters, unknown commands, and lines that exceed the receive buffer length. Rejected commands do not refresh the watchdog heartbeat and produce a UART error message.

### Brake behavior

The intended brake behavior is **Option A**:

1. Any `BRAKE` value greater than zero forces the actuator output to 0%.
2. While the brake lock is active, throttle and steering commands are ignored.
3. `PING` refreshes the heartbeat but cannot release the brake lock.
4. Only `BRAKE 0` releases the lock.
5. Releasing the brake does not restore a previous throttle or steering request. A new control command is required.

The numerical brake argument is retained for command/telemetry demonstration; it does not represent a proportional braking output.

### Communication failsafe

The watchdog checks the last valid command processed by the ACTUATE task. If no valid command has been processed for at least 500 ms, the watchdog:

- Activates the communication-failsafe state.
- Forces the LED output to 0%.
- Clears the previous throttle/output request so it cannot be restored automatically.
- Logs a link-loss message.

The watchdog polls every 100 ms, so the observed timeout can be later than exactly 500 ms by up to approximately one polling interval plus task scheduling delay.

Each queued command carries a small failsafe-generation value. When the watchdog enters failsafe, it advances that generation. Commands already waiting from the previous generation cannot refresh the heartbeat or restore throttle/steering output. A queued non-zero BRAKE command is still honored because asserting the brake lock is the conservative action; a stale `BRAKE 0` is discarded.

A fresh valid command received after link loss clears the communication-failsafe state when ACTUATE processes it. A fresh `THROTTLE` or `STEER` command can establish a new output as part of recovery. A fresh `PING` only restores the communication link, leaving output at 0% until a new control command arrives. Communication recovery never releases an active brake lock.

Brake state and communication-failsafe state are independent: recovery of the UART link does not clear the brake lock.

## PWM output mapping

The Timer0 compare ISR implements software PWM on PC0–PC2. All three pins are driven together as one LED output.

- `THROTTLE 60` requests 60% LED duty cycle.
- `STEER -100` maps to 0%.
- `STEER 0` maps to 50%.
- `STEER 100` maps to 100%.
- Brake or communication failsafe overrides the requested output to 0%.

The throttle/steering mapping is an educational stand-in. It does not represent independent steering and throttle actuators.

## Build

The repository includes a Makefile for a reproducible AVR-GCC build.

Required tools:

- AVR-GCC
- AVR-Libc
- AVR binutils (including `avr-objcopy` and `avr-size`)
- GNU Make

On Ubuntu/Debian, install the toolchain with:

```bash
sudo apt-get update
sudo apt-get install gcc-avr avr-libc binutils-avr make
```

Build the firmware from the repository root:

```bash
make clean all
```

The Makefile also provides `make memory-report`, which reports object-level `.data` and `.bss` sections before the final link. Constant log and format strings are kept in AVR program flash using `PROGMEM`, `PSTR`, and the AVR-libc `*_P` routines rather than consuming scarce SRAM.

Generated files:

- `build/firmware.elf`
- `build/firmware.hex`

The Makefile targets `atmega32` at `16 MHz` by default. Override these values with `MCU` or `F_CPU` when invoking make if the hardware configuration changes. Flashing is a separate step and requires a compatible programmer and the correct board configuration.

## GitHub Actions

The repository contains `.github/workflows/avr-build.yml`, which installs the AVR toolchain on a GitHub-hosted Ubuntu runner, reports object-level `.data`/`.bss` use, builds the firmware, and uploads the ELF and HEX files as workflow artifacts. To avoid notifications for every incremental commit, it runs on pull requests and manual dispatch, not on every push to `main`.

Open the repository's **Actions** tab and select **AVR Firmware Build** to inspect build results. A successful compile confirms that the source builds for the configured target; it does not replace hardware testing.

## Build verification

The AVR-GCC GitHub Actions build passed for the ATmega32 configuration on **8 December 2026**. The linker reported:

| Memory | Used | Capacity | Usage |
|---|---:|---:|---:|
| Program flash | 12,118 bytes | 32,768 bytes | 37.0% |
| SRAM data | 1,465 bytes | 2,048 bytes | 71.5% |

The workflow produced `firmware.elf` and `firmware.hex` artifacts. This verifies compilation and linking; it does not prove runtime behavior on the ETA board or in Proteus.

## Current verification limits

- The UART RX overflow counter makes buffer overruns observable, but stress testing is still required to establish the maximum reliable input rate.
- The command queue is FIFO, not a separate emergency-priority queue. A brake command can wait behind commands already queued.
- The FreeRTOS tick type is 16-bit at a 1 kHz tick rate, so the raw tick counter wraps every 65.536 seconds. The STATUS uptime display therefore wraps; the current implementation does not maintain a long-term 32-bit uptime counter.
- The repository's current test coverage does not yet include an automated host-side command/state test suite.
- The firmware has not been validated as a vehicle actuator controller. The PC0–PC2 LED output is only a demonstration load.

## Engineering concepts demonstrated

- Embedded C for AVR
- FreeRTOS task scheduling and priorities
- Queue-based inter-task communication
- UART interrupt reception and ring buffers
- Command parsing and validation
- Watchdog timeouts and fail-safe state handling
- Timer interrupts and software PWM
- Atomic access to shared state on an 8-bit MCU
- AVR-GCC build automation with Make and GitHub Actions

## Author

**Abdelrahman Hamada**  
Electronics & Communication Engineering  
Cairo University
