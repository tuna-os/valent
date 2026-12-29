#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: Tuna OS contributors

"""Run a test program with portal.py serving the portals on a private bus."""

import os
import subprocess
import sys

import dbusmock

HERE = os.path.dirname(os.path.realpath(__file__))


def main():
    # The session bus may not let us own the portal's name
    dbusmock.DBusTestCase.start_session_bus()
    portal = subprocess.Popen([sys.executable, os.path.join(HERE, "portal.py")],
                              stdout=subprocess.PIPE, text=True)
    try:
        if portal.stdout.readline().strip() != "portal ready":
            return 1
        env = dict(os.environ)
        if os.environ.get("G_TEST_LIBDIR"):
            env["LD_LIBRARY_PATH"] = os.environ["G_TEST_LIBDIR"]
        return subprocess.run([os.environ.get("G_TEST_EXE", ""), "--tap"], env=env,
                              check=False).returncode
    finally:
        portal.terminate()
        portal.wait()
        dbusmock.DBusTestCase.tearDownClass()


if __name__ == "__main__":
    sys.exit(main())
