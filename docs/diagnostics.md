# Diagnostics: crash reports and log lines

Status: implemented, tested in simulation, and tested on one device with an nRF5340 (Thingy:53, nRF
Connect SDK 3.3.0). Nothing of it ran on an nRF54L15. Section 12 lists the tests, the results and what
is open. Numbers without a method are limits, not measurements.

After a crash the device resets, connects again and sends a report: the reason, the thread,
the return addresses and, if the product switched it on, the last log lines. A server with the
ELF file of the same build turns the addresses into function, file and line.

The messages in sections 2 to 5 are open. Any Courier server can receive them. They are
ordinary application messages of Courier: the protocol and the core do not change.

The words MUST, SHOULD and MAY follow RFC 2119 in sections 2 to 5.

## Quick start

Without hardware, in the workspace of the [README](../README.md):

```
dovecave-zephyr-sdk/scripts/demo.sh diagnostics
```

Type `!crash assert`. The line goes to the console of the device. The device crashes, starts again
and sends the report. The demo server prints it as `uplink from ... to /diag/crash`.

In an application of your own for nRF54L15:

1. Give the application a file `VERSION`, or set `CONFIG_DOVECAVE_DIAGNOSTICS_VERSION`.
2. Switch the reports on in `prj.conf`. The log lines are a second decision, see section 1.

   ```
   CONFIG_DOVECAVE_DIAGNOSTICS=y
   # CONFIG_DOVECAVE_DIAGNOSTICS_LOG=y
   ```

3. Reserve 4 KB of RAM. Include `samples/common/diagnostics_nrf54l15.dtsi` in the overlay of the
   application, or copy it. With MCUboot its image needs the same file. For the sample `fw_update`
   the option `-DSB_CONFIG_SAMPLE_DIAGNOSTICS=y` does both.
4. Keep `zephyr.elf` of every build that you deliver. Section 10 shows how to find the place in
   the source.

The application calls nothing. Its own `k_sys_fatal_error_handler()` is the exception, see
section 6.

## 1. What a device sends

| Data | Default | Option |
|------|---------|--------|
| Reason of the fault, thread name, 1 to 16 addresses, the registers PC, LR, SP and xPSR | with `CONFIG_DOVECAVE_DIAGNOSTICS=y` | the option itself is off |
| Restart by the watchdog or after a CPU lockup, without addresses | as above | as above |
| Last log lines, at most 3072 bytes | off | `CONFIG_DOVECAVE_DIAGNOSTICS_LOG` |

The device never sends memory. RAM can contain keys, so no option for a memory dump exists.
The registers r0 to r12 are not sent, because they can contain a part of a key.

A function can use LR for data too. The device sends LR only if the value is an address of the code
or the mark of an exception entry (0xFFFFFF00 and above). Else it sends 0 and flag 4. The PC is always
sent. After a jump to a wrong address it is this address. If the wrong address came from overwritten
memory, the report has these 4 bytes in key 9 and key 10.

Log lines can contain personal data or secrets, if the application writes them into its log.
The recorder therefore is off, takes only warnings and errors by default, and never takes the
data of `LOG_HEXDUMP_*`. The maker decides which modules log what.

## 2. Transport

| Item | Value |
|------|-------|
| Method | POST, as a Courier uplink message |
| Paths | `/diag/crash`, `/diag/log` |
| Content-Format | 60 (`application/cbor`) |
| Encoding | Deterministic CBOR (RFC 8949, section 4.2.1), one map with unsigned keys |
| Payload | at most 480 bytes |

One Courier message has at most 512 bytes of options and payload in this SDK. The options need
12 bytes here. A crash report fits into one message: at most 244 bytes. A log does not. It is
sent as up to 8 messages of `/diag/log`. Each part names its report, so a receiver can store
the parts in any order and show a log with a gap. No block transfer is needed.

A receiver MUST skip unknown keys. It MUST answer 4.00 to a message that violates the CDDL or
the limits. The key `version` changes only if an old receiver would misread the message.

| Answer | Meaning | Device |
|--------|---------|--------|
| 2.xx | stored, or already known | sends the next message of the report |
| 4.29, 5.xx, no answer | not now | tries again after one hour, at most 3 times per message |
| other 4.xx | not wanted: diagnostics off, limit reached, unknown path | deletes the report |

