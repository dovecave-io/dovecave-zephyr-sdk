#!/usr/bin/env python3
"""Reports over many resets, for the complete stack without a radio: each life of the device is a
process. The program of the test answers in the place of a server.

Usage: run.py <zephyr.exe> [test...]
"""
import concurrent.futures
import os
import random
import shutil
import subprocess
import sys
import tempfile

EXE = sys.argv[1]
REGION, REGION_SIZE = 0x110000, 0x1000
BUILD = "f29ed50fc0bb7c653347a8024eff03813dd50b19"
TRACE = [0x1056, 0x106A, 0x1090, 0x10A2]
HOUR = 3600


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


class Message:
    def __init__(self, result, second, path, payload):
        self.result, self.second, self.path = int(result), int(second), path
        assert len(payload) <= 960
        self.raw = payload
        self.map, rest = decode(bytes.fromhex(payload))
        assert not rest


class Life:
    def __init__(self, text):
        self.text = text
        lines = [x.split() for x in text.splitlines()]
        self.sent = [Message(*x[1:]) for x in lines if x[:1] == ["send"]]
        self.steps = [(x[1], int(x[2])) for x in lines if x[:1] == ["step"]]
        self.states = [tuple(map(int, x[1:])) for x in lines if x[:1] == ["state"]]
        self.written = next((int(x[1]) for x in lines if x[:1] == ["written"]), None)
        self.cut = ["cut"] in lines

    def result(self, step):
        return dict(self.steps)[step]


class Device:
    def __init__(self, base=None):
        self.folder = tempfile.mkdtemp(prefix="courier-diag-", dir=WORK)
        self.flash = f"{self.folder}/flash.bin"
        if base:
            shutil.copyfile(base.flash, self.flash)

    def life(self, *steps, cause=None):
        """Runs until the end of the steps, a reset or the loss of power."""
        args = [EXE, f"-flash={self.flash}"] + ([f"-reset_cause={cause}"] if cause else [])
        out = subprocess.run([*args, "-testargs", *steps], capture_output=True, timeout=300,
                             cwd=self.folder).stdout.decode(errors="replace")
        life = Life(out)
        crashed = any(s.startswith("crash") for s in steps)
        assert life.written is not None or life.cut or crashed, out[-1500:]
        assert not (crashed and life.written is not None), "no reset after the crash"
        return life

    def region(self, data=None):
        with open(self.flash, "r+b") as f:
            f.seek(REGION)
            if data is None:
                return f.read(REGION_SIZE)
            f.write(data)


def check_report(messages, kind=1, cause=1, reason=3, parts=None, dropped=None, thread="life ?"):
    """The messages of one report: the crash message first, then the log in its order."""
    assert messages, "no message"
    first = messages[0].map
    logs = messages
    if cause == 1:
        assert messages[0].path == "diag/crash"
        assert first[5] == kind and first[1] == 1, first
        assert first.get(13) == dropped, first
        logs = messages[1:]
        assert first.get(14, 0) == len(logs), (first, len(logs))
        if kind == 1:
            assert first[6] == reason and first[8] == thread and first[9] == TRACE, first
        else:
            assert not {6, 7, 8, 9, 10} & first.keys()
    assert first[3].hex() == BUILD and first[4] == "3.0.1+0", first
    if parts is not None:
        assert len(logs) == parts, len(logs)
    text = ""
    for i, m in enumerate(logs):
        assert m.path == "diag/log" and m.map[2] == first[2] and m.map[5] == cause
        assert (m.map[6], m.map[7]) == (i, len(logs)) and 1 <= len(m.map[8]) <= 384
        assert m.map[8][-1] == "\n"
        text += m.map[8]
    return text


def test_once():
    d = Device()
    d.life("start", "log=3", "crash=oops")
    a = d.life("answers=2.04", "start", "sleep=5", "status")
    text = check_report(a.sent, parts=1)
    assert [x for x in text.splitlines() if "line" in x][-1].endswith(
        "W life: line 2 of the test with some more text"), text
    assert a.states == [(0, 0, 3, 1)], a.states
    assert not d.life("answers=2.04", "start", "sleep=9999").sent


def test_large_log():
    d = Device()
    d.life("start", "log=200", "crash=oops")
    a = d.life("answers=2.04", "start", "sleep=9")
    text = check_report(a.sent, parts=8)
    lines = [int(x.split("line ")[1].split()[0]) for x in text.splitlines() if "line" in x]
    print(f"  {len(text)} bytes, lines {lines[0]} to {lines[-1]}, parts "
          f"{[len(m.map[8]) for m in a.sent[1:]]}")
    assert lines == list(range(lines[0], 200)), "a gap"


