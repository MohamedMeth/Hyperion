using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using Hyperion.Monitor;
using Microsoft.Win32.SafeHandles;

namespace Hyperion.Desktop;

internal readonly record struct PresentInterval(long Qpc, string Chain, double Ms);

internal sealed class FrameReader(int pid)
{
    private int chain = -1, duration = -1, target = -1, qpc = -1;
    private string? lastChain;
    public string? Error { get; private set; }

    public PresentInterval? Parse(string? line)
    {
        if (string.IsNullOrWhiteSpace(line)) return null;
        if (duration < 0)
        {
            var header = line.Split(',');
            int Find(string key) => Array.FindIndex(header, f => f.Trim('"').Equals(key, StringComparison.OrdinalIgnoreCase));
            chain = Find("SwapChainAddress");
            target = Find("ProcessID");
            qpc = Find("QPCTime");
            if (qpc < 0) qpc = Find("CPUStartQPC");
            duration = Find("msBetweenPresents");
            if (duration >= 0 && (chain < 0 || target < 0)) Error = "Unexpected PresentMon CSV columns.";
            return null;
        }

        // PresentMon quotes an application name containing a comma. No other selected field is free text.
        ReadOnlySpan<char> row = line;
        if (row.StartsWith("\""))
        {
            var end = row.IndexOf("\",");
            if (end < 0) return null;
            row = row[(end + 1)..];
        }
        Span<Range> fields = stackalloc Range[48];
        int length = row.Split(fields, ',');
        if (chain < 0 || target < 0 || length <= Math.Max(qpc, Math.Max(duration, Math.Max(chain, target))) ||
            !int.TryParse(row[fields[target]].Trim('"'), out var observed) || observed != pid ||
            !double.TryParse(row[fields[duration]].Trim('"'), NumberStyles.Float, CultureInfo.InvariantCulture, out var ms) ||
            ms <= 0 || !double.IsFinite(ms)) return null;
        var swap = row[fields[chain]].Trim('"');
        if (swap.IsWhiteSpace()) return null;
        if (!swap.SequenceEqual(lastChain)) lastChain = swap.ToString();
        long time = 0;
        if (qpc >= 0) long.TryParse(row[fields[qpc]].Trim('"'), out time);
        return new(time, lastChain!, ms);
    }
}

internal sealed class LiveFrames : IDisposable
{
    private readonly Process process;
    private readonly FrameReader reader;
    private readonly SafeFileHandle job;
    private readonly string session = $"HyperionDesktop-{Environment.ProcessId}-{Guid.NewGuid():N}";
    private readonly object gate = new();
    private readonly Queue<PresentInterval> recent = new(), pending = new();
    private volatile string? error;
    private bool disposed;
    private long newest;
    public int HelperPid => process.Id;
    internal Process Helper => process;

    public LiveFrames(string tool, int pid)
    {
        reader = new(pid);
        var info = new ProcessStartInfo(tool) { UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true };
        foreach (var arg in new[] { "--process_id", pid.ToString(CultureInfo.InvariantCulture),
            "--v1_metrics", "--qpc_time", "--output_stdout", "--no_console_stats", "--no_track_input",
            "--terminate_on_proc_exit", "--session_name", session })
            info.ArgumentList.Add(arg);
        process = new Process { StartInfo = info };
        process.OutputDataReceived += (_, e) => Receive(e.Data);
        process.ErrorDataReceived += (_, e) => { if (e.Data?.Contains("error", StringComparison.OrdinalIgnoreCase) == true) error = e.Data.Trim(); };
        job = CreateJobObjectW(0, null);
        try
        {
            // JOBOBJECT_EXTENDED_LIMIT_INFORMATION.BasicLimitInformation.LimitFlags
            byte[] limits = new byte[IntPtr.Size == 8 ? 144 : 112];
            BitConverter.TryWriteBytes(limits.AsSpan(16), 0x2000u); // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            if (job.IsInvalid || !SetInformationJobObject(job, 9, limits, (uint)limits.Length))
                throw new Win32Exception();
            process.Start();
            if (!AssignProcessToJobObject(job, process.Handle)) throw new Win32Exception();
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    private void Receive(string? line)
    {
        if (reader.Parse(line) is not { } frame) return;
        lock (gate)
        {
            if (frame.Qpc <= 0)
            {
                error = "No PresentMon QPC timestamps. Matched frame capture unavailable.";
                frame = frame with { Qpc = Stopwatch.GetTimestamp() };
            }
            else
            {
                pending.Enqueue(frame);
                if (pending.Count > 32768) { pending.Dequeue(); error = "Frame backlog overflow. Incomplete capture."; }
            }
            newest = Math.Max(newest, frame.Qpc);
            recent.Enqueue(frame);
            while (recent.Count > 8192) recent.Dequeue();
        }
    }

    internal PresentInterval[] Drain()
    {
        lock (gate)
        {
            var result = pending.ToArray();
            pending.Clear();
            return result;
        }
    }

    public (string Text, double? MeanMs, double? P99Ms) Status()
    {
        if (process.HasExited) return ($"PresentMon exited ({process.ExitCode}). {error}", null, null);
        PresentInterval[] samples;
        lock (gate)
        {
            // ETW presents arrive in batches. Anchor to the last presented frame, not the time
            // of the UI refresh, and suppress stale data after three seconds of no presents.
            if (Stopwatch.GetTimestamp() - newest > Stopwatch.Frequency * 3) recent.Clear();
            var cutoff = newest - Stopwatch.Frequency * 3;
            while (recent.TryPeek(out var frame) && frame.Qpc < cutoff) recent.Dequeue();
            samples = recent.ToArray();
        }
        var primary = samples.GroupBy(s => s.Chain).MaxBy(group => group.Count());
        if (primary is null || primary.Count() < 2)
            return (error ?? reader.Error ?? "Waiting for game presents.", null, null);
        var stats = PresentMonReport.Summarize(primary.Key, primary.Select(s => s.Ms).ToList());
        var low = stats.SlowestOnePercentPresentsPerSecond is double fps ? $"{fps:F1}" : "—";
        return ($"Present FPS {stats.PresentsPerSecond:F1} · 1% low {low} · Mean {stats.MeanMilliseconds:F2} ms · P95 {stats.P95Milliseconds:F2} · P99 {stats.P99Milliseconds:F2} ms · >50 ms {stats.Over50Ms} (3 s) {error}".TrimEnd(),
            stats.MeanMilliseconds, stats.P99Milliseconds);
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        try
        {
            if (!process.HasExited)
            {
                using var stop = Process.Start(new ProcessStartInfo(process.StartInfo.FileName)
                {
                    UseShellExecute = false, CreateNoWindow = true,
                    ArgumentList = { "--session_name", session, "--terminate_existing_session" }
                });
                if (stop is not null && !stop.WaitForExit(1500)) stop.Kill();
                if (!process.WaitForExit(1200)) process.Kill();
            }
        }
        catch (Exception e) when (e is InvalidOperationException or Win32Exception or IOException) { }
        finally { job.Dispose(); process.Dispose(); }
    }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern SafeFileHandle CreateJobObjectW(nint attributes, string? name);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AssignProcessToJobObject(SafeFileHandle job, nint process);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetInformationJobObject(SafeFileHandle job, int information, byte[] buffer, uint size);
}


