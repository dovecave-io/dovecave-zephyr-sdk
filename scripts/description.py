#!/usr/bin/env python3
"""Checks the description of the functions and messages in a firmware file (dovecave/api.h).

    scripts/description.py zephyr.elf            prints the description
    scripts/description.py --check zephyr.elf    prints faults only. The build of the SDK runs this
    scripts/description.py --cbor zephyr.elf     prints the document for Dovecave as hexadecimal text

Exit code 1 if the description breaks a rule. The rules are in docs/device-description.md of
Dovecave, sections 2 to 4. Needs pyelftools, as the build of Zephyr does.
"""
import argparse
import re
import struct
import sys

SECTION = ".dovecave_api"
SECTION_MAX = 1 << 20
DOCUMENT_MAX = 32768
CONTENT_MAX = 900
# The Courier stack builds an address of a message with at most this number of parts.
MESSAGE_PARTS_MAX = 8
FUNCTION, MESSAGE = 1, 2
METHODS = {1: "GET", 2: "POST", 3: "PUT"}
INTEGER, DECIMAL, YES_NO, TEXT, CHOICE = range(1, 6)
TYPES = {INTEGER: "integer", DECIMAL: "decimal", YES_NO: "yes/no", TEXT: "text", CHOICE: "choice"}
ENTRY, FIELD, VERSION = 656, 512, 16
# Characters that a text for persons must not have: control, direction and invisible characters.
HIDDEN = re.compile("[\u0000-\u001f\u007f-\u009f\u061c\u200b-\u200f\u2028-\u202e"
                    "\u2060-\u206f\ufeff]")


class Fault(Exception):
    pass


def need(condition, text):
    if not condition:
        raise Fault(text)


# --- Section ------------------------------------------------------------------------------------

def section(path):
    """Content of the section, or None."""
    from elftools.common.exceptions import ELFError
    from elftools.elf.elffile import ELFFile

    with open(path, "rb") as f:
        try:
            found = [s for s in ELFFile(f).iter_sections() if s.name == SECTION]
        except ELFError as e:
            raise Fault(f"no ELF file: {e}") from e
        need(len(found) <= 1, f"{len(found)} sections with the name {SECTION}")
        if not found or found[0]["sh_size"] == 0:
            return None
        need(found[0]["sh_type"] == "SHT_PROGBITS" and not found[0]["sh_flags"] & 2,
             f"the section {SECTION} is a part of the image. The linker script must have the "
             "lines of src/description.ld")
        need(found[0]["sh_size"] <= SECTION_MAX, "the section is too large")
        return found[0].data()


def text(raw, what):
    end = raw.find(0)
    need(end >= 0, f"{what}: the text is too long")
    need(not any(raw[end:]), f"{what}: a byte after the end of the text")
    try:
        return raw[:end].decode()
    except UnicodeDecodeError as e:
        raise Fault(f"{what}: no UTF-8") from e


def read_field(raw, where):
    key, kind, required, places, reserved, least, largest = struct.unpack_from("<4B4s2q", raw)
    name = text(raw[24:56], f"{where}: name of a field")
    where = f"{where}, field \"{name}\""
    need(not any(reserved), f"{where}: a reserved byte is not zero")
    need(required <= 1, f"{where}: wrong value for required")
    return {"key": key, "type": kind, "required": required == 1, "places": places,
            "least": least, "largest": largest, "name": name,
            "unit": text(raw[56:72], f"{where}: unit"),
            "choices": text(raw[72:512], f"{where}: choices")}


def read_entry(raw, count):
    address = text(raw[16:80], "address")
    where = f"/{address}"
    need(not any(raw[10:16]), f"{where}: a reserved byte is not zero")
    return {"direction": raw[8], "method": raw[9], "address": address,
            "title": text(raw[80:144], f"{where}: title"),
            "description": text(raw[144:656], f"{where}: description"),
            "fields": [read_field(raw[ENTRY + i * FIELD:ENTRY + (i + 1) * FIELD], where)
                       for i in range(count)]}


