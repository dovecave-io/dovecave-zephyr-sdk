#!/usr/bin/env python3
"""Checks src/api_codec.c and scripts/description.py against the vectors of Dovecave.

    tests/api/codec_test.py

Compiles the codec for the host (CC, default cc) with the address and undefined behaviour sanitizers.
The entries are the ones of documents.json. Each valid content is decoded and encoded again and must
give the same bytes. Each invalid one is refused. Random changes of the contents follow.
"""
import json
import os
import pathlib
import random
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import description  # noqa: E402

TYPES = {"integer": 1, "decimal": 2, "yes/no": 3, "text": 4, "choice": 5}

MAIN = r"""
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "api_codec.h"
%s
static void values(void)
{
	/* Values that only the application can give. */
	static const struct dc_api_field decimal = {.least = -4000, .largest = 12500, .has = 0xffff,
						    .type = 2, .decimals = 2, .size = 8};
	const struct dc_api_entry e = {.fields = &decimal, .values_size = 8, .count = 1};
	static const struct { double v; int len; int scaled; } d[] = {
		{21.3, 5, 2130}, {21.304999, 5, 2130}, {21.305001, 5, 2131}, {1.15, 4, 115},
		{-40, 5, -4000}, {-40.004, 5, -4000}, {-40.006, -1, 0}, {125.01, -1, 0},
		{-0.001, 3, 0}, {NAN, -1, 0}, {INFINITY, -1, 0}, {-INFINITY, -1, 0}, {1e300, -1, 0}};
	uint8_t out[16];

	for (size_t i = 0; i < sizeof(d) / sizeof(d[0]); i++) {
		double back = 0;
		int n = dc_api_encode(&e, &d[i].v, out, sizeof(out));

		if (n != d[i].len || (n > 0 && (!dc_api_decode(&e, out, n, &back) ||
						back != d[i].scaled / 100.0))) {
			printf("decimal %%zu: %%d %%g\n", i, n, back);
			exit(1);
		}
		for (int cap = 0; cap < n; cap++) {
			uint8_t *small = malloc(cap ? cap : 1);
			if (dc_api_encode(&e, &d[i].v, small, cap) != DC_API_NO_SPACE) exit(2);
			free(small);
		}
	}
	/* A text of the application without its end, and a choice that is not in the list. */
	static const struct dc_api_field text = {.least = 1, .largest = 3, .has = 0xffff, .type = 4};
	const struct dc_api_entry t = {.fields = &text, .values_size = 4, .count = 1};
	char *s = malloc(4);
	memcpy(s, "abcd", 4);
	if (dc_api_encode(&t, s, out, sizeof(out)) != -1) exit(3);
	memcpy(s, "abc", 4);
	if (dc_api_encode(&t, s, out, sizeof(out)) != 6) exit(4);
	memcpy(s, "", 1);
	if (dc_api_encode(&t, s, out, sizeof(out)) != -1) exit(5);
	free(s);
	for (int size = 1; size <= 4; size *= 2) {
		const struct dc_api_field choice = {.largest = 2, .has = 0xffff, .type = 5, .size = size};
		const struct dc_api_entry c = {.fields = &choice, .values_size = size, .count = 1};
		uint32_t v = 2, back = 9;
		uint8_t want = 2;

		if (dc_api_encode(&c, &v, out, sizeof(out)) != 3 || out[2] != want) exit(6);
		if (!dc_api_decode(&c, out, 3, &back) || (uint8_t)back != want) exit(7);
		v = 3;
		if (dc_api_encode(&c, &v, out, sizeof(out)) != -1) exit(8);
	}
}
int main(void)
{
	char line[4096];

	values();
	while (fgets(line, sizeof(line), stdin)) {
		char *hex = strchr(line, ' ') + 1;
		const struct dc_api_entry *e = &entries[atoi(line)];
		size_t len = strcspn(hex, "\n") / 2;
		/* Exact sizes: the sanitizer sees an overrun. */
		uint8_t *data = malloc(len ? len : 1), *v = malloc(e->values_size ? e->values_size : 1);
		uint8_t out[1024];

		for (size_t i = 0; i < len; i++) { unsigned b; sscanf(hex + 2 * i, "%%2x", &b); data[i] = b; }
		if (!dc_api_decode(e, data, len, v)) {
			puts("refused");
		} else {
			int n = dc_api_encode(e, v, out, sizeof(out));
			for (int i = 0; i < n; i++) printf("%%02x", out[i]);
			puts(n < 0 ? "no encoding" : "");
		}
		free(data); free(v);
	}
	return 0;
}
"""


