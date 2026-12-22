"""Python bindings for the DreamPicoPort C API."""

from __future__ import annotations

import ctypes as C
import ctypes.util
import itertools
import logging
import os
import queue
import sys
import threading
from concurrent.futures import Future, ThreadPoolExecutor
from dataclasses import dataclass
from enum import IntEnum
from typing import Callable, Optional, Tuple, Union


class Status(IntEnum):
    OK = 0
    INVALID_ARGUMENT = 1
    DEVICE_ERROR = 2
    OUT_OF_MEMORY = 3
    EXCEPTION = 4


class Command(IntEnum):
    SUCCESS = 0x0A
    ATTENTION = 0x0B
    FAILURE = 0x0F
    INVALID = 0xFE
    SEND_FAILURE = -1
    TIMEOUT = -2
    DISCONNECT = -3


class Hat(IntEnum):
    CENTERED = 0
    UP = 1
    UP_RIGHT = 2
    RIGHT = 3
    DOWN_RIGHT = 4
    DOWN = 5
    DOWN_LEFT = 6
    LEFT = 7
    UP_LEFT = 8


class Button(IntEnum):
    A = 0
    B = 1
    C = 2
    X = 3
    Y = 4
    Z = 5
    DPAD_B_R = 6
    DPAD_B_L = 7
    DPAD_B_D = 8
    DPAD_B_U = 9
    D = 10
    START = 11
    VMU1_A = 12
    VMU1_B = 15
    VMU1_U = 16
    VMU1_D = 17
    VMU1_L = 18
    VMU1_R = 19
    CHANGE_DETECT = 20


class GamepadState(IntEnum):
    UNAVAILABLE = 0
    NOT_CONNECTED = 1
    CONNECTED = 2


class DreamPicoPortError(RuntimeError):
    def __init__(self, status, message):
        self.status = Status(status)
        super().__init__(message or self.status.name)


@dataclass(frozen=True)
class Filter:
    serial: str = ""
    index: int = 0
    vendor_id: int = 0x1209
    product_id: int = 0x2F07
    min_bcd_device: int = 0x0121
    max_bcd_device: int = 0xFFFF


@dataclass(frozen=True)
class ControllerState:
    x: int
    y: int
    z: int
    rz: int
    rx: int
    ry: int
    hat: int
    buttons: int
    pad: int


@dataclass(frozen=True)
class MapleData:
    packet: bytes


@dataclass(frozen=True)
class Maple32Data:
    packet: Tuple[int, ...]


@dataclass(frozen=True)
class RawData:
    payload: bytes


@dataclass(frozen=True)
class PlayerResetData:
    num_reset: int


@dataclass(frozen=True)
class SummaryFunction:
    code: int
    definition: int


@dataclass(frozen=True)
class SummaryPeripheral:
    functions: Tuple[SummaryFunction, ...]


@dataclass(frozen=True)
class SummaryData:
    peripherals: Tuple[SummaryPeripheral, ...]


@dataclass(frozen=True)
class InterfaceVersionData:
    major: int
    minor: int


@dataclass(frozen=True)
class GamepadsData:
    states: Tuple[GamepadState, ...]


@dataclass(frozen=True)
class Response:
    cmd: int
    data: Optional[Union[
        MapleData,
        Maple32Data,
        RawData,
        PlayerResetData,
        SummaryData,
        InterfaceVersionData,
        ControllerState,
        GamepadsData
    ]] = None


@dataclass(frozen=True)
class PendingCommand:
    id: int
    future: Future


class _Filter(C.Structure):
    _fields_ = [
        ("serial", C.c_char_p),
        ("idx", C.c_uint32),
        ("id_vendor", C.c_uint16),
        ("id_product", C.c_uint16),
        ("min_bcd_device", C.c_uint16),
        ("max_bcd_device", C.c_uint16)
    ]


class _Controller(C.Structure):
    _fields_ = [
        ("x", C.c_int8),
        ("y", C.c_int8),
        ("z", C.c_int8),
        ("rz", C.c_int8),
        ("rx", C.c_int8),
        ("ry", C.c_int8),
        ("hat", C.c_uint8),
        ("buttons", C.c_uint32),
        ("pad", C.c_uint8)
    ]


class _Maple(C.Structure):
    _fields_ = [
        ("status", C.c_int),
        ("cmd", C.c_int16),
        ("packet", C.POINTER(C.c_uint8)),
        ("count", C.c_size_t)
    ]


