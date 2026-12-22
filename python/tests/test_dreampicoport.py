import gc
import os
import subprocess
import sys
import threading
import unittest
from unittest import mock

import dream_pico_port_api as dpp


class LibraryLoadingTests(unittest.TestCase):
    def test_windows_loads_adjacent_libusb_first(self):
        native = os.path.abspath(os.path.join("libraries", "dream_pico_port_api.dll"))
        dependency = os.path.join(os.path.dirname(native), "libusb-1.0.dll")
        with mock.patch.object(dpp.sys, "platform", "win32"), \
             mock.patch.object(dpp.os.path, "isfile", return_value=True), \
             mock.patch.object(dpp.C, "CDLL") as loader, \
             mock.patch.object(dpp._Library, "_configure"):
            library = dpp._Library(native)
        self.assertEqual(loader.call_args_list, [mock.call(dependency), mock.call(native)])
        self.assertIs(library._libusb, loader.return_value)


class DeviceTests(unittest.TestCase):
    def setUp(self):
        self.library = dpp._Library(os.environ["DPP_TEST_LIBRARY"])
        dpp._library = self.library
        self.device = dpp.DppDevice.find()
        self.addCleanup(self.device.close)

    def test_device_and_errors(self):
        self.assertEqual(dpp.DppDevice.count(dpp.Filter()), 1)
        self.assertEqual(self.device.serial, "fake")
        self.assertEqual(self.device.version, (1, 2, 3))
        self.assertEqual((self.device.interface_number, self.device.ep_in, self.device.ep_out),
                         (2, 0x81, 1))
        with self.assertRaises(dpp.DreamPicoPortError):
            self.device.send_get_interface_version()
        with self.assertRaises(ValueError):
            self.device.send_get_controller_state(256)
        self.device.close()
        with self.assertRaises(RuntimeError):
            self.device.connect()

    def test_module_level_functions(self):
        with mock.patch.object(dpp, "_library", self.library):
            self.assertEqual(dpp.DppDevice.count(), 1)
            with dpp.DppDevice.find() as device:
                self.assertEqual(device.serial, "fake")
            with dpp.DppDevice.open(0) as device:
                self.assertEqual(device.serial, "fake")
            dpp.DppDevice.set_max_addr(0xffff)

    def test_empty_payloads(self):
        maple = dpp._Maple()
        maple.cmd = dpp.Command.SUCCESS
        self.assertEqual(dpp._copy_response(maple).data, dpp.MapleData(b""))
        summary = dpp._Summary()
        summary.cmd = dpp.Command.SUCCESS
        self.assertEqual(dpp._copy_response(summary).data, dpp.SummaryData(()))
        self.device.connect()
        raw = self.device.send_raw(ord("Z")).future.result(timeout=3)
        self.assertEqual(raw.data, dpp.RawData(b""))
        self.assertEqual(
            self.device.send_raw_sync(ord("Z")),
            dpp.Response(dpp.Command.SUCCESS, dpp.RawData(b"")),
        )

    def test_commands_and_copied_responses(self):
        self.device.connect()
        self.assertTrue(self.device.is_connected)
        maple = self.device.send_maple(b"\x01\x02\x03\x04", emu=True)
        words = self.device.send_maple32([0x12345678])
        summary = self.device.send_get_dc_summary(0)
        expected_summary = dpp.SummaryData((
            dpp.SummaryPeripheral((dpp.SummaryFunction(0x12345678, 42), dpp.SummaryFunction(1, 2))),
            dpp.SummaryPeripheral(()),
            dpp.SummaryPeripheral((dpp.SummaryFunction(3, 4),)),
        ))
        self.assertEqual(maple.data, dpp.MapleData(b"\x01\x02\x03\x04"))
        self.assertEqual(words.data, dpp.Maple32Data((0x12345678,)))
        self.assertEqual(summary.data, expected_summary)
        self.assertEqual(self.device.send_player_reset().data, dpp.PlayerResetData(4))
        self.assertEqual(self.device.send_change_player_display(1, 3).cmd, dpp.Command.SUCCESS)
        self.assertEqual(self.device.send_get_interface_version().data, dpp.InterfaceVersionData(3, 5))
        state = self.device.send_get_controller_state(3).data
        self.assertEqual((state.x, state.hat, state.buttons, state.pad), (1, 8, 513, 7))
        self.assertEqual(self.device.send_refresh_gamepad(1).cmd, dpp.Command.SUCCESS)
        raw = self.device.send_raw_sync(ord("Z"), b"\x09")
        self.assertEqual(raw, dpp.Response(dpp.Command.SUCCESS, dpp.RawData(b"\x09")))
        raw_timeout = self.device.send_raw_sync(ord("0"), b"\xff", timeout_ms=5)
        self.assertEqual(raw_timeout, dpp.Response(dpp.Command.TIMEOUT, dpp.RawData(b"")))
        gamepads = self.device.send_get_connected_gamepads().data
        self.assertEqual(gamepads, dpp.GamepadsData((
            dpp.GamepadState.CONNECTED,
            dpp.GamepadState.NOT_CONNECTED,
            dpp.GamepadState.UNAVAILABLE,
            dpp.GamepadState.UNAVAILABLE,
        )))
        self.assertIs(type(gamepads.states[0]), dpp.GamepadState)
        self.assertEqual(maple.data, dpp.MapleData(b"\x01\x02\x03\x04"))
        self.assertEqual(summary.data, expected_summary)
        timeout = self.device.send_maple(b"\xff\0\0\0", timeout_ms=5)
        self.assertEqual(timeout.cmd, dpp.Command.TIMEOUT)
        self.assertIsNone(timeout.data)

    def test_async_commands_and_disconnect(self):
        disconnected = threading.Event()
        self.device.connect(lambda reason: disconnected.set())
        calls = [
            (self.device.send_maple(b"\x01\x02\x03\x04", emu=True, asynchronous=True), dpp.MapleData(b"\x01\x02\x03\x04")),
            (self.device.send_maple32([0x12345678], asynchronous=True), dpp.Maple32Data((0x12345678,))),
            (self.device.send_player_reset(asynchronous=True), dpp.PlayerResetData(4)),
            (self.device.send_change_player_display(1, 3, asynchronous=True), None),
            (self.device.send_get_dc_summary(0, asynchronous=True), dpp.SummaryData((
                dpp.SummaryPeripheral((dpp.SummaryFunction(0x12345678, 42), dpp.SummaryFunction(1, 2))),
                dpp.SummaryPeripheral(()),
                dpp.SummaryPeripheral((dpp.SummaryFunction(3, 4),))))),
            (self.device.send_get_interface_version(asynchronous=True), dpp.InterfaceVersionData(3, 5)),
            (self.device.send_get_controller_state(3, asynchronous=True), None),
            (self.device.send_refresh_gamepad(1, asynchronous=True), None),
            (self.device.send_get_connected_gamepads(asynchronous=True), dpp.GamepadsData((
                dpp.GamepadState.CONNECTED,
                dpp.GamepadState.NOT_CONNECTED,
                dpp.GamepadState.UNAVAILABLE,
                dpp.GamepadState.UNAVAILABLE,
            ))),
            (self.device.send_raw(ord("Z"), b"\x09"), dpp.RawData(b"\x09")),
        ]
        for pending, expected in calls:
            self.assertNotEqual(pending.id, 0)
            response = pending.future.result(timeout=3)
            self.assertEqual(response.cmd, dpp.Command.SUCCESS)
            if expected is not None:
                self.assertEqual(response.data, expected)
        with self.assertRaises(dpp.DreamPicoPortError):
            self.device.send_maple(b"\x01", asynchronous=True)
        requests = [self.device.send_get_interface_version(asynchronous=True) for _ in range(50)]
        gc.collect()
        self.assertTrue(all(request.future.result(timeout=3).data == dpp.InterfaceVersionData(3, 5)
                            for request in requests))
        pending = self.device.send_maple(b"\xff\0\0\0", timeout_ms=10, asynchronous=True)
        gc.collect()
        self.assertEqual(pending.future.result(timeout=3).cmd, dpp.Command.TIMEOUT)
        pending = self.device.send_maple(b"\xff\0\0\0", timeout_ms=10000, asynchronous=True)
        self.device.disconnect()
        self.assertEqual(pending.future.result(timeout=3).cmd, dpp.Command.DISCONNECT)
        self.assertTrue(disconnected.wait(3))
        with self.assertRaises(dpp.DreamPicoPortError):
            self.device.send_get_interface_version(asynchronous=True)

    def test_unclosed_device_is_destroyed_once(self):
        destroy = self.library._lib.dpp_destroy
        destroyed = threading.Event()

        def track_destroy(handle):
            destroy(handle)
            destroyed.set()

        with mock.patch.object(self.library._lib, "dpp_destroy", side_effect=track_destroy) as tracked:
            device = dpp.DppDevice.find()
            del device
            gc.collect()
            self.assertTrue(destroyed.wait(5))
            tracked.assert_called_once()

    def test_connected_device_with_callback_cycle_is_finalized(self):
        destroy = self.library._lib.dpp_destroy
        destroyed = threading.Event()

        def track_destroy(handle):
            destroy(handle)
            destroyed.set()

        with mock.patch.object(self.library._lib, "dpp_destroy", side_effect=track_destroy) as tracked:
            device = dpp.DppDevice.find()
            device.connect(lambda reason, device=device: None)
            del device
            gc.collect()
            self.assertTrue(destroyed.wait(5))
            tracked.assert_called_once()

    def test_finalization_after_native_callback_runs_off_callback_thread(self):
        for raw in (False, True):
            with self.subTest(raw=raw):
                destroy = self.library._lib.dpp_destroy
                destroyed = threading.Event()
                destroy_threads = []

                def track_destroy(handle):
                    destroy_threads.append(threading.current_thread().name)
                    destroy(handle)
                    destroyed.set()

                with mock.patch.object(self.library._lib, "dpp_destroy", side_effect=track_destroy):
                    device = dpp.DppDevice.find()
                    device.connect()
                    if raw:
                        pending = device.send_raw(ord("0"), b"\xff\0\0\0", timeout_ms=100)
                    else:
                        pending = device.send_maple(b"\xff\0\0\0", timeout_ms=100, asynchronous=True)
                    del device
                    gc.collect()
                    self.assertEqual(pending.future.result(timeout=5).cmd, dpp.Command.TIMEOUT)
                    self.assertTrue(destroyed.wait(5))
                self.assertEqual(len(destroy_threads), 1)
                self.assertEqual(destroy_threads[0], "dpp-cleanup")

    def test_finalization_does_not_wait_for_completion_executor_lock(self):
        script = """
import gc
import threading
from unittest.mock import Mock
import dream_pico_port_api as dpp
destroyed = threading.Event()
library = Mock()
library._lib.dpp_destroy.side_effect = lambda handle: destroyed.set()
device = dpp.DppDevice(library, 1)
with dpp._completion_executor._shutdown_lock:
    del device
    gc.collect()
    assert destroyed.wait(5)
"""
        subprocess.run([sys.executable, "-c", script], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
