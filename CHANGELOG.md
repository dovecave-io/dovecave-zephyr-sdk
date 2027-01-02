# Changelog

The version is in the file `VERSION`. Below 1.0 each version can change the
interfaces.

## 0.3.0

Alpha software. Tested with Zephyr df244464c2b6 on `native_sim`. On 2 January 2027 the
sample `dovecave` ran on one Thingy:53 over real Bluetooth: registration, description,
GET and PUT `/led`, and the message `/temperature` worked. Not tested on hardware: the
update to this version over the air, `identify`, the nRF54L15 DK, and the energy that the
shorter advertising interval needs.

This version needs the Courier library and the core of version 0.3.0. `west.yml` names
them. An application of 0.2.0 builds without a change. Functions and messages need a
Dovecave server of version 0.3.0.

Added:

- `dovecave/api.h` with `CONFIG_DOVECAVE_API`: functions and messages of the product. The
  macros describe the address, the texts and the fields with their units and ranges. The
  functions get checked values and no CBOR. The description is in `zephyr.elf` only.
  [Functions and messages](docs/api.md) describes it.
- `dovecave_send()` sends a described message and repeats it until the server confirms it.
- `scripts/description.py` prints the description of a firmware file. The build runs it
  and fails if a name or an address breaks a rule.
- Sample `dovecave`: GET and PUT `/led`, the message `/temperature`, and a configuration
  for the nRF54L15 DK. Its version is now 0.8.0. On the Thingy:53 it advertises every
  417.5 ms, before every 1285 ms. `identify` blinks white and then shows the light again.
  `CONFIG_DOVECAVE_IDENTIFY_GREEN` has no effect on the sample any more.

## 0.2.0

Alpha software. Tested with Zephyr df244464c2b6 on `native_sim`. The images for the
nRF54L15 DK build, but had no test on hardware. The image for the Thingy:53 needs the nRF
Connect SDK, and the workflow does not build it.

This version needs the Courier library and the core of version 0.2.0. `west.yml` names
both. An application of 0.1.0 builds without a change.

Changed:

- After the server lost its contexts, for example after a restore from a backup, a device
  returns earlier. In 0.1.0 it waited 24 hours without the server before it made a new
  context. Now the time is two reporting intervals, at least 4 hours and at most
  24 hours. The lower limit is `CONFIG_COURIER_RECOVERY_AFTER_401_HOURS`.
- Set `CONFIG_COURIER_RECOVERY_AFTER_401_HOURS=24` for a device that a person carries: during
  the new handshake it shows a constant identifier.
- `scripts/provision.py` gives the device both keys of the server, if the server has
  a reserve key. Both keys have equal rights at the device. The file contains public
  credentials only.
- The Courier library sets a command buffer of 1024 bytes for the shell, before 512. The
  shell has two of them, so an image with the shell needs 1024 bytes more RAM.

## 0.1.0

First release. Alpha software. Tested with Zephyr df244464c2b6 on `native_sim`. The
images for the nRF54L15 DK build, but had no test on hardware. The image for the
Thingy:53 needs the nRF Connect SDK, and the workflow does not build it.

First version. The code comes from the repository `courier-zephyr-sdk`, which is
now divided: messages are in the Courier library (`courier-zephyr`), and the
device management is here.

Added:

- `dovecave/dovecave.h`: the client for Dovecave. Before, it was the source of the
  sample `dovecave`.
- `dovecave/update.h`: firmware update with MCUboot. The self-test was a member of
  `struct courier_client_config`.
- `dovecave/diagnostics.h`: crash reports, was `courier/diagnostics.h`
- `scripts/check-refs.sh` shows an outdated reference to the library or to the core
- Tests `client` and the scenario `dovecave`

Corrected:

- The log recorder keeps the rest of a line after a byte above 0x7f. The defect was
  only in the simulation on x86-64.
- `scripts/demo.sh` works on Linux with x86-64.

Changed for an application of `courier-zephyr-sdk`:

| Before | Now |
|--------|-----|
| `courier_diagnostics_*`, `CONFIG_COURIER_DIAGNOSTICS*` | `dovecave_diagnostics_*`, `CONFIG_DOVECAVE_DIAGNOSTICS*` |
| Chosen node `courier,diagnostics` | `dovecave,diagnostics` |
| `CONFIG_COURIER_FW_UPDATE` | `CONFIG_DOVECAVE_FW_UPDATE` |
| `CONFIG_COURIER_FW_AUTHOR_KEY`, `_VENDOR_ID`, `_CLASS_ID`, `_SEQUENCE` and others | `CONFIG_DOVECAVE_FW_*` |
| `.self_test` of `struct courier_client_config` | `.self_test` of `struct dovecave_config`, or `dovecave_update_self_test_set()` |
| `courier fw` in the shell | `dovecave update` |

Not changed: the messages, the identifiers of the records in the storage and the
partitions. A device with the earlier firmware can therefore take an update. This
update was not tested on hardware.
