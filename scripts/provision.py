#!/usr/bin/env python3
"""Gives a device with the Dovecave SDK its values, over the serial port of the shell.

    provision.py <provisioning.json> <port> [--subject device-1]

<provisioning.json> is the file of the product page in the Dovecave dashboard ("Download as
file"). <port> is the USB port of the Thingy:53, on macOS /dev/cu.usbmodem*.

1. The device creates its key pair. The private key stays in the device. An identity that exists
   is not replaced.
2. The device stores the enrolment identifier and the class identifier.
3. The tool prints the public credential of the device. It is the text for the field "Device
   credential" of the dashboard.
4. The device stores the name and the public credential of the server. If the server has a reserve
   key, the device also stores the public credential of this key.

Every step can run again. Needs pyserial.
"""
import argparse
import json
import re
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing: python3 -m pip install pyserial")

ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
ID = re.compile(r"[0-9a-f]{32}")
NAME = re.compile(r"[!-~]+")


class Shell:
    def __init__(self, port, timeout):
        self.port = serial.Serial(port, 115200, timeout=0.1)
        self.timeout = timeout
        # Ends a line that somebody typed before.
        self.port.write(b"\x03\r\n")
        time.sleep(0.3)
        self.port.reset_input_buffer()

    def command(self, text, *patterns):
        """Sends a command and returns the match of the first pattern in the output."""
        # Small blocks: the shell reads the port in a thread of low priority.
        data = (text + "\r\n").encode()
        for i in range(0, len(data), 16):
            self.port.write(data[i:i + 16])
            self.port.flush()
            time.sleep(0.005)
        output, end = "", time.monotonic() + self.timeout
        while time.monotonic() < end:
            output += self.port.read(self.port.in_waiting or 1).decode(errors="replace")
            clean = ANSI.sub("", output)
            for p in patterns:
                m = re.search(p, clean)
                if m:
                    return m
        name = " ".join(text.split()[:2])
        sys.exit(f"no answer to \"{name}\" within {self.timeout} s. Is this the port of the "
                 "Thingy:53, and is no other program connected to it?")


def values(path):
    """Reads and checks the provisioning file."""
    with open(path, encoding="utf-8") as f:
        p = json.load(f)
    if p.get("format") != "dovecave-provisioning-1":
        sys.exit(f"{path}: the format is not dovecave-provisioning-1")
    # Public credentials. A private key of the server is never in this file.
    name, creds = p.get("server_name") or "", p["cred_r"]
    ids = p["enrolment_id"].lower(), p["suit_class_id"].lower()
    if not all(ID.fullmatch(i) for i in ids):
        sys.exit(f"{path}: an identifier does not have 32 hexadecimal digits")
    if not NAME.fullmatch(name) or any(c in name for c in "\"'\\"):
        sys.exit(f"{path}: invalid server name")
    try:
        creds = [bytes.fromhex(c) for c in creds]
        home = bytes.fromhex(p["home_record"])
    except (ValueError, TypeError):
        sys.exit(f"{path}: no public credential of the server")
    if not 1 <= len(creds) <= 2 or len(set(creds)) != len(creds):
        sys.exit(f"{path}: the server must have one or two different public credentials")
    if not all(0 < len(c) <= 190 for c in creds):
        sys.exit(f"{path}: the credential of the server must have 1 to 190 bytes")
    # The home record holds the same values. The shell takes them one by one.
    if name.encode() not in home or any(c not in home for c in creds):
        sys.exit(f"{path}: the home record has other values than server_name and cred_r")
    return p.get("product", ""), name, " ".join(c.hex() for c in creds), ids


def main():
    a = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("file")
    a.add_argument("port")
    a.add_argument("--subject", default="device-1", help="name in the credential, no spaces")
    a.add_argument("--timeout", type=float, default=20)
    o = a.parse_args()
    if not NAME.fullmatch(o.subject) or any(c in o.subject for c in "\"'\\"):
        a.error("invalid subject")
    product, server, cred_r, ids = values(o.file)
    shell = Shell(o.port, o.timeout)

    m = shell.command(f"courier provision {o.subject}", r"courier-registration:1:([0-9a-f]+)\r?\n",
                      r"provision: -?\d+", r"no identity \(-?\d+\)", r"command not found")
    if not m.lastindex:
        sys.exit(f"the device did not create an identity: {m.group(0)}")
    credential = m.group(1)

    m = shell.command(f"dovecave set {ids[0]} {ids[1]}", r"(identifiers stored)",
                      r"dovecave set: .*", r"command not found")
    if not m.lastindex:
        sys.exit(f"the device did not store the identifiers: {m.group(0)}")
    print(f"The device has the identifiers of the product {product}.")

    # Before the server: the text is on the screen also if the next step fails.
    print("\nDashboard, Devices, Register device. Text for the field \"Device credential\":\n")
    print(credential + "\n")

    m = shell.command("courier status", r"server (yes|no), key exchange (\w+)", r"status: -?\d+")
    if not m.lastindex:
        sys.exit(f"the device has no state: {m.group(0)}")
    if m.group(1) == "yes":
        print("The device has a server already. It was not changed. To use another server, erase "
              "the device and start again.")
        return
    m = shell.command(f"courier bind {server} {cred_r}", r"(binding \d+ to )", r"bind: -?\d+",
                      r"cred_r is no hex", r"wrong parameter count")
    if m.group(0) == "wrong parameter count":
        sys.exit("the firmware of the device does not know the reserve key of the server. Build it "
                 "again with this version of the SDK")
    if not m.lastindex:
        sys.exit(f"the device did not accept the server: {m.group(0)}")
    print(f"The device has the server {server}. It connects as soon as a gateway is near it.")


if __name__ == "__main__":
    main()
