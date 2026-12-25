#!/usr/bin/env python3
"""Runs the crashes of src/main.c in QEMU (mps2-an521, Cortex-M33) and checks the reports.

A crash resets the simulated computer. The next start stores the report, and the program prints
its bytes. This script decodes them and looks up the addresses in the ELF file.

Usage: run.py <zephyr.elf> <prefix of the binutils>
Exit code 0 if every report is right.
"""
import subprocess
import sys
import threading

VICTIM, INTERRUPT, INCOMPLETE, NO_LR = "victim", 1, 2, 4
READ = ["read_register", "read_channel", "read_all"]
# reason, thread, flags, first functions, code
EXPECTED = {
    "undefined": (36, VICTIM, 0, [*READ, "victim", "z_thread_entry"], None),
    "assertion": (4, VICTIM, 0, ["assert_post_action", "check_range", "open_valve", "victim",
                                 "z_thread_entry"], None),
    "oops": (3, VICTIM, 0, ["give_up", "check_state", "victim", "z_thread_entry"], None),
    "oops-at-end": (3, VICTIM, 0, ["give_up_at_end", "check_state_at_end", "victim",
                                   "z_thread_entry"], None),
    "overflow-large": (2, VICTIM, 0, [*["parse_large"] * 10, "victim", "z_thread_entry"], None),
    "overflow-wide": (2, VICTIM, 0, [*["parse_wide"] * 7, "victim", "z_thread_entry"], None),
    # The CPU has no place for the registers.
    "overflow-small": (2, VICTIM, INCOMPLETE, [], None),
    # A stack frame above 1024 bytes.
    "large-frame": (36, VICTIM, 0, [*READ, "format_page", "victim", "z_thread_entry"], None),
    "null-call": (35, VICTIM, 0, [None, "call_handler", "victim", "z_thread_entry"], None),
    "bad-write": (19, VICTIM, 0, ["write_value", "victim", "z_thread_entry"], None),
    "interrupt-undefined": (36, VICTIM, INTERRUPT, [*READ, "undefined_expiry"], None),
    "interrupt-oops": (3, VICTIM, INTERRUPT, ["give_up", "check_state", "oops_expiry"], None),
    "rust-panic": (4, "courier", INCOMPLETE, ["courier_port_fatal"], 1),
    "courier-thread": (36, "courier", 0, [*READ, "on_state"], None),
    "bluetooth-rx": (36, "BT RX WQ", 0, [*READ, "on_connected"], None),
    "data-in-lr": (36, VICTIM, NO_LR, ["multiply", "encrypt", "victim", "z_thread_entry"], None),
    "walk-fault": (36, VICTIM, INCOMPLETE, [], None),
}


def decode(b):
    """Deterministic CBOR with the types of the messages."""
    major, n, b = b[0] >> 5, b[0] & 31, b[1:]
    if n >= 24:
        size = 1 << (n - 24)
        n, b = int.from_bytes(b[:size], "big"), b[size:]
    if major == 0:
        return n, b
    if major in (2, 3):
        return (b[:n] if major == 2 else b[:n].decode("ascii")), b[n:]
    items = []
    for _ in range(n * (2 if major == 5 else 1)):
        item, b = decode(b)
        items.append(item)
    return (dict(zip(items[::2], items[1::2])) if major == 5 else items), b


def message(text):
    value, rest = decode(bytes.fromhex(text))
    assert not rest
    return value


class Elf:
    def __init__(self, path, prefix):
        self.path, self.prefix = path, prefix

    def tool(self, name, *args):
        return subprocess.run([self.prefix + name, *args], check=True, capture_output=True,
                              text=True).stdout

    def symbol(self, part):
        lines = [x.split() for x in self.tool("nm", self.path).splitlines()]
        return next(int(x[0], 16) for x in lines if x[-1].endswith(part))

    def function(self, address):
        """The outermost function: the one with the frame, not an inlined one."""
        return self.tool("addr2line", "-f", "-i", "-C", "-e", self.path,
                         hex(address)).splitlines()[-2]

    def build_id(self):
        return self.tool("readelf", "-n", self.path).split("Build ID: ")[1].split()[0]