def parse(data):
    """Returns the main version and the entries in the order of the document."""
    versions, entries, at = [], [], 0
    while at < len(data):
        if data[at] == 0:
            at += 1
            continue
        where = f"record at byte {at}"
        need(data[at:at + 3] == b"DCA" and len(data) - at >= 8, f"{where}: no record")
        need(data[at + 3:at + 4] == b"1", f"{where}: another version of the format")
        size, kind, count = struct.unpack_from("<HBB", data, at + 4)
        need(kind in (1, 2), f"{where}: an unknown kind of record")
        need(size == (VERSION if kind == 1 else ENTRY + count * FIELD) and
             (kind == 2 or count == 0) and count <= 16,
             f"{where}: the size does not match the number of fields")
        raw = data[at:at + size]
        need(len(raw) == size, f"{where}: not complete")
        if kind == 1:
            need(not any(raw[10:]), f"{where}: a reserved byte is not zero")
            versions.append(struct.unpack_from("<H", raw, 8)[0])
        else:
            entries.append(read_entry(raw, count))
        at += size
    need(len(versions) == 1, f"{len(versions)} records of the version, and not one")
    entries.sort(key=lambda e: (e["address"].encode(), e["direction"], e["method"]))
    return versions[0], entries


# --- Rules --------------------------------------------------------------------------------------

def for_persons(value, largest, what):
    need(value, f"{what} is missing")
    need(len(value.encode()) <= largest, f"{what} has more than {largest} bytes")
    need(value == value.strip() and not HIDDEN.search(value),
         f"{what} has a space at an end, a line break or a hidden character")


def head(n):
    return 1 if n < 24 else 2 if n < 1 << 8 else 3 if n < 1 << 16 else 5 if n < 1 << 32 else 9


def check_field(f, where):
    """Returns the bytes of the largest value with its key."""
    need(re.fullmatch("[a-z][a-z0-9_]{0,30}", f["name"]),
         f"{where}: the name has other characters than a-z, 0-9 and _, no letter at the start, or "
         "more than 31 characters")
    need(1 <= f["key"] <= 255, f"{where}: wrong key")
    need(f["type"] in TYPES, f"{where}: unknown type")
    number = f["type"] in (INTEGER, DECIMAL)
    ranged = number or f["type"] == TEXT
    need(number or not f["unit"], f"{where}: this type has no unit")
    need(ranged or f["least"] == f["largest"] == 0, f"{where}: this type has no range")
    need(f["type"] == CHOICE or not f["choices"], f"{where}: this type has no choices")
    need(1 <= f["places"] <= 6 if f["type"] == DECIMAL else f["places"] == 0,
         f"{where}: wrong number of decimal places")
    need(f["least"] <= f["largest"], f"{where}: the least value is above the largest one")
    if f["unit"]:
        for_persons(f["unit"], 15, f"{where}: the unit")
    if number:
        limit = 2 ** 53 - 1 if f["type"] == INTEGER else 10 ** 15 - 1
        need(-limit <= f["least"] and f["largest"] <= limit, f"{where}: the range is too large")
        size = max(head(v if v >= 0 else -1 - v) for v in (f["least"], f["largest"]))
    elif f["type"] == TEXT:
        need(0 <= f["least"] and 1 <= f["largest"] <= 900, f"{where}: wrong length")
        size = head(f["largest"]) + f["largest"]
    elif f["type"] == CHOICE:
        names = f["choices"].split("|")
        need(len(names) <= 32, f"{where}: more than 32 choices")
        need(len(set(names)) == len(names), f"{where}: a choice is there twice")
        for n in names:
            need(re.fullmatch("[a-z0-9][a-z0-9_]{0,30}", n),
                 f"{where}: the choice \"{n}\" has other characters than a-z, 0-9 and _, a _ at "
                 "the start, or not 1 to 31 characters")
        size = head(len(names) - 1)
    else:
        size = 1
    return head(f["key"]) + size