class _Maple32(C.Structure):
    _fields_ = [
        ("status", C.c_int),
        ("cmd", C.c_int16),
        ("packet", C.POINTER(C.c_uint32)),
        ("count", C.c_size_t)
    ]


class _Reset(C.Structure):
    _fields_ = [
        ("status", C.c_int),
        ("cmd", C.c_int16),
        ("num_reset", C.c_uint8)
    ]


class _Empty(C.Structure):
    _fields_ = [("status", C.c_int), ("cmd", C.c_int16)]


class _Function(C.Structure):
    _fields_ = [("code", C.c_uint32), ("definition", C.c_uint32)]


class _Peripheral(C.Structure):
    _fields_ = [("functions", C.POINTER(_Function)), ("count", C.c_size_t)]


class _Summary(C.Structure):
    _fields_ = [("status", C.c_int), ("cmd", C.c_int16),
                ("peripherals", C.POINTER(_Peripheral)), ("count", C.c_size_t)]


class _InterfaceVersion(C.Structure):
    _fields_ = [("status", C.c_int), ("cmd", C.c_int16),
                ("major", C.c_uint8), ("minor", C.c_uint8)]


class _ControllerResponse(C.Structure):
    _fields_ = [("status", C.c_int), ("cmd", C.c_int16), ("state", _Controller)]


class _Gamepads(C.Structure):
    _fields_ = [
        ("status", C.c_int),
        ("cmd", C.c_int16),
        ("states", C.c_uint8 * 4)
    ]


class _RawResponse(C.Structure):
    _fields_ = [
        ("status", C.c_int),
        ("cmd", C.c_int16),
        ("payload", C.POINTER(C.c_uint8)),
        ("size", C.c_size_t)
    ]


def _integer(value, minimum, maximum, name):
    if not isinstance(value, int) or not minimum <= value <= maximum:
        raise ValueError(f"{name} must be an integer in [{minimum}, {maximum}]")
    return value


def _copy_response(response) -> Response:
    cmd = response.cmd
    if isinstance(response, _RawResponse):
        payload = bytes(response.payload[:response.size]) if response.size else b""
        return Response(cmd, RawData(payload))
    if cmd != Command.SUCCESS:
        return Response(cmd)
    if isinstance(response, _Maple):
        data = MapleData(bytes(response.packet[:response.count]))
    elif isinstance(response, _Maple32):
        data = Maple32Data(tuple(response.packet[:response.count]))
    elif isinstance(response, _Summary):
        data = SummaryData(tuple(
            SummaryPeripheral(tuple(
                SummaryFunction(p.functions[j].code, p.functions[j].definition)
                    for j in range(p.count)
            ))
            for p in response.peripherals[:response.count]
        ))
    elif isinstance(response, _Reset):
        data = PlayerResetData(response.num_reset)
    elif isinstance(response, _InterfaceVersion):
        data = InterfaceVersionData(response.major, response.minor)
    elif isinstance(response, _ControllerResponse):
        s = response.state
        data = ControllerState(
            s.x,
            s.y,
            s.z,
            s.rz,
            s.rx,
            s.ry,
            s.hat,
            s.buttons,
            s.pad
        )
    elif isinstance(response, _Gamepads):
        data = GamepadsData(tuple(GamepadState(state) for state in response.states))
    else:
        data = None
    return Response(cmd, data)


