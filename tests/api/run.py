#!/usr/bin/env python3
"""Checks of the build of dovecave/api.h: the description in the ELF file, and the messages of the
build for faults in a description.

    tests/api/run.py <build directory of tests/api>

Needs the complete build. The compiler gets the command of src/example.c with other sources.
"""
import json
import pathlib
import shlex
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "scripts"))
import description  # noqa: E402

BODY = " { return 0; }"


def put(fields, address='"led"', title='"Title"', text='"Text."'):
    return f"DOVECAVE_PUT(f, {address}, {title}, {text}, {fields}){BODY}"


OK = "YES_NO(on, REQUIRED)"
LONG = ", ".join(f"n{i:030}" for i in range(15))
# Source and the message of the build.
COMPILER = [
    (put("INTEGER(, REQUIRED, 0, 1)"), "the name is missing"),
    (put("YES_NO(, OPTIONAL)"), "the name is missing"),
    (put("YES_NO()"), "the name is missing"),
    (put("CHOICE(, REQUIRED, a)"), "the name is missing"),
    (put("brightness"), "the type is missing"),
    (put(f"{OK}, (brightness, REQUIRED, 0, 100)"), "the type is missing"),
    (put("FLOAT(brightness, REQUIRED, 0, 100)"), "the type is missing or unknown"),
    (put("INTEGER(brightness, REQUIRED)"), "the permitted range is missing: brightness"),
    (put("INTEGER(brightness, REQUIRED, 0)"), "the permitted range is missing: brightness"),
    (put("INTEGER(brightness, REQUIRED, , 9)"), "the permitted range is missing: brightness"),
    (put("DECIMAL(t, REQUIRED, 2)"), "the permitted range is missing: t"),
    (put("DECIMAL(t, REQUIRED, 2, -40.5)"), "the permitted range is missing: t"),
    (put("TEXT(name, OPTIONAL)"), "the permitted range is missing: name"),
    (put("CHOICE(colour, REQUIRED)"), "the permitted names are missing: colour"),
    (put("YES_NO(on)"), "write REQUIRED or OPTIONAL after the name of on"),
    (put("INTEGER(a, REQUIRED, 2, 1)"), "the least value is above the largest one: a"),
    (put("DECIMAL(a, REQUIRED, 1, 0.2, 0.1)"), "the least value is above the largest one: a"),
    (put("DECIMAL(a, REQUIRED, 0, 0, 1)"), "a DECIMAL has 1 to 6 decimal places: a"),
    (put("DECIMAL(a, REQUIRED, 7, 0, 1)"), "a DECIMAL has 1 to 6 decimal places: a"),
    (put("DECIMAL(a, REQUIRED, 6, 0, 1e9)"), "a DECIMAL has at most 15 digits: a"),
    (put("INTEGER(a, REQUIRED, 0, 9007199254740992)"), "an integer has at most 53 bits"),
    (put("TEXT(a, REQUIRED, 0, 0)"), "a TEXT has 1 to 900 bytes: a"),
    (put("TEXT(a, REQUIRED, 0, 901)"), "a TEXT has 1 to 900 bytes: a"),
    (put('INTEGER(a, REQUIRED, 0, 1, "1234567890123456")'), "a unit has more than 15 bytes: a"),
    (put('YES_NO(a, REQUIRED, "%")'), "too many values for the field a"),
    (put('INTEGER(a, REQUIRED, 0, 1, "%", 1)'), "too many values for the field a"),
    (put(f"YES_NO({'a' * 32}, REQUIRED)"), "a field name has more than 31 characters"),
    (put(f"CHOICE(a, REQUIRED, {LONG})"), "the names of a CHOICE have more than 439 bytes: a"),
    (put(", ".join(f"YES_NO(a{i}, REQUIRED)" for i in range(17))), "more than 16 fields"),
    (put(OK, address='""'), "the address is missing"),
    (put(OK, title='""'), "the title is missing"),
    (put(OK, text='""'), "the description is missing"),
    (put(OK, address=f'"{"a" * 64}"'), "the address has more than 63 bytes"),
    (put(OK, title=f'"{"a" * 64}"'), "the title has more than 63 bytes"),
    (put(OK, text=f'"{"a" * 512}"'), "the description has more than 511 bytes"),
    ('DOVECAVE_PUT(f, "led", "Title", "Text.")' + BODY, "a PUT needs at least one field"),
    ('DOVECAVE_GET(f, "led", "Title", "Text.")' + BODY, "a GET needs at least one field"),
    (put("TEXT(a, REQUIRED, 0, 460)"), "the input is too large for one request"),
    (f'DOVECAVE_GET(f, "a", "T", "D.", TEXT(a, REQUIRED, 0, 800), TEXT(b, REQUIRED, 0, 94)){BODY}',
     "the largest content has more than 900 bytes"),
    ('DOVECAVE_MESSAGE(f, "a", "T", "D.", TEXT(a, REQUIRED, 0, 470));', "the message is too large"),
    ('DOVECAVE_MESSAGE(f, "a", "T", "D.", YES_NO(a, REQUIRED));\n'
     'DOVECAVE_MESSAGE(g, "b", "T", "D.", YES_NO(a, REQUIRED));\n'
     "int h(void) { struct g v = {true}; return dovecave_send(f, &v); }",
     "incompatible pointer type"),
]
# These must compile: the largest permitted values.
VALID = [
    put("TEXT(a, REQUIRED, 0, 458)"),
    f'DOVECAVE_GET(f, "a", "T", "D.", TEXT(a, REQUIRED, 0, 800), TEXT(b, REQUIRED, 0, 92)){BODY}',
    'DOVECAVE_MESSAGE(f, "a", "T", "D.", TEXT(a, REQUIRED, 0, 468));',
    put("INTEGER(a, OPTIONAL, -9007199254740991, 9007199254740991), DECIMAL(b, REQUIRED, 6, "
        "-999999999.999999, 999999999.999999), DECIMAL(c, REQUIRED, 1, -1, -1), "
        f"CHOICE(d, OPTIONAL, {', '.join(f'n{i}' for i in range(32))}), CHOICE(e, REQUIRED, 3d)"),
    put(", ".join(f"YES_NO(a{i}, REQUIRED)" for i in range(16)), address=f'"{"a" * 63}"',
        title=f'"{"a" * 63}"', text=f'"{"a" * 511}"'),
]
# The compiler accepts these. The check after the link refuses them.
LINK = [
    (put("YES_NO(On, REQUIRED)"), "the name has other characters"),
    (put("CHOICE(a, REQUIRED, Red)"), 'the choice "Red" has other characters'),
    (put("CHOICE(a, REQUIRED, _red)"), 'the choice "_red" has other characters'),
    (put(OK, address='"/led"'), "It has no / at the start"),
    (put(OK, address='"Led"'), "Its parts have a-z"),
    (put(OK, address='"led/"'), "Its parts have a-z"),
    (put(OK, address='"app/led"'), "/app, /dc and /diag belong to Dovecave"),
    (put(OK, address='"dc/led"'), "/app, /dc and /diag belong to Dovecave"),
    (put(OK, address='"diag"'), "/app, /dc and /diag belong to Dovecave"),
    (put(OK, title='"Title "'), "the title has a space at an end"),
    (put(OK, text='"Two\\nlines."'), "the description has a space at an end, a line break"),
    (put(OK, text='"a\\xe2\\x80\\xae"'), "a hidden character"),
    (put(OK, text='"\\xff"'), "no UTF-8"),
    (put('INTEGER(a, REQUIRED, 0, 1, " ")'), "the unit has a space"),
    (put(OK) + "\n" + put(OK).replace("(f,", "(g,"), "PUT /led: described twice"),
    ('DOVECAVE_MESSAGE(f, "a/b/c/d/e/f/g/h/i", "T", "D.", YES_NO(a, REQUIRED));',
     "the address of a message has at most 8 parts"),
]