def test_refused():
    """A server without this resource answers 4.04. It gets one message."""
    d = Device()
    d.life("start", "log=50", "crash=oops")
    a = d.life("answers=4.04", "start", "sleep=20000", "status")
    assert len(a.sent) == 1 and a.states == [(0, 0, 4, 1)], (len(a.sent), a.states)
    assert not d.life("answers=2.04", "start", "sleep=20000").sent


def test_retry():
    for answer in ("5.03", "4.29", "none"):
        d = Device()
        d.life("start", "crash=oops")
        a = d.life(f"answers={answer}", "start", "sleep=30000", "status")
        times = [m.second for m in a.sent]
        assert len(times) == 3 and len({m.raw for m in a.sent}) == 1, times
        assert all(abs(y - x - HOUR) < 5 for x, y in zip(times, times[1:])), times
        assert a.states == [(0, 0, 4, 1)]
    d = Device()
    d.life("start", "log=1", "crash=oops")
    a = d.life("answers=5.03,2.04", "start", "sleep=9999")
    assert a.sent[0].raw == a.sent[1].raw
    check_report(a.sent[1:], parts=1)


def test_no_gateway():
    """The device starts again and again. Its message stays in the queue and has no copy there."""
    d = Device()
    d.life("start", "crash=oops")
    sent = []
    for i in range(60):
        sent += d.life("real", "start", "sleep=5").sent
        assert Device(d).life("start", "fill").result("fill") >= 7, i
    # A restart counts as up to four hours for the lifetime of 72 hours in the queue.
    print(f"  60 restarts, {len(sent)} messages")
    assert 2 <= len(sent) <= 3 and len({m.raw for m in sent}) == 1, len(sent)
    # An answer that a reset lost costs an attempt. After the third one the report ends.
    d = Device()
    d.life("start", "crash=oops")
    assert [len(d.life("start", "sleep=5").sent) for _ in range(4)] == [1, 1, 1, 0]
    assert d.life("start", "sleep=4000", "status").states == [(0, 0, 4, 1)]


