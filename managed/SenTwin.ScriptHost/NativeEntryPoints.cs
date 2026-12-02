using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace SenTwin.ScriptHost;

/// <summary>Minimal native ABI used to validate the embedded CoreCLR host.</summary>
public static class NativeEntryPoints
{
    // The host entry point and the bridge table are one ABI contract. Keep a
    // single source of truth so adding a bridge field cannot leave startup on
    // an older independently hard-coded version.
    public const int HostAbiVersion = (int)NativeManagedBridge.AbiVersion;
    public const int PingValue = 0x4E585348; // "NXSH"

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Ping() => PingValue;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Version() => HostAbiVersion;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static unsafe int InitializeBridge(
        void* callbacks,
        void* exports,
        void* error)
    {
        try
        {
            return NativeManagedBridge.Initialize(
                (NativeManagedBridge.NativeCallbackTable*)callbacks,
                (NativeManagedBridge.ManagedExportTable*)exports,
                (NativeManagedBridge.BridgeError*)error);
        }
        catch (Exception exception)
        {
            return NativeManagedBridge.ConvertBoundaryException(
                (NativeManagedBridge.BridgeError*)error, exception);
        }
    }
}
