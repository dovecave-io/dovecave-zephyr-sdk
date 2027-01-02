# Functions and messages of your product

A program of a customer calls your device with REST and JSON. Your firmware
describes each function in the code. Dovecave shows the description as a page, checks
each call against it and converts JSON for the radio. Your code gets and gives values
in C. It never sees CBOR.

- A *function* is a call from a program to the device: GET, PUT or POST.
- A *message* goes from the device to the server.

Set `CONFIG_DOVECAVE_API=y` and include `dovecave/api.h` in a `.c` file. C++ files
cannot use the macros.

## A function

```c
#include <dovecave/api.h>

DOVECAVE_PUT(set_led, "led", "Set the light",
	     "Switches the light on or off. Without a colour the light keeps its colour.",
	     YES_NO(on, REQUIRED),
	     CHOICE(colour, OPTIONAL, red, green, blue))
{
	if (in->has_colour) {
		led_colour(in->colour == set_led_colour_red ? RED : OTHER);
	}
	return led_switch(in->on);
}
```

A program then sends `{"on": true, "colour": "green"}` to the address `led` of the
device.

The macro defines `struct set_led` and the head of a function. Write the body after
the macro.

| Macro | Use | Body |
|-------|-----|------|
| `DOVECAVE_GET` | Reads. Changes nothing. | Fills `out`. The fields are the answer. |
| `DOVECAVE_PUT` | Sets a state. A newer call replaces one that waits. | Reads `in` |
| `DOVECAVE_POST` | Starts an action. All calls run in their order, each one once. | Reads `in` |
| `DOVECAVE_MESSAGE` | Describes a message. End it with a semicolon. | None |

A GET and a PUT have at least one field. A POST can have none. The answer of a PUT or
a POST has no values.

The arguments of all macros: a name in C, the address, a title, a description and up
to 16 fields. The address has no `/` at the start. Its parts have `a-z`, `0-9`, `-`
and `_`. The first part is not `app`, `dc` or `diag`.

The body runs in the Courier thread. It returns within a few milliseconds and does
not call `dovecave_send()`. Give longer work to a work queue of your own.

| Return value | Meaning | The caller sees |
|--------------|---------|-----------------|
| 0 | Done | The result |
| `-EINVAL` | The values do not fit together. Nothing happened. | 4.00 |
| `-EBUSY`, `-EAGAIN` | Not possible now. Nothing happened. | 4.09 |
| Other | The function failed | 5.00 |

## Fields

| Field | Type in C | Arguments after the name |
|-------|-----------|--------------------------|
| `INTEGER` | `int64_t` | `REQUIRED` or `OPTIONAL`, least, largest, unit |
| `DECIMAL` | `double` | `REQUIRED` or `OPTIONAL`, decimal places (1 to 6), least, largest, unit |
| `YES_NO` | `bool` | `REQUIRED` or `OPTIONAL` |
| `TEXT` | `char[largest + 1]` | `REQUIRED` or `OPTIONAL`, least and largest length in bytes |
| `CHOICE` | `enum` | `REQUIRED` or `OPTIONAL`, 1 to 32 names |

The unit is a text, for example `"°C"`. You can leave it out.

The name of a field is its name in JSON and in the structure. It has `a-z`, `0-9` and
`_`, starts with a letter and is no keyword of C. An optional field `x` has a member
`has_x`. Set it in a message or in the answer of a GET if the field has a value.

The choice `colour` in the function `set_led` gives the constants
`set_led_colour_red`, `set_led_colour_green` and so on.

The SDK checks each value before your code gets it. A value outside of its range never
reaches the function. It also checks the values that you send. A `DECIMAL` is rounded
to its decimal places.

**Add new fields and new choices at the end.** The place in the list is the number on
the radio. The signing tool refuses a release with another order if its main version is
not higher.

## A message

```c
DOVECAVE_MESSAGE(temperature, "temperature", "Temperature",
		 "The device sends the temperature every 5 minutes.",
		 DECIMAL(temperature, REQUIRED, 2, -40, 85, "°C"));

int r = dovecave_send(temperature, &(struct temperature){.temperature = 21.3});
```

`dovecave_send()` is for the same file as the macro. With the return value 0 the
message is in the flash memory. It survives a restart and waits for a gateway. The
SDK sends it again until Dovecave confirms it.

Dovecave takes a message only with the description of the running firmware. If you flash
by cable, upload the description with `dovecave-sign describe`. Until then the messages
wait in the device, and it sends them again after 30 seconds and later at most every 16
minutes.

- A message can arrive twice if an answer was lost. Messages can arrive in another
  order.
- Dovecave knows the time of the receipt and not the time of the event. Add a field
  for the age or the time if your product needs it.
- `CONFIG_DOVECAVE_API_MESSAGES_MAX` messages can wait, by default 4. Then
  `dovecave_send()` returns `-ENOSPC`. Decide if you send the newest value later or drop
  it.
- The copy for a repetition after "not stored" or "too many messages" is in the RAM.
  If the device restarts between this answer and the repetition, the message is lost.
- Dovecave takes 60 messages per hour from one device by default, with 30 at once after
  a pause. The measurements of `dovecave_start()` count too. After a message of your
  product they wait for the next free place and then go out together.
- The values of one message have at most 474 bytes together with the address. The
  address of a message has at most 8 parts.

`dovecave/api.h` lists all return values.

## The main version

`CONFIG_DOVECAVE_API_VERSION` is the main version of your API. Increase it when you
remove or change something that a program uses. The signing tool compares each release
with the earlier one and refuses such a change without a higher number. A new function
or a new optional field needs no new number.

## Errors of the build

The compiler stops with a text if the name, the type, the range or a text is missing or
too long:

```
error: static assertion failed: "set_led: the permitted range is missing: brightness.
Write INTEGER(name, REQUIRED or OPTIONAL, least, largest, unit)"
```

C cannot check the characters of a text. `scripts/description.py` does this after the
link, and the build fails too:

```
zephyr.elf: error in the description of the API: PUT /led: described twice
```

The script also shows what Dovecave will show:

```
$ scripts/description.py build/dovecave/zephyr/zephyr.elf
main version 1, 3 functions and messages
GET /led: Read the light. The present state of the light.
  on: yes/no
  colour: choice, red green blue white
...
```

## Memory

The description is in the section `.dovecave_api` of `zephyr.elf`. The image for the
device does not have it. The device keeps the code of your functions and a table of 24
bytes per field.

If you use a linker script of your own, it needs the lines of
[description.ld](../src/description.ld).

## How fast a call arrives

A gateway can bring a call only after it heard the device.
`CONFIG_COURIER_ADV_INTERVAL_IDLE_US` is the time between two advertisements without a
waiting message. The default is 1285 ms. With 417500 (417.5 ms) the device sends three
times as often and a gateway hears it earlier, but the radio uses more energy. The
consumption was not measured. Measure it before you select a shorter time for a device
with a battery.