def check(version, entries):
    need(version >= 1, "the main version is 0")
    need(len(entries) <= 64, f"{len(entries)} functions and messages, more than 64")
    seen = set()
    for e in entries:
        need(e["direction"] in (FUNCTION, MESSAGE) and e["method"] in METHODS and
             (e["direction"] == FUNCTION or e["method"] == 2),
             f"/{e['address']}: wrong direction or method")
        where = label(e)
        parts = e["address"].split("/")
        need(len(e["address"]) <= 63 and
             all(re.fullmatch("[a-z0-9][a-z0-9_-]*", p) for p in parts),
             f"{where}: an address has 1 to 63 characters. Its parts have a-z, 0-9, - and _, and "
             "start with a letter or a digit. It has no / at the start")
        need(parts[0] not in ("app", "dc", "diag"),
             f"{where}: /app, /dc and /diag belong to Dovecave")
        need(e["direction"] == FUNCTION or len(parts) <= MESSAGE_PARTS_MAX,
             f"{where}: the address of a message has at most {MESSAGE_PARTS_MAX} parts")
        need(where not in seen, f"{where}: described twice")
        seen.add(where)
        for_persons(e["title"], 63, f"{where}: the title")
        for_persons(e["description"], 511, f"{where}: the description")
        need(e["fields"] or e["method"] == 2, f"{where}: no field")
        e["fields"].sort(key=lambda f: f["key"])
        for what in ("key", "name"):
            values = [f[what] for f in e["fields"]]
            need(len(set(values)) == len(values), f"{where}: two fields have the same {what}")
        size = 1 + sum(check_field(f, f"{where}, field \"{f['name']}\"") for f in e["fields"])
        need(size <= CONTENT_MAX, f"{where}: the largest content has {size} bytes, more than "
             f"{CONTENT_MAX}")


# --- Document -----------------------------------------------------------------------------------

def cbor(v):
    def number(major, n):
        size = head(n) - 1
        return bytes([major << 5 | (n if size == 0 else {1: 24, 2: 25, 4: 26, 8: 27}[size])]) + \
            (n.to_bytes(size, "big") if size else b"")
    if isinstance(v, bool):
        return b"\xf5" if v else b"\xf4"
    if isinstance(v, int):
        return number(0, v) if v >= 0 else number(1, -1 - v)
    if isinstance(v, str):
        return number(3, len(v.encode())) + v.encode()
    if isinstance(v, list):
        return number(4, len(v)) + b"".join(map(cbor, v))
    return number(5, len(v)) + b"".join(cbor(k) + cbor(v[k]) for k in sorted(v))


def document(version, entries):
    def field(f):
        out = {1: f["key"], 2: f["name"], 3: f["type"], 4: f["required"]}
        if f["unit"]:
            out[5] = f["unit"]
        if f["type"] in (INTEGER, DECIMAL, TEXT):
            out |= {6: f["least"], 7: f["largest"]}
        if f["type"] == DECIMAL:
            out[8] = f["places"]
        if f["type"] == CHOICE:
            out[9] = f["choices"].split("|")
        return out
    raw = cbor({1: 1, 2: version, 3: [
        {1: e["direction"], 2: e["method"], 3: e["address"], 4: e["title"], 5: e["description"],
         6: [field(f) for f in e["fields"]]} for e in entries]})
    need(len(raw) <= DOCUMENT_MAX, f"the description has {len(raw)} bytes, more than {DOCUMENT_MAX}")
    return raw


def label(e):
    return f"{METHODS[e['method']] if e['direction'] == FUNCTION else 'message'} /{e['address']}"


def show(version, entries):
    print(f"main version {version}, {len(entries)} functions and messages")
    for e in entries:
        print(f"{label(e)}: {e['title']}. {e['description']}")
        for f in e["fields"]:
            line = f"  {f['name']}: {TYPES[f['type']]}"
            if f["type"] == DECIMAL:
                scale = 10 ** f["places"]
                line += f", {f['least'] / scale:g} to {f['largest'] / scale:g}"
            elif f["type"] in (INTEGER, TEXT):
                line += f", {f['least']} to {f['largest']}"
            elif f["type"] == CHOICE:
                line += ", " + " ".join(f["choices"].split("|"))
            print(line + (" bytes" if f["type"] == TEXT else f" {f['unit']}" if f["unit"] else "") +
                  ("" if f["required"] else ", optional"))


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--check", action="store_true")
    p.add_argument("--cbor", action="store_true")
    p.add_argument("elf")
    o = p.parse_args()
    try:
        data = section(o.elf)
        need(data is not None, "no description: set CONFIG_DOVECAVE_API=y")
        version, entries = parse(data)
        check(version, entries)
        raw = document(version, entries)
    except Fault as e:
        print(f"{o.elf}: error in the description of the API: {e}", file=sys.stderr)
        return 1
    if o.cbor:
        print(raw.hex())
    elif not o.check:
        show(version, entries)
    return 0


if __name__ == "__main__":
    sys.exit(main())
