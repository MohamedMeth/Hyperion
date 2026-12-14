using System.Runtime.InteropServices;

namespace Hyperion.Desktop;

// A single adapter may execute compute, copy and 3D work concurrently.
// Report the maximum game engine occupancy, never a sum across engines or PIDs.
internal sealed class GpuEngineSampler(int pid) : IDisposable
{
    private readonly string prefix = FormattableString.Invariant($"pid_{pid}_");
    private nint query, counter;
    private nint buffer;
    private uint capacity;
    private bool attempted;

    public double? Read()
    {
        if (!attempted)
        {
            attempted = true;
            if (PdhOpenQuery(null, 0, out query) != 0 ||
                PdhAddEnglishCounter(query, @"\GPU Engine(*)\Utilization Percentage", 0, out counter) != 0)
                return null;
            PdhCollectQueryData(query);
            return null;
        }
        if (counter == 0 || PdhCollectQueryData(query) != 0) return null;
        uint size = capacity;
        var status = PdhGetFormattedCounterArrayW(counter, 0x200, ref size, out uint items, buffer);
        if (status == 0x800007D2 && size is > 0 and < 8_388_608)
        {
            var replacement = Marshal.AllocHGlobal((int)size);
            Marshal.FreeHGlobal(buffer);
            buffer = replacement;
            capacity = size;
            status = PdhGetFormattedCounterArrayW(counter, 0x200, ref size, out items, buffer);
        }
        int stride = Marshal.SizeOf<Item>();
        if (status != 0 || items > capacity / stride) return null;
        double? peak = null;
        for (int i = 0; i < items; i++)
        {
            var item = Marshal.PtrToStructure<Item>(buffer + stride * i);
            if (item.Name == 0 || item.Counter.Status > 1 || !double.IsFinite(item.Counter.Value)) continue;
            var name = Marshal.PtrToStringUni(item.Name);
            if (name?.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) == true)
                peak = Math.Clamp(Math.Max(peak ?? 0, item.Counter.Value), 0, 100);
        }
        return peak;
    }

    public void Dispose()
    {
        if (query != 0) PdhCloseQuery(query);
        Marshal.FreeHGlobal(buffer);
        query = counter = buffer = 0;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Counter { public uint Status; public double Value; }
    [StructLayout(LayoutKind.Sequential)]
    private struct Item { public nint Name; public Counter Counter; }
    [DllImport("pdh.dll", EntryPoint = "PdhOpenQueryW", CharSet = CharSet.Unicode)]
    private static extern uint PdhOpenQuery(string? source, nuint user, out nint query);
    [DllImport("pdh.dll", EntryPoint = "PdhAddEnglishCounterW", CharSet = CharSet.Unicode)]
    private static extern uint PdhAddEnglishCounter(nint query, string path, nuint user, out nint counter);
    [DllImport("pdh.dll")]
    private static extern uint PdhCollectQueryData(nint query);
    [DllImport("pdh.dll")]
    private static extern uint PdhCloseQuery(nint query);
    [DllImport("pdh.dll", ExactSpelling = true)]
    private static extern uint PdhGetFormattedCounterArrayW(nint counter, uint format, ref uint bytes, out uint items, nint buffer);
}
