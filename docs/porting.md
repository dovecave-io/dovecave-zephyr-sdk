# Porting to a board

The requirements of the Courier library apply first:
[Porting](https://github.com/courier-protocol/courier-zephyr/blob/main/docs/porting.md). The SDK adds:

| Part | Requirement |
|------|-------------|
| Client | A partition with the label `dovecave_partition`, NVS, at least two sectors. The samples use 24 KB. |
| Firmware update | MCUboot in a mode with trial boot, `slot0_partition` and `slot1_partition` |
| Diagnostics | Cortex-M33 or another Cortex-M with the main extension, 4 KB of RAM that a restart does not change |

**Partition of the client.** It contains the identifiers, the start counter and
the configuration. No other code may write to it. If the start counter is lost,
Dovecave takes new measurements for old ones. Without `dovecave_partition` the
SDK uses a partition with the label `nvs_storage`, for the partition manager of
the nRF Connect SDK. `samples/dovecave` has an example for the Thingy:53.

**Second slot.** Its memory needs no erase before a write, for example RRAM, or it
has sectors of 4 KB or a whole fraction of it. With another memory the device
refuses every update.

**RAM for diagnostics.** [Diagnostics](diagnostics.md) describes the region. MCUboot
must not use it either.

**Watchdog.** With `CONFIG_DOVECAVE_FW_UPDATE` on a Nordic chip, the SDK starts the
watchdog of the alias `watchdog0` for the time of a trial boot. The application
cannot use the same watchdog. Set `CONFIG_DOVECAVE_FW_TRIAL_WATCHDOG=n` if it
needs it. The function was not tested on hardware.

The SDK has no watchdog for the normal operation. The driver for Nordic chips
gives all channels of a watchdog the same time, so the trial and the normal
operation cannot share one with different times. Such a watchdog can also
continue over a software reset into MCUboot, which must then feed it.
