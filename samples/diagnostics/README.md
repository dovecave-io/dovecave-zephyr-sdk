# Diagnostics

Crashes on command. After the restart the device sends a report: the reason, the
thread, the return addresses and the last log lines. The source has no code for
the reports. `prj.conf`, `VERSION` and the board overlay switch them on.
[docs/diagnostics.md](../../docs/diagnostics.md) describes the content and the limits.

| Command on the console | Effect | `native_sim` |
|------------------------|--------|--------------|
| `crash null` | Write through a NULL pointer | no |
| `crash overflow` | Recursion without an end | no |
| `crash assert` | Failed assertion | yes |
| `crash oops` | `k_oops()` | yes |
| `crash watchdog` | Endless loop without interrupts, reset after one second | no watchdog |
| `report status` | State of the diagnostics | yes |
| `report log` | Sends the last log lines now | yes |
| `report off`, `report on` | Switch for the user, stored | yes |

The server asks for the log with `POST diag/log`.

## Build and run

Without hardware, in the workspace of the [quick start](../../README.md):

```
dovecave-zephyr-sdk/scripts/demo.sh diagnostics
```

A line with a leading `!` goes to the console of the device, any other line to the
server:

```
!crash assert
/post diag/log
```

The console shows the content of a report after the restart, also without a server:

```
diagnostics: report of a crash, reason 4, thread shell_uart
diagnostics: addresses 0x1056 0x106a 0x1090 0x10a2
diagnostics: build ID f29ed50fc0bb7c653347a8024eff03813dd50b19, version 1.0.0+0
```

The simulated CPU has no registers. Every report of the simulation has these four example addresses.
They belong to a small example program.

nRF54L15 DK (built, not run on hardware):

```
west build -b nrf54l15dk/nrf54l15/cpuapp dovecave-zephyr-sdk/samples/diagnostics
```

Then provision the device: [provisioning](https://github.com/courier-protocol/courier-zephyr/blob/main/docs/provisioning.md). In
short, with the values of your server:

```
courier-zephyr/scripts/provision.py --port <serial port> --subject diagnostics-1 \
    --server <name> --server-credential <credential>
```

Provisioning is the same on both boards. A report waits in the device until it has a server.

## Find the place in the source

The compiler put `check_range` into `read_sensor`, so one address gives two functions. The example of
the simulation, in the directory `dovecave-zephyr-sdk`:

```
$ arm-zephyr-eabi-addr2line -f -i -e tests/diagnostics/vectors/firmware-1.elf 0x1056
check_range
/home/developer/app/src/main.c:17
read_sensor
/home/developer/app/src/main.c:26
```

For your own firmware use `build/zephyr/zephyr.elf` of the same build and an address of its report.

Take the first address of a report as it is and subtract 1 from every other one.
`arm-zephyr-eabi-readelf -n build/zephyr/zephyr.elf` shows the build ID. It must be the one in
the report.
