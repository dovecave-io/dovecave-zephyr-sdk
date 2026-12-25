#!/usr/bin/env python3
"""Writes vectors.json, the test vectors of the diagnostics messages (docs/diagnostics.md).

The script uses the standard library only. The addresses and the expected places in the source
come from arm-zephyr-eabi-objdump and arm-zephyr-eabi-addr2line of the Zephyr SDK 1.0.1, run on
firmware-1.elf and firmware-2.elf. They do not come from a server.

  generate.py          writes vectors.json
  generate.py --check  fails if vectors.json differs
"""
import hashlib
import json
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
TEXT_MAX = 384
LINE_MAX = 160
PARTS_MAX = 8


def head(major, n):
    for size, add in ((1, 24), (2, 25), (4, 26), (8, 27)):
        if n < 24:
            return bytes([major << 5 | n])
        if n < 1 << (8 * size):
            return bytes([major << 5 | add]) + n.to_bytes(size, "big")
    raise ValueError(n)


def cbor(v):
    """Deterministic CBOR of the types that the messages use (RFC 8949, Section 4.2.1)."""
    if isinstance(v, int):
        return head(0, v)
    if isinstance(v, bytes):
        return head(2, len(v)) + v
    if isinstance(v, str):
        return head(3, len(v.encode())) + v.encode()
    if isinstance(v, list):
        return head(4, len(v)) + b"".join(cbor(x) for x in v)
    if isinstance(v, dict):
        return head(5, len(v)) + b"".join(cbor(k) + cbor(v[k]) for k in sorted(v))
    raise TypeError(v)


def build_id(name):
    data = (HERE / name).read_bytes()
    at = data.index(b"GNU\0")
    return data[at + 4 : at + 24]


B1, B2 = build_id("firmware-1.elf"), build_id("firmware-2.elf")
ID1, ID2, ID3, ID4 = (bytes.fromhex(x * 8) for x in ("a1", "a2", "a3", "a4"))
CRASH = ["version", "report_id", "build_id", "fw_version", "kind", "reason", "uptime_s", "thread",
         "trace", "registers", "flags", "code", "dropped", "log_parts"]
LOG = ["version", "report_id", "build_id", "fw_version", "cause", "part", "parts", "text"]


def keyed(names, fields):
    return {names.index(k) + 1: v for k, v in fields.items()}


def content(fields):
    return {k + "_hex" if isinstance(v, bytes) else k: v.hex() if isinstance(v, bytes) else v
            for k, v in fields.items()}


def vector(name, message, fields):
    names = CRASH if message == "crash" else LOG
    data = cbor(keyed(names, fields))
    assert len(data) <= 480, (name, len(data))
    return {"name": name, "message": message, "path": f"/diag/{message}", "size": len(data),
            "cbor_hex": data.hex(), "content": content(fields)}


# Undefined instruction in check_range(), which the compiler placed inside read_sensor().
FAULT_1 = {"version": 1, "report_id": ID1, "build_id": B1, "fw_version": "1.4.0", "kind": 1,
           "reason": 36, "uptime_s": 86412, "thread": "main",
           "trace": [0x1056, 0x106A, 0x1090, 0x10A2],
           "registers": [0x1056, 0x106A, 0x20001F80, 0x61000000], "log_parts": 2}
# The same defect in the next version. All addresses and lines differ.
FAULT_2 = {**FAULT_1, "report_id": ID2, "build_id": B2, "fw_version": "1.5.0", "uptime_s": 61,
           "trace": [0x1070, 0x1086, 0x10AC, 0x10C4],
           "registers": [0x1070, 0x1086, 0x20001F80, 0x61000000], "log_parts": 0}
# A failed assertion. open_valve() ends with the call, so its return address 0x1082 is behind its
# last instruction. report_loop() has the same: 0x109a is the start of z_thread_entry().
ASSERT = {"version": 1, "report_id": ID3, "build_id": B1, "fw_version": "1.4.0", "kind": 1,
          "reason": 4, "uptime_s": 12, "thread": "valve",
          "trace": [0x1040, 0x1082, 0x109A, 0x10A2],
          "registers": [0x1040, 0x1082, 0x20001F70, 0x21000000], "dropped": 7}
WATCHDOG = {"version": 1, "report_id": ID4, "build_id": B1, "fw_version": "1.4.0", "kind": 2}
LARGEST = {"version": 1, "report_id": b"\xff" * 8, "build_id": b"\xff" * 20,
           "fw_version": "v" * 40, "kind": 1, "reason": 0xFFFF, "uptime_s": 0xFFFFFFFF,
           "thread": "t" * 31, "trace": [0xFFFFFFFF] * 16, "registers": [0xFFFFFFFF] * 4,
           "flags": 3, "code": 0xFFFFFFFF, "dropped": 0xFFFFFFFF, "log_parts": 8}

