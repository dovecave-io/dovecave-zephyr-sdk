# Test vectors of the diagnostics messages

`vectors.json` has the bytes of every message of `docs/diagnostics.md`. The encoder of the SDK
and the decoder of a server are tested against this file. The same directory is in the source of
the server. A test on each side compares the files with `SHA256SUMS`.

| List | Content |
|------|---------|
| `valid` | Messages of the SDK with path, size and content. Encoders give exactly these bytes. |
| `also_valid_for_a_receiver` | Messages that a receiver accepts although the SDK does not send them |
| `invalid` | Messages with one fault each. A receiver answers 4.00. |
| `log_split` | Log texts and their parts |
| `symbols` | Reports, the places in the source, the text for the grouping and its SHA-256 |

`firmware-1.elf` and `firmware-2.elf` are two versions of a small program for Cortex-M33. They
never run. `build.sh` builds them with the Zephyr SDK 1.0.1. The expected places in `symbols` come
from `arm-zephyr-eabi-addr2line`, not from a server.

`python3 generate.py` writes `vectors.json`. `python3 generate.py --check` compares.