class _Library:
    def _result_type(name, value_type):
        return type(
            name,
            (C.Structure,),
            {"_fields_": [("status", C.c_int), ("value", value_type)]}
        )

    @staticmethod
    def _native_filter(value):
        if value is None:
            return None
        serial = value.serial.encode("utf-8")
        if b"\0" in serial:
            raise ValueError("serial must not contain NUL")
        return _Filter(serial, _integer(value.index, 0, 0xffffffff, "index"),
                    _integer(value.vendor_id, 0, 0xffff, "vendor_id"),
                    _integer(value.product_id, 0, 0xffff, "product_id"),
                    _integer(value.min_bcd_device, 0, 0xffff, "min_bcd_device"),
                    _integer(value.max_bcd_device, 0, 0xffff, "max_bcd_device"))

    _DeviceResult = _result_type("_DeviceResult", C.c_void_p)
    _CountResult = _result_type("_CountResult", C.c_uint32)
    _VersionResult = _result_type("_VersionResult", C.c_uint8 * 3)
    _IntResult = _result_type("_IntResult", C.c_int)
    _SizeResult = _result_type("_SizeResult", C.c_size_t)
    _U8Result = _result_type("_U8Result", C.c_uint8)
    _result_type = staticmethod(_result_type)
    _DisconnectCallback = C.CFUNCTYPE(None, C.c_char_p, C.c_void_p)
    _RawCallback = C.CFUNCTYPE(None, C.c_int16, C.POINTER(C.c_uint8), C.c_size_t, C.c_void_p)
    _TypedCallback = C.CFUNCTYPE(None, C.c_int, C.c_void_p, C.c_void_p)
    _COMMANDS = {
        "maple": (_Maple, [C.POINTER(C.c_uint8), C.c_size_t, C.c_int]),
        "maple32": (_Maple32, [C.POINTER(C.c_uint32), C.c_size_t, C.c_int]),
        "player_reset": (_Reset, [C.c_int8]),
        "change_player_display": (_Empty, [C.c_uint8, C.c_uint8]),
        "get_dc_summary": (_Summary, [C.c_uint8]),
        "get_interface_version": (_InterfaceVersion, []),
        "get_controller_state": (_ControllerResponse, [C.c_uint8]),
        "refresh_gamepad": (_Empty, [C.c_uint8]),
        "get_connected_gamepads": (_Gamepads, []),
    }

    def __init__(self, path=None):
        if path is None:
            if sys.platform == "win32":
                name = "dream_pico_port_api.dll"
            elif sys.platform == "darwin":
                name = "libdream_pico_port_api.dylib"
            else:
                name = "libdream_pico_port_api.so"
            bundled = os.path.join(os.path.dirname(__file__), name)
            path = bundled if os.path.isfile(bundled) else ctypes.util.find_library("dream_pico_port_api")
        if not path:
            raise OSError("DreamPicoPort shared library not found")
        self._libusb = None
        if sys.platform == "win32" and os.path.isabs(path):
            dependency = os.path.join(os.path.dirname(path), "libusb-1.0.dll")
            if os.path.isfile(dependency):
                self._libusb = C.CDLL(dependency)
        self._lib = C.CDLL(path)
        self._configure()

    def _configure(self):
        def bind(name, result, *args):
            fn = getattr(self._lib, "dpp_" + name)
            fn.restype = result
            fn.argtypes = list(args)

        p = C.c_void_p
        bind("last_error", C.c_char_p)
        bind("filter_init", None, C.POINTER(_Filter))
        bind("find", __class__._DeviceResult, C.POINTER(_Filter))
        bind("open", __class__._DeviceResult, C.c_ssize_t)
        bind("get_count", __class__._CountResult, C.POINTER(_Filter))
        bind("set_max_addr", None, C.c_uint64)
        bind("destroy", None, p)
        for name in ("get_serial", "get_device_error"):
            bind(name, C.c_int, p, C.c_void_p, C.c_size_t, C.POINTER(C.c_size_t))
        for name, result in (("get_version", __class__._VersionResult), ("is_connected", __class__._IntResult),
                            ("get_num_waiting", __class__._SizeResult), ("get_interface_number", __class__._IntResult),
                            ("get_ep_in", __class__._U8Result), ("get_ep_out", __class__._U8Result)):
            bind(name, result, p)
        bind("connect", C.c_int, p, __class__._DisconnectCallback, p)
        bind("disconnect", C.c_int, p)
        bind("send_raw", C.c_int, p, C.c_uint8, C.POINTER(C.c_uint8), C.c_size_t,
            __class__._RawCallback, p, C.c_uint32, C.POINTER(C.c_uint64))
        bind("send_raw_sync", _RawResponse, p, C.c_uint8, C.POINTER(C.c_uint8), C.c_size_t,
            C.c_uint32)
        for name, (response, args) in __class__._COMMANDS.items():
            bind("send_" + name, C.c_int, p, *args, __class__._TypedCallback, p,
                C.c_uint32, C.POINTER(C.c_uint64))
            bind("send_" + name + "_sync", response, p, *args, C.c_uint32)

    def _check(self, status):
        if status:
            message = self._lib.dpp_last_error()
            raise DreamPicoPortError(status, message.decode("utf-8", errors="replace") if message else "")

_library = None
_library_lock = threading.Lock()

def _ensure_library():
    global _library
    global _library_lock
    if _library is None: # This check is atomic and doesn't require acquiring the lock
        with _library_lock:
            if _library is None: # This check ensures only one thread initializes the library
                _library = _Library()


_completion_executor = ThreadPoolExecutor(thread_name_prefix="dpp-completion")
_pending = {}
_pending_lock = threading.Lock()
_tokens = itertools.count(1)


