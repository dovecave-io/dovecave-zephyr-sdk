# Firmware update

A device in the field gets new firmware through the same gateways as its
messages. This page describes what the maker of a device must decide and
configure for it. Why the update has two signatures and what happens on the way
is in [Firmware update](https://github.com/courier-protocol/courier/blob/main/docs/firmware-update.md) of the courier
repository.

`CONFIG_DOVECAVE_FW_UPDATE=y` adds the function. It needs the bootloader MCUboot
with two places for an image, the *slots*. The sample
[fw_update](../samples/fw_update) is a complete application with both. The steps
for a first update with it are in
[Do your first update](https://github.com/courier-protocol/courier/blob/main/docs/firmware-update.md#do-your-first-update).

## What the application does

The SDK does most of the work. It checks the offer of the server, loads the
image into the second slot and checks it again. Then it asks MCUboot for a trial
and resets the device. A lost connection or a restart does not matter, because
the device continues with the blocks that it still needs.

One question remains that only the application can answer: whether the new image
works. After the trial boot, the SDK therefore calls the function `self_test` of
the application. It is a member of `struct dovecave_config`. An application
without the Dovecave client sets it with `dovecave_update_self_test_set()`.

| Result of `self_test` | What follows |
|-----------------------|--------------|
| True | The image confirms itself and stays |
| False | The device resets, and MCUboot restores the old image |
| No result in 300 seconds | The same as false |

The time is `CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S`. An image can also fail so early
that nobody calls the test. For this case an independent timer resets the device
after 330 seconds. On Nordic chips the watchdog, a timer in the hardware, does
the same after 360 seconds if the kernel hangs. This watchdog function was not
tested on hardware.

## What the self-test should examine

After the confirmation there is no way back. An error that the test misses needs
a new release. But a new release needs a device that can still receive one. Thus
test first what the update needs, and then what the product needs.

Bluetooth, storage and the Courier software already run when the test starts. An
image that cannot start them never gets to this point. Without a function
`self_test` the image therefore stays as soon as these parts run.

A contact with the server is a condition with two sides. It proves that the
device can get the next update. But a gateway can be absent for days, and a good
image is then lost. The Dovecave client has this condition: it calls `self_test`
only after Dovecave answered the new image. Set the time long enough for your
gateways. The sample `dovecave` has 30 minutes. Without the client no contact is
necessary.

## Keys

| Key | Signs | Checked by |
|-----|-------|------------|
| Boot key, Ed25519 | Image | MCUboot at every start |
| Author key, P-256 | Manifest, the description of the release | Courier before the download |

`scripts/fw-keys.sh` creates both for tests, without a passphrase. Create the
keys of a product on a computer without a network connection and keep them
there.

The public author key is part of the image. If you have to change it, the device
needs an image that contains the old and the new key. The option for the second
one is `CONFIG_DOVECAVE_FW_AUTHOR_KEY_2`.

## Values of a product

The identifiers in the sample are public examples. A product needs its own, so
that a device refuses a release for another product.

| Option | Content |
|--------|---------|
| `CONFIG_DOVECAVE_FW_VENDOR_ID` | UUID of your company, 32 hexadecimal digits |
| `CONFIG_DOVECAVE_FW_CLASS_ID` | UUID of the hardware variant |
| `CONFIG_DOVECAVE_FW_AUTHOR_KEY` | Output of `courier-suit-tool public` |
| `CONFIG_DOVECAVE_FW_SEQUENCE` | Number of the release |

Two numbers must increase with each release, because two programs refuse an old
one. Courier compares the sequence number, and MCUboot compares the version in
the file `VERSION`. If you forget one of them, the device does not install the
release.

## Memory

The second slot can be in memory with or without an erase before a write. The
RRAM, the permanent memory of the nRF54L15, needs no erase, and the flash of the
nRF5340 needs one. In the second case the sectors must have 4 KB, or a whole
fraction of it. Otherwise the
device refuses each offer.

## State

On a Thingy:53 with the nRF Connect SDK 3.3.0 and MCUboot, an update over real
Bluetooth was successful. The return to the old image worked too, when the new
one did not confirm itself. The transfer ran at about 2 KB per second, so an
image of about 430 KB needs about 4 minutes. The code was then in one repository
with the Courier library. The divided code did not run on hardware.

Nothing ran on an nRF54L15. A loss of power during an update was not tested on
any hardware.

The protocol also knows an offer that asks for a contact with the server after
the trial boot. The device refuses it with the error -9, because MCUboot does
not go back after the confirmation.
