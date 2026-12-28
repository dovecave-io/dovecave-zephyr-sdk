#!/usr/bin/env python3
"""Tests of scripts/provision.py with a simulated shell in the place of the serial port. It needs
no device and no pyserial. The tests of the samples run the script with the real firmware."""
import contextlib
import importlib.util
import io
import json
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

A, B = "a1" * 90, "b2" * 90
# Public credential of a device, a CCS with the key of RFC 9529.
CRED_I = ("a2026b6578616d706c652e65647508a101a501020241322001215820"
          "bbc34960526ea4d32e940cad2a234148ddc21791a12afbcbac93622046dd44f0"
          "2258204519e257236b2a0ce2023f0931f1f386ca7afda64fcde0108c224c51eabf6072")


class Port:
    """The shell of a device. `arguments`: largest number of credentials of `courier bind`."""
    arguments = 2
    lines = []

    def __init__(self, *_, **__):
        self.input, self.output = b"", b""

    def write(self, data):
        self.input += data
        while b"\n" in self.input:
            line, self.input = self.input.split(b"\n", 1)
            self.run(line.decode().strip("\x03\r"))

    def run(self, line):
        words = line.split()
        if not words:
            return
        Port.lines.append(line)
        answer = "command not found"
        if words[:2] == ["courier", "provision"]:
            answer = f"courier-registration:1:{CRED_I}"
        elif words[:2] == ["dovecave", "set"]:
            answer = "identifiers stored"
        elif words[:2] == ["courier", "status"]:
            answer = "server no, key exchange none"
        elif words[:2] == ["courier", "bind"]:
            creds = words[3:]
            if not 1 <= len(creds) <= Port.arguments:
                answer = "bind: wrong parameter count"
            elif len(set(creds)) != len(creds):
                answer = "bind: -22"
            else:
                answer = f"binding 0 to {words[2]}"
        self.output += (answer + "\r\n").encode()

    @property
    def in_waiting(self):
        return len(self.output)

    def read(self, n):
        out, self.output = self.output[:n], self.output[n:]
        return out

    def flush(self):
        pass

    def reset_input_buffer(self):
        self.output = b""


sys.modules["serial"] = types.SimpleNamespace(Serial=Port)
spec = importlib.util.spec_from_file_location(
    "provision", os.path.join(os.path.dirname(os.path.abspath(__file__)), "provision.py"))
provision = importlib.util.module_from_spec(spec)
spec.loader.exec_module(provision)


def binds():
    return [x.split()[2:] for x in Port.lines if x.startswith("courier bind")]


class Provision(unittest.TestCase):
    def setUp(self):
        Port.arguments, Port.lines = 2, []
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def run_script(self, creds, **changes):
        name = changes.get("server_name", "a.example.com")
        home = (name or "").encode() + b"".join(bytes.fromhex(c) for c in creds)
        values = {"format": "dovecave-provisioning-1", "product": "P", "server_name": name,
                  "cred_r": creds, "home_record": home.hex(),
                  "enrolment_id": "a1" * 16, "suit_class_id": "b2" * 16, **changes}
        if name is None:
            del values["server_name"]
        path = os.path.join(self.dir.name, "provisioning.json")
        with open(path, "w", encoding="utf-8") as f:
            json.dump(values, f)
        argv = ["provision.py", path, "x", "--subject", "s-1", "--timeout", "1"]
        out = io.StringIO()
        code = 0
        with mock.patch.object(sys, "argv", argv), contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(out):
            try:
                provision.main()
            except SystemExit as e:
                code = e.code
        # sys.exit with a text prints it later. argparse prints its text at once and gives 2.
        return code in (0, None), f"{code} {out.getvalue()}"

    def test_one_credential(self):
        ok, text = self.run_script([A])
        self.assertTrue(ok, text)
        self.assertEqual(binds(), [["a.example.com", A]])

    def test_two_credentials(self):
        ok, text = self.run_script([A, B])
        self.assertTrue(ok, text)
        self.assertEqual(binds(), [["a.example.com", A, B]])

    def test_two_equal_none_and_three_credentials(self):
        for creds in ([A, A], [A, A.upper()], [], [A, B, "c3" * 90]):
            ok, text = self.run_script(creds)
            self.assertFalse(ok, text)
            self.assertIn("one or two different public credentials", text)
        self.assertEqual(Port.lines, [], "nothing goes to the device")

    def test_a_credential_that_is_not_in_the_home_record(self):
        ok, text = self.run_script([A, B], home_record=(b"a.example.com" + bytes.fromhex(A)).hex())
        self.assertFalse(ok, text)
        self.assertEqual(Port.lines, [], "nothing goes to the device")

    def test_a_firmware_without_the_second_argument(self):
        Port.arguments = 1
        ok, text = self.run_script([A, B])
        self.assertFalse(ok, text)
        self.assertIn("does not know the reserve key", text)
        ok, text = self.run_script([A])
        self.assertTrue(ok, text)

    def test_no_server_name(self):
        for name in (None, "", "a b"):
            ok, text = self.run_script([A], server_name=name)
            self.assertFalse(ok, text)
            self.assertIn("invalid server name", text)
        self.assertEqual(Port.lines, [], "nothing goes to the device")


if __name__ == "__main__":
    unittest.main()