def _register_pending(device, future, response_type):
    with _pending_lock:
        token = next(_tokens)
        _pending[token] = (device, future, response_type)
        return token


def _pop_pending(token):
    with _pending_lock:
        return _pending.pop(token)


@_Library._TypedCallback
def _typed_callback(status, pointer, token):
    device, future, response_type = _pop_pending(token)
    try:
        device._library._check(status)
        response = C.cast(pointer, C.POINTER(response_type)).contents
        result = _copy_response(response)
    except Exception as error:
        _completion_executor.submit(future.set_exception, error)
    else:
        _completion_executor.submit(future.set_result, result)


@_Library._RawCallback
def _raw_callback(command, pointer, size, token):
    _, future, _ = _pop_pending(token)
    try:
        result = Response(command, RawData(bytes(pointer[:size])))
    except Exception as error:
        _completion_executor.submit(future.set_exception, error)
    else:
        _completion_executor.submit(future.set_result, result)


def _notify_disconnect(callback, reason):
    try:
        callback(reason)
    except Exception:
        logging.getLogger(__name__).exception("Disconnect callback failed")


def _close_finalized_device(device):
    try:
        device.close()
    except Exception:
        logging.getLogger(__name__).exception("Failed to close finalized device")


# Finalizers can run on native callback threads or while executor locks are held.
_cleanup_queue = queue.SimpleQueue()


# This thread target ensures that cleanup is always handled within Python context.
def _cleanup_devices():
    while True:
        _close_finalized_device(_cleanup_queue.get())


threading.Thread(target=_cleanup_devices, name="dpp-cleanup", daemon=True).start()


