#!/usr/bin/env python3
"""Checks src/contract.c against the test vectors of the Dovecave device contract.

    tests/contract/contract_test.py <vectors.json> [<config-json.json>]

Compiles contract.c for the host (CC, default cc, with the address and undefined behaviour
sanitizers in a second program that decodes random changes of the vectors).
"""
import ctypes as c
import json
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
SRC = ROOT + "/src"
CC = os.environ.get("CC", "cc")
RESET_UNKNOWN = 255
INT, FLOAT, BOOL, TEXT = range(4)
U8P = c.POINTER(c.c_uint8)


class Hello(c.Structure):
    _fields_ = [("enrolment_id", c.c_uint8 * 16), ("class_id", c.c_uint8 * 16),
                ("fw_version", c.c_char_p), ("fw_sequence", c.c_uint32),
                ("fw_digest", c.c_uint8 * 8), ("boot", c.c_uint32), ("reset", c.c_uint32),
                ("config_version", c.c_uint64), ("has_uptime", c.c_bool),
                ("uptime_s", c.c_uint32)]


class HelloAnswer(c.Structure):
    _fields_ = [("has_time", c.c_bool), ("time", c.c_uint64), ("has_interval", c.c_bool),
                ("interval_s", c.c_uint32)]


class Value(c.Structure):
    _fields_ = [("channel", c.c_char_p), ("type", c.c_int), ("i", c.c_int64), ("f", c.c_float),
                ("text", c.c_char_p)]


class Record(c.Structure):
    _fields_ = [("seq", c.c_uint32), ("age_s", c.c_uint32), ("values", c.POINTER(Value)),
                ("count", c.c_size_t)]


class Config(c.Structure):
    _fields_ = [("version", c.c_uint64), ("content", U8P), ("content_len", c.c_size_t)]


class Command(c.Structure):
    _fields_ = [("command", c.c_int), ("seconds", c.c_uint32)]


