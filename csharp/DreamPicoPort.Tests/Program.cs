using System;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using DreamPicoPortApi;

internal static class Program
{
    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
    }

    private static async Task Main(string[] args)
    {
        string nativeLibrary = Environment.GetEnvironmentVariable("DPP_TEST_LIBRARY");
        if (!string.IsNullOrEmpty(nativeLibrary)) {
            NativeLibrary.SetDllImportResolver(typeof(DppDevice).Assembly, (name, assembly, searchPath) =>
                name == "dream_pico_port_api" ? NativeLibrary.Load(nativeLibrary) : IntPtr.Zero);
        }
        if (args.Length == 1 && args[0] == "--smoke-real") {
            Console.WriteLine($"Native device count: {DppDevice.Count()}");
            return;
        }
        Check(DppDevice.Count(new Filter()) == 1, "count");
        using (var device = DppDevice.Find()) {
            Check(device.Serial == "fake", "serial");
            Check(device.Version.SequenceEqual(new byte[] { 1, 2, 3 }), "version");
            Check(device.InterfaceNumber == 2 && device.EpIn == 0x81 && device.EpOut == 1, "endpoints");
            try { device.SendGetInterfaceVersion(); throw new Exception("missing disconnected error"); }
            catch (DreamPicoPortException e) { Check(e.Status == Status.DeviceError, "error status"); }
            var disconnected = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            device.Connect(_ => disconnected.TrySetResult(true));
            Check(device.IsConnected, "connect");
            var maple = device.SendMaple(new byte[] { 1, 2, 3, 4 }, true);
            Check(maple.Data.Packet.SequenceEqual(new byte[] { 1, 2, 3, 4 }), "maple");
            Check(device.SendMaple32(new uint[] { 0x12345678 }).Data.Packet[0] == 0x12345678, "maple32");
            var summary = device.SendGetDcSummary(0).Data;
            Check(summary.Peripherals.Length == 3 && summary.Peripherals[0].Functions.Length == 2 &&
                  summary.Peripherals[1].Functions.Length == 0 &&
                  summary.Peripherals[0].Functions[0].Code == 0x12345678 &&
                  summary.Peripherals[0].Functions[0].Definition == 42 &&
                  summary.Peripherals[2].Functions[0].Code == 3, "summary");
            Check(device.SendPlayerReset().Data.NumReset == 4, "reset");
            Check(device.SendChangePlayerDisplay(1, 3).Command == (short)Command.Success, "display");
            var version = device.SendGetInterfaceVersion().Data;
            Check(version.Major == 3 && version.Minor == 5, "interface version");
            var controller = device.SendGetControllerState(3).Data.Value;
            Check(controller.X == 1 && controller.Hat == 8 && controller.Buttons == 513 && controller.Pad == 7, "controller");
            Check(device.SendRefreshGamepad(1).Command == (short)Command.Success, "refresh");
            Check(device.SendGetConnectedGamepads().Data.States.SequenceEqual(new byte[] { 2, 1, 0, 0 }), "gamepads");
            var emptyRaw = device.SendRawSync((byte)'Z', Array.Empty<byte>());
            Check(emptyRaw.Command == (short)Command.Success && emptyRaw.Data.Payload.Length == 0, "sync empty raw");
            var raw = device.SendRawSync((byte)'Z', new byte[] { 9 });
            Check(raw.Command == (short)Command.Success && raw.Data.Payload.SequenceEqual(new byte[] { 9 }), "sync raw");
            raw = device.SendRawSync((byte)'0', new byte[] { 0xff }, 5);
            Check(raw.Command == (short)Command.Timeout && raw.Data.Payload.Length == 0, "sync raw timeout");
            Check(maple.Data.Packet[0] == 1, "copied response");
            Check(device.SendMaple(new byte[] { 0xff, 0, 0, 0 }, false, 5).Command == (short)Command.Timeout, "timeout");

            var mapAsync = device.SendMapleAsync(new byte[] { 1, 2, 3, 4 }, true);
            Check(mapAsync.Id != 0 && (await mapAsync.Response).Data.Packet[0] == 1, "async maple");
            Check((await device.SendMaple32Async(new uint[] { 0x12345678 }).Response).Data.Packet[0] == 0x12345678, "async maple32");
            Check((await device.SendPlayerResetAsync().Response).Data.NumReset == 4, "async reset");
            Check((await device.SendChangePlayerDisplayAsync(1, 3).Response).Command == (short)Command.Success, "async display");
            Check((await device.SendGetDcSummaryAsync(0).Response).Data.Peripherals[0].Functions[0].Definition == 42, "async summary");
            Check((await device.SendGetInterfaceVersionAsync().Response).Data.Minor == 5, "async version");
            Check((await device.SendGetControllerStateAsync(3).Response).Data.Value.Buttons == 513, "async controller");
            Check((await device.SendRefreshGamepadAsync(1).Response).Command == (short)Command.Success, "async refresh");
            Check((await device.SendGetConnectedGamepadsAsync().Response).Data.States[0] == 2, "async gamepads");
            Check((await device.SendRaw((byte)'Z', new byte[] { 9 }).Response).Data.Payload[0] == 9, "raw");
            try { device.SendMapleAsync(new byte[] { 1 }); throw new Exception("missing invalid packet error"); }
            catch (DreamPicoPortException e) { Check(e.Status == Status.InvalidArgument, "invalid packet status"); }
            var timeout = device.SendMapleAsync(new byte[] { 0xff, 0, 0, 0 }, false, 10);
            GC.Collect();
            GC.WaitForPendingFinalizers();
            var timeoutResponse = await timeout.Response;
            Check(timeoutResponse.Command == (short)Command.Timeout && timeoutResponse.Data == null, "async timeout");
            var waiting = device.SendMapleAsync(new byte[] { 0xff, 0, 0, 0 }, false, 10000);
            device.Disconnect();
            Check((await waiting.Response).Command == (short)Command.Disconnect, "disconnect response");
            Check(await Task.WhenAny(disconnected.Task, Task.Delay(3000)) == disconnected.Task, "disconnect handler");
        }
        Console.WriteLine("C# wrapper tests passed");
    }
}
