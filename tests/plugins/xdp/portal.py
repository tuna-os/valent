#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: Tuna OS contributors

"""A stand-in xdg-desktop-portal for the XDP clipboard adapter's tests.

Serves org.freedesktop.portal.Desktop with the RemoteDesktop portal (a
session with no devices, persistent, granting the clipboard) and the
Clipboard portal, plus a control interface the test drives:

- ca.andyholmes.Valent.Test.Portal.SetHostSelection(s text): the host
  clipboard changes to `text` (SelectionOwnerChanged, not session-owned);
- RequestTransfer(s mime_type) -> u serial: the host asks for the
  session's selection (SelectionTransfer);
- Written(u serial) -> ay: what the session wrote for a transfer.
"""

import os
import sys

from gi.repository import Gio, GLib

NAME = "org.freedesktop.portal.Desktop"
PATH = "/org/freedesktop/portal/desktop"

XML = """<node>
  <interface name="org.freedesktop.portal.RemoteDesktop">
    <method name="CreateSession"><arg type="a{sv}" direction="in"/><arg type="o" direction="out"/></method>
    <method name="SelectDevices"><arg type="o" direction="in"/><arg type="a{sv}" direction="in"/><arg type="o" direction="out"/></method>
    <method name="Start"><arg type="o" direction="in"/><arg type="s" direction="in"/><arg type="a{sv}" direction="in"/><arg type="o" direction="out"/></method>
    <property name="AvailableDeviceTypes" type="u" access="read"/>
    <property name="version" type="u" access="read"/>
  </interface>
  <interface name="org.freedesktop.portal.ScreenCast">
    <property name="AvailableSourceTypes" type="u" access="read"/>
    <property name="version" type="u" access="read"/>
  </interface>
  <interface name="org.freedesktop.portal.Clipboard">
    <method name="RequestClipboard"><arg type="o" direction="in"/><arg type="a{sv}" direction="in"/></method>
    <method name="SetSelection"><arg type="o" direction="in"/><arg type="a{sv}" direction="in"/></method>
    <method name="SelectionWrite"><arg type="o" direction="in"/><arg type="u" direction="in"/><arg type="h" direction="out"/></method>
    <method name="SelectionWriteDone"><arg type="o" direction="in"/><arg type="u" direction="in"/><arg type="b" direction="in"/></method>
    <method name="SelectionRead"><arg type="o" direction="in"/><arg type="s" direction="in"/><arg type="h" direction="out"/></method>
    <signal name="SelectionOwnerChanged"><arg type="o"/><arg type="a{sv}"/></signal>
    <signal name="SelectionTransfer"><arg type="o"/><arg type="s"/><arg type="u"/></signal>
    <property name="version" type="u" access="read"/>
  </interface>
  <interface name="ca.andyholmes.Valent.Test.Portal">
    <method name="SetHostSelection"><arg type="s" direction="in"/></method>
    <method name="RequestTransfer"><arg type="s" direction="in"/><arg type="u" direction="out"/></method>
    <method name="Written"><arg type="u" direction="in"/><arg type="ay" direction="out"/></method>
  </interface>
</node>"""

SESSION_XML = """<node>
  <interface name="org.freedesktop.portal.Session">
    <method name="Close"/>
    <signal name="Closed"><arg type="a{sv}"/></signal>
  </interface>
</node>"""

REQUEST_XML = """<node>
  <interface name="org.freedesktop.portal.Request">
    <method name="Close"/>
    <signal name="Response"><arg type="u"/><arg type="a{sv}"/></signal>
  </interface>
</node>"""


