using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace DreamPicoPortApi
{
    public enum Status { Ok, InvalidArgument, DeviceError, OutOfMemory, Exception }
    public enum Command : short { Success = 0x0a, Attention = 0x0b, Failure = 0x0f, Invalid = 0xfe, SendFailure = -1, Timeout = -2, Disconnect = -3 }
    public enum Hat : byte { Centered, Up, UpRight, Right, DownRight, Down, DownLeft, Left, UpLeft }
    public enum GamepadState : byte { Unavailable, NotConnected, Connected }
    public enum Button
    {
        A = 0, B = 1, C = 2, X = 3, Y = 4, Z = 5, DpadBR = 6, DpadBL = 7,
        DpadBD = 8, DpadBU = 9, D = 10, Start = 11, Vmu1A = 12, Vmu1B = 15,
        Vmu1U = 16, Vmu1D = 17, Vmu1L = 18, Vmu1R = 19, ChangeDetect = 20
    }

    public sealed class DreamPicoPortException : Exception
    {
        public Status Status { get; }
        internal DreamPicoPortException(Status status, string message) : base(message) { Status = status; }
    }

    public sealed class Filter
    {
        public string Serial { get; set; } = "";
        public uint Index { get; set; }
        public ushort VendorId { get; set; } = 0x1209;
        public ushort ProductId { get; set; } = 0x2f07;
        public ushort MinBcdDevice { get; set; } = 0x0121;
        public ushort MaxBcdDevice { get; set; } = 0xffff;
    }

    public sealed class Response<T>
    {
        public short Command { get; }
        public T Data { get; }
        internal Response(short command, T data) { Command = command; Data = data; }
    }

    public sealed class MapleData
    {
        public byte[] Packet { get; }
        public MapleData(byte[] packet) { Packet = packet; }
    }

    public sealed class Maple32Data
    {
        public uint[] Packet { get; }
        public Maple32Data(uint[] packet) { Packet = packet; }
    }

    public sealed class RawData
    {
        public byte[] Payload { get; }
        public RawData(byte[] payload) { Payload = payload; }
    }

    public sealed class PlayerResetData
    {
        public byte NumReset { get; }
        public PlayerResetData(byte numReset) { NumReset = numReset; }
    }

    public sealed class PendingCommand<T>
    {
        public ulong Id { get; internal set; }
        public Task<Response<T>> Response { get; internal set; }
    }

    public struct ControllerState
    {
        public sbyte X, Y, Z, Rz, Rx, Ry;
        public byte Hat;
        public uint Buttons;
        public byte Pad;
    }

    public struct SummaryFunction
    {
        public uint Code;
        public uint Definition;
    }

    public sealed class SummaryPeripheral
    {
        public SummaryFunction[] Functions { get; }
        public SummaryPeripheral(SummaryFunction[] functions) { Functions = functions; }
    }

    public sealed class SummaryData
    {
        public SummaryPeripheral[] Peripherals { get; }
        public SummaryData(SummaryPeripheral[] peripherals) { Peripherals = peripherals; }
    }

    public sealed class InterfaceVersionData
    {
        public byte Major { get; }
        public byte Minor { get; }
        public InterfaceVersionData(byte major, byte minor) { Major = major; Minor = minor; }
    }

    public sealed class GamepadsData
    {
        public byte[] States { get; }
        public GamepadsData(byte[] states) { States = states; }
    }

    public sealed class DppDevice : IDisposable
    {
        private readonly object gate = new object();
        private IntPtr handle;
        private Native.DisconnectCallback disconnectCallback;

        private static IntPtr MakeFilter(Filter filter)
        {
            if (filter == null) return IntPtr.Zero;
            if (filter.Serial != null && filter.Serial.IndexOf('\0') >= 0)
                throw new ArgumentException("Serial must not contain NUL", nameof(filter));
            var value = new Native.Filter {
                Serial = Native.ToUtf8(filter.Serial), Index = filter.Index,
                VendorId = filter.VendorId, ProductId = filter.ProductId,
                MinBcdDevice = filter.MinBcdDevice, MaxBcdDevice = filter.MaxBcdDevice
            };
            try {
                IntPtr pointer = Marshal.AllocHGlobal(Marshal.SizeOf<Native.Filter>());
                try {
                    Marshal.StructureToPtr(value, pointer, false);
                    return pointer;
                } catch { Marshal.FreeHGlobal(pointer); throw; }
            } catch { Marshal.FreeHGlobal(value.Serial); throw; }
        }

        private static void FreeFilter(IntPtr pointer)
        {
            if (pointer == IntPtr.Zero) return;
            Marshal.FreeHGlobal(Marshal.PtrToStructure<Native.Filter>(pointer).Serial);
            Marshal.FreeHGlobal(pointer);
        }

        public static DppDevice Find(Filter filter = null)
        {
            IntPtr pointer = MakeFilter(filter);
            try {
                var result = Native.Find(pointer);
                Native.Check(result.Status);
                return new DppDevice(result.Value);
            } finally { FreeFilter(pointer); }
        }

        public static DppDevice Open(IntPtr fileDescriptor)
        {
            var result = Native.Open(fileDescriptor);
            Native.Check(result.Status);
            return new DppDevice(result.Value);
        }

        public static uint Count(Filter filter = null)
        {
            IntPtr pointer = MakeFilter(filter);
            try {
                var result = Native.Count(pointer);
                Native.Check(result.Status);
                return result.Value;
            } finally { FreeFilter(pointer); }
        }

        public static void SetMaxAddress(ulong value) { Native.SetMaxAddress(value); }

        internal DppDevice(IntPtr handle) { this.handle = handle; }
        private IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(DppDevice));

        ~DppDevice() { Release(); }

        public void Dispose()
        {
            Release();
            GC.SuppressFinalize(this);
        }

        private void Release()
        {
            lock (gate) {
                if (handle == IntPtr.Zero) return;
                Native.Destroy(handle);
                GC.KeepAlive(disconnectCallback);
                handle = IntPtr.Zero;
                disconnectCallback = null;
            }
        }

        public void Connect(Action<string> onDisconnect = null)
        {
            lock (gate) {
                Native.DisconnectCallback callback = onDisconnect == null ? null :
                    new Native.DisconnectCallback((reason, user) => {
                        string text = Native.FromUtf8(reason);
                        ThreadPool.QueueUserWorkItem(_ => {
                            try { onDisconnect(text); }
                            catch (Exception e) { Trace.TraceError("Disconnect callback failed: {0}", e); }
                        });
                    });
                Native.Check(Native.Connect(Handle, callback, IntPtr.Zero));
                disconnectCallback = callback;
            }
        }

        public void Disconnect()
        {
            lock (gate) {
                Native.Check(Native.Disconnect(Handle));
                disconnectCallback = null;
            }
        }

        private string ReadString(Native.StringGetter getter)
        {
            lock (gate) {
                UIntPtr required;
                Native.Check(getter(Handle, IntPtr.Zero, UIntPtr.Zero, out required));
                IntPtr buffer = Marshal.AllocHGlobal(checked((int)required.ToUInt64()));
                try {
                    Native.Check(getter(Handle, buffer, required, out required));
                    return Native.FromUtf8(buffer);
                } finally { Marshal.FreeHGlobal(buffer); }
            }
        }

        public string Serial => ReadString(Native.GetSerial);
        public string LastDeviceError => ReadString(Native.GetDeviceError);
        public byte[] Version { get { lock (gate) { var r = Native.GetVersion(Handle); Native.Check(r.Status); return new[] { r.A, r.B, r.C }; } } }
        public bool IsConnected { get { lock (gate) { var r = Native.IsConnected(Handle); Native.Check(r.Status); return r.Value != 0; } } }
        public ulong NumWaiting { get { lock (gate) { var r = Native.GetNumWaiting(Handle); Native.Check(r.Status); return r.Value.ToUInt64(); } } }
        public int InterfaceNumber { get { lock (gate) { var r = Native.GetInterfaceNumber(Handle); Native.Check(r.Status); return r.Value; } } }
        public byte EpIn { get { lock (gate) { var r = Native.GetEpIn(Handle); Native.Check(r.Status); return r.Value; } } }
        public byte EpOut { get { lock (gate) { var r = Native.GetEpOut(Handle); Native.Check(r.Status); return r.Value; } } }

        private static Response<T> Copy<T>(Native.Header header, T value)
        {
            Native.Check(header.Status);
            return new Response<T>(header.Cmd, value);
        }
        private static bool IsSuccess(Native.Header header) =>
            header.Status == Status.Ok && header.Cmd == (short)Command.Success;
        private static byte[] Bytes(IntPtr pointer, UIntPtr count)
        {
            int length = checked((int)count.ToUInt64());
            byte[] result = new byte[length];
            if (length != 0) Marshal.Copy(pointer, result, 0, length);
            return result;
        }
        private static Response<MapleData> CopyMaple(Native.Maple r) =>
            Copy(r.Header, IsSuccess(r.Header) ? new MapleData(Bytes(r.Packet, r.Count)) : null);
        private static Response<Maple32Data> CopyMaple32(Native.Maple r)
        {
            uint[] values = null;
            if (IsSuccess(r.Header)) {
                int length = checked((int)r.Count.ToUInt64());
                values = new uint[length];
                for (int i = 0; i < length; i++) values[i] = unchecked((uint)Marshal.ReadInt32(r.Packet, checked(i * 4)));
            }
            return Copy(r.Header, values == null ? null : new Maple32Data(values));
        }
        private static Response<PlayerResetData> CopyReset(Native.Reset r) =>
            Copy(r.Header, IsSuccess(r.Header) ? new PlayerResetData(r.NumReset) : null);
        private static Response<bool> CopyEmpty(Native.Header r) => Copy(r, true);
        private static Response<InterfaceVersionData> CopyInterface(Native.Interface r) =>
            Copy(r.Header, IsSuccess(r.Header) ? new InterfaceVersionData(r.Major, r.Minor) : null);
        private static Response<ControllerState?> CopyController(Native.ControllerResponse r) =>
            Copy(r.Header, IsSuccess(r.Header) ? r.State : (ControllerState?)null);
        private static Response<GamepadsData> CopyGamepads(Native.Gamepads r) =>
            Copy(r.Header, IsSuccess(r.Header) ? new GamepadsData(new[] { r.A, r.B, r.C, r.D }) : null);
        private static Response<RawData> CopyRaw(Native.RawResponse r) =>
            Copy(new Native.Header { Status = r.Status, Cmd = r.Cmd }, new RawData(Bytes(r.Payload, r.Size)));
        private static Response<SummaryData> CopySummary(Native.Summary r)
        {
            SummaryData result = null;
            if (IsSuccess(r.Header)) {
                int count = checked((int)r.Count.ToUInt64());
                var peripherals = new SummaryPeripheral[count];
                int psize = Marshal.SizeOf<Native.Peripheral>();
                int fsize = Marshal.SizeOf<SummaryFunction>();
                for (int i = 0; i < count; i++) {
                    var p = Marshal.PtrToStructure<Native.Peripheral>(IntPtr.Add(r.Peripherals, checked(i * psize)));
                    var functions = new SummaryFunction[checked((int)p.Count.ToUInt64())];
                    for (int j = 0; j < functions.Length; j++)
                        functions[j] = Marshal.PtrToStructure<SummaryFunction>(IntPtr.Add(p.Functions, checked(j * fsize)));
                    peripherals[i] = new SummaryPeripheral(functions);
                }
                result = new SummaryData(peripherals);
            }
            return Copy(r.Header, result);
        }

        public Response<MapleData> SendMaple(byte[] packet, bool emu = false, uint timeoutMs = 1000)
        { lock (gate) return CopyMaple(Native.SendMapleSync(Handle, packet, (UIntPtr)packet.Length, emu ? 1 : 0, timeoutMs)); }
        public Response<Maple32Data> SendMaple32(uint[] packet, bool emu = false, uint timeoutMs = 1000)
        { lock (gate) return CopyMaple32(Native.SendMaple32Sync(Handle, packet, (UIntPtr)packet.Length, emu ? 1 : 0, timeoutMs)); }
        public Response<PlayerResetData> SendPlayerReset(sbyte index = -1, uint timeoutMs = 1000)
        { lock (gate) return CopyReset(Native.SendPlayerResetSync(Handle, index, timeoutMs)); }
        public Response<bool> SendChangePlayerDisplay(byte index, byte toIndex, uint timeoutMs = 1000)
        { lock (gate) return CopyEmpty(Native.SendChangePlayerDisplaySync(Handle, index, toIndex, timeoutMs)); }
        public Response<SummaryData> SendGetDcSummary(byte index, uint timeoutMs = 1000)
        { lock (gate) return CopySummary(Native.SendGetDcSummarySync(Handle, index, timeoutMs)); }
        public Response<InterfaceVersionData> SendGetInterfaceVersion(uint timeoutMs = 1000)
        { lock (gate) return CopyInterface(Native.SendGetInterfaceVersionSync(Handle, timeoutMs)); }
        public Response<ControllerState?> SendGetControllerState(byte index, uint timeoutMs = 1000)
        { lock (gate) return CopyController(Native.SendGetControllerStateSync(Handle, index, timeoutMs)); }
        public Response<bool> SendRefreshGamepad(byte index, uint timeoutMs = 1000)
        { lock (gate) return CopyEmpty(Native.SendRefreshGamepadSync(Handle, index, timeoutMs)); }
        public Response<GamepadsData> SendGetConnectedGamepads(uint timeoutMs = 1000)
        { lock (gate) return CopyGamepads(Native.SendGetConnectedGamepadsSync(Handle, timeoutMs)); }
        public Response<RawData> SendRawSync(byte command, byte[] payload, uint timeoutMs = 1000)
        {
            if (payload == null) throw new ArgumentNullException(nameof(payload));
            lock (gate) return CopyRaw(Native.SendRawSync(Handle, command, payload, (UIntPtr)payload.Length, timeoutMs));
        }

        private interface IPending { void Complete(Status status, IntPtr response); }
        private sealed class Pending<TNative, T> : IPending where TNative : struct
        {
            internal readonly TaskCompletionSource<Response<T>> Source =
                new TaskCompletionSource<Response<T>>(TaskCreationOptions.RunContinuationsAsynchronously);
            private readonly Func<TNative, Response<T>> copy;
            private readonly DppDevice owner;
            internal Pending(DppDevice owner, Func<TNative, Response<T>> copy) { this.owner = owner; this.copy = copy; }
            public void Complete(Status status, IntPtr response)
            {
                try {
                    Native.Check(status);
                    Source.TrySetResult(copy(Marshal.PtrToStructure<TNative>(response)));
                } catch (Exception e) { Source.TrySetException(e); }
                finally { GC.KeepAlive(owner); }
            }
        }
        private static readonly Native.TypedCallback typedCallback = (status, response, user) => {
            var root = GCHandle.FromIntPtr(user);
            try { ((IPending)root.Target).Complete(status, response); }
            finally { root.Free(); }
        };
        private delegate Status Start(IntPtr device, Native.TypedCallback callback, IntPtr user, out ulong id);
        private PendingCommand<T> SendAsync<TNative, T>(Start start, Func<TNative, Response<T>> copy) where TNative : struct
        {
            lock (gate) {
                var pending = new Pending<TNative, T>(this, copy);
                var root = GCHandle.Alloc(pending);
                ulong id;
                Status status;
                try { status = start(Handle, typedCallback, GCHandle.ToIntPtr(root), out id); }
                catch { root.Free(); throw; }
                if (status != Status.Ok) { root.Free(); Native.Check(status); }
                return new PendingCommand<T> { Id = id, Response = pending.Source.Task };
            }
        }

        public PendingCommand<MapleData> SendMapleAsync(byte[] packet, bool emu = false, uint timeoutMs = 1000) =>
            SendAsync<Native.Maple, MapleData>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendMaple(d, packet, (UIntPtr)packet.Length, emu ? 1 : 0, cb, u, timeoutMs, out id), CopyMaple);
        public PendingCommand<Maple32Data> SendMaple32Async(uint[] packet, bool emu = false, uint timeoutMs = 1000) =>
            SendAsync<Native.Maple, Maple32Data>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendMaple32(d, packet, (UIntPtr)packet.Length, emu ? 1 : 0, cb, u, timeoutMs, out id), CopyMaple32);
        public PendingCommand<PlayerResetData> SendPlayerResetAsync(sbyte index = -1, uint timeoutMs = 1000) =>
            SendAsync<Native.Reset, PlayerResetData>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendPlayerReset(d, index, cb, u, timeoutMs, out id), CopyReset);
        public PendingCommand<bool> SendChangePlayerDisplayAsync(byte index, byte toIndex, uint timeoutMs = 1000) =>
            SendAsync<Native.Header, bool>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendChangePlayerDisplay(d, index, toIndex, cb, u, timeoutMs, out id), CopyEmpty);
        public PendingCommand<SummaryData> SendGetDcSummaryAsync(byte index, uint timeoutMs = 1000) =>
            SendAsync<Native.Summary, SummaryData>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendGetDcSummary(d, index, cb, u, timeoutMs, out id), CopySummary);
        public PendingCommand<InterfaceVersionData> SendGetInterfaceVersionAsync(uint timeoutMs = 1000) =>
            SendAsync<Native.Interface, InterfaceVersionData>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendGetInterfaceVersion(d, cb, u, timeoutMs, out id), CopyInterface);
        public PendingCommand<ControllerState?> SendGetControllerStateAsync(byte index, uint timeoutMs = 1000) =>
            SendAsync<Native.ControllerResponse, ControllerState?>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendGetControllerState(d, index, cb, u, timeoutMs, out id), CopyController);
        public PendingCommand<bool> SendRefreshGamepadAsync(byte index, uint timeoutMs = 1000) =>
            SendAsync<Native.Header, bool>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendRefreshGamepad(d, index, cb, u, timeoutMs, out id), CopyEmpty);
        public PendingCommand<GamepadsData> SendGetConnectedGamepadsAsync(uint timeoutMs = 1000) =>
            SendAsync<Native.Gamepads, GamepadsData>((IntPtr d, Native.TypedCallback cb, IntPtr u, out ulong id) =>
                Native.SendGetConnectedGamepads(d, cb, u, timeoutMs, out id), CopyGamepads);

        private sealed class RawPending
        {
            internal readonly DppDevice Owner;
            internal readonly TaskCompletionSource<Response<RawData>> Source =
                new TaskCompletionSource<Response<RawData>>(TaskCreationOptions.RunContinuationsAsynchronously);
            internal RawPending(DppDevice owner) { Owner = owner; }
        }
        private static readonly Native.RawCallback rawCallback = (command, payload, size, user) => {
            var root = GCHandle.FromIntPtr(user);
            try {
                var pending = (RawPending)root.Target;
                try { pending.Source.TrySetResult(new Response<RawData>(command, new RawData(Bytes(payload, size)))); }
                catch (Exception e) { pending.Source.TrySetException(e); }
                finally { GC.KeepAlive(pending.Owner); }
            } finally { root.Free(); }
        };
        public PendingCommand<RawData> SendRaw(byte command, byte[] payload, uint timeoutMs = 1000)
        {
            if (payload == null) throw new ArgumentNullException(nameof(payload));
            lock (gate) {
                var pending = new RawPending(this);
                var root = GCHandle.Alloc(pending);
                ulong id;
                Status status;
                try { status = Native.SendRaw(Handle, command, payload, (UIntPtr)payload.Length, rawCallback, GCHandle.ToIntPtr(root), timeoutMs, out id); }
                catch { root.Free(); throw; }
                if (status != Status.Ok) { root.Free(); Native.Check(status); }
                return new PendingCommand<RawData> { Id = id, Response = pending.Source.Task };
            }
        }
    }

    internal static class Native
    {
        private const string Dll = "dream_pico_port_api";
        [StructLayout(LayoutKind.Sequential)] internal struct Filter { public IntPtr Serial; public uint Index; public ushort VendorId, ProductId, MinBcdDevice, MaxBcdDevice; }
        [StructLayout(LayoutKind.Sequential)] internal struct DeviceResult { public Status Status; public IntPtr Value; }
        [StructLayout(LayoutKind.Sequential)] internal struct CountResult { public Status Status; public uint Value; }
        [StructLayout(LayoutKind.Sequential)] internal struct IntResult { public Status Status; public int Value; }
        [StructLayout(LayoutKind.Sequential)] internal struct SizeResult { public Status Status; public UIntPtr Value; }
        [StructLayout(LayoutKind.Sequential)] internal struct U8Result { public Status Status; public byte Value; }
        [StructLayout(LayoutKind.Sequential)] internal struct VersionResult { public Status Status; public byte A, B, C; }
        [StructLayout(LayoutKind.Sequential)] internal struct Header { public Status Status; public short Cmd; }
        [StructLayout(LayoutKind.Sequential)] internal struct Maple { public Header Header; public IntPtr Packet; public UIntPtr Count; }
        [StructLayout(LayoutKind.Sequential)] internal struct RawResponse { public Status Status; public short Cmd; public IntPtr Payload; public UIntPtr Size; }
        [StructLayout(LayoutKind.Sequential)] internal struct Reset { public Status Status; public short Cmd; public byte NumReset; public Header Header => new Header { Status = Status, Cmd = Cmd }; }
        [StructLayout(LayoutKind.Sequential)] internal struct Interface { public Status Status; public short Cmd; public byte Major, Minor; public Header Header => new Header { Status = Status, Cmd = Cmd }; }
        [StructLayout(LayoutKind.Sequential)] internal struct ControllerResponse { public Header Header; public ControllerState State; }
        [StructLayout(LayoutKind.Sequential)] internal struct Gamepads { public Status Status; public short Cmd; public byte A, B, C, D; public Header Header => new Header { Status = Status, Cmd = Cmd }; }
        [StructLayout(LayoutKind.Sequential)] internal struct Summary { public Header Header; public IntPtr Peripherals; public UIntPtr Count; }
        [StructLayout(LayoutKind.Sequential)] internal struct Peripheral { public IntPtr Functions; public UIntPtr Count; }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate void TypedCallback(Status status, IntPtr response, IntPtr user);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate void RawCallback(short cmd, IntPtr payload, UIntPtr size, IntPtr user);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] internal delegate void DisconnectCallback(IntPtr reason, IntPtr user);
        internal delegate Status StringGetter(IntPtr device, IntPtr buffer, UIntPtr capacity, out UIntPtr required);
        internal static IntPtr ToUtf8(string text) {
            byte[] bytes = Encoding.UTF8.GetBytes((text ?? "") + "\0");
            IntPtr result = Marshal.AllocHGlobal(bytes.Length);
            Marshal.Copy(bytes, 0, result, bytes.Length);
            return result;
        }
        internal static string FromUtf8(IntPtr pointer) {
            if (pointer == IntPtr.Zero) return "";
            int length = 0;
            while (Marshal.ReadByte(pointer, length) != 0) length++;
            byte[] bytes = new byte[length];
            Marshal.Copy(pointer, bytes, 0, length);
            return Encoding.UTF8.GetString(bytes);
        }
        internal static void Check(Status status) {
            if (status != Status.Ok) throw new DreamPicoPortException(status, FromUtf8(LastError()));
        }
        [DllImport(Dll, EntryPoint = "dpp_last_error", CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr LastError();
        [DllImport(Dll, EntryPoint = "dpp_find", CallingConvention = CallingConvention.Cdecl)] internal static extern DeviceResult Find(IntPtr filter);
        [DllImport(Dll, EntryPoint = "dpp_open", CallingConvention = CallingConvention.Cdecl)] internal static extern DeviceResult Open(IntPtr fd);
        [DllImport(Dll, EntryPoint = "dpp_get_count", CallingConvention = CallingConvention.Cdecl)] internal static extern CountResult Count(IntPtr filter);
        [DllImport(Dll, EntryPoint = "dpp_set_max_addr", CallingConvention = CallingConvention.Cdecl)] internal static extern void SetMaxAddress(ulong value);
        [DllImport(Dll, EntryPoint = "dpp_destroy", CallingConvention = CallingConvention.Cdecl)] internal static extern void Destroy(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_connect", CallingConvention = CallingConvention.Cdecl)] internal static extern Status Connect(IntPtr device, DisconnectCallback callback, IntPtr user);
        [DllImport(Dll, EntryPoint = "dpp_disconnect", CallingConvention = CallingConvention.Cdecl)] internal static extern Status Disconnect(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_get_serial", CallingConvention = CallingConvention.Cdecl)] internal static extern Status GetSerial(IntPtr device, IntPtr buffer, UIntPtr capacity, out UIntPtr required);
        [DllImport(Dll, EntryPoint = "dpp_get_device_error", CallingConvention = CallingConvention.Cdecl)] internal static extern Status GetDeviceError(IntPtr device, IntPtr buffer, UIntPtr capacity, out UIntPtr required);
        [DllImport(Dll, EntryPoint = "dpp_get_version", CallingConvention = CallingConvention.Cdecl)] internal static extern VersionResult GetVersion(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_is_connected", CallingConvention = CallingConvention.Cdecl)] internal static extern IntResult IsConnected(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_get_num_waiting", CallingConvention = CallingConvention.Cdecl)] internal static extern SizeResult GetNumWaiting(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_get_interface_number", CallingConvention = CallingConvention.Cdecl)] internal static extern IntResult GetInterfaceNumber(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_get_ep_in", CallingConvention = CallingConvention.Cdecl)] internal static extern U8Result GetEpIn(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_get_ep_out", CallingConvention = CallingConvention.Cdecl)] internal static extern U8Result GetEpOut(IntPtr device);
        [DllImport(Dll, EntryPoint = "dpp_send_raw", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendRaw(IntPtr d, byte cmd, byte[] p, UIntPtr n, RawCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_raw_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern RawResponse SendRawSync(IntPtr d, byte cmd, byte[] p, UIntPtr n, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_maple", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendMaple(IntPtr d, byte[] p, UIntPtr n, int emu, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_maple_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Maple SendMapleSync(IntPtr d, byte[] p, UIntPtr n, int emu, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_maple32", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendMaple32(IntPtr d, uint[] p, UIntPtr n, int emu, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_maple32_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Maple SendMaple32Sync(IntPtr d, uint[] p, UIntPtr n, int emu, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_player_reset", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendPlayerReset(IntPtr d, sbyte i, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_player_reset_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Reset SendPlayerResetSync(IntPtr d, sbyte i, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_change_player_display", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendChangePlayerDisplay(IntPtr d, byte i, byte j, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_change_player_display_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Header SendChangePlayerDisplaySync(IntPtr d, byte i, byte j, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_get_dc_summary", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendGetDcSummary(IntPtr d, byte i, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_get_dc_summary_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Summary SendGetDcSummarySync(IntPtr d, byte i, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_get_interface_version", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendGetInterfaceVersion(IntPtr d, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_get_interface_version_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Interface SendGetInterfaceVersionSync(IntPtr d, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_get_controller_state", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendGetControllerState(IntPtr d, byte i, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_get_controller_state_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern ControllerResponse SendGetControllerStateSync(IntPtr d, byte i, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_refresh_gamepad", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendRefreshGamepad(IntPtr d, byte i, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_refresh_gamepad_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Header SendRefreshGamepadSync(IntPtr d, byte i, uint t);
        [DllImport(Dll, EntryPoint = "dpp_send_get_connected_gamepads", CallingConvention = CallingConvention.Cdecl)] internal static extern Status SendGetConnectedGamepads(IntPtr d, TypedCallback cb, IntPtr u, uint t, out ulong id);
        [DllImport(Dll, EntryPoint = "dpp_send_get_connected_gamepads_sync", CallingConvention = CallingConvention.Cdecl)] internal static extern Gamepads SendGetConnectedGamepadsSync(IntPtr d, uint t);
    }
}
