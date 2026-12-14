using System.Globalization;
using System.IO;
using System.Windows;
using Hyperion.Monitor;
using Microsoft.Win32;

namespace Hyperion.Desktop;

public partial class MainWindow
{
    private BenchmarkEntry? comparisonA;
    private BenchmarkEntry? comparisonB;

    private void UseBenchmarkBaseline(object sender, RoutedEventArgs e) => PickBenchmark(first: true);
    private void UseBenchmarkCandidate(object sender, RoutedEventArgs e) => PickBenchmark(first: false);

    private void PickBenchmark(bool first)
    {
        if (BenchmarkHistoryList.SelectedItem is not BenchmarkEntry entry)
        {
            BenchmarkPairLabel.Text = "Select an imported capture from the history.";
            return;
        }
        if (first) comparisonA = entry;
        else comparisonB = entry;
        MatchedBenchmarkConditions.IsChecked = false;
        UpdateBenchmarkComparison();
    }

    private void ClearBenchmarkComparison(object sender, RoutedEventArgs e)
    {
        comparisonA = comparisonB = null;
        MatchedBenchmarkConditions.IsChecked = false;
        UpdateBenchmarkComparison();
    }

    private void BenchmarkConditionsChanged(object sender, RoutedEventArgs e) => UpdateBenchmarkComparison();

    private void UpdateBenchmarkComparison()
    {
        if (BenchmarkComparisonExport is null || BenchmarkComparison is null) return;
        BenchmarkPairLabel.Text = $"A · {Label(comparisonA)}{Environment.NewLine}B · {Label(comparisonB)}";
        var ready = comparisonA is not null && comparisonB is not null && comparisonA != comparisonB &&
            MatchedBenchmarkConditions.IsChecked == true && Compatible(comparisonA,comparisonB);
        static bool Compatible(BenchmarkEntry a,BenchmarkEntry b)
        {
            if(a.Source==b.Source && a.Pid==b.Pid) return false;
            bool left=a.Source.Contains("ABBA-"), right=b.Source.Contains("ABBA-");
            if(!left&&!right) return true;
            if(!left||!right||a.Pid!=b.Pid) return false;
            var ab=System.Text.RegularExpressions.Regex.Match(a.Source,@"ABBA-(\d+)-([AB])\d");
            var bb=System.Text.RegularExpressions.Regex.Match(b.Source,@"ABBA-(\d+)-([AB])\d");
            return ab.Success && bb.Success && ab.Groups[1].Value==bb.Groups[1].Value && ab.Groups[2].Value!=bb.Groups[2].Value;
        }
        BenchmarkComparisonExport.IsEnabled = ready;
        BenchmarkComparison.Text = ready
            ? string.Join(Environment.NewLine, CompareBenchmarks().Select(row =>
                $"{row.Metric}: {Format(row.A)} → {Format(row.B)}   ({FormatDelta(row.Delta)})"))
            : "Select two distinct captures and confirm matching conditions. For a matched test, choose A and B from the same run.";

        static string Label(BenchmarkEntry? entry) => entry is null ? "No capture selected" :
            $"{entry.Source} · PID {entry.Pid} · {entry.Chain.Intervals} intervals";
        static string Format(double? number) => number?.ToString("0.00", CultureInfo.CurrentCulture) ?? "Unavailable";
        static string FormatDelta(double? number) => number?.ToString("+0.00;-0.00;0.00", CultureInfo.CurrentCulture) ?? "No delta";
    }

