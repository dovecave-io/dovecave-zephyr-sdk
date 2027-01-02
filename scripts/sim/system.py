#!/usr/bin/env python3
"""End-to-end tests of the samples without hardware. update_system.py describes the
simulation.

  dovecave   identifiers, message hello, measurements, restart with the next boot number, refused
             command and configuration, functions GET and PUT /led, message /temperature
  diagnostics  crash on command, report with log lines after the restart, request of the log,
             watchdog, switch of the user
  update     signed update, trial boot by MCUboot, confirmation, refusal of an older and of the
             same sequence number, update with a failed self test, return to the old image
  refusal    foreign signature, wrong content key (changed image), blocks changed on the radio
  trial      a new image that hangs or fails before the stack starts is reverted
  attack     image changed in the flash memory: before the activation and after it

Usage: system.py --build DIR [--port N] [--work DIR] SCENARIO
DIR is DOVECAVE_SDK_BUILD of scripts/build-sample.sh. Exit code 0 on success. Each scenario uses
10 TCP ports from N on. scripts/test-samples.sh builds everything and runs this program.
"""
import argparse
import asyncio
import os
import secrets
import time

from update_system import SESSION, SLOT0, UpdateSystem


def first_flash(image):
    """Flash memory as the manufacturer delivers it: an image in slot 0, the rest erased."""
    flash = bytearray(b"\xff" * 0x105000)
    flash[SLOT0:SLOT0 + len(image)] = image
    return bytes(flash)


async def dovecave(s):
    """The test server is no Dovecave: it answers every message with 2.05."""
    await s.start_network()
    await s.provision("dovecave-1")
    s.device.send(f"dovecave set {'a1' * 16} {'b2' * 16}")
    await s.device.expect("identifiers stored")
    await s.server.expect("to /dc/hello: ", timeout=120)
    await s.device.expect("Dovecave accepted the device", timeout=SESSION)
    await s.server.expect("to /dc/t: ", timeout=2 * SESSION)
    await s.device.expect("measurements stored", timeout=2 * SESSION)
    s.device.send("dovecave status")
    # The identifiers were set in the second start: the first one was for scripts/provision.py.
    await s.device.expect("identifiers yes, accepted by Dovecave yes, last answer to hello 2.05")
    await s.device.expect("boot 2, configuration 0, interval 60 s")
    s.ok("the server has the message hello and measurements")
    count = len(s.server.lines)
    s.server.send("/post dc/cmd x")
    s.server.send("/post dc/cfg x")
    await s.server.expect("response 4.00", start=count, timeout=2 * SESSION)
    s.ok("the device refuses a command that breaks the contract")
    # The API of the sample: {1: true, 2: 1} is {"on": true, "colour": "green"}.
    await s.server.expect("to /temperature: ", timeout=2 * SESSION)
    await s.device.expect("temperature: the server has the message", timeout=2 * SESSION)
    s.ok("the server has the message of the API")
    for line, answer in (("/put led cbor:a201f50201", "response 2.04"),
                         ("/get led", "response 2.05 cbor:a201f50201"),
                         ("/put led cbor:a201f50204", "response 4.00"),
                         ("/get led", "response 2.05 cbor:a201f50201"),
                         ("/put led cbor:a101f4", "response 2.04"),
                         ("/get led", "response 2.05 cbor:a201f40201")):
        count = len(s.server.lines)
        s.server.send(line)
        await s.server.expect(answer, start=count, timeout=2 * SESSION)
    assert s.device.times("light on, colour 1") == 1 and s.device.times("light off, colour 1") == 1
    s.ok("the functions of the API run once, a colour outside of the list changes nothing")
    await s.power_off()
    count = len(s.server.lines)
    await s.boot()
    await s.server.expect("to /dc/hello: ", start=count, timeout=2 * SESSION)
    s.device.send("dovecave status")
    await s.device.expect("identifiers yes")
    await s.device.expect("boot 3, configuration 0, interval 60 s")
    s.ok("after a restart the device has its identifiers and the next boot number")


