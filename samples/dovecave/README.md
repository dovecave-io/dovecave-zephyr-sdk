# Dovecave

Dovecave is a server for Courier devices. This sample is a complete device for
it: it introduces itself, sends measurements, applies a configuration, obeys
commands and installs signed updates. A program can switch its light with REST.
The [SDK](../../README.md) does this work.

You can use it in two ways. Run it unchanged to see your first value. Then
replace the functions in `src/main.c` and `src/led.c`.

If you write the messages yourself, for another language or an existing
application, read [Messages](../../docs/messages.md). It describes each byte that Dovecave
expects.

## State

The Thingy:53 ran the code of this application on 2026-12-25 over real Bluetooth, through a
Raspberry Pi 3B, against a public server. Values, commands, updates, the return
to the old firmware and crash reports worked. That image had other keys and the
test options, and its code was not yet divided into the SDK and the sample. The
present image was built, but nobody ran it. A loss of power during an update was not
tested. The sample also has a configuration for `native_sim`, and one for the
nRF54L15 DK without MCUboot and thus without updates. Version 0.8.0 with the
functions of the API had no test on hardware.

## Before you start

You need the nRF Connect SDK 3.3.0, Rust with the target of the nRF5340, and
`libclang`:

```
rustup target add thumbv8m.main-none-eabihf
```

The Thingy:53 also needs an external J-Link programmer.

Create your product in Dovecave and download its provisioning file. The file has
three values for the firmware: `suit_vendor_id`, `suit_class_id` and
`author_keys`. Enter them in `product.conf`:

```
cp product.conf.example product.conf
```

Without the author key the device works, but it refuses every update.

The bootloader needs a key of its own. Create it once, outside of the
repository, and keep a copy:

```
openssl genrsa -out boot.pem 2048
```

A device accepts only images that were signed with this key. An update cannot
change it.

## Build

Run this in your workspace of the nRF Connect SDK. `SDK` is the absolute path of
`dovecave-zephyr-sdk`:

```
export COURIER_CORE_DIR=<path of the repository courier>
export COURIER_ZEPHYR_DIR=<path of the repository courier-zephyr>
west build --sysbuild -b thingy53/nrf5340/cpuapp $SDK/samples/dovecave -- \
  -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<absolute path>/boot.pem\" \
  -Ddovecave_EXTRA_CONF_FILE=$SDK/samples/dovecave/product.conf
```

The nRF5340 has two processors, so the build makes two files: `merged.hex` with
the application and the bootloader, and `merged_CPUNET.hex` with the Bluetooth
controller. Both are necessary. Write them to a new device with `west flash`.

A device in use keeps its key and its server in the flash memory. Do not erase
the complete chip of such a device, or you must register it again.

Keep the file `build/dovecave/zephyr/zephyr.elf` of each release. Dovecave needs
it to show function names in a crash report.

## Give the device its values

Connect the Thingy:53 with USB and run the tool. It needs Python 3 and the
package `pyserial`:

```
$SDK/scripts/provision.py <provisioning file> <serial port> --subject SN-0001
```

The device creates its private key and keeps it. The tool gives it the two
identifiers and the server, and prints its public credential. Copy this text
into the field "Device credential" when you register the device in Dovecave.

After some minutes near a gateway the device is active in Dovecave and shows its
first values. If not, two commands on the serial port tell you how far it came:

```
courier status       identity, server, key exchange
dovecave status      identifiers, answer of Dovecave, waiting measurements
```

An answer `4.03` means that the identifiers belong to another product, or that
the device is not active. Correct the cause, then enter `dovecave hello`.

## Use it for your product

| File | Content | For your product |
|------|---------|------------------|
| `src/main.c` | Sensors, message `/temperature`, function for the self-test, start of the SDK | Replace the measurements |
| `src/led.c` | Functions `GET /led` and `PUT /led` | Replace them with your functions |
| `product.conf` | Identifiers and author key of the product | Your values |
| `prj.conf`, `VERSION` | Options, sequence number and version | Increase both numbers with each release |
| `src/crash.c`, `test-crash.conf` | Commands that crash the device, for a test | Remove |

[Getting started](../../docs/getting-started.md) describes the functions that an
application can give to the SDK. Remove the shell for devices in the field.

The Thingy:53 sends `temperature` (°C), `humidity` (%), `pressure` (hPa) and
`battery_mv`. A board without these sensors sends `uptime_s` and `test_value`, a
generated number.

The only setting is `interval_s`, the time between two measurements, from 15 to
86400 seconds. In Dovecave you write `{"interval_s": 60}`. More settings go into
the function `configure` of `struct dovecave_config`.

## Functions and messages

`src/led.c` describes two functions, and `src/main.c` one message.
[Functions and messages](../../docs/api.md) describes the macros.

| Address | Content as JSON |
|---------|-----------------|
| `GET /led` | `{"on": true, "colour": "green"}` |
| `PUT /led` | `{"on": true, "colour": "green"}`. Without `colour` the light keeps its colour. |
| Message `/temperature` | `{"temperature": 21.3}`, at most every 5 minutes |

The colours are `red`, `green`, `blue` and `white`. After a restart the light is off.

The Thingy:53 advertises every 417.5 ms, so that a call arrives earlier. This needs more
energy than the default. Remove `CONFIG_COURIER_ADV_INTERVAL_IDLE_US` from
`boards/thingy53_nrf5340_cpuapp.conf` for a device with a small battery.

## Update

Increase `CONFIG_DOVECAVE_FW_SEQUENCE` and the version in the file `VERSION` for
each release. Dovecave sends the new image, and the device stores it in the
external flash memory. The bootloader exchanges both images and starts the new
one for a trial.

The new image stays only if Dovecave answers its first message. Without an
answer in 30 minutes the device starts the old image again. The time is
`CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S`.

An update replaces only the application. The Bluetooth controller keeps its
firmware.

## Crash reports

On the Thingy:53 the crash reports are on, with the last log lines. Dovecave
stores them only if you switch them on for the product.

`test-crash.conf` adds commands that crash the device, for example
`crash assert`. Add the file to `dovecave_EXTRA_CONF_FILE` after a semicolon to
try the reports. It is not for a product.

## Storage

Courier has a part of the flash memory for itself, and the SDK has another. On the Thingy:53, `pm_static_thingy53_nrf5340_cpuapp.yml` takes 24 KB
of the settings partition for it. Do not change this layout after the first
release, because an update does not move the data.

## Test

`scripts/test-samples.sh dovecave` runs the sample in the simulation against
`courier-server`. [Testing](../../docs/testing.md) describes it.

`scripts/demo.sh dovecave` runs it for a try. The device has no identifiers then
and sends nothing. Give it some, for example with this line in the demo:

```
!dovecave set a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1 b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2
```

## Limits

- Measurements that wait for an answer are in RAM. A restart loses them, except
  for the messages that Courier has stored already.
- If Dovecave answers that the device sends too much, the device waits 5
  minutes. It does not read the time in the answer.
- The sample has a shell and an open debug port. Do not use it in the field like
  this.