    private IEnumerable<(string Metric, double? A, double? B, double? Delta)> CompareBenchmarks()
    {
        var a = comparisonA!.Chain;
        var b = comparisonB!.Chain;
        foreach (var item in new (string Metric, double? A, double? B)[]
        {
            ("Intervals >33.3 ms/min", a.Over33Ms * 60000d / (a.Intervals*a.MeanMilliseconds), b.Over33Ms * 60000d / (b.Intervals*b.MeanMilliseconds)),
            ("Intervals >50 ms/min", a.Over50Ms * 60000d / (a.Intervals*a.MeanMilliseconds), b.Over50Ms * 60000d / (b.Intervals*b.MeanMilliseconds)),
            ("Game window thread (%)",comparisonA.Metrics?.WindowThreadPercent,comparisonB.Metrics?.WindowThreadPercent),
            ("Game CPU (% of one LP)", comparisonA.Metrics?.CpuPercent, comparisonB.Metrics?.CpuPercent),
            ("GPU engine (%)", comparisonA.Metrics?.GpuPercent, comparisonB.Metrics?.GpuPercent),
            ("Busiest thread (%)", comparisonA.Metrics?.BusiestThreadPercent, comparisonB.Metrics?.BusiestThreadPercent),
            ("Working set (MiB)", comparisonA.Metrics?.WorkingSetMiB, comparisonB.Metrics?.WorkingSetMiB),
            ("Presents per second", a.PresentsPerSecond, b.PresentsPerSecond),
            ("Mean frame interval (ms)", a.MeanMilliseconds, b.MeanMilliseconds),
            ("P95 frame interval (ms)", a.P95Milliseconds, b.P95Milliseconds),
            ("P99 frame interval (ms)", a.P99Milliseconds, b.P99Milliseconds),
            ("1% low (presents/s)", a.SlowestOnePercentPresentsPerSecond, b.SlowestOnePercentPresentsPerSecond),
            ("0.1% low (presents/s)", a.SlowestPointOnePercentPresentsPerSecond, b.SlowestPointOnePercentPresentsPerSecond)
        })
            yield return (item.Metric, item.A, item.B, item.B - item.A);
        foreach (var (label,left,right) in new[] {
            ("System LP",comparisonA.Metrics?.LogicalCpuPercent,comparisonB.Metrics?.LogicalCpuPercent),
            ("Thread",comparisonA.Metrics?.ThreadPercent,comparisonB.Metrics?.ThreadPercent) })
            if (left != null && right != null)
                foreach (var key in left.Keys.Intersect(right.Keys).OrderByDescending(key => left[key]))
                    yield return ($"{label} {key.Replace(",", "/")} (%)",left[key],right[key],right[key]-left[key]);
    }

    private void ExportBenchmarkPair(object sender, RoutedEventArgs e)
    {
        if (BenchmarkComparisonExport.IsEnabled != true) return;
        var dialog = new SaveFileDialog { Filter = "CSV (*.csv)|*.csv", FileName = "hyperion-comparison.csv" };
        if (dialog.ShowDialog(this) != true) return;
        Run(() =>
        {
            using var writer = File.CreateText(dialog.FileName);
            writer.WriteLine("Metric,A,B,Delta (B minus A),A source,A PID,B source,B PID");
            foreach (var row in CompareBenchmarks())
                writer.WriteLine(string.Join(",", row.Metric, Number(row.A), Number(row.B), Number(row.Delta),
                    Csv(comparisonA!.Source), comparisonA.Pid.ToString(CultureInfo.InvariantCulture),
                    Csv(comparisonB!.Source), comparisonB.Pid.ToString(CultureInfo.InvariantCulture)));
        });
        static string Number(double? value) => value?.ToString("R", CultureInfo.InvariantCulture) ?? "";
        static string Csv(string value)
        {
            if (value.Length > 0 && ("=+-@".Contains(value[0]) || char.IsWhiteSpace(value[0])))
                value = "'" + value;
            return "\"" + value.Replace("\"", "\"\"") + "\"";
        }
    }

    private void RefreshDiagnosticFilter(object sender, RoutedEventArgs e)
    {
        if (DiagnosticSearch is null || DiagnosticCategory is null || DiagnosticMatchCount is null ||
            EngineLog is null || FilteredEngineLog is null) return;
        var query = DiagnosticSearch.Text.Trim();
        int category = DiagnosticCategory.SelectedIndex;
        var lines = EngineLog.Text.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        bool filtering = query.Length > 0 || category > 0;
        var matches = filtering ? lines.Where(line =>
            line.Contains(query, StringComparison.OrdinalIgnoreCase) && MatchesCategory(line, category)).ToArray() : lines;
        EngineLog.Visibility = filtering ? Visibility.Collapsed : Visibility.Visible;
        FilteredEngineLog.Visibility = filtering ? Visibility.Visible : Visibility.Collapsed;
        if (filtering) FilteredEngineLog.Text = string.Join(Environment.NewLine, matches);
        DiagnosticMatchCount.Text = filtering ? $"{matches.Length} of {lines.Length} recent lines" :
            $"{lines.Length} recent lines";
    }

    private static bool MatchesCategory(string line, int category) =>
        category == 0 || line.Contains(category switch { 1 => "[Initialization]", 2 => "[Policy]", _ => "[Warning]" });
    private void ResetDiagnosticFilter(object sender, RoutedEventArgs e)
    {
        DiagnosticSearch.Clear();
        DiagnosticCategory.SelectedIndex = 0;
    }
}