class Portal:
    def __init__(self, conn):
        self.conn = conn
        self.session = None
        self.client = None
        self.clipboard_requested = False
        self.host_text = b""
        self.host_mimes = []
        self.serial = 0
        self.transfers = {}
        self.written = {}
        self.objects = []

    @staticmethod
    def sender_path(sender):
        return sender[1:].replace(".", "_")

    def respond(self, sender, token, results):
        path = f"{PATH}/request/{self.sender_path(sender)}/{token}"
        info = Gio.DBusNodeInfo.new_for_xml(REQUEST_XML).interfaces[0]
        reg = self.conn.register_object(path, info, lambda *a: a[-1].return_value(None), None, None)

        def emit():
            self.conn.emit_signal(sender, path, "org.freedesktop.portal.Request", "Response",
                                  GLib.Variant("(ua{sv})", (0, results)))
            self.conn.unregister_object(reg)
            return GLib.SOURCE_REMOVE

        GLib.timeout_add(20, emit)
        return path

    def method(self, conn, sender, path, iface, name, params, invocation):
        args = params.unpack()
        if name == "CreateSession":
            opts = args[0]
            session_path = f"{PATH}/session/{self.sender_path(sender)}/{opts['session_handle_token']}"
            info = Gio.DBusNodeInfo.new_for_xml(SESSION_XML).interfaces[0]
            self.objects.append(conn.register_object(session_path, info, self.session_method, None, None))
            self.session = session_path
            self.client = sender
            req = self.respond(sender, opts["handle_token"],
                               {"session_handle": GLib.Variant("s", session_path)})
            invocation.return_value(GLib.Variant("(o)", (req,)))
        elif name == "SelectDevices":
            req = self.respond(sender, args[1]["handle_token"], {})
            invocation.return_value(GLib.Variant("(o)", (req,)))
        elif name == "Start":
            req = self.respond(sender, args[2]["handle_token"], {
                "devices": GLib.Variant("u", 0),
                "clipboard_enabled": GLib.Variant("b", self.clipboard_requested),
                "restore_token": GLib.Variant("s", "4f1d5b9e-3c2a-4f7a-9d1e-0123456789ab"),
            })
            invocation.return_value(GLib.Variant("(o)", (req,)))
        elif name == "RequestClipboard":
            self.clipboard_requested = True
            invocation.return_value(None)
        elif name == "SetSelection":
            self.host_mimes = list(args[1].get("mime_types", []))
            invocation.return_value(None)
            self.emit_owner_changed(sender, self.host_mimes, True)
        elif name == "SelectionRead":
            r, w = os.pipe()
            os.write(w, self.host_text)
            os.close(w)
            fds = Gio.UnixFDList.new_from_array([r])
            invocation.return_value_with_unix_fd_list(GLib.Variant("(h)", (0,)), fds)
        elif name == "SelectionWrite":
            serial = args[1]
            r, w = os.pipe()
            self.transfers[serial] = r
            fds = Gio.UnixFDList.new_from_array([w])
            invocation.return_value_with_unix_fd_list(GLib.Variant("(h)", (0,)), fds)
        elif name == "SelectionWriteDone":
            serial, success = args[1], args[2]
            data = b""
            fd = self.transfers.pop(serial, None)
            if fd is not None:
                while True:
                    chunk = os.read(fd, 65536)
                    if not chunk:
                        break
                    data += chunk
                os.close(fd)
            self.written[serial] = data if success else b""
            invocation.return_value(None)
        elif name == "SetHostSelection":
            self.host_text = args[0].encode()
            invocation.return_value(None)
            self.emit_owner_changed(None, ["text/plain;charset=utf-8"], False)
        elif name == "RequestTransfer":
            self.serial += 1
            invocation.return_value(GLib.Variant("(u)", (self.serial,)))
            # Unicast, as xdg-desktop-portal sends it (libportal adds no match rule)
            self.conn.emit_signal(self.client, PATH, "org.freedesktop.portal.Clipboard", "SelectionTransfer",
                                  GLib.Variant("(osu)", (self.session, args[0], self.serial)))
        elif name == "Written":
            invocation.return_value(GLib.Variant("(ay)", (self.written.get(args[0], b""),)))
        else:
            invocation.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", name)

    def emit_owner_changed(self, _sender, mimes, is_owner):
        self.conn.emit_signal(self.client, PATH, "org.freedesktop.portal.Clipboard", "SelectionOwnerChanged",
                              GLib.Variant("(oa{sv})", (self.session or "/", {
                                  "mime_types": GLib.Variant("as", mimes),
                                  "session_is_owner": GLib.Variant("b", is_owner),
                              })))

    def session_method(self, conn, sender, path, iface, name, params, invocation):
        invocation.return_value(None)
        if name == "Close":
            conn.emit_signal(sender, path, "org.freedesktop.portal.Session", "Closed",
                             GLib.Variant("(a{sv})", ({},)))

    def get_property(self, conn, sender, path, iface, name):
        if name == "AvailableDeviceTypes":
            return GLib.Variant("u", 7)
        if name == "AvailableSourceTypes":
            return GLib.Variant("u", 0)
        if name == "version":
            return GLib.Variant("u", {"org.freedesktop.portal.RemoteDesktop": 2,
                                      "org.freedesktop.portal.ScreenCast": 5}.get(iface, 1))
        return None


def main():
    loop = GLib.MainLoop()
    node = Gio.DBusNodeInfo.new_for_xml(XML)

    def on_bus(conn, _name):
        portal = Portal(conn)
        for info in node.interfaces:
            conn.register_object(PATH, info, portal.method, portal.get_property, None)

    def on_name(_conn, _name):
        print("portal ready", flush=True)

    Gio.bus_own_name(Gio.BusType.SESSION, NAME, Gio.BusNameOwnerFlags.NONE, on_bus, on_name,
                     lambda *_: loop.quit())
    loop.run()


if __name__ == "__main__":
    sys.exit(main())
