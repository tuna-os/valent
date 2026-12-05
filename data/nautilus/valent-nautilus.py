# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: Tuna OS contributors

"""Files: "Send to Device" through Valent.

A nautilus-python extension. Selected local files go to a paired,
connected device through Valent's public D-Bus API: the device model at
the application's object path (org.freedesktop.DBus.ObjectManager with
ca.andyholmes.Valent.Device) and each device's `share.uris` action on
its org.gtk.Actions. Valent itself may run as a Flatpak; this file is
installed by the host (meson option `nautilus_extension`).

Valent answers under its application id: ca.andyholmes.Valent for
upstream's build, org.tunaos.valent for Tuna's (UPSTREAM.md). The first
of APPS that is running is used.
"""

from gi.repository import Gio, GLib, GObject

try:
    from gi.repository import Nautilus
except ImportError:  # imported outside Nautilus (the tests)
    Nautilus = None

# (bus name, object path), in the order they are tried.
APPS = (
    ("org.tunaos.valent", "/org/tunaos/valent"),
    ("ca.andyholmes.Valent", "/ca/andyholmes/Valent"),
)
DEVICE_IFACE = "ca.andyholmes.Valent.Device"
STATE_CONNECTED = 1
STATE_PAIRED = 2
TIMEOUT_MS = 1000


def shareable_devices(managed_objects):
    """Paired, connected devices from GetManagedObjects' unpacked reply,
    as (object path, name) pairs sorted by name."""
    devices = []
    for path, interfaces in managed_objects.items():
        props = interfaces.get(DEVICE_IFACE)
        if props is None:
            continue
        state = props.get("State", 0)
        if state & STATE_CONNECTED and state & STATE_PAIRED:
            devices.append((path, props.get("Name") or path.rsplit("/", 1)[-1]))
    return sorted(devices, key=lambda d: (d[1], d[0]))


def local_uris(files):
    """The URIs to send: only local files, which a device can read."""
    uris = []
    for f in files:
        location = f.get_location()
        if location is None or location.get_path() is None:
            return []
        uris.append(location.get_uri())
    return uris


def share_args(uris):
    """org.gtk.Actions.Activate's arguments for `share.uris`."""
    return GLib.Variant("(sava{sv})", ("share.uris", [GLib.Variant("as", uris)], {}))


class _Valent:
    def __init__(self, bus=None):
        self.bus = bus or Gio.bus_get_sync(Gio.BusType.SESSION, None)
        self.bus_name = None

    def devices(self):
        """The first running Valent's shareable devices (empty if none runs)."""
        for bus_name, object_path in APPS:
            try:
                reply = self.bus.call_sync(
                    bus_name, object_path, "org.freedesktop.DBus.ObjectManager",
                    "GetManagedObjects", None, GLib.VariantType("(a{oa{sa{sv}}})"),
                    Gio.DBusCallFlags.NO_AUTO_START, TIMEOUT_MS, None)
            except GLib.Error:
                continue
            self.bus_name = bus_name
            return shareable_devices(reply.unpack()[0])
        self.bus_name = None
        return []

    def share(self, path, uris):
        if self.bus_name is None:
            return
        self.bus.call(self.bus_name, path, "org.gtk.Actions", "Activate", share_args(uris),
                      None, Gio.DBusCallFlags.NO_AUTO_START, -1, None, None, None)


if Nautilus is not None:
    class ValentMenuProvider(GObject.GObject, Nautilus.MenuProvider):
        """"Send to Device" in the file context menu."""

        def __init__(self):
            super().__init__()
            self.valent = None

        def get_file_items(self, files):
            uris = local_uris(files)
            if not uris:
                return []
            if self.valent is None:
                try:
                    self.valent = _Valent()
                except GLib.Error:
                    return []
            devices = self.valent.devices()
            if not devices:
                return []
            top = Nautilus.MenuItem(name="ValentShare::Menu", label="Send to Device")
            submenu = Nautilus.Menu()
            top.set_submenu(submenu)
            for path, name in devices:
                item = Nautilus.MenuItem(name="ValentShare::" + path, label=name)
                item.connect("activate", self._send, path, uris)
                submenu.append_item(item)
            return [top]

        def _send(self, _item, path, uris):
            self.valent.share(path, uris)
