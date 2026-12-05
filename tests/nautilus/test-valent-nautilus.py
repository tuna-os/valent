#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: Tuna OS contributors

"""Tests for data/nautilus/valent-nautilus.py, without Nautilus."""

import importlib.util
import os
import sys
import unittest

from gi.repository import Gio

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "..", "data", "nautilus", "valent-nautilus.py")
spec = importlib.util.spec_from_file_location("valent_nautilus", SCRIPT)
M = importlib.util.module_from_spec(spec)
spec.loader.exec_module(M)


class FakeFile:
    def __init__(self, uri):
        self.location = Gio.File.new_for_uri(uri)

    def get_location(self):
        return self.location


class SendToDevice(unittest.TestCase):
    def test_only_paired_connected_devices_are_offered(self):
        objects = {
            "/ca/andyholmes/Valent/Device/b": {M.DEVICE_IFACE: {"Name": "Pixel", "State": 3}},
            "/ca/andyholmes/Valent/Device/a": {M.DEVICE_IFACE: {"Name": "Galaxy Tab", "State": 3}},
            "/ca/andyholmes/Valent/Device/c": {M.DEVICE_IFACE: {"Name": "Away", "State": 2}},
            "/ca/andyholmes/Valent/Device/d": {M.DEVICE_IFACE: {"Name": "Stranger", "State": 1}},
            "/ca/andyholmes/Valent/Other": {"org.example.Other": {}},
        }
        self.assertEqual(
            M.shareable_devices(objects),
            [("/ca/andyholmes/Valent/Device/a", "Galaxy Tab"),
             ("/ca/andyholmes/Valent/Device/b", "Pixel")],
        )

    def test_only_local_files_are_sent(self):
        local = [FakeFile("file:///home/u/a.jpg"), FakeFile("file:///home/u/b%20c.pdf")]
        self.assertEqual(M.local_uris(local), ["file:///home/u/a.jpg", "file:///home/u/b%20c.pdf"])
        self.assertEqual(M.local_uris(local + [FakeFile("sftp://phone/x")]), [])

    def test_share_uses_the_devices_share_uris_action(self):
        args = M.share_args(["file:///home/u/a.jpg"])
        self.assertEqual(args.get_type_string(), "(sava{sv})")
        name, params, platform = args.unpack()
        self.assertEqual((name, params, platform), ("share.uris", [["file:///home/u/a.jpg"]], {}))


if __name__ == "__main__":
    unittest.main()