def tables(entries):
    """The entries as the macros of dovecave/api.h write them, with another order of the values."""
    fields, heads = "", []
    for n, e in enumerate(entries):
        at, rows = 0, []
        for f in e["fields"]:
            kind = TYPES[f["type"]]
            least, largest = (
                next((f[k + s] for s in ("", "_bytes", "_scaled") if k + s in f), 0)
                for k in ("least", "largest"))
            size = {1: 8, 2: 8, 3: 1, 4: largest + 1, 5: 1}[kind]
            has = "0xffff" if f["required"] else str(at + size)
            largest = len(f["choices"]) - 1 if kind == 5 else largest
            rows.append(f"{{.least = {least}LL, .largest = {largest}LL, .offset = {at}, "
                        f".has = {has}, .type = {kind}, .decimals = {f.get('decimals', 0)}, "
                        f".size = {min(size, 255)}}}")
            at += size + 1
        fields += f"static const struct dc_api_field f{n}[] = {{{', '.join(rows) or '{0}'}}};\n"
        heads.append(f"{{.fields = f{n}, .values_size = {at}, .count = {len(rows)}}}")
    return fields + f"static const struct dc_api_entry entries[] = {{{', '.join(heads)}}};\n"


def codec(work, entries, contents):
    (work / "main.c").write_text(MAIN % tables(entries))
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    f"-I{ROOT}/src", f"-I{ROOT}/include", str(work / "main.c"),
                    str(ROOT / "src/api_codec.c"), "-lm", "-o", str(work / "codec")], check=True)

    def run(lines):
        text = "".join(f"{n} {h}\n" for n, h in lines)
        r = subprocess.run([str(work / "codec")], input=text, capture_output=True, text=True)
        assert r.returncode == 0, f"exit code {r.returncode}\n{r.stdout[-500:]}\n{r.stderr[-3000:]}"
        out = r.stdout.splitlines()
        assert len(out) == len(lines)
        return out

    label = {("message" if e["direction"] == "message" else e["method"]) + " /" + e["address"]: n
             for n, e in enumerate(entries)}
    valid = [(label[v["entry"]], v["cbor_hex"]) for v in contents["valid"]]
    for (_, want), got in zip(valid, run(valid)):
        assert got == want, f"{want} became {got}"
    invalid = [(label[v["entry"]], v["cbor_hex"]) for v in contents["invalid_cbor"]]
    for v, got in zip(contents["invalid_cbor"], run(invalid)):
        assert got == "refused", v
    # A content that the decoder accepts has one encoding: the encoder gives the same bytes.
    rng, lines = random.Random(1), []
    for _ in range(200000):
        n, h = rng.choice(valid)
        b = bytearray.fromhex(h)
        for _ in range(rng.randint(1, 3)):
            at = rng.randrange(len(b) + 1)
            what = rng.randrange(3)
            if what == 0:
                b[at:at] = bytes([rng.randrange(256)])
            elif what == 1:
                del b[at:at + 1]
            elif at < len(b):
                b[at] = rng.randrange(256)
        lines.append((n, b.hex()))
    accepted = 0
    for (_, h), got in zip(lines, run(lines)):
        assert got in ("refused", h), f"{h} became {got}"
        accepted += got == h
    assert accepted > 100
    print(f"codec: {len(valid)} valid, {len(invalid)} invalid contents, {len(lines)} changed ones, "
          f"{accepted} of them valid")


def sections(documents, faults):
    want = next(v["cbor_hex"] for v in documents["valid"] if v["name"] == "example")
    data = description.section(HERE / "vectors/example.elf")

    def read(raw):
        version, entries = description.parse(raw)
        description.check(version, entries)
        return description.document(version, entries).hex()

    assert read(data) == want
    assert read(b"\0" * 7 + data + b"\0" * 9) == want
    for v in faults["invalid"]:
        raw, new = bytearray(data), bytes.fromhex(v["bytes_hex"])
        raw[v["at"]:v["at"] + len(new)] = new
        try:
            read(bytes(raw))
        except description.Fault:
            continue
        raise AssertionError(f"accepted: {v['name']}, {v['why']}")
    print(f"description: the example and {len(faults['invalid'])} faults")


def main():
    load = lambda name: json.loads((HERE / "vectors" / name).read_text())  # noqa: E731
    documents = load("documents.json")
    entries = next(v["entries"] for v in documents["valid"] if v["name"] == "example")
    with tempfile.TemporaryDirectory() as work:
        codec(pathlib.Path(work), entries, load("contents.json"))
    sections(documents, load("sections.json"))


if __name__ == "__main__":
    main()