def test_lifetime():
    """Nobody takes the message in its lifetime. The device keeps its count over a restart."""
    d = Device()
    d.life("start", "crash=oops")
    a = d.life("real", "start", "sleep=600000")
    b = d.life("real", "start", "sleep=600000", "status")
    times = [m.second // HOUR for m in a.sent + b.sent]
    print(f"  attempts at the hours {times}")
    assert len(times) == 3 and b.states == [(0, 0, 4, 1)], (times, b.states)


def test_hourly_crash_without_gateway():
    """One crash per hour, and nobody takes a message. The places of the queue belong to the
    application, except one."""
    d = Device()
    free, reports = [], set()
    for _ in range(40):
        a = d.life("real", "start", "sleep=3660", "crash=oops")
        reports |= {m.map[2] for m in a.sent if m.result == 0}
        free.append(Device(d).life("start", "fill").result("fill"))
    print(f"  {len(reports)} reports, free places {free}")
    assert min(free) >= 7, free


def test_kinds():
    d = Device()
    for cause, kind in (("watchdog", 2), ("lockup", 3)):
        d.life("start", "sleep=1")
        a = d.life("answers=2.04", "start", "sleep=2", cause=cause)
        check_report(a.sent, kind=kind, parts=0)
    d = Device()
    d.life("start", "crash=assert")
    check_report(d.life("answers=2.04", "start", "sleep=2", cause="watchdog").sent, reason=4)
    d.life("start", "crash=fatal")
    a = d.life("answers=2.04", "start", "sleep=2")
    check_report(a.sent, reason=4)
    assert a.sent[0].map[12] == 2
    d.life("start", "crash=interrupt")
    a = d.life("answers=2.04", "start", "sleep=2")
    assert a.sent[0].map[11] == 1 and a.sent[0].map[6] == 4, a.sent[0].map
    # The second error of the same start is no other crash.
    d.life("start", "crash=twice")
    check_report(d.life("answers=2.04", "start", "sleep=2").sent, reason=3)
    # Before Courier runs, over several starts.
    d = Device()
    d.life("crash=oops")
    d.life("crash=assert")
    check_report(d.life("answers=2.04", "start", "sleep=2").sent, reason=3, dropped=1)


def test_trial():
    """The watchdog after a trial of a new image: MCUboot restored the old one."""
    for image, cause, known in (("own", "watchdog", False), ("own", "lockup", False),
                                ("other", "watchdog", True)):
        d = Device()
        d.life("start", f"trial={image}")
        a = d.life("answers=2.04", "start", "sleep=2", cause=cause)
        first = a.sent[0].map
        if known:
            check_report(a.sent, kind=2, parts=0)
        else:
            assert (first[3], first[4]) == (bytes(8), "unknown"), first
            # The next one is of this image.
            a = d.life("answers=2.04", "start", "sleep=2", cause=cause)
            check_report(a.sent, kind=a.sent[0].map[5], parts=0)
    # A crash has the image in its record.
    d = Device()
    d.life("start", "trial=own", "crash=oops")
    check_report(d.life("answers=2.04", "start", "sleep=2", cause="watchdog").sent)


def test_fifty_without_gateway():
    """Crashes directly after the start. The messages go into the queue of Courier."""
    d = Device()
    d.life("start")
    sent = []
    for i in range(50):
        a = d.life("real", "start", "crash=oops")
        sent += a.sent
        if i == 5:
            assert Device(d).life("start", "fill").result("fill") == 7
    # A restart counts as up to four hours for the lifetime of 72 hours in the queue.
    assert len({m.map[2] for m in sent}) == 1, "one report"
    print(f"  {len(sent)} messages")
    assert 1 <= len(sent) <= 3, len(sent)
    assert all(m.result == 0 for m in sent)
    # The first crash and the last one: 49 counted, one waits in the region.
    a = d.life("real", "start", "status")
    assert a.states[0][0] == 49, a.states
    # Later the server is there.
    d.life("answers=2.04", "start", "sleep=600000")
    d.life("start", "crash=oops")
    a = d.life("answers=2.04", "start", "sleep=5")
    check_report(a.sent, dropped=49)


def test_fifty_with_server():
    d = Device()
    d.life("start")
    sent = []
    for i in range(50):
        sent += d.life("answers=2.04", "start", "sleep=3", "crash=oops").sent
    crashes = [m for m in sent if m.path == "diag/crash"]
    assert len({m.map[2] for m in crashes}) == len(crashes) == 4, len(crashes)
    a = d.life("answers=2.04", "start", "sleep=5", "status", "sleep=4000", "status", "crash=oops")
    assert a.states == [(46, 0, 0, 1), (46, 0, 1, 1)], a.states
    check_report(d.life("answers=2.04", "start", "sleep=5").sent, dropped=46)


def test_switch():
    d = Device()
    d.life("start", "log=5", "crash=oops")
    a = d.life("start", "off", "status", "send-log", "request", "log=5")
    assert a.states == [(0, 0, 3, 0)], a.states
    assert a.result("off") == 0 and a.result("send-log") == -1 and a.result("request") == 404
    assert b"of the test" not in d.region(), "text in the RAM"
    d.life("start", "crash=oops")
    d.life("crash=oops")
    a = d.life("answers=2.04", "start", "sleep=9999", "status")
    assert not a.sent and a.states == [(0, 0, 4, 0)], a.states
    assert d.life("start", "on").result("on") == 0
    d.life("start", "crash=oops")
    check_report(d.life("answers=2.04", "start", "sleep=5").sent)
    # Its message is in the queue when the user switches the reports off: no new report before
    # that message is gone.
    d = Device()
    d.life("start", "crash=oops")
    a = d.life("real", "start", "sleep=5", "off", "on", "log=1", "sleep=1", "send-log", "crash=oops")
    assert len(a.sent) == 1 and a.result("send-log") == -16, a.steps
    a = d.life("real", "start", "sleep=5", "status")
    assert not a.sent and a.states == [(1, 0, 3, 1)], a.states
    assert Device(d).life("start", "fill").result("fill") == 7


def test_log():
    """The log without a crash: by the application and by a request of the server."""
    d = Device()
    a = d.life("answers=2.04", "start", "send-log", "request")
    assert a.result("send-log") == -61 and a.result("request") == 422, a.steps
    a = d.life("answers=2.04", "start", "log=40", "send-log", "sleep=9", "status")
    text = check_report(a.sent, cause=2)
    assert "line 0 of" in text and "line 39 of" in text and a.states == [(0, 0, 4, 1)]
    a = d.life("answers=2.04", "start", "log=9", "sleep=2", "request", "sleep=9")
    assert a.result("request") == 204, a.steps
    check_report(a.sent, cause=3)
    a = d.life("start", "log=9", "sleep=2", "send-log", "sleep=1", "request", "send-log")
    assert a.steps[-2:] == [("request", 503), ("send-log", -16)], a.steps


def test_full_queue():
    """Eight messages of the application wait. The report stays in its records."""
    d = Device()
    d.life("start", "log=200", "crash=oops")
    a = d.life("real", "start", "fill", "sleep=5")
    assert all(m.result in (0, -28) for m in a.sent)
    d = Device()
    a = d.life("start", "fill", "log=200", "crash=oops")
    assert a.result("fill") == 8
    a = d.life("real", "start", "sleep=5")
    b = d.life("real", "start", "sleep=2000", "status")
    assert not a.sent and not b.sent and b.states == [(0, 9, 3, 1)], b.states
    print(f"  {b.written} bytes written in 2000 s with a full queue")
    # Restarts with a full queue cost no attempt.
    for _ in range(4):
        a = d.life("real", "start", "sleep=5", "status")
        assert a.states == [(0, 9, 3, 1)], a.states
    a = d.life("answers=2.04", "start", "sleep=9")
    check_report(a.sent, parts=8)


def test_request_budget():
    """Each request writes the log to the flash. The credits limit them, and one stays for a
    crash."""
    d = Device()
    steps = [x for _ in range(30) for x in ("log=40", "sleep=2", "request", "sleep=20")]
    a = d.life("answers=2.04", "start", *steps, "status")
    results = [r for name, r in a.steps if name == "request"]
    print(f"  30 requests in 11 minutes: {results.count(204)} answered, {len(a.sent)} messages, "
          f"{a.written} bytes written")
    assert results == [204] * 3 + [429] * 27, results
    assert a.states == [(0, 0, 1, 1)], a.states
    d.life("start", "crash=oops")
    check_report(d.life("answers=2.04", "start", "sleep=9").sent)
    a = d.life("answers=2.04", "start", "sleep=7300", "log=1", "sleep=2", "request")
    assert a.result("request") == 204, a.steps


def cut_once(base, cut, lose_ram):
    d = Device(base)
    a = d.life(f"cut={cut}", "start", "sleep=2")
    assert a.cut
    if lose_ram:
        d.region(random.Random(cut).randbytes(REGION_SIZE))
    b = d.life("answers=2.04", "start", "sleep=9", "status")
    if b.sent:
        check_report(b.sent, parts=8)
    else:
        assert lose_ram, "the report is lost"
    # Nothing is left, and the device makes the next report.
    c = d.life("answers=2.04", "start", "log=1", "sleep=9", "crash=oops")
    assert not c.sent
    check_report(d.life("answers=2.04", "start", "sleep=9").sent, parts=1)
    shutil.rmtree(d.folder)
    return bool(b.sent)


def test_power_cuts():
    base = Device()
    base.life("start", "fill", "log=200", "crash=oops")
    total = Device(base).life("start", "sleep=2").written
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        for lose_ram in (False, True):
            jobs = [pool.submit(cut_once, base, c, lose_ram) for c in range(1, total, 16)]
            complete = sum(j.result() for j in jobs)
            print(f"  {len(jobs)} cuts in {total} bytes, RAM {'lost' if lose_ram else 'kept'}: "
                  f"{complete} complete reports, {len(jobs) - complete} absent")


def damaged(base, seed):
    r = random.Random(seed)
    d = Device(base)
    data = bytearray(d.region())
    if seed % 4 == 0:
        data = bytearray(r.randbytes(REGION_SIZE))
    else:
        for _ in range(1 << r.randrange(8)):
            data[r.randrange(512 if seed % 4 < 3 else REGION_SIZE)] = r.randrange(256)
    d.region(bytes(data))
    a = d.life("answers=2.04", "start", "log=3", "sleep=9", "status")
    for m in a.sent:
        assert m.map[1] == 1 and len(m.map[2]) == 8 and m.map[4] == "3.0.1+0"
    shutil.rmtree(d.folder)
    return len(a.sent) > 0


def test_damaged_region():
    """The RAM after a loss of power, or with single wrong bytes."""
    base = Device()
    base.life("start", "log=200", "crash=oops")
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        reports = sum(pool.map(lambda s: damaged(base, s), range(400)))
    print(f"  400 damaged regions, {reports} with a report")


def main():
    tests = {n[5:]: f for n, f in globals().items() if n.startswith("test_")}
    failures = 0
    for name in sys.argv[2:] or tests:
        try:
            tests[name]()
            print(f"ok {name}", flush=True)
        except Exception as e:  # noqa: BLE001, a failure of one test
            failures += 1
            print(f"FAIL {name}: {e!r}", flush=True)
    print(f"{failures} failures")
    return failures != 0


if __name__ == "__main__":
    JOBS = max(1, min(4, (os.cpu_count() or 1) // 2))
    with tempfile.TemporaryDirectory(prefix="courier-diag-") as WORK:
        sys.exit(main())