Courier delivers a message at most once to the application of the server, and the device can
send a message again after a restart. The pair (device, `report-id`) and, for a log, `part`
identify a message. A receiver MUST answer 2.04 to a repetition and MUST NOT store it twice.

## 3. Messages

```cddl
crash = {
  1 => 1,                         ; version
  2 => report-id,
  3 => build-id,                  ; of the image that crashed, 8 zero bytes: not known
  4 => fw-version,                ; of the image that crashed
  5 => kind,
  ? 6 => 0..65535,                ; reason, required for kind 1, section 4
  ? 7 => u32,                     ; seconds from the start to the crash
  ? 8 => tstr .size (0..31),      ; name of the thread
  ? 9 => [1*16 u32],              ; the PC, then the return addresses from inside to outside
  ? 10 => [4*4 u32],              ; PC, LR, SP, xPSR
  ? 11 => 0..255,                 ; flags: 1 in an interrupt, 2 the trace is incomplete,
                                  ; 4 LR had no address, its value here is 0
  ? 12 => u32,                    ; code of the Courier library, section 4
  ? 13 => u32,                    ; crashes without a report since the last report
  ? 14 => 0..8,                   ; number of log messages that follow, absent: 0
  * uint => any
}

log = {
  1 => 1,                         ; version
  2 => report-id,                 ; the one of the crash, or a new one
  3 => build-id,
  4 => fw-version,
  5 => cause,
  6 => 0..7,                      ; part, below key 7
  7 => 1..8,                      ; number of parts
  8 => tstr .size (1..384),       ; lines, each ends with a line feed
  * uint => any
}

report-id  = bstr .size 8         ; random, from the generator of the device
build-id   = bstr .size (8..20)   ; content of the GNU build ID note
fw-version = tstr .size (1..40)
kind       = 1 / 2 / 3 / 4..255   ; fault, watchdog, CPU lockup, other
cause      = 1 / 2 / 3 / 4..255   ; crash, call of the application, request, other
u32        = 0..4294967295
```

Text has no control characters. The log text may contain the line feed. The SDK writes ASCII
only and replaces every other byte by `?`.

Bit 0 of an address in the trace is clear. The first entry is the instruction that failed. After
`k_oops()`, `k_panic()` and a failed assertion this is the `svc` instruction, and the PC in key 10
is the address behind it. A receiver looks the first entry up as it is. Every other entry is a
return address. A receiver looks up the address minus 1, because the call can be the last instruction
of a function.

The device has no clock. A receiver uses the time of receipt and can show the seconds from the
start to the crash.

A log line of the SDK is `<seconds>.<milliseconds> <E|W|I|D> <module>: <text>` with at most
160 bytes including the line feed. A longer line is cut. A receiver MUST NOT depend on this
form.

A log is divided at line ends. Each part takes as many whole lines as fit into 384 bytes. If
more than 8 parts are needed, the oldest lines are left out.

## 4. Numbers

`reason` is the number that Zephyr gives to `k_sys_fatal_error_handler()`.

| Reason | Meaning |
|--------|---------|
| 0 | CPU exception without more detail |
| 1 | Interrupt without a handler |
| 2 | Stack overflow, found by a check |
| 3 | Kernel oops |
| 4 | Kernel panic, also a failed assertion |
| 16 to 21 | Arm: memory access not permitted (19 data, 20 instruction) |
| 22 to 28 | Arm: bus fault (25 precise, 26 imprecise data access) |
| 29 to 36 | Arm: usage fault (30 division by zero, 31 unaligned access, 32 stack overflow, 36 undefined instruction) |
| 37 to 44 | Arm: security fault |

With `CONFIG_HW_STACK_PROTECTION=y` a Cortex-M33 gives 2 for a stack overflow. Zephyr replaces the
more specific 32.

`code` is the parameter of `courier_port_fatal()`: 1 is a panic of the Rust library, 2 is a failure
of the random number generator. It is present only for these causes. The trace then ends at the
function that reports the end, so it does not name the place of the fault.

## 5. Request of the log

`POST /diag/log` from the server to the device asks for the present log lines. The payload is
empty. The device sends them as `log` messages with cause 3.

