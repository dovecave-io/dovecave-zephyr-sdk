# Messages between a device and Dovecave

Courier brings a message to the server and keeps it secret on the way. It does
not say what is in the message. This page does: it describes contract version 1
between a device and Dovecave.

The [SDK](../README.md) does all of this. You need this page only if you write the
messages yourself, for another language or an existing application.

A device needs two messages for its first value: the first message `hello` and
the values. Events, configuration and commands can follow later.

All messages are CBOR maps with small numbers as keys. The descriptions are in
CDDL (RFC 8610). `?` marks a key that you can leave out. Write each integer in
its shortest form, the keys in ascending order and each length as a number at
the start. Dovecave refuses other encodings. Ignore keys that you do not know.

| Path | Direction | Content |
|------|-----------|---------|
| `dc/hello` | device to server | Who the device is and what it runs |
| `dc/t` | device to server | Measurements |
| `dc/s` | device to server | Events |
| `dc/cfg` | server to device | Configuration |
| `dc/cmd` | server to device | Command |

Every message is a request with the method POST.

A product can have functions and messages of its own beside these.
[Functions and messages](api.md) describes them. All other addresses are free for
them.

## The first message

The device sends `hello` after each start, before all other messages. It also
sends it after it confirmed an update.

```cddl
hello = {
  1 => 1,                     ; contract version
  2 => bstr .size 16,         ; enrolment_id of the provisioning file
  3 => bstr .size 16,         ; suit_class_id of the provisioning file
  4 => tstr .size (1..40),    ; firmware version, for people
  5 => uint,                  ; sequence number of the running firmware
  6 => bstr .size 8,          ; first 8 bytes of the SHA-256 of the running image
  7 => uint,                  ; start counter
  8 => 0..6 / 255,            ; reason of the last start
  9 => uint,                  ; configuration version in use, 0 for none
  ? 10 => uint                ; seconds since the start
}
```

The reasons in key 8 are 0 power on, 1 reset pin, 2 software, 3 watchdog, 4 low
voltage, 5 fault, 6 update and 255 unknown.

Store the start counter before you send the message, and never use a value
twice. Dovecave recognizes a measurement by the start counter and its number, so
a repeated counter makes new measurements look like old ones.

The answer 2.04 can contain two values:

```cddl
hello-answer = {
  ? 1 => uint,                ; time of the server, seconds since 1970
  ? 2 => uint                 ; least seconds between two messages with values
}
```

If the identifiers do not match the registration, Dovecave answers 4.03 and puts
the device into quarantine. Only a person can end the quarantine.

## Measurements

One message has up to 16 records. A record has up to 16 values from one moment.

```cddl
telemetry = {
  1 => uint,                  ; start counter, the same as in hello
  ? 2 => uint,                ; time of the device, seconds since 1970
  3 => [1*16 record]
}
record = [
  uint,                       ; number, starts at 1 after each start
  uint,                       ; age: seconds from the measurement to the sending
  { 1*16 name => value }
]
name  = tstr .regexp "[a-z][a-z0-9_]{0,11}"
value = int / float / bool / tstr .size (0..32)
```

- The records are in ascending order of their numbers.
- The names in a record are in this order: a shorter name first, names of the
  same length by their bytes.
- A floating point value can have 16, 32 or 64 bits. Dovecave refuses "not a
  number" and infinite values.

A device often has no clock. For this reason it sends the age of a record, and
Dovecave subtracts the age from the time of receipt. Calculate the age when you
send, not when you measure.

Keep each record until Dovecave answers 2.04 to a message with this record.
Without an answer, send the record again in a new message, with the same number
and its new age. Dovecave stores each number once, so a repetition does no harm.

If your memory is full, delete the oldest records first and report event 5.

This message has one record with the number 1, the age 0 and the value `t` =
1.5, after the first start:

```
a2 01 01 03 81 83 01 00 a1 61 74 fa 3f c0 00 00
```

## Events

One message has one event. Events and measurements count with the same numbers.

```cddl
state = {
  1 => uint,                  ; start counter
  2 => uint,                  ; number
  3 => uint,                  ; code of the event
  ? 4 => bstr .size (0..64)   ; detail
}
```

| Code | Event | Detail |
|------|-------|--------|
| 1 | Configuration applied | version, as a CBOR integer |
| 2 | Configuration rejected | version and reason |
| 3 | Low supply voltage | millivolts, as a CBOR integer |
| 4 | Enclosure opened | none |
| 5 | Records deleted because the memory was full | number of records |
| 6 | Fault of the storage | none |
| 64 and above | Defined by your product | |

## Configuration

A person writes the configuration in Dovecave as a JSON object. Dovecave
converts it to CBOR and sends it with a version. The version of a device only
increases.

```cddl
config = {
  1 => uint,                  ; version
  2 => bstr .size (0..800)    ; your configuration, one CBOR map
}
config-answer = {
  1 => uint,                  ; version that the device now uses
  2 => 0 / 1,                 ; 0 applied, 1 rejected
  ? 3 => int                  ; your reason for a rejection
}
```

Check every value, because Dovecave does not know what your settings mean. Apply
the configuration completely, or reject it completely and keep the old one.
Store it before you answer. If the version is not above the one in use, change
nothing and answer with the version in use.

A name such as `"3"` in the JSON becomes the integer 3 as a key, which saves
space. Every other name stays a text. The file
[config-json.json](../tests/contract/config-json.json) has examples.

## Commands

```cddl
command = {
  1 => 1 / 2 / 3,             ; 1 identify, 2 restart, 3 send hello again
  ? 2 => uint                 ; identify: seconds, at most 300
}
```

Answer 2.04 without content. For a restart, answer first and restart some
seconds later.

A configuration and a command cause an action, so the device must refuse an old
copy of the message. Define both resources with a freshness, as
[dovecave.c](../src/dovecave.c) does with `COURIER_RESOURCE_DEFINE`. The Courier
library then does the check.

## Answers of Dovecave

| Code | Meaning | What the device does |
|------|---------|----------------------|
| 2.04 | Stored, or known already | Deletes its copy |
| 4.00 | The message has a fault | Deletes the message. The same bytes always get the same answer. |
| 4.03 | The device is not active | Stops all messages. Sends `hello` once per day. |
| 4.04 | The path is unknown | Deletes the message |
| 4.29 | Too many messages | Waits, then continues |
| 5.03 | Not stored | Keeps the data and sends it again later |

Treat a missing answer like 5.03.

By default Dovecave accepts 60 messages per hour from one device, and 30 at once
after a pause. The operator can change this.

## Updates and crash reports

The SDK sends and receives these messages itself. You write no code for them.
[Firmware update](firmware-update.md) and
[Diagnostics](diagnostics.md) describe them.

## Check your encoder

[vectors.json](../tests/contract/vectors.json) has the exact bytes of each message, together
with its content. It also has 16 messages with one fault each, which a receiver
must refuse. Compare the output of your encoder with this file before you
connect a device.
