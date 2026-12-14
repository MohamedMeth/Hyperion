using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace Hyperion.Desktop;

public sealed record GpuAdapterInfo(string Name, double? VramGiB, string? DriverVersion);

public sealed record SystemHardwareInfo(
    string CpuName,
    double TotalRamGiB,
    string StorageType,
    IReadOnlyList<GpuAdapterInfo> Gpus,
    bool HasNvidiaSmi);

public sealed record LiveGpuSample(int UtilizationPercent, int ClockMhz, double TemperatureC);

public static class SystemHardwareService
{
    public static SystemHardwareInfo Detect(string? sampleDrivePath = null)
    {
        string cpuName = (Registry.GetValue(
            @"HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0",
            "ProcessorNameString", null) as string)?.Trim() ?? "Unknown CPU";

        double ramGiB = ReadTotalRamGiB();
        string storageType = DetectStorageType(sampleDrivePath ?? Environment.SystemDirectory);
        var gpus = ReadGpuAdapters();
        bool hasNvSmi = File.Exists(System.IO.Path.Combine(Environment.SystemDirectory, "nvidia-smi.exe"));

        return new SystemHardwareInfo(cpuName, ramGiB, storageType, gpus, hasNvSmi);
    }

    public static async Task<LiveGpuSample?> ReadNvidiaLiveAsync()
    {
        string exe = System.IO.Path.Combine(Environment.SystemDirectory, "nvidia-smi.exe");
        if (!File.Exists(exe))
            return null;

        try
        {
            using var proc = new Process
            {
                StartInfo = new ProcessStartInfo
                {
                    FileName = exe,
                    Arguments = "--query-gpu=utilization.gpu,clocks.gr,temperature.gpu --format=csv,noheader,nounits",
                    RedirectStandardOutput = true,
                    UseShellExecute = false,
                    CreateNoWindow = true
                }
            };
            proc.Start();
            string output = await proc.StandardOutput.ReadToEndAsync();
            await proc.WaitForExitAsync();
            if (proc.ExitCode != 0 || string.IsNullOrWhiteSpace(output))
                return null;

            string firstLine = output.Split('\n', StringSplitOptions.RemoveEmptyEntries)[0];
            string[] parts = firstLine.Split(',');
            if (parts.Length >= 3 &&
                int.TryParse(parts[0].Trim(), out int util) &&
                int.TryParse(parts[1].Trim(), out int clk) &&
                double.TryParse(parts[2].Trim(), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out double temp))
            {
                return new LiveGpuSample(util, clk, temp);
            }
        }
        catch { /* ignore transient nvidia-smi errors */ }
        return null;
    }

    private static double ReadTotalRamGiB()
    {
        var mem = new MemoryStatusEx { dwLength = (uint)Marshal.SizeOf<MemoryStatusEx>() };
        return GlobalMemoryStatusEx(ref mem) ? mem.ullTotalPhys / (1024.0 * 1024.0 * 1024.0) : 0.0;
    }

    private static IReadOnlyList<GpuAdapterInfo> ReadGpuAdapters()
    {
        var list = new List<GpuAdapterInfo>();
        try
        {
            using var root = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}");
            if (root is null) return list;
            foreach (string subName in root.GetSubKeyNames())
            {
                if (subName.Length != 4 || !int.TryParse(subName, out _)) continue;
                using var sub = root.OpenSubKey(subName);
                if (sub?.GetValue("DriverDesc") is not string desc || string.IsNullOrWhiteSpace(desc)) continue;
                double? vram = null;
                if (sub.GetValue("HardwareInformation.qwMemorySize") is long qw && qw > 0)
                    vram = qw / (1024.0 * 1024.0 * 1024.0);
                else if (sub.GetValue("HardwareInformation.MemorySize") is int dw && dw > 0)
                    vram = (uint)dw / (1024.0 * 1024.0 * 1024.0);
                string? drv = sub.GetValue("DriverVersion") as string;
                list.Add(new GpuAdapterInfo(desc.Trim(), vram, drv));
            }
        }
        catch { /* ignore */ }
        return list;
    }

    private static string DetectStorageType(string path)
    {
        try
        {
            string? root = System.IO.Path.GetPathRoot(path);
            if (string.IsNullOrEmpty(root)) return "Unknown";
            string volume = $@"\\.\{root.TrimEnd('\\')}";
            IntPtr h = CreateFileW(volume, 0, 3 /* FILE_SHARE_READ|WRITE */, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0, IntPtr.Zero);
            if (h == new IntPtr(-1)) return "Unknown";
            try
            {
                var query = new StoragePropertyQuery { PropertyId = 7 /* StorageDeviceSeekPenaltyProperty */, QueryType = 0 };
                var desc = new DeviceSeekPenaltyDescriptor();
                if (DeviceIoControl(h, 0x002D1400 /* IOCTL_STORAGE_QUERY_PROPERTY */,
                    ref query, Marshal.SizeOf<StoragePropertyQuery>(),
                    ref desc, Marshal.SizeOf<DeviceSeekPenaltyDescriptor>(),
                    out _, IntPtr.Zero))
                {
                    return desc.IncursSeekPenalty ? "HDD (Seek Penalty)" : "SSD / NVMe";
                }
            }
            finally { CloseHandle(h); }
        }
        catch { }
        return "Unknown";
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatusEx
    {
        public uint dwLength, dwMemoryLoad;
        public ulong ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct StoragePropertyQuery { public int PropertyId, QueryType; public byte AdditionalParameters; }

    [StructLayout(LayoutKind.Sequential)]
    private struct DeviceSeekPenaltyDescriptor
    {
        public uint Version, Size;
        [MarshalAs(UnmanagedType.U1)] public bool IncursSeekPenalty;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatusEx lpBuffer);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateFileW(string lpFileName, uint dwDesiredAccess, uint dwShareMode, IntPtr lpSecurityAttributes, uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DeviceIoControl(IntPtr hDevice, uint dwIoControlCode, ref StoragePropertyQuery lpInBuffer, int nInBufferSize, ref DeviceSeekPenaltyDescriptor lpOutBuffer, int nOutBufferSize, out uint lpBytesReturned, IntPtr lpOverlapped);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandle(IntPtr hObject);
}
