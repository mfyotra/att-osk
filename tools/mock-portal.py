#!/usr/bin/env python3
"""Mock org.freedesktop.portal.RemoteDesktop service for tests.

Run inside dbus-run-session. The test binary starts one process per scenario and
sets MOCK_PORTAL_SCENARIO. No real portal, permission prompt, or user input is
involved; every response is scripted.
"""
import os
import sys

import dbus
import dbus.lowlevel
import dbus.service
import dbus.mainloop.glib
from gi.repository import GLib

SERVICE = "org.freedesktop.portal.Desktop"
PORTAL_PATH = "/org/freedesktop/portal/desktop"
REMOTE_DESKTOP = "org.freedesktop.portal.RemoteDesktop"
REQUEST_IFACE = "org.freedesktop.portal.Request"
SESSION_IFACE = "org.freedesktop.portal.Session"

SCENARIO = os.environ.get("MOCK_PORTAL_SCENARIO", "allow")
TOKEN = "mock-restore-token-abc123"


def sender_token(sender):
    value = sender[1:] if sender.startswith(":") else sender
    return value.replace(".", "_")


def response_results(**values):
    return dbus.Dictionary({k: dbus.String(str(v)) for k, v in values.items()},
                           signature="sv")


def devices_results(devices, restore_token=None):
    raw = dbus.Dictionary({}, signature="sv")
    raw["devices"] = dbus.UInt32(devices)
    if restore_token:
        raw["restore_token"] = dbus.String(restore_token)
    return raw


class MockPortal(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, PORTAL_PATH)
        self.bus = bus
        self.starts = 0
        self.saw_restore_token = False
        self.first_start_request = None
        self.session = None

    def _request_path(self, sender, options):
        token = str(options.get("handle_token", "mock_req"))
        return f"{PORTAL_PATH}/request/{sender_token(sender)}/{token}"

    def _session_path(self, sender, options):
        token = str(options.get("session_handle_token", "mock_sess"))
        return f"{PORTAL_PATH}/session/{sender_token(sender)}/{token}"

    def _signal(self, path, iface, member, args):
        msg = dbus.lowlevel.SignalMessage(path, iface, member)
        for arg in args:
            msg.append(arg)
        self.bus.send_message(msg)

    def _respond(self, path, response, results, delay=25):
        def send():
            self._signal(path, REQUEST_IFACE, "Response",
                         [dbus.UInt32(response), results])
            return False
        GLib.timeout_add(delay, send)

    @dbus.service.method(REMOTE_DESKTOP, in_signature="a{sv}", out_signature="o",
                         sender_keyword="sender")
    def CreateSession(self, options, sender=None):
        path = self._request_path(sender, options)
        self.session = self._session_path(sender, options)
        self._respond(path, 0, response_results(session_handle=self.session))
        return dbus.ObjectPath(path)

    @dbus.service.method(REMOTE_DESKTOP, in_signature="oa{sv}", out_signature="o",
                         sender_keyword="sender")
    def SelectDevices(self, session_handle, options, sender=None):
        # Each flow reports whether it carried a token; do not carry the flag across retries.
        self.saw_restore_token = "restore_token" in options
        path = self._request_path(sender, options)
        self._respond(path, 0, response_results())
        return dbus.ObjectPath(path)

    @dbus.service.method(REMOTE_DESKTOP, in_signature="osa{sv}", out_signature="o",
                         sender_keyword="sender")
    def Start(self, session_handle, parent_window, options, sender=None):
        path = self._request_path(sender, options)
        self.starts += 1
        if self.starts == 1:
            self.first_start_request = path

        if SCENARIO == "deny":
            self._respond(path, 1, response_results())
        elif SCENARIO == "startError":
            self._respond(path, 2, response_results())
        elif SCENARIO == "rejectedToken" and self.saw_restore_token:
            self._respond(path, 2, response_results())
        elif SCENARIO == "denyThenRetry" and self.starts == 1:
            self._respond(path, 1, response_results())
        elif SCENARIO == "staleResponse" and self.starts == 1:
            self._respond(path, 1, response_results())
        else:
            self._respond(path, 0, devices_results(1, TOKEN))

        if SCENARIO == "staleResponse" and self.starts == 2 and self.first_start_request:
            # A late response for the *previous* request must not touch the new session.
            self._respond(self.first_start_request, 1, response_results(), delay=250)

        if SCENARIO == "sessionClosed" and self.starts == 1:
            def close():
                self._signal(session_handle, SESSION_IFACE, "Closed",
                             [dbus.Dictionary({}, signature="sv")])
                return False
            GLib.timeout_add(350, close)

        return dbus.ObjectPath(path)

    @dbus.service.method(REMOTE_DESKTOP, in_signature="oa{sv}iu", out_signature="")
    def NotifyKeyboardKeysym(self, session_handle, options, keysym, state):
        return


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    name = dbus.service.BusName(SERVICE, bus)
    portal = MockPortal(bus)  # noqa: F841  (kept alive for the main loop)
    print(f"mock-portal: ready scenario={SCENARIO}", flush=True)
    GLib.MainLoop().run()


if __name__ == "__main__":
    sys.exit(main())