async def diagnostics(s):
    await s.start_network()
    await s.provision("diagnostics-1")
    await s.server.expect("/version: 1.0.0", timeout=120)

    async def report(count, parts):
        """Waits until the server confirmed the report, and checks that it has it once."""
        await s.device.expect("diagnostics: the server has the report", timeout=6 * SESSION)
        lines = s.server.lines[count:]
        crashes = [x for x in lines if "to /diag/crash: " in x]
        assert len(crashes) == 1 and "1.0.0" in crashes[0], crashes
        # The server prints a payload as an escaped text.
        logs = [x for x in lines if "to /diag/log: " in x]
        assert len(logs) == parts, lines
        return crashes[0], "".join(logs)

    # Ten warnings: more than one message.
    for _ in range(10):
        s.device.send("crash watchdog")
        await asyncio.sleep(0.3)
    s.device.send("crash assert")
    await s.reset()
    count = len(s.server.lines)
    await s.boot()
    await s.device.expect("report of a crash, reason 4, thread shell_uart", timeout=10)
    await s.device.expect("diagnostics: addresses 0x1056 0x106a 0x1090 0x10a2", timeout=10)
    line, text = await report(count, 2)
    assert "shell_uart" in line
    assert text.count('W diagnostics: crash \\"watchdog\\" on command') == 10, text
    assert text.count('W diagnostics: crash \\"assert\\" on command') == 1, text
    s.ok("the server has the crash message and both log messages, each one once")

    await s.power_off()
    count = len(s.server.lines)
    await s.boot()
    await s.device.expect("client ready", timeout=10)
    s.device.send("report status")
    await s.device.expect("reports on, 0 messages wait, 3 more reports, 0 crashes without")
    s.device.send("crash watchdog")
    s.server.send("/post diag/log")
    await s.server.expect("response 2.04", start=count, timeout=2 * SESSION)
    await s.server.expect("to /diag/log: ", start=count, timeout=2 * SESSION)
    # A report that waits for its answer would take the place of the next one.
    await s.device.expect("diagnostics: the server has the report", timeout=2 * SESSION)
    assert not any("to /diag/crash" in x for x in s.server.lines[count:])
    s.ok("nothing arrives twice after a restart, the server gets the log on request")

    # native_sim has no watchdog. The option of the simulation gives the reset cause. The region of
    # the simulation keeps the log. The watchdog of nRF54L15 clears the RAM.
    await s.power_off()
    count = len(s.server.lines)
    await s.boot("-reset_cause=watchdog")
    await s.device.expect("report of a watchdog reset", timeout=10)
    await report(count, 1)
    s.ok("the server has the report of the watchdog reset")

    s.device.send("report off")
    s.device.send("crash oops")
    await s.reset()
    count = len(s.server.lines)
    await s.boot()
    await s.device.expect("client ready", timeout=10)
    await s.server.expect("/version: 1.0.0", start=count, timeout=2 * SESSION)
    s.device.send("report status")
    await s.device.expect("reports off, 0 messages wait")
    assert not any("/diag/" in x for x in s.server.lines[count:])
    s.ok("no report after the user switched the diagnostics off")


async def update(s):
    old_path, old = s.image("1.0.0")
    new_path, new = s.image("1.1.0")
    bad_path, bad = s.image("1.2.0")
    await s.start(first_flash(old))
    await s.device.expect("image version 1.0.0")

    s.server.send(f"/offer {s.release(new_path, 5)}")
    t = time.monotonic()
    await s.reset(300)
    s.ok(f"image of {len(new)} bytes loaded and verified, device reset "
         f"({time.monotonic() - t:.0f} s after the offer)")
    assert s.slot0(len(old)) == old
    text = await s.bootloader()
    assert "Jumping to the first image slot" in text and "Image version: v1.1.0" in text
    assert s.slot0(len(new)) == new
    s.ok("MCUboot verified the new image and swapped the slots")
    await s.boot()
    await s.device.expect("image version 1.1.0")
    await s.device.expect("self test of the new image passed (0)")
    line = await s.status("sequence 5", "state 6")
    assert "error" not in line
    s.ok("the new image confirmed itself, the server has the state Confirmed")

    count = len(s.server.lines)
    s.server.send(f"/offer {s.release(old_path, 4)}")
    await s.status("sequence 4", "state 8", "error -1", start=count)
    s.ok("an older sequence number is refused, although the signature is valid")
    # The same number with other content.
    count = len(s.server.lines)
    s.server.send(f"/offer {s.release(old_path, 5)}")
    await s.status("sequence 5", "state 8", "error -1", start=count)
    s.ok("the same sequence number with another image is refused")

    await s.power_off()
    text = await s.bootloader()
    assert "Image version: v1.1.0" in text and s.slot0(len(new)) == new
    await s.boot()
    s.ok("the confirmed image stays after a restart")

    s.server.send(f"/offer {s.release(bad_path, 6)}")
    await s.reset(400)
    assert "Image version: v1.2.0" in await s.bootloader()
    await s.boot("-fail_test")
    await s.device.expect("self test of the new image failed")
    await s.reset()
    assert "Image version: v1.1.0" in await s.bootloader()
    assert s.slot0(len(new)) == new
    await s.boot()
    await s.device.expect("image version 1.1.0")
    await s.status("sequence 6", "state 7", timeout=2 * SESSION)
    s.ok("an image with a failed self test is reverted, the server has the state RolledBack")


