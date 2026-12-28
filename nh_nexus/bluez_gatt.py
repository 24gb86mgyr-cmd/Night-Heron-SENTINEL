"""BlueZ peripheral. Host tests do not execute this module's radio path.

Characteristic flags are encrypt-write / indicate. That is link-layer
encryption of a bonded peer, not an application credential. No passkey,
PIN, or Just Works agent is implemented: the contract forbids carrying
credentials, and it also does not define a one-time pairing ceremony.
"""
from __future__ import annotations

from typing import Callable, Optional

from nh_nexus.protocol import ADVERTISED_NAME, CHUNK, RX_UUID, SERVICE_UUID, TX_UUID, Link

BLUEZ = "org.bluez"
APP_PATH = "/org/nightheron/nexus"
ADV_PATH = "/org/nightheron/nexus/advertisement0"
SVC_PATH = "/org/nightheron/nexus/service0"


def probe() -> Optional[str]:
    try:
        import dbus  # noqa: F401
        import gi  # noqa: F401
    except ImportError as exc:
        return "BlueZ Python bindings unavailable: " + str(exc)
    return None


def serve(link: Link, on_ready: Callable[[], None], on_lost: Callable[[str], None]) -> None:
    import dbus
    import dbus.mainloop.glib
    import dbus.service
    from gi.repository import GLib

    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    failures = {"n": 0}

    class App(dbus.service.Object):
        def __init__(self) -> None:
            super().__init__(bus, APP_PATH)
            self.rx = Rx(bus)
            self.tx = Tx(bus)

        @dbus.service.method("org.freedesktop.DBus.ObjectManager", out_signature="a{oa{sa{sv}}}")
        def GetManagedObjects(self):
            return {
                SVC_PATH: {"org.bluez.GattService1": {
                    "UUID": SERVICE_UUID,
                    "Primary": dbus.Boolean(True),
                    "Includes": dbus.Array([], signature="o"),
                }},
                self.rx.path: self.rx.iface(),
                self.tx.path: self.tx.iface(),
            }

    class Rx(dbus.service.Object):
        def __init__(self, bus) -> None:
            self.path = SVC_PATH + "/rx"
            super().__init__(bus, self.path)

        def iface(self):
            return {"org.bluez.GattCharacteristic1": {
                "UUID": RX_UUID,
                "Service": SVC_PATH,
                "Flags": dbus.Array(["write", "encrypt-write"], signature="s"),
            }}

        @dbus.service.method("org.bluez.GattCharacteristic1", in_signature="aya{sv}", out_signature="")
        def WriteValue(self, value, _options):
            # BlueZ delivers this only when the encrypt-write flag is satisfied.
            link.authorized = True
            data = bytes(int(b) & 0xFF for b in value)
            for offset in range(0, len(data), CHUNK):
                link.write(data[offset:offset + CHUNK])
            app.tx.drain()

    class Tx(dbus.service.Object):
        def __init__(self, bus) -> None:
            self.path = SVC_PATH + "/tx"
            self.notifying = False
            super().__init__(bus, self.path)

        def iface(self):
            return {"org.bluez.GattCharacteristic1": {
                "UUID": TX_UUID,
                "Service": SVC_PATH,
                "Flags": dbus.Array(["indicate", "encrypt-read"], signature="s"),
                "Notifying": dbus.Boolean(False),
            }}

        @dbus.service.method("org.bluez.GattCharacteristic1", in_signature="", out_signature="")
        def StartNotify(self):
            self.notifying = True
            self.drain()

        @dbus.service.method("org.bluez.GattCharacteristic1", in_signature="", out_signature="")
        def StopNotify(self):
            self.notifying = False

        @dbus.service.signal("org.freedesktop.DBus.Properties", signature="sa{sv}as")
        def PropertiesChanged(self, interface, changed, invalidated):
            return None

        def drain(self) -> None:
            if not self.notifying:
                return
            while True:
                chunk = link.pull()
                if chunk is None:
                    return
                self.PropertiesChanged(
                    "org.bluez.GattCharacteristic1",
                    {"Value": dbus.Array(list(chunk), signature="y")},
                    [],
                )

    class Advertisement(dbus.service.Object):
        def __init__(self) -> None:
            super().__init__(bus, ADV_PATH)

        @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="s", out_signature="a{sv}")
        def GetAll(self, _interface):
            return {
                "Type": "peripheral",
                "ServiceUUIDs": dbus.Array([SERVICE_UUID], signature="s"),
                "LocalName": ADVERTISED_NAME,
                "Includes": dbus.Array([], signature="s"),
            }

        @dbus.service.method("org.bluez.LEAdvertisement1", in_signature="", out_signature="")
        def Release(self):
            on_lost("advertisement released")

    app = App()
    adv = Advertisement()
    adapter = dbus.Interface(bus.get_object(BLUEZ, "/org/bluez/hci0"), "org.freedesktop.DBus.Properties")
    try:
        adapter.Set("org.bluez.Adapter1", "Powered", dbus.Boolean(True))
        adapter.Set("org.bluez.Adapter1", "Alias", ADVERTISED_NAME)
    except dbus.exceptions.DBusException as exc:
        on_lost("adapter: " + str(exc))
        return
    gatt = dbus.Interface(bus.get_object(BLUEZ, "/org/bluez/hci0"), "org.bluez.GattManager1")
    lem = dbus.Interface(bus.get_object(BLUEZ, "/org/bluez/hci0"), "org.bluez.LEAdvertisingManager1")
    loop = GLib.MainLoop()

    def failed(err) -> None:
        on_lost(str(err))
        if loop.is_running():
            loop.quit()

    def advertised() -> None:
        on_ready()

    def registered() -> None:
        lem.RegisterAdvertisement(ADV_PATH, {}, reply_handler=advertised, error_handler=failed)

    def reregister(*_args) -> None:
        failures["n"] += 1
        if failures["n"] > 3:
            failed("advertisement lost")
            return
        try:
            lem.RegisterAdvertisement(ADV_PATH, {})
        except dbus.exceptions.DBusException as exc:
            failed(str(exc))

    gatt.RegisterApplication(APP_PATH, {}, reply_handler=registered, error_handler=failed)
    bus.add_signal_receiver(
        reregister,
        signal_name="InterfacesRemoved",
        dbus_interface="org.freedesktop.DBus.ObjectManager",
        path="/",
    )
    loop.run()
