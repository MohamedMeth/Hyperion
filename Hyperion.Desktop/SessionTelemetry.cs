using System.Diagnostics;

using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using Hyperion.Monitor;

namespace Hyperion.Desktop;

internal sealed class SessionTelemetry : IDisposable
{
    private sealed record Hardware(long From, long To, IReadOnlyList<(string Id, double Load)> Cpu, double? Gpu);
    private readonly Process self = Process.GetCurrentProcess();
    private double? priorSelf, priorHelper;
    private readonly int pid;
    private readonly LiveFrames? capture;
    private readonly CancellationTokenSource cancel = new();
    private readonly bool test;
    private readonly Task polling;
    private volatile Hardware hardware = new(0, 0, [], null);
    private readonly List<Segment> segments = [];
    private StreamWriter? frames, samples, windows;
    private string label = "";
    private int mark, index;
    private long priorQpc, priorHardware;
    private bool disposed;
    private const long MaxBytes = 256L * 1024 * 1024;
    public string Folder { get; }
    public string? Error { get; private set; }
    public double? GpuPercent => hardware.Gpu;
    public IReadOnlyList<(string Id, double Load)> LogicalCpu => hardware.Cpu;
    public bool Foreground => GetWindowThreadProcessId(GetForegroundWindow(), out int foreground) != 0 && foreground == pid;