| Answer | Meaning |
|--------|---------|
| 2.04 | the log follows |
| 4.04 | the firmware records no log |
| 4.22 | the log is empty |
| 4.29 | the device made or sent too many reports in the last hours |
| 5.03 | another report is on its way |

OSCORE authenticates the server, so no other party can send this request. Each request writes up to
4 KB of flash. It therefore costs one of the 4 credits of section 9. The last credit stays for a
crash. A device without crashes answers 3 requests, then one more per hour.

## 6. Interface of the SDK

`#include <dovecave/diagnostics.h>`

```c
struct dovecave_diagnostics_status {
	uint32_t dropped;     /* crashes without a report since the last report */
	uint8_t waiting;      /* messages of the present report that wait */
	uint8_t credits;      /* reports that the device may still make, 0..4 */
	bool enabled;
};

/* 0, or -EAGAIN before courier_client_start() */
int dovecave_diagnostics_status(struct dovecave_diagnostics_status *out);

/* Switch for the user of the device. Stored. false also deletes the waiting report and the
 * recorded lines in the RAM. 0, or a negative errno of the storage. */
int dovecave_diagnostics_enable(bool enabled);

/* Sends the present log lines, cause 2. 0, -ENOTSUP without the log option, -ENODATA if the log
 * is empty, -EBUSY while a report waits, -EPERM if switched off, -EAGAIN before the start. It costs
 * no credit: the application limits its calls. */
int dovecave_diagnostics_log_send(void);

/* For an application with its own k_sys_fatal_error_handler(). Writes to RAM only. Returns. The
 * application then calls LOG_PANIC() and resets the device. */
void dovecave_diagnostics_capture(unsigned int reason, const struct arch_esf *esf);
```

An application that keeps `CONFIG_COURIER_RESET_ON_FATAL_ERROR=y` calls none of these
functions. The functions other than the last one are not for callbacks of Courier: they return
`-EBUSY` there.

| Option | Default | Effect |
|--------|---------|--------|
| `DOVECAVE_DIAGNOSTICS` | n | Crash reports. Depends on `COURIER_CLIENT` and on Cortex-M mainline or native_sim. Selects `EXTRA_EXCEPTION_INFO` (Arm), `HWINFO`, `THREAD_NAME`. Requires `SIMPLIFIED_EXCEPTION_CODES=n` |
| `DOVECAVE_DIAGNOSTICS_LOG` | n | Records log lines. Depends on `LOG_MODE_DEFERRED` |
| `DOVECAVE_DIAGNOSTICS_LOG_LEVEL` | 2 | 1 errors, 2 also warnings, 3 also information, 4 also debug |
| `DOVECAVE_DIAGNOSTICS_LOG_SIZE` | 2048 | 512 to 3072 bytes |
| `DOVECAVE_DIAGNOSTICS_LOG_ON_REQUEST` | y | The resource of section 5 |
| `DOVECAVE_DIAGNOSTICS_ENABLED` | y | State of the switch before the first call of `dovecave_diagnostics_enable()` |
| `DOVECAVE_DIAGNOSTICS_VERSION` | `APP_VERSION_EXTENDED_STRING` | Text for `fw-version` |
| `DOVECAVE_DIAGNOSTICS_DATA_ID` | 4080 | First of 11 record identifiers of `courier_data_store()` |
| `DOVECAVE_DIAGNOSTICS_STACK_SIZE` | 1536 | Stack of the thread that stores and sends the report, in bytes |
| `DOVECAVE_DIAGNOSTICS_SIM_BUILD_ID`, `DOVECAVE_DIAGNOSTICS_SIM_TRACE` | empty | native_sim only: build ID and addresses for tests, as hexadecimal text |

The maker decides with the first two options what a product can send. The user of a device
decides with `dovecave_diagnostics_enable()`, for example from a menu or a command. A server can
refuse reports.

`dovecave_diagnostics_enable(false)` overwrites the lines in the RAM with zeros. The storage only adds
data: a deleted report stays in the flash until the storage collects its sector. An additional write
of zeros would go to another place of the flash and would not change this.

After the restart the SDK writes the content of the report into the log of the device: reason,
thread, addresses, build ID and version. A developer at the console needs no server for it.

## 7. Capture