LINES = "".join(f"{86400 + i // 2}.{i % 2 * 5}00 {'W' if i % 5 == 4 else 'I'} sensor: "
                f"channel {i % 4} value {i * 37 % 1000}\n" for i in range(12))
LONG = "".join(f"{i}.000 I app: {'x' * (LINE_MAX - 13 - len(str(i)))}\n" for i in range(24))


def split(text):
    """Whole lines, as many as fit into TEXT_MAX bytes. Only the newest PARTS_MAX parts stay."""
    parts, now = [], ""
    for line in text.splitlines(keepends=True):
        assert len(line) <= LINE_MAX
        if len(now) + len(line) > TEXT_MAX:
            parts.append(now)
            now = ""
        now += line
    if now:
        parts.append(now)
    return parts[-PARTS_MAX:]


SHORT_PARTS, LONG_PARTS = split(LINES), split(LONG)
assert len(SHORT_PARTS) == 2


def log(i, parts, **more):
    return {"version": 1, "report_id": ID1, "build_id": B1, "fw_version": "1.4.0", "cause": 1,
            "part": i, "parts": len(parts), "text": parts[i], **more}


valid = [
    vector("crash-undefined-instruction", "crash", FAULT_1),
    vector("crash-same-defect-next-version", "crash", FAULT_2),
    vector("crash-assertion", "crash", ASSERT),
    vector("crash-watchdog", "crash", WATCHDOG),
    vector("crash-largest", "crash", LARGEST),
    vector("log-of-crash-part-0", "log", log(0, SHORT_PARTS)),
    vector("log-of-crash-part-1", "log", log(1, SHORT_PARTS)),
    vector("log-on-request", "log", log(0, ["5.250 E app: valve does not close\n"],
                                        report_id=bytes.fromhex("b1" * 8), cause=3)),
    vector("log-largest", "log", log(0, ["y" * (TEXT_MAX - 1) + "\n"], fw_version="v" * 40)),
]


def wrong(name, message, why, data):
    return {"name": name, "message": message, "why": why, "cbor_hex": data.hex()}


def crash_with(**f):
    return cbor(keyed(CRASH, {k: v for k, v in {**WATCHDOG, **f}.items() if v is not None}))


def log_with(**f):
    base = log(0, ["1.000 I a: b\n"])
    return cbor(keyed(LOG, {k: v for k, v in {**base, **f}.items() if v is not None}))


W, L = crash_with(), log_with()
also_valid = [
    wrong("crash-unknown-key", "crash", "key 200 is skipped",
          cbor({**keyed(CRASH, WATCHDOG), 200: [1, {1: "x"}]})),
    wrong("crash-unknown-kind", "crash", "kind 9 is stored as another restart", crash_with(kind=9)),
    wrong("log-unknown-key", "log", "key 200 is skipped",
          cbor({**keyed(LOG, log(0, ["1.000 I a: b\n"])), 200: 1})),
    wrong("log-text-outside-ascii", "log", "a device of another maker sends UTF-8",
          log_with(text="1.000 I a: 21 \u00b0C\n")),
]
invalid = [
    wrong("crash-version-2", "crash", "another version", crash_with(version=2)),
    wrong("crash-no-report-id", "crash", "key 2 is missing", crash_with(report_id=None)),
    wrong("crash-no-build-id", "crash", "key 3 is missing", crash_with(build_id=None)),
    wrong("crash-no-kind", "crash", "key 5 is missing", crash_with(kind=None)),
    wrong("crash-short-report-id", "crash", "7 bytes", crash_with(report_id=ID4[:7])),
    wrong("crash-short-build-id", "crash", "7 bytes", crash_with(build_id=B1[:7])),
    wrong("crash-long-build-id", "crash", "21 bytes", crash_with(build_id=B1 + b"\0")),
    wrong("crash-fault-without-reason", "crash", "kind 1 needs key 6", crash_with(kind=1)),
    wrong("crash-empty-trace", "crash", "an absent trace has no key", crash_with(trace=[])),
    wrong("crash-long-trace", "crash", "17 addresses", crash_with(trace=[0x1056] * 17)),
    wrong("crash-large-address", "crash", "address above 32 bits", crash_with(trace=[1 << 32])),
    wrong("crash-three-registers", "crash", "3 registers", crash_with(registers=[1, 2, 3])),
    wrong("crash-long-thread", "crash", "32 bytes", crash_with(thread="t" * 32)),
    wrong("crash-control-character", "crash", "line feed in the thread name",
          crash_with(thread="a\nb")),
    wrong("crash-nine-log-parts", "crash", "9 parts", crash_with(log_parts=9)),
    wrong("crash-long-head", "crash", "kind 2 in two bytes", W[:-1] + b"\x18\x02"),
    wrong("crash-key-twice", "crash", "key 5 twice", bytes([W[0] + 1]) + W[1:] + b"\x05\x02"),
    wrong("crash-trailing-byte", "crash", "one byte after the map", W + b"\0"),
    wrong("crash-cut", "crash", "the last byte is missing", W[:-1]),
    wrong("crash-indefinite-map", "crash", "indefinite length", b"\xbf" + W[1:] + b"\xff"),
    wrong("crash-array", "crash", "not a map", cbor([1, 2])),
    wrong("log-part-behind-the-last", "log", "part 1 of 1", log_with(part=1)),
    wrong("log-nine-parts", "log", "9 parts", log_with(parts=9)),
    wrong("log-no-parts", "log", "0 parts", log_with(parts=0)),
    wrong("log-empty-text", "log", "no text", log_with(text="")),
    wrong("log-long-text", "log", "385 bytes", log_with(text="z" * (TEXT_MAX + 1))),
    wrong("log-control-character", "log", "escape character in the text",
          log_with(text="\x1b[31mred\n")),
    wrong("log-no-utf-8", "log", "the text is not UTF-8", L[:-2] + b"\xff" + L[-1:]),
]

