using System.Runtime.InteropServices;

namespace Hyperion.Desktop;

internal sealed class LogicalCpuSampler : IDisposable
{
    private readonly object gate = new();
    private readonly List<(string Id, nint Handle)> counters = [];
    private readonly Dictionary<nint, RawCounter> last = [];
    private nint query;
    private bool attempted;
    private bool disposed;

    internal IReadOnlyList<(string Id, double Load)> Read()
    {
        lock (gate)
        {
            if (disposed) return [];
            if (!attempted)
            {
                attempted = true;
                Open();
                return [];
            }
            if (query == 0 || PdhCollectQueryData(query) != 0) return [];

            var samples = new List<(string, double)>(counters.Count);
            foreach (var (id, handle) in counters)
            {
                // PERF_100NSEC_TIMER_INV stores idle ticks on the same 100 ns scale
                // as the sample interval. Windows sometimes rounds idle time a few
                // ticks above the interval and rejects an otherwise valid sample.
                if (PdhGetRawCounterValue(handle, out uint type, out var raw) == 0 &&
                    type == 0x21510500 && raw.Status <= 1)
                {
                    bool known = last.TryGetValue(handle, out var prev);
                    last[handle] = raw;
                    if (known && raw.Timestamp > prev.Timestamp && raw.Idle >= prev.Idle)
                    {
                        var busy = 100 - 100d * (raw.Idle - prev.Idle) / (raw.Timestamp - prev.Timestamp);
                        samples.Add((id, Math.Clamp(busy, 0, 100)));
                        continue;
                    }
                }
                if (PdhGetFormattedCounterValue(handle, 0x200, 0, out var value) == 0 &&
                    value.Status <= 1 && double.IsFinite(value.Value))
                    samples.Add((id, Math.Clamp(value.Value, 0, 100)));
            }
            return samples;
        }
    }

    private void Open()
    {
        if (PdhOpenQuery(null, 0, out query) != 0) return;
        for (ushort group = 0; group < GetActiveProcessorGroupCount(); group++)
        {
            var count = Math.Min(64u, GetActiveProcessorCount(group));
            for (uint index = 0; index < count; index++)
            {
                string instance = FormattableString.Invariant($"{group},{index}");
                if (PdhAddEnglishCounter(query, $@"\Processor Information({instance})\% Processor Time", 0,
                    out var counter) == 0)
                    counters.Add((instance, counter));
            }
        }
        if (counters.Count == 0 || PdhCollectQueryData(query) != 0) return;
        foreach (var (_, handle) in counters)
            if (PdhGetRawCounterValue(handle, out uint type, out var raw) == 0 && type == 0x21510500 && raw.Status <= 1)
                last[handle] = raw;
    }

    public void Dispose()
    {
        lock (gate)
        {
            if (query != 0) PdhCloseQuery(query);
            query = 0;
            disposed = true;
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RawCounter
    {
        public uint Status;
        public uint DateLow, DateHigh;
        public long Idle, Timestamp;
        public uint MultiCount;
    }

    [DllImport("pdh.dll")]
    private static extern uint PdhGetRawCounterValue(nint counter, out uint type, out RawCounter value);
    [StructLayout(LayoutKind.Sequential)]
    private struct FormattedCounter
    {
        public uint Status;
        public double Value;
    }

    [DllImport("pdh.dll", EntryPoint = "PdhOpenQueryW", CharSet = CharSet.Unicode)]
    private static extern uint PdhOpenQuery(string? source, nuint user, out nint query);
    [DllImport("pdh.dll", EntryPoint = "PdhAddEnglishCounterW", CharSet = CharSet.Unicode)]
    private static extern uint PdhAddEnglishCounter(nint query, string path, nuint user, out nint counter);
    [DllImport("pdh.dll")]
    private static extern uint PdhCollectQueryData(nint query);
    [DllImport("pdh.dll")]
    private static extern uint PdhCloseQuery(nint query);
    [DllImport("pdh.dll")]
    private static extern uint PdhGetFormattedCounterValue(nint counter, uint format, nint type, out FormattedCounter value);
    [DllImport("kernel32.dll")]
    private static extern ushort GetActiveProcessorGroupCount();
    [DllImport("kernel32.dll")]
    private static extern uint GetActiveProcessorCount(ushort group);
}



