#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A stand-in for elogind on a system bus of the test's own (lock-light.sh): SetBrightness of the caller's
session, which takes a moment, writes the level into the pretended light and a line into LOG.
    elogind.py LOG [refuse]"""
import os, sys, time
from gi.repository import Gio, GLib
LOG, refuse = sys.argv[1], len(sys.argv) > 2
XML = """<node><interface name='org.freedesktop.login1.Session'><method name='SetBrightness'>
<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='u' direction='in'/></method></interface></node>"""
def call(bus, sender, path, iface, method, args, inv):
    kind, name, level = args.unpack()
    with open(LOG, "a") as f:
        f.write("%s %s %d\n" % (kind, name, level))
    if refuse:
        inv.return_dbus_error("org.freedesktop.DBus.Error.AccessDenied", "no")
        return
    def write():
        with open("/sys/class/backlight/%s/brightness" % name, "w") as f:
            f.write("%d\n" % level)
        inv.return_value(None)
    GLib.timeout_add(int(float(os.environ.get("SLOW", ".2")) * 1000), write)
def got(bus, name):
    for i in Gio.DBusNodeInfo.new_for_xml(XML).interfaces:
        bus.register_object("/org/freedesktop/login1/session/auto", i, call, None, None)
Gio.bus_own_name(Gio.BusType.SYSTEM, "org.freedesktop.login1", 0, got, None, lambda *a: sys.exit("no name"))
GLib.MainLoop().run()