def main(build):
    build = pathlib.Path(build)
    documents = json.loads((HERE / "vectors/documents.json").read_text())
    want = next(v["cbor_hex"] for v in documents["valid"] if v["name"] == "example")

    def read(raw):
        version, entries = description.parse(raw)
        description.check(version, entries)
        return description.document(version, entries).hex()

    elf = description.section(build / "zephyr/zephyr.elf")
    assert read(elf) == want, "the description in zephyr.elf differs from the vector"
    print("the description in zephyr.elf is equal to the vector")

    command = next(c for c in json.loads((build / "compile_commands.json").read_text())
                   if c["file"].endswith("tests/api/src/example.c"))
    words = shlex.split(command["command"])
    del words[words.index("-o"):words.index("-o") + 2]
    words.remove(command["file"])
    failed = []
    with tempfile.TemporaryDirectory() as work:
        source, output = pathlib.Path(work, "t.c"), pathlib.Path(work, "t.o")

        def compile_(text):
            source.write_text(f"#include <dovecave/api.h>\n{text}\n")
            r = subprocess.run([*words, "-Werror=incompatible-pointer-types", "-o", str(output),
                                str(source)], cwd=command["directory"], capture_output=True,
                               text=True)
            return r.returncode, r.stderr

        # The record of the version, which the SDK has in its own object.
        version = b"DCA1" + bytes([16, 0, 1, 0, 1, 0]) + bytes(6)

        def after_link():
            from elftools.elf.elffile import ELFFile
            with open(output, "rb") as f:
                return version + b"".join(s.data() for s in ELFFile(f).iter_sections()
                                          if s.name.startswith(".dovecave_api.") and
                                          s["sh_type"] == "SHT_PROGBITS")

        for text, message in COMPILER:
            code, out = compile_(text)
            first = next((x for x in out.splitlines() if "error:" in x), "")
            if code == 0 or message not in first:
                failed.append(f"{text}\n    wanted: {message}\n    got: {first or 'no error'}")
        for text in VALID:
            code, out = compile_(text)
            if code != 0 or "warning:" in out:
                failed.append(f"{text}\n{out[:1500]}")
            else:
                read(after_link())
        for text, message in LINK:
            code, out = compile_(text)
            try:
                got = out if code else read(after_link())
            except description.Fault as e:
                got = str(e)
            if message not in got:
                failed.append(f"{text}\n    wanted: {message}\n    got: {got[:500]}")
    print("\n".join(failed))
    assert not failed, f"{len(failed)} wrong messages"
    print(f"{len(COMPILER)} faults stop the compiler, {len(LINK)} the check after the link, each "
          f"one with its message. {len(VALID)} descriptions at the limits build")


if __name__ == "__main__":
    main(*sys.argv[1:])