def check(elf, name, report, log):
    reason, thread, flags, functions, code = EXPECTED[name]
    trace = report.get(9, [])
    found = [elf.function(a if i == 0 else a - 1) for i, a in enumerate(trace)]
    print(f"{name}: reason {report[6]}, thread {report[8]}, flags {report.get(11, 0)}, "
          f"{len(trace)} addresses\n    {' < '.join(found)}")
    assert report[1] == 1 and report[5] == 1, report
    assert report[3].hex() == elf.build_id()
    assert report[4] == "2.1.0-qemu+0", report[4]
    assert report[6] == reason, "reason"
    assert report[8] == thread, "thread"
    assert report.get(12) == code, "code"
    assert report.get(11, 0) == flags, "flags"
    assert len(found) >= len(functions), "too few addresses"
    if not functions:
        assert not trace, "a trace without registers"
    for expected, function in zip(functions, found):
        assert expected in (None, function), f"{function}, not {expected}"
    if name == "null-call":
        assert trace[0] == 0
    # The registers are absent only without a frame.
    assert (10 in report) == (name != "overflow-small"), "registers"
    if 10 in report:
        # After svc the saved address is behind the instruction.
        if trace:
            assert (report[10][0] & ~1) - trace[0] in (0, 2), "PC"
        assert 0x38000000 <= report[10][2] <= 0x383FF000, "SP"
        lr = report[10][1]
        assert (lr == 0) == bool(flags & NO_LR), f"LR {lr:#x}"
    assert report[14] == 1
    lines = log[8].splitlines()
    print(f"    log: {lines}")
    # The second fault resets the device before the logging writes its last messages.
    if name == "walk-fault":
        return
    assert log[2] == report[2] and log[3] == report[3] and log[5] == 1
    assert any(x.endswith(f"W trace_test: before {name}") for x in lines), "last line"
    assert any(x.endswith("E trace_test: data") for x in lines)
    assert not any("not recorded" in x or "de ad" in x or " os: " in x for x in lines)


def main(path, prefix):
    elf = Elf(path, prefix)
    # The last argument writes the address of the Rust function into the RAM at each reset.
    args = ["qemu-system-arm", "-machine", "mps2-an521", "-nographic",
            "-serial", "mon:stdio", "-kernel", path, "-device",
            f"loader,addr={elf.symbol('rust_panic_address'):#x},data-len=4,"
            f"data={elf.symbol('9panicking5panic') | 1:#x}"]
    qemu = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace")
    timer = threading.Timer(120, qemu.kill)
    timer.start()
    name, report, stacks, reports, failures = None, None, {}, {}, 0
    for line in qemu.stdout:
        print(f"  | {line.rstrip()}")
        word, _, rest = line.strip().partition(" ")
        if word == "@crash":
            name = rest
        elif word == "@report":
            report = message(rest) if rest else None
        elif word == "@log":
            try:
                assert report, "no report"
                check(elf, name, report, message(rest) if rest else {8: ""})
            except (AssertionError, KeyError) as e:
                failures += 1
                print(f"FAIL {name}: {e!r}")
            reports[name] = report
        elif word == "@stack":
            thread, used, _, size = rest.rsplit(" ", 3)
            stacks[thread] = max(stacks.get(thread, (0,)), (int(used), int(size)))
        elif word == "@end":
            break
    timer.cancel()
    qemu.kill()
    missing = EXPECTED.keys() - reports.keys()
    ids = {x[2] for x in reports.values() if x}
    print(f"stack use: {stacks}")
    print(f"{len(reports)} reports, {failures} failures, missing: {sorted(missing)}")
    return failures != 0 or bool(missing) or len(ids) != len(reports)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]))
