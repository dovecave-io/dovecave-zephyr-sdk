<p align="center">
  <img src=".github/assets/banner.png" alt="Dovecave SDK for Zephyr" width="100%">
</p>

<p align="center">
  <a href="docs/getting-started.md">Getting started</a>
  · <a href="docs/api.md">Device API</a>
  · <a href="docs/firmware-update.md">Firmware update</a>
  · <a href="docs/diagnostics.md">Diagnostics</a>
  · <a href="samples">Samples</a>
  · <a href="https://github.com/courier-protocol/courier-zephyr">Courier library</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/license-Apache--2.0-4F35C8" alt="License: Apache-2.0">
  <img src="https://img.shields.io/badge/status-alpha-b83219" alt="Status: alpha">
  <img src="https://img.shields.io/badge/Zephyr-module-26221D" alt="Zephyr module">
</p>

The Dovecave SDK connects a Zephyr device to Dovecave through Bluetooth. Your
application supplies the measured values. The SDK sends the values, applies the
configuration, executes commands, installs signed firmware updates and reports
crashes.

```c
#include <dovecave/dovecave.h>

static size_t measure(struct dovecave_value *values, size_t max, void *user_data)
{
	values[0] = (struct dovecave_value){
		.channel = "temperature", .type = DOVECAVE_FLOAT, .f = read_sensor()};
	return 1;
}

int main(void)
{
	static const struct dovecave_config config = {.measure = measure};

	return dovecave_start(&config);
}
```

> [!WARNING]
> This SDK is alpha software. No independent expert examined its cryptography.
> Do not use it in a product.

## Features

| Function | Option | Necessary server |
|----------|--------|------------------|
| Measurements, configuration and commands | `CONFIG_DOVECAVE` | Dovecave |
| [Functions and messages](docs/api.md) of your product, described in the code | `CONFIG_DOVECAVE_API` | Dovecave |
| [Firmware update](docs/firmware-update.md) with MCUboot and a trial start | `CONFIG_DOVECAVE_FW_UPDATE` | Any Courier server |
| [Diagnostics](docs/diagnostics.md) with crash reports, stack trace and log lines | `CONFIG_DOVECAVE_DIAGNOSTICS` | Any Courier server |

The [Courier library](https://github.com/courier-protocol/courier-zephyr) transports the messages. Any Courier
gateway near the device can carry them. The gateway cannot read them.

## Quick start

You do not need hardware for this procedure. You need Docker, Git and
[west](https://docs.zephyrproject.org/latest/develop/west/install.html).

1. Make a workspace and get the code.

   ```
   mkdir courier-ws && cd courier-ws
   git clone https://github.com/dovecave-io/dovecave-zephyr-sdk
   west init -l dovecave-zephyr-sdk
   west update --narrow -o=--depth=1
   ```

2. Start the sample `diagnostics`.

   ```
   dovecave-zephyr-sdk/scripts/demo.sh diagnostics
   ```

3. Type `!crash assert`. The device stops, starts again and sends its crash
   report.

Press Ctrl-C to stop the demo. The container `dovecave-sdk` continues to run for
a maximum of 24 hours. To remove it, use
`dovecave-zephyr-sdk/scripts/container.sh --remove`.

> [!NOTE]
> Docker must have access to the workspace directory. On macOS, use a directory
> in your home directory.

## Samples

| Sample | Function |
|--------|----------|
| [dovecave](samples/dovecave) | Complete device for Dovecave. Use this sample to start a product |
| [diagnostics](samples/diagnostics) | Sends a report with addresses and log lines after a crash |
| [fw_update](samples/fw_update) | Installs a signed update and returns to the old image after a failure |

## Supported boards

| Board | State |
|-------|-------|
| `native_sim/native/64` | Tests of all samples pass from end to end |
| `thingy53/nrf5340/cpuapp` | `dovecave` operates on hardware with nRF Connect SDK 3.3.0. On 2026-12-26 the device installed two signed updates through Bluetooth |
| `nrf54l15dk/nrf54l15/cpuapp` | The builds of all samples pass. No test on hardware |

## Documentation

| Document | Content |
|----------|---------|
| [Getting started](docs/getting-started.md) | Add the SDK to your application |
| [Functions and messages](docs/api.md) | Describe what a program can do with the device |
| [Firmware update](docs/firmware-update.md) | Decisions for the manufacturer of a product |
| [Diagnostics](docs/diagnostics.md) | Crash reports for device and server developers |
| [Messages](docs/messages.md) | All messages between a device and Dovecave |
| [Porting](docs/porting.md) | Requirements for boards |
| [Testing](docs/testing.md) | Tests of this repository |
| [Security and limits](docs/security.md) | Known limits and open points |
| [Changelog](CHANGELOG.md), [Release](RELEASING.md) | Changes of each version, procedure of a release |

## Contribute

Read the [contribution guide](https://github.com/dovecave-io/.github/blob/main/CONTRIBUTING.md) before you
open a pull request. To report a vulnerability, follow the
[security policy](https://github.com/dovecave-io/.github/blob/main/SECURITY.md). Do not open a public issue
for a vulnerability.

## License

This repository has the license [Apache-2.0](LICENSE).
