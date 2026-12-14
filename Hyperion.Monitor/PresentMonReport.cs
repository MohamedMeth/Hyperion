using System.Globalization;
using Microsoft.VisualBasic.FileIO;

namespace Hyperion.Monitor;

public sealed record PresentChain(string SwapChain, int Intervals, double MeanMilliseconds,
    double PresentsPerSecond, double P95Milliseconds, double P99Milliseconds,
    double? SlowestOnePercentPresentsPerSecond, double? SlowestPointOnePercentPresentsPerSecond, int? Over33Ms = null, int? Over50Ms = null);

public static class PresentMonReport
{
    public static IReadOnlyList<PresentChain> Read(string path, int processId)
    {
        if (processId <= 0)
            throw new ArgumentException("A positive process ID is required.");

        using var parser = new TextFieldParser(path);
        parser.SetDelimiters(",");
        var header = parser.ReadFields() ?? throw new InvalidDataException("PresentMon CSV is empty.");
        int pidColumn = Column("ProcessID");
        int chainColumn = Column("SwapChainAddress");
        int intervalColumn = Column("MsBetweenPresents");
        var chains = new Dictionary<string, List<double>>(StringComparer.OrdinalIgnoreCase);
        while (parser.ReadFields() is { } row)
        {
            if (row.Length != header.Length)
                throw new InvalidDataException($"Unexpected column count around line {parser.LineNumber}.");
            if (!int.TryParse(row[pidColumn], NumberStyles.None, CultureInfo.InvariantCulture, out int pid) ||
                pid != processId || string.IsNullOrWhiteSpace(row[chainColumn]) ||
                !double.TryParse(row[intervalColumn], NumberStyles.Float, CultureInfo.InvariantCulture, out double ms) ||
                !double.IsFinite(ms) || ms <= 0)
                continue;

            string chain = row[chainColumn];
            if (!chains.TryGetValue(chain, out var intervals))
                chains.Add(chain, intervals = []);
            intervals.Add(ms);
        }

        if (chains.Count == 0)
            throw new InvalidDataException($"No positive present interval was found for PID {processId}.");

        return chains.Select(chain => Summarize(chain.Key, chain.Value))
            .OrderByDescending(chain => chain.Intervals)
            .ThenBy(chain => chain.SwapChain, StringComparer.OrdinalIgnoreCase)
            .ToArray();

        int Column(string name)
        {
            int column = Array.FindIndex(header, field => field.Equals(name, StringComparison.OrdinalIgnoreCase));
            return column >= 0 ? column : throw new InvalidDataException($"Missing {name}. Export with PresentMon --v1_metrics.");
        }
    }

    public static PresentChain Summarize(string chain, List<double> elapsed)
    {
        if (elapsed.Count == 0 || elapsed.Any(ms => ms <= 0 || !double.IsFinite(ms))) throw new ArgumentException("Invalid present interval.");
        elapsed.Sort();
        int count = elapsed.Count;
        double mean = elapsed.Average();
        return new(chain, count, mean, 1000 / mean, Percentile(0.95), Percentile(0.99),
            count >= 100 ? SlowestRate(100) : null, count >= 1000 ? SlowestRate(1000) : null,
            elapsed.Count(ms => ms > 1000.0 / 30), elapsed.Count(ms => ms > 50));

        double Percentile(double fraction) => elapsed[(int)Math.Ceiling(count * fraction) - 1];
        double SlowestRate(int divisor) => 1000 / elapsed.TakeLast((int)Math.Ceiling(count / (double)divisor)).Average();
    }
}