`k_sys_fatal_error_handler()` of the SDK calls `dovecave_diagnostics_capture()` first, then
`LOG_PANIC()`, then resets the device. The capture works in this order:

1. If the region of section 8 has a record that is not saved yet, add 1 to its counter and
   return. The first crash is the cause of the later ones more often than the reverse.
2. Write reason, uptime, thread name, registers, build ID and version. Write the CRC-32 and
   then the mark "valid".
3. Walk the stack with `diag_stack_walk()` into a separate field with its own CRC-32.
4. Return.

A second fault during step 3 therefore costs the trace and not the record. A variable
says that a capture runs. A fault during this time resets the device at once. A lockup during
step 3 has the same result, if the RAM survives it. The report then has flag 2, and the lines that
the logging did not process yet are missing.

The capture allocates nothing, writes no flash and calls neither Bluetooth nor Courier. The one
kernel function that takes a lock is `k_uptime_get()`. The kernel itself uses it just before, for
the time of its log message. Its path is the same for a crash in the application, in the Bluetooth host, in the
controller and in the Courier thread. The report is sent after the reset by new instances of
all of them.

`courier_port_fatal()` calls `k_panic()` instead of `sys_reboot()` when the diagnostics are on.
The kernel then collects the registers, and the record gets `code`.

The SDK has its own walk (`src/arm_stack_walk.c`). Zephyr before 4.4 has none for Arm, and nRF Connect
SDK 3.3 is based on such a version. The walk of later versions loses the callers of a function that ends
with a call that does not return, for example a failed assertion. The decoder of the unwind tables comes
from Zephyr. A walk ends if the stack pointer is outside the RAM or not aligned to 4 bytes.

Zephyr before 4.4 gives the handler no `exc_return` after `k_panic()`, `k_oops()` and a failed assertion.
The capture reads the value from the stack of the exception entry.

A stack overflow stops the instruction that reserves the stack frame of a function. The unwind
table describes the stack after this instruction. The capture reads the size from the instruction
and corrects the start of the walk.

A trace ends early, with flag 2, in these cases:

| Case | Content of the report |
|------|-----------------------|
| Stack overflow with less than 32 free bytes | The CPU cannot store the registers. No registers and no addresses, only reason and thread |
| Function of the Rust library | The library has no unwind tables. The trace ends at this function. After a panic it has two addresses, and key 12 says that it was a panic |
| More than 16 addresses | The 16 innermost ones |

Unwind tables for the Rust library were tried (`-Cforce-unwind-tables=yes`). They add 9072 bytes of
flash to the sample `diagnostics`, and the trace of a panic gets one more address: the
precompiled `core` library of Rust has no tables. The SDK does not use them.

The fault status registers are 0 when the handler runs at this revision. `reason` has the
specific cause, therefore `CONFIG_SIMPLIFIED_EXCEPTION_CODES` has to stay off.

### Log recorder

The recorder is a backend of the Zephyr logging in deferred mode. It writes lines into a ring
in the same region. The logging thread is its only writer. `LOG_PANIC()` in the fault handler
flushes the messages that wait, so the ring has the lines up to the crash. The recorder leaves
out the lines of the module `os`, because the record has the same content in short form. It also
leaves out `printk()`.

The recorder uses text and not the dictionary format of Zephyr. A dictionary message needs the
database of the exact build and a parser for binary data from the device in the server. The
gain is about 4.6 KB of flash (4456 against 9108 bytes, minimal application for nRF54L15 with a
UART backend). The ring is short, and the text can be read without the file of the build.

## 8. What stays over a reset

The device needs a region of RAM that no image initializes, at the end of the RAM:

```dts
/ {
	chosen {
		dovecave,diagnostics = &dovecave_diag_ram;
	};
	dovecave_diag_ram: memory@2003f000 {
		compatible = "zephyr,memory-region", "mmio-sram";
		reg = <0x2003f000 0x1000>;
		zephyr,memory-region = "DovecaveDiag";
	};
};
&cpuapp_sram {
	reg = <0x20000000 0x3f000>;
	ranges = <0x0 0x20000000 0x3f000>;
};
```

