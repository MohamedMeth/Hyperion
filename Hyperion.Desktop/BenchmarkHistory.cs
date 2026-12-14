using System.IO;
using System.Text.Json;
using Hyperion.Monitor;

namespace Hyperion.Desktop;

internal sealed record CaptureMetrics(double? CpuPercent, double? GpuPercent, double? WorkingSetMiB, double? BusiestThreadPercent, Dictionary<string,double> LogicalCpuPercent, Dictionary<string,double> ThreadPercent, int? WindowThreadId = null, double? WindowThreadPercent = null);
internal sealed record BenchmarkEntry(DateTimeOffset Imported, string Source, int Pid, PresentChain Chain, CaptureMetrics? Metrics = null)
{
    public override string ToString() =>
        $"{Imported:g} · {Source} · PID {Pid} · {Chain.Intervals} intervals · {Chain.PresentsPerSecond:F1} presents/s · P95 {Chain.P95Milliseconds:F2} ms · P99 {Chain.P99Milliseconds:F2} ms · 1% low {Chain.SlowestOnePercentPresentsPerSecond?.ToString("F1") ?? "—"}";
}

internal static class BenchmarkHistory
{
    private static string FileLocation => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Hyperion", "benchmark-history.json");

    internal static IReadOnlyList<BenchmarkEntry> Read()
    {
        try
        {
            if(!File.Exists(FileLocation) || new FileInfo(FileLocation).Length>8388608) return [];
            return (JsonSerializer.Deserialize<List<BenchmarkEntry>>(File.ReadAllText(FileLocation)) ?? [])
                .Where(e=>e?.Chain!=null && !string.IsNullOrWhiteSpace(e.Source) && e.Pid>0 && e.Chain.Intervals>0 && e.Chain.MeanMilliseconds>0)
                .Take(50).ToArray();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return [];
        }
    }

    internal static void Add(string source, int pid, PresentChain chain, CaptureMetrics? metrics = null)
    {
        var entries = Read().Where(entry => entry.Source != source || entry.Pid != pid).Prepend(
            new BenchmarkEntry(DateTimeOffset.Now, source, pid, chain, metrics)).Take(50).ToArray();
        Directory.CreateDirectory(Path.GetDirectoryName(FileLocation)!);
        var temporary = FileLocation + "." + Environment.ProcessId + ".tmp";
        File.WriteAllText(temporary, JsonSerializer.Serialize(entries));
        File.Move(temporary, FileLocation, overwrite: true);
    }
}




