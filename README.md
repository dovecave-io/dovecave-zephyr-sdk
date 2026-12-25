# Dovecave SDK for Zephyr

Dovecave is a server for devices that have Bluetooth and no internet connection.
This SDK connects a device with the operating system Zephyr to it. The
application measures, and the SDK does the rest: it introduces the device, sends
the values, applies the configuration, executes commands, installs signed
firmware updates and reports crashes.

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

The messages travel with Courier: any nearby gateway carries them, and no gateway
can read them. The [Courier library for Zephyr](../courier-zephyr/README.md) does
this part. It is a repository of its own and knows nothing about Dovecave.

| Part | Option | Needs Dovecave |
|------|--------|----------------|
| Client: measurements, configuration, commands | `CONFIG_DOVECAVE` | yes |
| [Firmware update](docs/firmware-update.md) with MCUboot and a trial boot | `CONFIG_DOVECAVE_FW_UPDATE` | no, any Courier server |
| [Diagnostics](docs/diagnostics.md): crash reports, stack trace, log lines | `CONFIG_DOVECAVE_DIAGNOSTICS` | no, any Courier server |

## State

**Experimental.** The protocol and this implementation have no cryptographic
review. Do not use them in a product.

On 2026-12-25 the code of this SDK worked over real Bluetooth on one board, a
Thingy:53 (nRF5340) with the nRF Connect SDK 3.3.0, through a Raspberry Pi 3B, to
a public server. After that the code was divided into the Courier library and
this SDK. The divided code ran in simulation only. Nothing ran on an nRF54L15.
All limits are in [Security and limits](docs/security.md).

## Requirements

- Docker, Git,
  [west](https://docs.zephyrproject.org/latest/develop/west/install.html)
- The repositories `courier` (protocol core in Rust) and `courier-zephyr`
  (Courier library) beside this one

If they are in another place, set `COURIER_CORE_DIR` and `COURIER_ZEPHYR_DIR` to
their paths.

## Quick start without hardware

Create a directory for the workspace, for example `courier-ws`, and put your
copies of the three repositories into it:

```
courier-ws/
  courier/                protocol core in Rust, server, gateway
  courier-zephyr/         Courier library for Zephyr
  dovecave-zephyr-sdk/    this repository
```

Load Zephyr, once:

```
cd courier-ws
west init -l dovecave-zephyr-sdk
west update --narrow -o=--depth=1
```

Run the sample `diagnostics`:

```
dovecave-zephyr-sdk/scripts/demo.sh diagnostics
```

The workspace must be in a directory that Docker shares with containers, on
macOS usually the home directory. The script starts a container and builds the
sample for `native_sim`, the simulation of Zephyr. Then it starts a Courier
server and a gateway and connects them with virtual Bluetooth controllers. At
last it gives the device its keys and its server. The first run loads the
toolchains and takes some minutes.

Type `!crash assert`. The device crashes, starts again and sends its report.
Ctrl-C ends the demo, but not the container. Its name is `dovecave-sdk`, and it
runs for at most 24 hours. The guides use it with `docker exec`.
`scripts/container.sh` starts it again. `scripts/container.sh --remove` removes
it, and the loaded toolchains stay in a Docker volume.

If you have a west workspace with the same Zephyr revision, skip `west` and pass
its path: `dovecave-zephyr-sdk/scripts/demo.sh diagnostics <workspace>`.

## Samples

| Sample | Shows |
|--------|-------|
| [dovecave](samples/dovecave) | Complete device for Dovecave. Start here for a product. |
| [diagnostics](samples/diagnostics) | Report with addresses and log lines after a crash |
| [fw_update](samples/fw_update) | Signed firmware update with trial boot and return to the old image |

| Board | State |
|-------|-------|
| `native_sim/native/64` | All samples, built and tested end to end |
| `nrf54l15dk/nrf54l15/cpuapp` | `diagnostics` and `fw_update`, built. Not run on hardware |
| Thingy:53 (`thingy53/nrf5340/cpuapp`) | `dovecave`, built with nRF Connect SDK 3.3.0. The code before the division ran on this board. |

## Documentation

1. [Getting started](docs/getting-started.md): the SDK in your own application
2. [Firmware update](docs/firmware-update.md): what the maker of a product
   decides
3. [Security and limits](docs/security.md)

References:

- [Messages](docs/messages.md): each message between a device and Dovecave, for
  another language or an application without this SDK
- [Diagnostics](docs/diagnostics.md): crash reports. The quick start and section
  1 are for the developer of a device, sections 2 to 5 for the developer of a
  server.
- [Porting](docs/porting.md): requirements for boards
- [Testing](docs/testing.md): the tests of this repository

## Repository

```
include/dovecave/   dovecave.h (start here), value.h, update.h, diagnostics.h
src/                client, messages, storage, update, diagnostics, shell
samples/            three samples
tests/              tests of the module
scripts/            demo, provisioning, keys, builds, tests, ci.sh
west.yml            pinned revisions of Zephyr, Courier and the library
```

License: [Apache-2.0](LICENSE).
