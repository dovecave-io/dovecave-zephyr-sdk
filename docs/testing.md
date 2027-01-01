# Testing

```
scripts/ci.sh [west workspace]
```

The script starts a container, runs all steps and removes the container. The
workflow `ci` runs the same steps on GitHub, each one in its own job:

| Step | Content |
|------|---------|
| `refs` | The references in `west.yml`: a release needs released versions. On `main` and in a pull request a commit from the `main` of the other repository is permitted too. Also `scripts/provision.py` with a simulated shell |
| `twister` | Tests with a `testcase.yaml` on `native_sim`, builds of all samples for `native_sim`, and `diagnostics` and `dovecave` for the nRF54L15 DK |
| `module` | The tests that Twister does not contain |
| `samples` | The samples against the gateway and the server, with MCUboot |
| `boards` | nRF54L15 images with MCUboot |

`scripts/ci.sh --steps "refs twister"` runs only these steps. Single
steps, in a running container of `container.sh`:

```
docker exec dovecave-sdk /courier-ws/dovecave-zephyr-sdk/scripts/test-module.sh [test...]
docker exec dovecave-sdk /courier-ws/dovecave-zephyr-sdk/scripts/test-samples.sh [scenario...]
docker exec dovecave-sdk /courier-ws/dovecave-zephyr-sdk/scripts/build-boards.sh
docker exec dovecave-sdk /courier-ws/dovecave-zephyr-sdk/scripts/test-twister.sh
```

`JOBS` sets the number of parallel tests, default 2. The logs are in
`/cache/dovecave-build`.

| Step | Test | Content |
|------|------|---------|
| Module | `contract` | Encoder and decoder of the messages against the test vectors of Dovecave |
| Module | `client` | `dovecave.h` with answers of the test: records of a device in the field, order of the messages, full memory, commands, configuration, device that is not active |
| Module | `api` | `dovecave/api.h`: contents against the test vectors, functions, results, repetition of messages, the queue of Courier, the description in the ELF file, the text of each error of the build |
| Module | `diagnostics` | Crash and log messages against the test vectors, division of a log, log recorder |
| Module | `diagnostics_reset` | Reports over many resets: answers of a server, repeated crashes, loss of power at every 16-byte line, damaged RAM |
| Module | `diagnostics_trace` | Seventeen ways to crash on a Cortex-M33 in QEMU, addresses compared with the ELF file |
| Samples | `dovecave` | Identifiers, message hello, measurements, restart, refused messages, a call of GET and PUT `/led`, the message `/temperature`. The server is `courier-server`, not Dovecave. |
| Samples | `update`, `trial`, `refusal`, `attack` | `fw_update` with MCUboot: complete update, failed trial, foreign signature, changed image |
| Samples | `diagnostics` | Crash on command, report and log at the server, request of the log, reset cause watchdog, switch of the user |
| Boards | `diagnostics`, `fw_update` | nRF54L15 images with MCUboot, field variant, crash reports with MCUboot, sizes |

The simulation is the one of the Courier library
(`scripts/sim/harness.py` of `courier-zephyr`), with MCUboot added. The radio is
two virtual controllers (Bumble). They have no radio errors and no real timing.
No test of this repository uses the real server or a Thingy:53. The image for the
Thingy:53 needs the nRF Connect SDK, which is not in the container.