async def trial(s):
    """Review finding: a new image that failed before the stack started was never reverted."""
    old_path, old = s.image("1.0.0")
    new_path, new = s.image("1.1.0", 30000)
    await s.start(first_flash(old))
    await s.device.expect("image version 1.0.0")

    for sequence, option, sign in ((5, ["-hang_start"], "did not confirm itself in 330 s"),
                                   (6, [], "start failed: -19, reset")):
        release = s.release(new_path, sequence)
        s.server.send(f"/offer {release}")
        await s.reset(300)
        assert "Image version: v1.1.0" in await s.bootloader()
        assert s.slot0(len(new)) == new
        # The new image runs for its trial and never reaches the end of courier_client_start.
        text = await s.alone(*option)
        assert "trial boot: the image has 330 s" in text, "the guard did not start"
        assert sign in text and "sys_arch_reboot called" in text, "the device did not reset"
        assert "Image version: v1.0.0" in await s.bootloader()
        assert s.slot0(len(old)) == old
        count = len(s.server.lines)
        await s.boot()
        await s.device.expect("image version 1.0.0")
        await s.status(f"sequence {sequence}", "state 7", "error -5", start=count,
                       timeout=2 * SESSION)
        s.ok("a new image that " + ("hangs before the start" if option else
                                    "cannot start Bluetooth") +
             " resets itself, MCUboot restores the previous image, the server has RolledBack")

    # Control: a confirmed image has no guard. It hangs for the whole hour.
    await s.power_off()
    text = await s.alone("-hang_start")
    assert "the image hangs" in text
    assert "trial boot" not in text and "sys_arch_reboot called" not in text
    s.ok("a confirmed image has no guard")


async def refusal(s):
    old_path, old = s.image("1.0.0")
    new_path, new = s.image("1.1.0", 30000)
    await s.start(first_flash(old))
    foreign = f"{s.dir}/foreign.pem"
    s.tool(s.bin("courier-suit-tool"), "keygen", "--key", foreign)

    s.server.send(f"/offer {s.release(new_path, 5, foreign)}")
    line = await s.status("sequence 5", "state 8", "error ")
    print(f"  {line}")
    assert "error -24" in line
    s.ok("an update with a foreign signature is refused before the transfer")

    # The manifest is genuine, the key for the content is not: the image has other bytes.
    release = s.release(new_path, 5)
    os.chmod(f"{release}/cek.bin", 0o600)
    with open(f"{release}/cek.bin", "wb") as f:
        f.write(secrets.token_bytes(16))
    s.server.send(f"/offer {release}")
    await s.status("sequence 5", "state 8", "error -4", timeout=300)
    assert s.device.process.returncode is None, "the device did not reset"
    s.ok("an image that differs from the signed digest is refused after the transfer")

    s.radio.damage = 3
    s.server.send(f"/offer {s.release(new_path, 6)}")
    await s.reset(500)
    assert s.radio.damaged > 0
    assert "Image version: v1.1.0" in await s.bootloader()
    assert s.slot0(len(new)) == new
    s.ok(f"{s.radio.damaged} frames that the radio changed did no harm: their blocks were "
         "refused and loaded again")


async def attack(s):
    _, old = s.image("1.0.0")
    new_path, new = s.image("1.1.0")
    newer_path, newer = s.image("1.2.0")
    await s.start(first_flash(old))

    s.server.send(f"/offer {s.release(new_path, 5)} wait")
    await s.status("sequence 5", "state 4", timeout=300)
    await s.power_off()
    s.change_new_image()
    await s.boot()
    count = len(s.server.lines)
    s.server.send("/activate 5")
    await s.device.expect("is not installed", timeout=2 * SESSION)
    await s.reset()
    assert "Image version: v1.0.0" in await s.bootloader()
    assert s.slot0(len(old)) == old
    await s.boot()
    await s.status("sequence 5", "state 7", start=count, timeout=2 * SESSION)
    s.ok("the device does not activate an image that changed in the memory")

    s.server.send(f"/offer {s.release(newer_path, 6)}")
    await s.reset(500)
    s.change_new_image()
    text = await s.bootloader()
    assert "Image version: v1.0.0" in text and s.slot0(len(old)) == old
    await s.boot()
    await s.status("sequence 6", "state 7", timeout=2 * SESSION)
    s.ok("MCUboot refuses an image that changed after the activation")


async def main(o):
    s = UpdateSystem(o, o.scenario if o.scenario in SAMPLES else "fw_update", name=o.scenario)
    try:
        await SCENARIOS[o.scenario](s)
        print(f"PASS {o.scenario}: {time.monotonic() - s.t0:.0f} s")
    finally:
        await s.stop()


# Scenarios with a sample of the same name. The others use fw_update.
SAMPLES = ("dovecave", "diagnostics")
SCENARIOS = {f.__name__: f for f in (dovecave, diagnostics, update, trial, refusal, attack)}

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build", required=True)
    p.add_argument("--port", type=int, default=9100)
    p.add_argument("--work")
    p.add_argument("scenario", choices=SCENARIOS)
    asyncio.run(main(p.parse_args()))