The region needs 512 bytes plus the size of the log. The build fails without the chosen node or
with a smaller region. MCUboot runs before the application and uses the same RAM. Its image
needs the same change of `cpuapp_sram`, and `CONFIG_MCUBOOT_CLEANUP_RAM` has to be off. The
file `samples/common/diagnostics_nrf54l15.dtsi` has this layout.
`samples/fw_update/sysbuild.cmake` applies it to both images.

| Reset | Region |
|-------------------|--------|
| Software reset after a crash | kept. Seen on an nRF5340 with MCUboot. For nRF54L15 by the datasheet only |
| CPU lockup | kept or lost, not known. The report says "CPU lockup" in both cases |
| Watchdog | lost. The report has no addresses and no log |
| Pin reset, brownout, power loss | treated as lost. No report |

On native_sim the region is a partition of the flash simulator, addressed as memory. The
simulator maps its file, so a write is in the file at once and survives the end of the process.
The CPU of native_sim has no registers for a trace. The two `SIM` options supply one, so the way
of a report to a server can be tested. A signal such as SIGSEGV ends the process without a
report. The capture on Cortex-M is tested in QEMU (mps2/an521/cpu0).

After the start the SDK checks the region:

1. A valid record is a crash, kind 1. Else the reset cause of `hwinfo_get_reset_cause()` decides:
   watchdog is kind 2, lockup is kind 3. Everything else is no report.
2. If there is a report, the ring stays as it is and records nothing new. Else it starts empty.
3. When Courier runs, a work queue of the diagnostics stores the report with
   `courier_data_store()`: first the log messages, then the crash message, then the state
   record. The state record is the commit. A power loss before it leaves the region or nothing.
4. The region is released and the ring records again. The SDK clears the reset cause with
   `hwinfo_clear_reset_cause()`, because the bits of the nRF chips stay set. An application that
   needs the reset cause reads it before `courier_client_start()`.

A crash before Courier runs stays in the region over further software resets, until a start
reaches step 3. If MCUboot returns to the previous image, that image sends the report. The report of a
crash names the build that crashed, because build ID and version are in the record.

A watchdog reset and a lockup leave no record. Their report gets the values of the image that runs,
except after a trial. The old image stores its build ID when it starts the trial of a new one. If the
same image runs at the next start, MCUboot restored it. A watchdog reset or lockup then came from the
new image. The report has 8 zero bytes as build ID and `unknown` as version.

| Record | Content | Size |
|--------|---------|------|
| `DATA_ID + 0` | switch, credits, next message, last message, attempts, dropped, start of the last `report-id`, identifier of the message in the queue | 20 bytes |
| `DATA_ID + 1` | crash message, ready to send | up to 244 bytes |
| `DATA_ID + 2` to `+ 9` | log messages, ready to send | up to 472 bytes each |
| `DATA_ID + 10` | build ID of the image that started a trial | 20 bytes |

## 9. Sending and repeated crashes

One message of a report is in the queue of Courier at a time, with a lifetime of 72 hours. The
other 7 places stay free for the application. The next message follows after a 2.xx answer.
Before
each attempt the state record gets the new number of attempts, after it the identifier of the message
in the queue. After the third attempt without an answer the device deletes the report.

The queue of Courier stays over a restart, and so does the identifier. After a restart the device
finds its message there, waits for the answer and puts no copy into the queue. If the message is not
there any more, the attempt counts as one without an answer. As long as a message of the diagnostics
is in the queue, no other report starts. This is also true after `dovecave_diagnostics_enable(false)`.
The diagnostics therefore use at most one place of the queue. The exception is a reset between the
sending and the storing of the identifier. It can leave a copy. The number of attempts limits these
copies to 3, and the report then keeps its place for one more hour of operation.

If all 8 places of the queue are in use, the device looks again after 60 seconds. This does not count
as an attempt and writes no flash.

The Courier library reads the identifiers from its records in the storage, because the interface of
the library does not have them. A change of these records in the library makes the test
`diagnostics_reset` fail.

A crash loop must not fill the queue, the radio time or the storage:

- A report and an answer to a request of section 5 cost one credit each. A device has at most 4 credits. It gets one back after each hour
  of operation without a crash. The value is stored.
- Without a credit the device counts the crash and deletes the record. The next report has the
  number in key 13.
- While a report waits, a new crash is only counted.
- The counter for crashes without a report is in the region and goes to the storage with the
  next state record, so a loop does not write the storage for each crash.