MAIN = "app/src/main.c"


def place(function, line, inline=False):
    return {"function": function, "file": MAIN, "line": line, "inline": inline}


NAMED = [
    ("crash-undefined-instruction", "firmware-1.elf",
     [place("check_range", 17, True), place("read_sensor", 26), place("sample_all", 34),
      place("report_loop", 48), place("z_thread_entry", 61)], 0),
    ("crash-same-defect-next-version", "firmware-2.elf",
     [place("check_range", 24, True), place("read_sensor", 33), place("sample_all", 41),
      place("report_loop", 55), place("z_thread_entry", 69)], 0),
    ("crash-assertion", "firmware-1.elf",
     [place("assert_post_action", 11), place("open_valve", 43), place("report_loop", 51),
      place("z_thread_entry", 61)], 1),
]
by_name = {v["name"]: v for v in valid}


def grouping(kind, reason, rest):
    return "dovecave-crash-1\n" + f"{kind}\n{reason}\n" + "".join(r + "\n" for r in rest)


def hashed(name, text, **more):
    return {"crash": name, **more, "group_input": text,
            "group_sha256": hashlib.sha256(text.encode()).hexdigest()}


symbols = []
for name, elf, frames, skip in NAMED:
    c = by_name[name]["content"]
    rest = [f["function"] + "|main.c" for f in frames[skip : skip + 4]]
    symbols.append(hashed(name, grouping(c["kind"], c["reason"], rest), elf=elf, frames=frames,
                          first_own_frame=skip))
c = by_name["crash-undefined-instruction"]["content"]
symbols.append(hashed("crash-undefined-instruction",
                      grouping(1, 36, ["build " + c["build_id_hex"], "pc 00001056"]), elf=None))
symbols.append(hashed("crash-watchdog", grouping(2, "-", []), elf=None))
assert symbols[0]["group_sha256"] == symbols[1]["group_sha256"]

out = {
    "about": "Test vectors of the diagnostics messages, version 1. Text: docs/diagnostics.md. "
             "Generated by generate.py in the same directory.",
    "limits": {"payload": 480, "log_text": TEXT_MAX, "log_line": LINE_MAX, "log_parts": PARTS_MAX,
               "trace": 16},
    "files": {n: {"sha256": hashlib.sha256((HERE / n).read_bytes()).hexdigest(),
                  "build_id_hex": b.hex()}
              for n, b in (("firmware-1.elf", B1), ("firmware-2.elf", B2))},
    "valid": valid,
    "also_valid_for_a_receiver": also_valid,
    "invalid": invalid,
    "log_split": [{"name": "two-parts", "text": LINES, "parts": SHORT_PARTS},
                  {"name": "oldest-lines-dropped", "text": LONG, "parts": LONG_PARTS}],
    "symbols": symbols,
}
data = json.dumps(out, indent=1, ensure_ascii=True, sort_keys=False) + "\n"
target = HERE / "vectors.json"
if "--check" in sys.argv[1:]:
    sys.exit(0 if target.read_text() == data else "vectors.json differs from generate.py")
target.write_text(data)