FUZZ = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "contract.h"
int main(void)
{
	char line[4096];
	unsigned long n = 0;
	while (fgets(line, sizeof(line), stdin)) {
		size_t len = strcspn(line, "\n") / 2;
		uint8_t *d = malloc(len ? len : 1); /* exact size: the sanitizer sees an overrun */
		struct dc_hello_answer a; struct dc_config f; struct dc_command m; uint32_t s;
		for (size_t i = 0; i < len; i++) { unsigned b; sscanf(line + 2 * i, "%2x", &b); d[i] = b; }
		dc_well_formed(d, len); dc_decode_hello_answer(d, len, &a);
		dc_decode_command(d, len, &m); dc_product_config(d, len, &s);
		if (dc_decode_config(d, len, &f)) dc_product_config(f.content, f.content_len, &s);
		free(d); n++;
	}
	printf("%lu\n", n);
}
"""


def main():
    with open(sys.argv[1]) as f:
        vectors = json.load(f)
    tmp = tempfile.TemporaryDirectory()
    so = tmp.name + "/contract.so"
    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-I", SRC, "-I", ROOT + "/include"]
    subprocess.run([CC, *flags, "-shared", "-fPIC", "-o", so, SRC + "/contract.c"], check=True)
    lib = c.CDLL(so)
    for name in ("dc_well_formed", "dc_decode_hello_answer", "dc_decode_config",
                 "dc_decode_command"):
        getattr(lib, name).restype = c.c_bool
    out = (c.c_uint8 * 1024)()
    passed, not_covered = 0, []

    def bytes_of(n):
        return None if n < 0 else bytes(out[:n]).hex()

    def ok(name, got, want):
        nonlocal passed
        if got != want:
            sys.exit(f"FAIL {name}\n  got  {got}\n  want {want}")
        passed += 1

    def size(n):
        return c.c_size_t(n)

    def telemetry(boot, records):
        keep, rs = [], (Record * len(records))()
        for r, j in zip(rs, records):
            vs = (Value * max(1, len(j["values"])))()
            # The order of the contract: by length, then by bytes.
            for v, (k, x) in zip(vs, sorted(j["values"].items(), key=lambda e: (len(e[0]), e[0]))):
                v.channel = k.encode()
                if isinstance(x, bool):
                    v.type, v.i = BOOL, x
                elif isinstance(x, int):
                    v.type, v.i = INT, x
                elif isinstance(x, float):
                    v.type, v.f = FLOAT, x
                else:
                    v.type, v.text = TEXT, x.encode()
            keep.append(vs)
            r.seq, r.age_s, r.values, r.count = j["seq"], j["age_s"], vs, len(j["values"])
        return bytes_of(lib.dc_encode_telemetry(out, size(1024), boot, rs, size(len(records))))

    def hello(j):
        h = Hello(fw_version=j["fw_version"].encode(), fw_sequence=j["fw_sequence"],
                  boot=j["boot"], reset=j["reset_reason"], config_version=j["config_version"],
                  has_uptime="uptime_s" in j, uptime_s=j.get("uptime_s", 0))
        h.enrolment_id[:] = bytes.fromhex(j["enrolment_id_hex"])
        h.class_id[:] = bytes.fromhex(j["class_id_hex"])
        h.fw_digest[:] = bytes.fromhex(j["fw_digest_hex"])
        return bytes_of(lib.dc_encode_hello(out, size(1024), c.byref(h)))

    def decode(message, data):
        """Returns the content as in the vectors, or None if the decoder refuses the message."""
        n = size(len(data))
        if message == "hello-answer":
            a = HelloAnswer()
            if not lib.dc_decode_hello_answer(data, n, c.byref(a)):
                return None
            r = {"server_time": a.time} if a.has_time else {}
            return {**r, **({"telemetry_interval_s": a.interval_s} if a.has_interval else {})}
        if message == "config":
            f = Config()
            if not lib.dc_decode_config(data, n, c.byref(f)):
                return None
            return {"version": f.version,
                    "content_hex": bytes(f.content[:f.content_len]).hex()}
        m = Command()
        if not lib.dc_decode_command(data, n, c.byref(m)):
            return None
        return {"command": m.command, "seconds": m.seconds}

    def product(data):
        s = c.c_uint32(7)
        r = lib.dc_product_config(data, size(len(data)), c.byref(s))
        return r, s.value

    for v in vectors["valid"]:
        name, m, j, want = v["name"], v["message"], v["content"], v["cbor_hex"]
        data = bytes.fromhex(want)
        ok(name + " (well formed)", lib.dc_well_formed(data, size(len(data))), True)
        if m == "hello":
            ok(name, hello(j), want)
        elif m == "telemetry":
            got = telemetry(j["boot"], j["records"])
            if "device_time" in j:
                # The sample does not send the optional key 2. The rest must be the same.
                time = "02" + "1a" + j["device_time"].to_bytes(4, "big").hex()
                want = want.replace("a3", "a2", 1).replace(time, "", 1)
            ok(name, got, want)
        elif m == "state":
            d = bytes.fromhex(j.get("detail_hex", ""))
            ok(name, bytes_of(lib.dc_encode_state(out, size(1024), j["boot"], j["seq"], j["code"],
                                                  d, size(len(d)))), want)
        elif m == "config-answer":
            ok(name, bytes_of(lib.dc_encode_config_answer(
                out, size(1024), c.c_uint64(j["version"]), j.get("reason", 0))), want)
        elif m == "config":
            got = decode(m, data)
            ok(name, got, {k: j[k] for k in ("version", "content_hex")})
            ok(name + " (product)", product(bytes.fromhex(got["content_hex"])), (0, 60))
        elif m == "command":
            ok(name, decode(m, data), {"seconds": 30, **j})
        else:
            ok(name, decode(m, data), j)

    for v in vectors["also_valid_for_a_receiver"]:
        data = bytes.fromhex(v["cbor_hex"])
        ok(v["name"], lib.dc_well_formed(data, size(len(data))), True)

    # The device sends the messages of this list. It decodes only answers, configurations and
    # commands. The faults in the encoding are checked with the rules that all decoders share.
    encoding = {"indefinite-map", "duplicate-key", "descending-keys", "trailing-byte",
                "long-integer", "long-key", "text-key"}
    for v in vectors["invalid"]:
        data = bytes.fromhex(v["cbor_hex"])
        if v["message"] in ("command", "config", "hello-answer"):
            ok(v["name"], decode(v["message"], data), None)
        elif v["name"] in encoding:
            ok(v["name"], lib.dc_well_formed(data, size(len(data))), False)
        else:
            not_covered.append(v["name"])
    # What the encoder itself must refuse, the same faults as in the list.
    one = [{"seq": 1, "age_s": 0, "values": {"t": 1.5}}]
    for name, records in {
        "no value": [{**one[0], "values": {}}], "no record": [],
        "not a number": [{**one[0], "values": {"t": float("nan")}}],
        "infinite": [{**one[0], "values": {"t": float("inf")}}],
        "capital": [{**one[0], "values": {"T": 1}}],
        "long name": [{**one[0], "values": {"a" * 13: 1}}],
        "long text": [{**one[0], "values": {"a": "x" * 33}}],
        "same number": one + one, "number 0": [{**one[0], "seq": 0}],
    }.items():
        ok("refuse " + name, telemetry(1, records), None)
    base = next(v["content"] for v in vectors["valid"] if v["message"] == "hello")
    for change in ({"reset_reason": 9}, {"fw_version": ""}, {"fw_version": "1" * 41}):
        ok(f"refuse {change}", hello({**base, **change}), None)
    ok("reset 255", hello({**base, "reset_reason": RESET_UNKNOWN}) is not None, True)
    for text in ("a0", "a10201", "a2010102", "a1011801"):
        ok("refuse command " + text, decode("command", bytes.fromhex(text)), None)
    for text in ("a0", "a10101", "a10240", "a201010261", "a201010242a0"):
        ok("refuse config " + text, decode("config", bytes.fromhex(text)), None)
    ok("empty answer", decode("hello-answer", b"\xa0"), {})
    # Configuration of this product. A rejection keeps the previous interval (7).
    key = "6a" + b"interval_s".hex()
    for text, want in {"a0": (0, 60), "a1" + key + "0f": (0, 15), "a1" + key + "0e": (-3, 7),
                       "a1" + key + "1a00015180": (0, 86400), "a1" + key + "1a00015181": (-3, 7),
                       "a1" + key + "f5": (-3, 7), "a10105": (-2, 7), "a1616105": (-2, 7),
                       "a2" + key + "183c616101": (-2, 7), "a1" + key: (-1, 7), "": (-1, 7),
                       "80": (-1, 7), "a000": (-1, 7)}.items():
        ok("product " + text, product(bytes.fromhex(text)), want)
    if len(sys.argv) > 2:
        with open(sys.argv[2]) as f:
            for v in json.load(f)["vectors"]:
                j, r = json.loads(v["json"]), product(bytes.fromhex(v["cbor_hex"]))[0]
                want = 0 if set(j) <= {"interval_s"} else -2
                ok("content " + v["json"], r, want)

    with open(tmp.name + "/fuzz.c", "w") as f:
        f.write(FUZZ)
    subprocess.run([CC, *flags, "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-o", tmp.name + "/fuzz", tmp.name + "/fuzz.c", SRC + "/contract.c"], check=True)
    rng = random.Random(1)
    seeds = [bytes.fromhex(v["cbor_hex"]) for k in ("valid", "also_valid_for_a_receiver", "invalid")
             for v in vectors[k]]
    lines = []
    for _ in range(200000):
        b = bytearray(rng.choice(seeds))
        for _ in range(rng.randint(1, 4)):
            what, at = rng.randrange(4), rng.randrange(len(b)) if b else 0
            if what == 0 and b:
                b[at] = rng.randrange(256)
            elif what == 1:
                b.insert(at, rng.choice((0x1b, 0xbb, 0x9b, 0x5b, 0xff, 0xa1, 0x80, rng.randrange(256))))
            elif what == 2 and b:
                del b[at]
            else:
                b = b[:at]
        lines.append(b.hex())
    r = subprocess.run([tmp.name + "/fuzz"], input="\n".join(lines) + "\n", text=True,
                       capture_output=True)
    if r.returncode != 0:
        sys.exit("FAIL sanitizer\n" + r.stderr[:3000])
    print(f"PASS {passed} checks, {r.stdout.strip()} changed messages with the sanitizers")
    print("Not decoded by a device, not checked: " + ", ".join(not_covered))


if __name__ == "__main__":
    main()