class DppDevice:
    """The public entrypoint for interacting with DreamPicoPort devices."""
    def __init__(self, library:_Library, handle:C.c_void_p):
        self._library = library
        self._handle = handle
        self._lock = threading.RLock()
        self._disconnect_callback = None

    def _device(self) -> C.c_void_p:
        if not self._handle:
            raise RuntimeError("Device is closed")
        return self._handle

    @staticmethod
    def find(filter:Filter=Filter()) -> DppDevice:
        """Find the first DreamPicoPort device matching the given filter.
        Raises DreamPicoPortError if no matching device is found."""
        _ensure_library()
        result = _library._lib.dpp_find(_Library._native_filter(filter))
        _library._check(result.status)
        return DppDevice(_library, result.value)

    @staticmethod
    def open(fd) -> DppDevice:
        """Open a DreamPicoPort device by file descriptor.
        Raises DreamPicoPortError if the device cannot be opened."""
        _ensure_library()
        result = _library._lib.dpp_open(fd)
        _library._check(result.status)
        return DppDevice(_library, result.value)

    @staticmethod
    def count(filter:Filter=None) -> int:
        """Get the count of DreamPicoPort devices matching the given filter.
        Raises DreamPicoPortError if the count cannot be retrieved."""
        _ensure_library()
        result = _library._lib.dpp_get_count(_Library._native_filter(filter))
        _library._check(result.status)
        return result.value

    @staticmethod
    def set_max_addr(max_addr):
        """Sets the maximum return address value used to tag each command"""
        _ensure_library()
        max_addr = _integer(max_addr, 0, 0xffffffffffffffff, "max_addr")
        _library._lib.dpp_set_max_addr(max_addr)

    def close(self):
        """Closes and invalidates this DppDevice. This must not be called within callback context."""
        with self._lock:
            if self._handle:
                self._library._lib.dpp_destroy(self._handle)
                self._handle = None
                self._disconnect_callback = None

    def __del__(self):
        # Note: __del__ will not be called again for the same object after resurrection.
        # Closing the handle within a callback would be invalid, so we defer it to a cleanup thread.
        # Disconnect is safe within callback context, so we do it immediately.
        if getattr(self, "_handle", None):
            self.disconnect()
            _cleanup_queue.put(self) # object resurrection here

    def __enter__(self):
        self._device()
        return self

    def __exit__(self, *args):
        self.close()

    def _string(self, name):
        with self._lock:
            fn = getattr(self._library._lib, "dpp_" + name)
            size = C.c_size_t()
            self._library._check(fn(self._device(), None, 0, C.byref(size)))
            buf = C.create_string_buffer(size.value)
            self._library._check(fn(self._device(), buf, size.value, C.byref(size)))
            return buf.value.decode("utf-8", errors="replace")

    def _value(self, name):
        with self._lock:
            result = getattr(self._library._lib, "dpp_" + name)(self._device())
            self._library._check(result.status)
            return result.value

    @property
    def serial(self) -> str:
        """Returns the serial number of the device."""
        return self._string("get_serial")

    @property
    def last_device_error(self) -> str:
        """Returns the last device error description as a string."""
        return self._string("get_device_error")

    @property
    def version(self) -> tuple:
        """Returns the version of the device as a 3-point (major, minor, patch) tuple."""
        return tuple(self._value("get_version"))

    @property
    def is_connected(self) -> bool:
        """Returns True if the device is currently connected, False otherwise."""
        return bool(self._value("is_connected"))

    @property
    def num_waiting(self) -> int:
        """Returns the number of waiting responses"""
        return self._value("get_num_waiting")

    @property
    def interface_number(self) -> int:
        """Returns the USB interface number of the device."""
        return self._value("get_interface_number")

    @property
    def ep_in(self) -> int:
        """Returns the USB endpoint number for incoming data."""
        return self._value("get_ep_in")

    @property
    def ep_out(self) -> int:
        """Returns the USB endpoint number for outgoing data."""
        return self._value("get_ep_out")

    def connect(self, on_disconnect:Callable[[str], None]|None=None):
        """
        Connect to the device, optionally providing a callback for disconnection events.
        Raises DreamPicoPortError if the connection fails.
        """
        def disconnected(reason, _):
            if on_disconnect is not None:
                text = reason.decode("utf-8", errors="replace") if reason else ""
                _completion_executor.submit(_notify_disconnect, on_disconnect, text)

        with self._lock:
            callback = _Library._DisconnectCallback(disconnected) if on_disconnect else _Library._DisconnectCallback()
            self._library._check(self._library._lib.dpp_connect(self._device(), callback, None))
            self._disconnect_callback = callback

    def disconnect(self):
        """Disconnects from the device.
        Raises DreamPicoPortError if disconnection fails."""
        with self._lock:
            self._library._check(self._library._lib.dpp_disconnect(self._device()))
            self._disconnect_callback = None

    def _sync(self, name, args, timeout_ms) -> Response:
        _integer(timeout_ms, 0, 0xffffffff, "timeout_ms")
        with self._lock:
            response = getattr(self._library._lib, "dpp_send_" + name + "_sync")(
                self._device(), *args, timeout_ms)
            self._library._check(response.status)
            return _copy_response(response)

    def _async(self, name, args, timeout_ms) -> PendingCommand:
        _integer(timeout_ms, 0, 0xffffffff, "timeout_ms")
        response_type = _Library._COMMANDS[name][0]
        future = Future()
        future.set_running_or_notify_cancel()
        with self._lock:
            token = _register_pending(self, future, response_type)
            try:
                request_id = C.c_uint64()
                status = getattr(self._library._lib, "dpp_send_" + name)(
                    self._device(), *args, _typed_callback, token, timeout_ms, C.byref(request_id))
                self._library._check(status)
                return PendingCommand(request_id.value, future)
            except BaseException:
                with _pending_lock:
                    _pending.pop(token, None)
                raise

    def send_raw(self, cmd:int, payload:bytes|bytearray=b"", timeout_ms:int=1000) -> PendingCommand:
        """Sends a raw command to the device asynchronously.

        Args:
            cmd: The DreamPicoPort command byte.
            payload: The payload as bytes or bytearray.
            timeout_ms: Response timeout in milliseconds.

        Returns:
            A PendingCommand representing the asynchronous operation.
        """
        _integer(cmd, 0, 0xff, "cmd")
        _integer(timeout_ms, 0, 0xffffffff, "timeout_ms")
        payload = bytes(payload)
        data = (C.c_uint8 * len(payload)).from_buffer_copy(payload)
        future = Future()
        future.set_running_or_notify_cancel()
        with self._lock:
            token = _register_pending(self, future, None)
            try:
                request_id = C.c_uint64()
                status = self._library._lib.dpp_send_raw(
                    self._device(), cmd, data, len(payload), _raw_callback, token, timeout_ms, C.byref(request_id))
                self._library._check(status)
                return PendingCommand(request_id.value, future)
            except BaseException:
                with _pending_lock:
                    _pending.pop(token, None)
                raise

    def send_raw_sync(self, cmd:int, payload:bytes|bytearray=b"", timeout_ms:int=1000) -> Response:
        """Sends a raw command to the device synchronously.

        Args:
            cmd: The DreamPicoPort command byte.
            payload: The payload as bytes or bytearray.
            timeout_ms: Response timeout in milliseconds.

        Returns:
            A Response representing the result of the operation.
        """
        _integer(cmd, 0, 0xff, "cmd")
        _integer(timeout_ms, 0, 0xffffffff, "timeout_ms")
        payload = bytes(payload)
        data = (C.c_uint8 * len(payload)).from_buffer_copy(payload)
        return self._sync("raw", (cmd, data, len(payload)), timeout_ms)

    @staticmethod
    def _packet(packet, element):
        values = tuple(packet)
        maximum = (1 << (C.sizeof(element) * 8)) - 1
        for value in values:
            _integer(value, 0, maximum, "packet element")
        return (element * len(values))(*values), len(values)

    def send_maple(self, packet:bytes|bytearray, emu:bool=False, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a Maple packet to the device.

        Args:
            packet: The packet data as bytes or bytearray (first byte is command).
            emu: True if this packet was sent by an emulator or False for general purpose.
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        data, count = self._packet(packet, C.c_uint8)
        return (self._async if asynchronous else self._sync)("maple", (data, count, emu), timeout_ms)

    def send_maple32(self, packet:list[int], emu:bool=False, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a Maple32 packet to the device.

        Args:
            packet: The packet data as a list of U32 integers (MSB of first element is command).
            emu: True if this packet was sent by an emulator or False for general purpose.
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        data, count = self._packet(packet, C.c_uint32)
        return (self._async if asynchronous else self._sync)("maple32", (data, count, emu), timeout_ms)

    def send_player_reset(self, index:int=-1, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a player reset command to display the hardware player character (A-D) on the screen.

        Args:
            index: The player index to reset (-1 for all players).
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        _integer(index, -1, 3, "index")
        return (self._async if asynchronous else self._sync)("player_reset", (index,), timeout_ms)

    def send_change_player_display(self, index:int, to_index:int, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a command to change the displayed player character (A-D) on the screen.

        Args:
            index: The current player index.
            to_index: The new player index to display.
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        _integer(index, 0, 3, "index")
        _integer(to_index, 0, 3, "to_index")
        return (self._async if asynchronous else self._sync)(
            "change_player_display", (index, to_index), timeout_ms)

    def send_get_dc_summary(self, index:int, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a command to get the DC summary for a specific player.

        Args:
            index: The player index.
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        _integer(index, 0, 3, "index")
        return (self._async if asynchronous else self._sync)("get_dc_summary", (index,), timeout_ms)

    def send_get_interface_version(self, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a command to get the API version.

        Args:
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        return (self._async if asynchronous else self._sync)("get_interface_version", (), timeout_ms)

    def send_get_controller_state(self, index:int, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a command to get the button state of a specific controller.

        Args:
            index: The controller index.
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        _integer(index, 0, 3, "index")
        return (self._async if asynchronous else self._sync)("get_controller_state", (index,), timeout_ms)

    def send_refresh_gamepad(self, index:int, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a command to refresh the state of a specific gamepad to the USB interrupt for the gamepad device.
        This helps correct some issues with the gamepad state not being properly updated on the host system.

        Args:
            index: The gamepad index.
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        _integer(index, 0, 3, "index")
        return (self._async if asynchronous else self._sync)("refresh_gamepad", (index,), timeout_ms)

    def send_get_connected_gamepads(self, timeout_ms:int=1000, asynchronous:bool=False) -> PendingCommand|Response:
        """Sends a command to get the list of connected gamepads.

        Args:
            timeout_ms: Response timeout in milliseconds.
            asynchronous: Whether to send asynchronously.

        Returns:
            PendingCommand or Response depending on asynchronous flag.
        """
        return (self._async if asynchronous else self._sync)("get_connected_gamepads", (), timeout_ms)

find = DppDevice.find
open = DppDevice.open
count = DppDevice.count
set_max_addr = DppDevice.set_max_addr

__all__ = [
    "Button",
    "Command",
    "ControllerState",
    "DppDevice",
    "DreamPicoPortError",
    "Filter",
    "GamepadState",
    "GamepadsData",
    "Hat",
    "InterfaceVersionData",
    "Maple32Data",
    "MapleData",
    "PendingCommand",
    "PlayerResetData",
    "RawData",
    "Response",
    "Status",
    "SummaryData",
    "SummaryFunction",
    "SummaryPeripheral",
    "count",
    "find",
    "open",
    "set_max_addr",
]