The work queue has a stack of its own and priority 10. It waits for the Courier thread; the
system work queue must not do that (docs/extending.md).

## 10. Build ID and ELF file

The SDK adds `--build-id=sha1` to the link and keeps the note in the image. The note has 20
bytes and is the SHA-1 over the linked content. Two different builds have different values. The
same note is in `build/<application>/zephyr/zephyr.elf`. This file has the debug information,
and it has to be kept for each release: the addresses of a report have no meaning without it.
The signed image has the same build ID, because signing happens after the link.

A maker can check a file:

```sh
arm-zephyr-eabi-readelf -n build/zephyr/zephyr.elf
arm-zephyr-eabi-addr2line -f -i -e build/zephyr/zephyr.elf 0x1056
```

The ELF file contains names and paths of the source. It belongs to the maker. The device does
not contain it.

## 11. Not included

| Left out | Reason |
|----------|--------|
| Memory dump, local variables, heap | Contain keys and personal data. Zephyr's coredump always has raw RAM |
| Registers r0 to r12 | Can contain a part of a key |
| Metrics, sessions, battery statistics | The application sends telemetry |
| Continuous log | Radio time and the queue of 8 messages |
| Trace of all threads | One thread caused the fault. More addresses need more memory |
| Trace of a hang | The watchdog of nRF54L15 clears the RAM. `CONFIG_TASK_WDT` with a callback that calls `k_panic()` gives a report with the interrupted thread |
| Reports without a crash with a trace | Possible later with the same message and a new `kind` |

## 12. Tests and results

The table is for the simulation. "On a device" has the results for hardware. `scripts/test-module.sh` runs the tests of the module,
`scripts/test-samples.sh diagnostics` the scenario, `scripts/build-boards.sh` the builds.

| | Criterion | Test | Result |
|-|-----------|------|--------|
| 1 | The encoder gives the bytes of all `valid` vectors in `tests/diagnostics/vectors` | `diagnostics` | 9 of 9 |
| 2 | The division of a log gives the parts in `log_split`, at every 37th position of a ring | `diagnostics` | 2 of 2 |
| 3 | Reason, thread and functions of the report after the reset, compared with `addr2line` | `diagnostics_trace` | 17 of 17, see below |
| 4 | A second fault during the walk leaves a report with flag 2 and without a trace | `diagnostics_trace` | yes |
| 5 | A crash in the Bluetooth receive thread and one in the Courier thread give a report. The controller is a part of the test | `diagnostics_trace` | yes |
| 6 | Crash, end of the process, new start: `courier-server` gets the crash message and all log messages once each over `courier-gateway` | scenario `diagnostics` | yes |
| 6 | A server that answers 4.04 gets one message | `diagnostics_reset` | yes. The test gives the answer in the place of a server, because `courier-server` always answers 2.05 |
| 7 | Fifty crashes directly after the start | `diagnostics_reset` | Without a gateway 1 report and 3 messages one after the other, 1 at a time in the queue. With a server 4 reports. Key 13 of the next report is 49 and 46 |
| 8 | Loss of power at every 16-byte line while a full queue and a report with 8 log messages are in the storage | `diagnostics_reset` | 468 cuts with the RAM kept: 468 complete reports. 468 cuts with the RAM lost: 6 complete, 462 absent, none in part |
| 9 | `dovecave_diagnostics_enable(false)` deletes the report. Later crashes give none, also after a restart | `diagnostics_reset`, scenario | yes |
| 10 | The log has no data of `LOG_HEXDUMP_*`, no level above the option and no byte outside ASCII | `diagnostics` | yes |
| 11 | With all options off, `samples/hello` for nRF54L15 does not change | comparison of `zephyr.bin` | the file is the same byte for byte |
| 12 | `samples/diagnostics` and `samples/fw_update` with crash reports build for nRF54L15, and the map files of the application and of MCUboot leave the region free | `build-boards.sh` | yes, with 4 KB |

