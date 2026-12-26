# Security and limits

State: 2026-12-25. Read this page before you connect a device that matters.

The protocol protects a message on its way from the device to the server. The
page [Security](https://github.com/courier-protocol/courier/blob/main/docs/security.md) of the courier repository
describes this part, and
[Security and limits](https://github.com/courier-protocol/courier-zephyr/blob/main/docs/security.md) of the library the
keys in the device. This page is about the image of the device and the data that
it sends.

## Not reviewed

The protocol and this implementation have no cryptographic review. Do not use
them in a product.

The Rust crate `crypto-bigint` 0.5.5 also has the open advisory
RUSTSEC-2026-0387. No compatible version with a correction exists.

## What the protocol protects

| Attacker | Result |
|----------|--------|
| Changes the image in the second slot | The hash check and MCUboot refuse the image |
| Offers an old release | The sequence number prevents the installation |
| Has the debug port or the shell | Not protected in the developer build |

The last row of the table is the important one for a device in the field,
because it leads to the keys.

## Keys in the device

The private key, the common keys and the records of the application are in the
flash memory without encryption. A person who can read this memory can copy the
device. The SDK does not support the protected storage of the chips (KMU, TF-M)
or a secure element, a separate chip for keys.

The storage only adds data and erases a sector later. A deleted key therefore
stays readable until then.

The debug port is the easiest way to the memory. The field variant of
[fw_update](../samples/fw_update) locks it, but this lock was not tested on
hardware.

Images for `native_sim`, the simulation, use the random numbers of the computer.
They are only for tests.

## Commands and configuration

The operator of the server can restart the device, change its configuration and,
with the author key, its firmware. The device refuses a request that is older
than the freshness of the resource.

The shell command `dovecave set` changes the identifiers without a password.
Remove the shell for devices in the field.

## Crash reports

A crash report helps the developer, but it takes data out of the device.
Therefore `CONFIG_DOVECAVE_DIAGNOSTICS` is off by default.

If you switch it on, the device sends after a crash:

- the reason and the name of the thread
- up to 16 addresses of the code
- the registers PC, LR, SP and xPSR

It never sends memory or the registers r0 to r12, because they can contain keys.
Two registers need a remark. Functions use LR for data too, so the device sends
it only if it contains an address of the code. The PC is always sent. After a
jump to a wrong address it is this address, and the wrong address can come from
data.

Log lines are a second decision with the option
`CONFIG_DOVECAVE_DIAGNOSTICS_LOG`, also off by default. They can contain personal
data or secrets if a module writes them into its log. The device keeps at most
3072 bytes, by default only warnings and errors.

A report waits in the flash memory without encryption.
`dovecave_diagnostics_enable(false)` overwrites the lines in the RAM. A deleted
report stays readable in the flash until the storage erases the sector.

The kind of a crash and the lines before it tell the operator of the server
something about the user. Tell the user this, and give them the switch
`dovecave_diagnostics_enable(false)`. [Diagnostics](diagnostics.md) has all
details.

## What was tested

The tests run in the simulation `native_sim` and, for a Cortex-M33 processor, in
the emulator QEMU.

One device ran over real Bluetooth: a Thingy:53 (nRF5340) with the nRF Connect
SDK 3.3.0 and MCUboot. Messages, commands, a signed update, the return to the
old image, crash reports with a complete trace and log lines worked. The code was
then in one repository with the Courier library. The divided code did not run on
hardware.

One result of this test concerns the search for errors. A write to address 0
causes no fault on the nRF5340, so the program continues and no report comes.
The cause is not known.

These points were not tested:

- anything on an nRF54L15
- a loss of power while the device writes the second slot, asks MCUboot for the
  trial or exchanges the slots
- the lock of the debug port and the watchdog of the trial boot on hardware
- the wear of the memory and the use of energy

## Functions that do not exist

- a function that sets the device back to its factory state
- a lock of the provisioning commands
- a return to the old image after a confirmed update

## Report a vulnerability

Do not write the details into a public issue. The project has not published an
address for private reports yet. Ask the maintainers for one first, and do not
mention the problem itself in this question.
