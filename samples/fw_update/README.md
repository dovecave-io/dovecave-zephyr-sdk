# Firmware update

Checks, loads and starts a signed image for a trial. The application only has the
function `self_test()`. The sample works with any Courier server. The sequence, the keys and the limits are in
[docs/firmware-update.md](../../docs/firmware-update.md).

## Without hardware

```
dovecave-zephyr-sdk/scripts/demo.sh fw_update
```

The demo runs the sample. A complete update with MCUboot runs as a test, about five
minutes:

```
docker exec dovecave-sdk /courier-ws/dovecave-zephyr-sdk/scripts/test-samples.sh update
```

## nRF54L15 DK

Built, not run on hardware. `scripts/fw-keys.sh` creates test keys in `keys/`.
It needs cargo and openssl.

```
dovecave-zephyr-sdk/scripts/fw-keys.sh
west build --sysbuild -b nrf54l15dk/nrf54l15/cpuapp dovecave-zephyr-sdk/samples/fw_update -- \
    -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"$PWD/dovecave-zephyr-sdk/keys/boot.pem\" \
    -Dfw_update_EXTRA_CONF_FILE=$PWD/dovecave-zephyr-sdk/keys/author.conf
```

In the container: `scripts/build-sample.sh fw_update nrf54l15`.

## Make a release

1. Increase the version in `VERSION` and `CONFIG_DOVECAVE_FW_SEQUENCE` in `prj.conf`.
2. Build with the same keys.
3. Sign and encrypt. `courier-suit-tool` is in the courier repository
   (`cargo build -p courier-suit --features author`):

```
courier-suit-tool release --key keys/author.pem --sequence 2 \
    --image build/fw_update/zephyr/zephyr.signed.bin \
    --vendor 0e4c8a7ab1d24f0d9f3de9c1a5b76210 --class 5d1f3b2c6a7848e2a0b94c1d8e7f6031 \
    --out release-2
```

4. Offer it. In the demo server: `/offer release-2`.

## Crash reports

`-DSB_CONFIG_SAMPLE_DIAGNOSTICS=y` adds [crash reports](../../docs/diagnostics.md) without log
lines. It reserves the last 4 KB of the RAM in the image and in MCUboot, which runs first after a
crash. Built, not run on hardware.

## Field variant

`-DSB_CONFIG_SAMPLE_PRODUCTION=y` removes console and log and locks the debug port in
MCUboot and in the image. Only an erase of the chip opens it. Do not use it for the
first test. The build fails if only one of the two images has the lock.