| 13 | 40 crashes, one per hour, without a gateway | `diagnostics_reset` | 1 report. At least 7 of the 8 places of the queue are free each time |
| 14 | 60 restarts with a report in the queue. A server that is away for the complete lifetime of the message | `diagnostics_reset` | 3 messages without a copy, attempts at the hours 0, 73 and 146 |
| 15 | A full queue costs no attempt, also over four restarts | `diagnostics_reset` | yes, 32 bytes written in 2000 s |
| 16 | 30 requests of the log in 11 minutes | `diagnostics_reset` | 3 answered, 27 times 4.29. A crash after them gives a report |
| 17 | LR with data at the crash | `diagnostics_trace` | flag 4 and 0 in key 10 |
| 18 | Watchdog and lockup after a trial that failed | `diagnostics_reset` | build ID of zeros and `unknown`. The next report names the image again |
| 19 | `dovecave_diagnostics_enable(false)` overwrites the lines in the RAM | `diagnostics_reset` | yes |

The trial in number 18 is a call of the test program. MCUboot was not a part of it.

400 regions with random content or single wrong bytes give a complete report or none
(`diagnostics_reset`).

The crashes of `diagnostics_trace`: undefined instruction, failed assertion, `k_oops()` in the
middle and at the end of a function, stack overflow with frames of 400 and 600 bytes and with small
frames, crash below a function with a frame of 2000 bytes, call of a NULL function pointer, write
to a protected address, undefined instruction and `k_oops()` in an interrupt with an odd stack
alignment, panic of the Rust library, crash in the Courier thread and in the Bluetooth receive
thread, data in LR, second fault during the walk. Section 7 lists the ones without a complete trace.

### Size

Linker report of `samples/diagnostics` for `nrf54l15dk/nrf54l15/cpuapp`, Zephyr SDK 1.0.1, default
optimization for size:

| Build | Flash | RAM |
|-------|-------|-----|
| Without the module | 400592 bytes | 87088 bytes |
| Crash reports | 426992 bytes (+26400) | 90464 bytes (+3376) |
| Crash reports and log | 428224 bytes (+27632) | 90640 bytes (+3552) |

The build without the log was made in a directory with another path, which changes the size by some
bytes. The build without the module has `CONFIG_DOVECAVE_DIAGNOSTICS=n` and is otherwise the same. The RAM
column does not contain the 4096 bytes of the region. The numbers contain the commands `report` of
the sample.

In the build with the log 13788 bytes of the flash are the unwind tables for all C functions
(`.ARM.exidx`, `.ARM.extab`). They grow with the application. The four source files of the
diagnostics have 7665 bytes. The rest is the walk through the stack, the driver for the reset cause, the
output of the trace in the log and the larger exception entry. `CONFIG_EXCEPTION_STACK_TRACE=n`
removes the output of the trace in the log. The report does not need it.

The thread of the diagnostics has a stack of 1536 bytes. The high-water mark in QEMU is 568
bytes. The test stores a report there and calls the send function without a server.

### On a device

Thingy:53 (nRF5340, application core), nRF Connect SDK 3.3.0, MCUboot, 2026-12-24. The region is a
partition of the partition manager, so that MCUboot and the application leave it free. The report went
over a gateway to a server that answered 4.04.

| Crash | Reason | Trace |
|-------|--------|-------|
| Failed assertion | 4 | complete, 8 addresses |
| Stack overflow by recursion | 2 | 16 addresses, the limit |
| Call through a NULL pointer | 35 | complete, 7 addresses, the first one is 0 |
| Write to an address without memory | 25 | complete, 7 addresses |
| Endless loop with the interrupts off | watchdog | none, as in section 8 |
| Crash while a report waits | | counted, no report |

The last log lines were in each report with a record. Names and lines of a Dovecave server for the
first, second and fourth crash were correct.

A write to address 0 gives no fault on this device: the MPU does not cover this area of the flash, and
the flash ignores the write. The program continues. `CONFIG_NULL_POINTER_EXCEPTION_DETECTION_DWT=y` did not
change this: the registers of the watchpoint were empty after the start. The cause is not known.

### Needs a device

- nRF54L15: everything in this section.
- The reset causes of the table in section 8, and the reset by the watchdog itself. The scenario
  gives the reset cause with an option of the simulation. QEMU ends at a CPU lockup.
- `crash null`, `crash overflow` and `crash watchdog` of the sample. They are built. The same kinds
  of a fault ran in QEMU with the test program, without the watchdog.
- The time and the stack use of the capture on hardware.
