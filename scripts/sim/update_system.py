"""Simulation without hardware, with MCUboot: the simulation of the Courier library
(scripts/sim/harness.py of courier-zephyr) and what an update needs.

A reset of the device ends its process. The tests then run MCUboot (native_sim) on the flash file
and start the device again.
"""
import asyncio
import os
import secrets
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
LIBRARY = os.environ.get("COURIER_ZEPHYR_DIR") or HERE + "/../../../courier-zephyr"
sys.path.insert(0, LIBRARY + "/scripts/sim")

from harness import SESSION, Lines, System  # noqa: E402, F401

MCUBOOT_DIR = os.environ.get("MCUBOOT") or os.environ["ZEPHYR_BASE"] + "/../bootloader/mcuboot"
IMGTOOL = os.environ.get("IMGTOOL", MCUBOOT_DIR + "/scripts/imgtool.py")
# Values of samples/fw_update/prj.conf.
VENDOR = "0e4c8a7ab1d24f0d9f3de9c1a5b76210"
CLASS = "5d1f3b2c6a7848e2a0b94c1d8e7f6031"
# Partitions of native_sim.
SLOT0, SLOT1, SLOT_SIZE, SECTOR = 0xC000, 0x75000, 0x69000, 0x1000


class UpdateSystem(System):
    def __init__(self, options, sample, address="127.0.0.1", name=None):
        super().__init__(options, sample, address, name)
        # First line of the sample, in its main.c.
        self.marker = {"dovecave": "Dovecave sample", "diagnostics": "Dovecave diagnostics sample",
                       "fw_update": "Dovecave firmware update sample"}[sample]

    async def bootloader(self):
        """Runs MCUboot on the flash file. Returns its messages."""
        p = await asyncio.create_subprocess_exec(
            f"{self.o.build}/mcuboot/zephyr/zephyr.exe", f"-flash={self.flash}", "-stop_at=60",
            "-no-rt", cwd=self.dir, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT)
        text = (await asyncio.wait_for(p.communicate(), 60))[0].decode(errors="replace")
        for line in text.splitlines():
            print(f"  mcuboot| {line}", flush=True)
        return text

    async def alone(self, *extra):
        """Runs the device image without a radio, in simulated time. Returns its messages.

        The run ends with the reset of the device, or after one hour of simulated time.
        """
        p = await asyncio.create_subprocess_exec(
            self.sim, f"-flash={self.flash}", "-no-rt", "-stop_at=3600", *extra, cwd=self.dir,
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
        text = (await asyncio.wait_for(p.communicate(), 120))[0].decode(errors="replace")
        for line in text.splitlines():
            print(f"  alone| {line}", flush=True)
        return text

    async def status(self, *parts, start=0, timeout=SESSION):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for line in self.server.lines[start:]:
                if line.startswith("fw-status ") and all(p in line for p in parts):
                    return line
            await asyncio.sleep(0.05)
        raise TimeoutError(f"no fw-status with {parts} within {timeout} s")

    # --- Images and flash file ---------------------------------------------------------------

    def image(self, version, size=60000):
        """An image as MCUboot expects it. The code is random: native_sim does not run it."""
        raw, out = f"{self.dir}/{version}.raw", f"{self.dir}/{version}.bin"
        with open(raw, "wb") as f:
            f.write(secrets.token_bytes(size))
        self.tool("python3", IMGTOOL, "sign", "--key", self.o.build + "/keys/boot.pem",
                  "--version", version, "--header-size", "0x800", "--pad-header",
                  "--align", "16", "--max-align", "16",
                  "--slot-size", hex(SLOT_SIZE), raw, out)
        with open(out, "rb") as f:
            return out, f.read()

    def release(self, image, sequence, key=None):
        out = f"{self.dir}/release-{len(os.listdir(self.dir))}"
        self.tool(self.bin("courier-suit-tool"), "release",
                  "--key", key or self.o.build + "/keys/author.pem", "--image", image,
                  "--sequence", str(sequence), "--vendor", VENDOR,
                  "--class", CLASS, "--out", out)
        return out

    def slot0(self, size):
        with open(self.flash, "rb") as f:
            f.seek(SLOT0)
            return f.read(size)

    def change_new_image(self):
        """An attacker with access to the memory changes one bit of the new image."""
        with open(self.flash, "r+b") as f:
            f.seek(SLOT1 + SECTOR + 30000)
            b = f.read(1)[0]
            f.seek(-1, os.SEEK_CUR)
            f.write(bytes([b ^ 1]))
