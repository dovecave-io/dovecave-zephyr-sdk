# Getting started

This guide adds the SDK to an application of your own. If you want to see a
device work first, build the sample [dovecave](../samples/dovecave).

## Add the SDK

In the west manifest of your application:

```yaml
manifest:
  projects:
    - name: dovecave-zephyr-sdk
      url: https://github.com/dovecave-io/dovecave-zephyr-sdk
      revision: v0.2.0
      import: true
```

The page of each [release](https://github.com/dovecave-io/dovecave-zephyr-sdk/releases)
gives the same entry with the commit hash.

The import loads the Courier library, the protocol core and the Zephyr revision
of the tests. With a Zephyr of your own, for example from the nRF Connect SDK,
import only the two Courier projects:

```yaml
      import:
        name-allowlist: [courier, courier-zephyr]
```

Without west, pass both modules to the build:
`-DZEPHYR_EXTRA_MODULES="<path>/courier-zephyr;<path>/dovecave-zephyr-sdk"`.

The build of the protocol core needs Rust and `libclang`. The
[guide of the library](https://github.com/courier-protocol/courier-zephyr/blob/main/docs/getting-started.md) describes
the toolchain and the errors of a first build.

## Configure

`prj.conf`:

```
CONFIG_COURIER=y
CONFIG_DOVECAVE=y
CONFIG_SHELL=y
```

The application needs a file `VERSION`. The SDK sends its version to Dovecave.

The devicetree needs two partitions, one for Courier and one for the SDK:

```dts
&flash0 {
	partitions {
		courier_partition: partition@... { ... };
		dovecave_partition: partition@... { ... };
	};
};
```

[Porting](porting.md) has the sizes. Do not change the partitions after the first
delivery: an update does not move the data.

| Option | Default | Meaning |
|--------|---------|---------|
| `CONFIG_DOVECAVE_VALUES_MAX` | 4 | Values in one measurement, 1 to 16 |
| `CONFIG_DOVECAVE_RECORDS_MAX` | 64 | Measurements that can wait in the RAM |
| `CONFIG_DOVECAVE_THREAD_STACK_SIZE` | 4096 | Stack for `measure` and `self_test` |
| `CONFIG_DOVECAVE_IDENTIFY_LED` | y with `led0` | The command *identify* blinks the LEDs |
| `CONFIG_DOVECAVE_SHELL` | y with the shell | Commands `dovecave ...` |
| `CONFIG_DOVECAVE_API` | n | [Functions and messages](api.md) of your product |
| `CONFIG_DOVECAVE_FW_SEQUENCE` | 1 | Number of the release |
| `CONFIG_DOVECAVE_FW_UPDATE` | n | [Firmware update](firmware-update.md) |
| `CONFIG_DOVECAVE_DIAGNOSTICS` | n | [Crash reports](diagnostics.md) |

## Write the application

`dovecave_start()` takes a structure with functions of the application. Each one
may be missing.

| Function | Task | Thread |
|----------|------|--------|
| `measure` | Returns the values of one measurement | SDK |
| `identify` | Makes the device visible, in place of the LEDs | Courier |
| `configure` | Applies a configuration of your own, as CBOR | Courier |
| `self_test` | Tests a new image, see [Firmware update](firmware-update.md) | SDK |

The functions in the Courier thread must return at once. A function in the thread
of the SDK may block for some seconds.

The SDK calls `measure` once per interval. The interval is 60 seconds until the
configuration changes it. `dovecave_record()` adds a measurement at any time, for
example after a door opened. A channel name has 1 to 12 characters: `a` to `z`,
then also digits and `_`.

Describe the functions and the messages of your product with `dovecave/api.h`. Then a
program can call the device, and Dovecave shows a page of what it can do.
[Functions and messages](api.md) describes it.

Do not call `courier_client_start()`. The SDK does it.

## Provision a device

Dovecave gives you a provisioning file for a product. This command gives a device
its keys, its server and its identifiers over the serial port:

```
scripts/provision.py <provisioning file> <serial port> --subject SN-0001
```

It prints the public credential of the device. Copy it into the field "Device
credential" when you register the device in Dovecave.

## If no value arrives

| Command on the serial port | Shows |
|----------------------------|-------|
| `courier status` | Identity, server, key exchange |
| `dovecave status` | Identifiers, last answer of Dovecave, waiting measurements |
| `dovecave hello` | Introduces the device again |
| `dovecave update` | State of the firmware update |

An answer `4.03` means that the identifiers belong to another product, or that the
device is not active in Dovecave.

## What the SDK does not have

- a periodic sign of life. Dovecave sees the device with each measurement. A
  message for a device that does not measure needs an addition to the
  [messages](messages.md) and to the server first.
- a watchdog for the normal operation. The watchdog of this SDK runs only during
  the trial of a new image. The reasons are in [Porting](porting.md).