    public SessionTelemetry(int pid, LiveFrames? capture, string? testRoot = null)
    {
        this.pid = pid;
        this.capture = capture;
        test = testRoot != null;
        Folder = Path.Combine(testRoot ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "Hyperion", "sessions"), $"{DateTime.UtcNow:yyyyMMdd-HHmmssfff}-{pid}-{Guid.NewGuid():N}");
        try
        {
            Directory.CreateDirectory(Folder);
            frames = Open("frames.csv");
            frames.WriteLine("ProcessID,SwapChainAddress,QPCTime,msBetweenPresents");
            samples = Open("samples.jsonl");
            windows = Open("windows.jsonl");
            File.WriteAllText(Path.Combine(Folder, "session.json"), JsonSerializer.Serialize(new {
                Pid = pid, QpcFrequency = Stopwatch.Frequency, Qpc = Stopwatch.GetTimestamp(), StartedUtc = DateTime.UtcNow,
                HyperionPid = Environment.ProcessId, PresentMonPid = capture?.HelperPid, MaxBytes,
                Units = "CPU 100% = 1 logical processor. GPU = PID busiest engine %. Processor counters are system-wide. QPC ticks use Stopwatch frequency. Frames are presents."
            }));
            StreamWriter Open(string name) => new(new FileStream(Path.Combine(Folder, name), FileMode.CreateNew, FileAccess.Write, FileShare.Read));
        }
        catch (Exception e) when (StorageError(e)) { StopWriting(e.Message); }
        polling = Task.Run(PollAsync);
    }

    private async Task PollAsync()
    {
        using var cpu = new LogicalCpuSampler();
        using var gpu = new GpuEngineSampler(pid);
        long from = 0;
        try
        {
            while (!cancel.IsCancellationRequested)
            {
                var logical = cpu.Read();
                var engine = gpu.Read();
                long to = Stopwatch.GetTimestamp();
                hardware = new(from, to, logical, engine);
                from = to;
                await Task.Delay(1000, cancel.Token).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception e) when (e is ExternalException or DllNotFoundException or EntryPointNotFoundException)
        {
            Error = "Hardware counters unavailable. " + e.Message;
            hardware = new(0, 0, [], null);
        }
    }

    public void Mark(string label)
    {
        this.label = label.Trim();
        mark++;
    }

    public void Record(ProcessSample sample, string mode)
    {
        var now = Stopwatch.GetTimestamp();
        uint tid = GetWindowThreadProcessId(GetForegroundWindow(), out int owner);
        bool foreground = tid != 0 && owner == pid;
        RecordAt(sample, mode, now, foreground, capture?.Drain() ?? [], foreground ? (int)tid : null);
    }

    internal void RecordAt(ProcessSample sample, string mode, long now, bool foreground, PresentInterval[] batch, int? ownerThread = null)
    {
        if (disposed || samples == null) return;
        try
        {
            var segment = segments.LastOrDefault();
            bool boundary = segment == null || segment.Mode != mode || segment.Mark != mark ||
                segment.Foreground != foreground || segment.WindowThreadId != ownerThread || now - priorQpc > 4 * Stopwatch.Frequency ||
                now - segment.Start >= 600 * Stopwatch.Frequency;
            if (boundary)
            {
                segment = new(++index, mode, label, mark, foreground, now, ownerThread);
                segments.Add(segment);
            }
            var current = segment!;
            current.End = now;
            var hw = hardware;
            bool fresh = priorHardware != hw.To && hw.From > 0;
            var logical = fresh ? hw.Cpu.ToDictionary(s => s.Id, s => s.Load) : null;
            var gpu = fresh ? hw.Gpu : null;
            var threadMs = sample.Threads.Where(t => t.CpuMillisecondsSinceLastSample.HasValue)
                .ToDictionary(t => $"{t.ThreadId}-{t.StartTimeFileTime}", t => t.CpuMillisecondsSinceLastSample!.Value);
            var duration = (now - priorQpc) * 1000d / Stopwatch.Frequency;
            var overhead = Measure(self, ref priorSelf);
            var helper = Measure(capture?.Helper, ref priorHelper);
            samples.WriteLine(JsonSerializer.Serialize(new {
                HyperionCpuMs = overhead.CpuMs, HyperionWorkingSetBytes = overhead.Bytes,
                PresentMonCpuMs = helper.CpuMs, PresentMonWorkingSetBytes = helper.Bytes,
                Utc = DateTime.UtcNow, Qpc = now, current.Index, current.Mode, current.Label, current.WindowThreadId, Foreground = foreground,
                Boundary = boundary, IntervalMs = priorQpc > 0 ? duration : (double?)null,
                CpuPercent = sample.CpuPercentOfOneLogicalProcessor, sample.WorkingSetBytes, sample.PrivateBytes,
                sample.ReportedThreadCount, ThreadMs = threadMs, GpuPercent = gpu, LogicalCpuPercent = logical,
                HardwareFrom = fresh ? hw.From : (long?)null, HardwareTo = fresh ? hw.To : (long?)null
            }));
            if (!boundary && foreground && duration > 0)
            {
                current.Cpu.Add(sample.CpuPercentOfOneLogicalProcessor, duration);
                current.Memory.Add(sample.WorkingSetBytes / 1048576d, duration);
                foreach (var (key, ms) in threadMs)
                    current.Threads[key] = current.Threads.GetValueOrDefault(key) + ms;
                if (logical != null && hw.From >= current.Start)
                {
                    current.Gpu.Add(gpu, hw.To - hw.From);
                    foreach (var (key, pct) in logical)
                    {
                        if (!current.Logical.TryGetValue(key, out var mean)) current.Logical[key] = mean = new();
                        mean.Add(pct, hw.To - hw.From);
                    }
                }
            }
            priorHardware = hw.To;
            priorQpc = now;
            WriteFrames(batch);
            while (segments.Count > 1 && now - segments[0].End >= 2 * Stopwatch.Frequency)
                Finish();
            frames!.Flush();
            samples.Flush();
            if (frames.BaseStream.Position + samples.BaseStream.Position + windows!.BaseStream.Position >= MaxBytes)
                StopWriting("Session evidence reached 256 MiB. Restart monitoring for a new recording.");
        }
        catch (Exception e) when (StorageError(e)) { StopWriting(e.Message); }
    }

    private static (double? CpuMs, long? Bytes) Measure(Process? target, ref double? previous)
    {
        if (target == null) return (null, null);
        try
        {
            double total = target.TotalProcessorTime.TotalMilliseconds;
            var elapsed = total - previous;
            previous = total;
            uint size = (uint)Marshal.SizeOf<MemoryCounters>();
            return (elapsed, K32GetProcessMemoryInfo(target.Handle, out var data, size)
                ? (long)data.WorkingSetSize : null);
        }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception or EntryPointNotFoundException)
        {
            previous = null;
            return (null, null);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryCounters
    {
        public uint Size, PageFaultCount;
        public nuint PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
            QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage;
    }

    [DllImport("kernel32.dll")]
    private static extern bool K32GetProcessMemoryInfo(nint process, out MemoryCounters counters, uint size);

    private void WriteFrames(PresentInterval[] batch)
    {
        foreach (var frame in batch)
        {
            frames!.WriteLine(FormattableString.Invariant($"{pid},{frame.Chain},{frame.Qpc},{frame.Ms:R}"));
            // Never count an interval spanning a change in focus, mode or user marker.
            for (int i = segments.Count - 1; i >= 0; i--)
            {
                var segment = segments[i];
                if (frame.Qpc < segment.Start) continue;
                if (segment.Foreground && frame.Qpc <= segment.End &&
                    frame.Qpc - frame.Ms * Stopwatch.Frequency / 1000d >= segment.Start)
                {
                    if (!segment.Frames.TryGetValue(frame.Chain, out var values))
                        segment.Frames[frame.Chain] = values = [];
                    values.Add(frame.Ms);
                }
                break;
            }
        }
    }

    private void Finish()
    {
        var s = segments[0];
        segments.RemoveAt(0);
        double seconds = (s.End - s.Start) / (double)Stopwatch.Frequency;
        var primary = s.Frames.Count == 0 ? default : s.Frames.MaxBy(x => x.Value.Count);
        var chain = primary.Value == null ? null : PresentMonReport.Summarize(primary.Key, primary.Value);
        var threads = s.Threads.ToDictionary(t => t.Key, t => t.Value / (seconds * 10));
        var owner = s.WindowThreadId.HasValue ? threads
            .Where(t => t.Key.StartsWith($"{s.WindowThreadId.Value}-", StringComparison.Ordinal))
            .Select(t => (double?)t.Value).FirstOrDefault() : null;
        var metrics = new CaptureMetrics(s.Cpu.Value, s.Gpu.Value, s.Memory.Value,
            threads.Count == 0 ? null : threads.Values.Max(),
            s.Logical.ToDictionary(c => c.Key, c => c.Value.Value!.Value), threads, s.WindowThreadId, owner);
        double? coverage = chain?.Intervals * chain?.MeanMilliseconds / (1000 * seconds);
        var eligible = CanImport(s.Label, s.Foreground, seconds, chain?.Intervals, coverage);
        windows!.WriteLine(JsonSerializer.Serialize(new {
            s.Index, s.Mode, s.Label, s.Foreground, StartQpc = s.Start, EndQpc = s.End, Seconds = seconds,
            FrameCoverage = coverage, Eligible = eligible, Chain = chain, Metrics = metrics
        }));
        windows.Flush();
        if (eligible && !test)
            BenchmarkHistory.Add($"{s.Mode} {s.Label} · {seconds:F1}s · {Path.GetFileName(Folder)[..18]}#{s.Index}", pid, chain!, metrics);
    }

    internal static bool CanImport(string label, bool foreground, double seconds, int? intervals, double? coverage)
    {
        if (!foreground || seconds < 5 || intervals is not >= 100 || coverage is not (>= .90 and <= 1.05) ||
            label.StartsWith("Settling", StringComparison.OrdinalIgnoreCase)) return false;
        if (label.StartsWith("ABBA-", StringComparison.OrdinalIgnoreCase))
            return seconds is >= 28 and <= 34 && coverage is >= .95 and <= 1.01;
        return true;
    }

    private static bool StorageError(Exception e) => e is IOException or UnauthorizedAccessException or JsonException;
    private void StopWriting(string? reason)
    {
        if (reason != null) Error = reason;
        foreach (var file in new[] { frames, samples, windows })
            try { file?.Dispose(); } catch (Exception e) when (StorageError(e)) { Error = e.Message; }
        frames = samples = windows = null;
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        cancel.Cancel();
        self.Dispose();
        _ = polling.ContinueWith(_ => cancel.Dispose(), TaskScheduler.Default);
        try
        {
            if (samples == null) return;
            // Request a final ETW flush before summarizing the last foreground segment.
            capture?.Dispose();
            WriteFrames(capture?.Drain() ?? []);
            while (segments.Count > 0) Finish();
        }
        catch (Exception e) when (StorageError(e)) { Error = e.Message; }
        finally { StopWriting(null); }
    }

    private sealed record Segment(int Index, string Mode, string Label, int Mark, bool Foreground, long Start, int? WindowThreadId)
    {
        public long End;
        public readonly Mean Cpu = new(), Gpu = new(), Memory = new();
        public readonly Dictionary<string, Mean> Logical = [];
        public readonly Dictionary<string, double> Threads = [];
        public readonly Dictionary<string, List<double>> Frames = [];
    }

    private sealed class Mean
    {
        private double sum, weight;
        public double? Value => weight > 0 ? sum / weight : null;
        public void Add(double? value, double duration)
        {
            if (value.HasValue && duration > 0) { sum += value.Value * duration; weight += duration; }
        }
    }

    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window, out int pid);
}




