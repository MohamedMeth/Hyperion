global using System.IO;
using System;
using System.Diagnostics;

using System.Windows;
using System.Windows.Media;
using System.Windows.Threading;
using Hyperion.Monitor;
using Hyperion.Desktop;

internal static class TestRunner
{
    [STAThread]
    static void Main(string[] args)
    {
        void Check(bool status, string message)
        {
            if (!status) throw new Exception("FAIL " + message);
            Console.WriteLine("PASS " + message);
        }
        var test = PresentMonReport.Summarize("test", [.. Enumerable.Repeat(10d, 98),34,60]);
        Check(test.Over33Ms == 2 && test.Over50Ms == 1 && test.P95Milliseconds == 10 &&
            test.P99Milliseconds == 34 && test.SlowestOnePercentPresentsPerSecond == 1000d / 60, "percentiles, lows and stutters");
        var parser = new FrameReader(508);
        parser.Parse("Application,ProcessID,SwapChainAddress,QPCTime,msBetweenPresents");
        Check(parser.Parse("other,507,0x1,25,8") == null &&
            parser.Parse("same,508,0x1,25,NaN") == null &&
            parser.Parse("\"foo,bar\",508,0x1,25,8") == new PresentInterval(25,"0x1",8), "PID and QPC parser");
        if (args.Length >= 1)
        {
            var old = PresentMonReport.Read(args[0], 508)[0];
            var live = new FrameReader(508);
            var replay = File.ReadLines(args[0]).Select(live.Parse).OfType<PresentInterval>()
                .Where(x => x.Chain == old.SwapChain).Select(x => x.Ms).ToList();
            Check(PresentMonReport.Summarize(old.SwapChain, replay) == old, "replayed " + old);
        }
        Check(!SessionTelemetry.CanImport("Settling",true,30,1000,1) &&
            !SessionTelemetry.CanImport("ABBA-B",true,27.99,1000,1) &&
            !SessionTelemetry.CanImport("ABBA-A",true,34.01,1000,1) &&
            !SessionTelemetry.CanImport("ABBA-A",true,30,1000,.94) &&
            !SessionTelemetry.CanImport("ABBA-A",false,30,1000,1) &&
            !SessionTelemetry.CanImport("ABBA-B",true,30,null,null) &&
            SessionTelemetry.CanImport("ABBA-B",true,30,1000,.99), "ABBA timing, focus, warmup and coverage guards");
        var root = Directory.CreateTempSubdirectory("Hyperion-Telemetry").FullName;
        var session = new SessionTelemetry(508, null, root);
        var sample = new ProcessSample(1000, 141, 10485760, 4194304, 2, [new(1, 1000, 800, 123), new(2, 800, 610, 124)]);
        long stamp = Stopwatch.Frequency;
        PresentInterval[] prev = [];
        for (int i = 0; i < 18; i++)
        {
            long end = stamp * (i + 1);
            if (i == 8) session.Mark("B");
            session.RecordAt(sample, i >= 8 ? "Active" : "Stock", end, i != 7, prev, i != 7 ? 2 : null);
            prev = Enumerable.Range(1, 100).Select(n => new PresentInterval(end - stamp + n * stamp / 100, "0x1", 10)).ToArray();
        }
        session.Dispose();
        var summaries = File.ReadLines(Path.Combine(session.Folder, "windows.jsonl"))
            .Select(line => System.Text.Json.JsonDocument.Parse(line).RootElement).ToArray();
        Check(session.Error == null && summaries.Length == 3 && summaries[0].GetProperty("Eligible").GetBoolean() &&
            !summaries[1].GetProperty("Eligible").GetBoolean() && summaries[2].GetProperty("Label").GetString() == "B" &&
            summaries[0].GetProperty("Chain").GetProperty("Intervals").GetInt32() == 600 &&
            summaries[0].GetProperty("Metrics").GetProperty("BusiestThreadPercent").GetDouble() == 80 &&
            summaries[0].GetProperty("Metrics").GetProperty("WindowThreadPercent").GetDouble() == 61,
            "foreground segmentation, delayed frame attribution, CPU deltas, marker and mode split");
        Check(PresentMonReport.Read(Path.Combine(session.Folder, "frames.csv"),508)[0].Intervals == 1700,
            "re-import persisted presents");
        if (args.Length < 2) return;
        using var self = Process.GetCurrentProcess();
        var ps = new ProcessSampler(self);

        var win = new Window { ShowActivated=false,ShowInTaskbar=false,WindowStyle=WindowStyle.None,Left=-200,Top=-200,Width=64,Height=64 };
        win.Show();
        var frames = new LiveFrames(args[1], self.Id);
        var id = frames.HelperPid;
        var testTelemetry = new SessionTelemetry(self.Id, frames, root);
        var app = new Application();
        var clock = Stopwatch.StartNew();
        var timer = new DispatcherTimer { Interval=TimeSpan.FromMilliseconds(12) };
        int seconds = -1;
        timer.Tick += (s,e) => {
            win.Background = new SolidColorBrush(Color.FromRgb((byte)clock.ElapsedMilliseconds, 0, 0));
            if (seconds != (int)clock.Elapsed.TotalSeconds)
            {
                seconds = (int)clock.Elapsed.TotalSeconds;
                testTelemetry.RecordAt(ps.Read()!, "WPF test · simulated foreground", Stopwatch.GetTimestamp(), true, frames.Drain());
                Console.WriteLine($"s={seconds} logical={testTelemetry.LogicalCpu.Count} gpu={testTelemetry.GpuPercent} frames={frames.Status()}");
            }
            if (seconds > 10) {timer.Stop();win.Close();app.Shutdown();}
        };
        timer.Start();
        app.Run();
        testTelemetry.Dispose();
        frames.Dispose();
        var window = System.Text.Json.JsonDocument.Parse(File.ReadAllText(Path.Combine(testTelemetry.Folder, "windows.jsonl"))).RootElement;
        Console.WriteLine($"QPC coverage {window.GetProperty("FrameCoverage")} · {testTelemetry.Folder}");
        Check(window.GetProperty("Metrics").GetProperty("LogicalCpuPercent").EnumerateObject().Count() == Environment.ProcessorCount, "logical CPU coverage");
        Check(window.GetProperty("Metrics").GetProperty("GpuPercent").GetDouble() > 0, "GPU PID occupancy");
        Check(window.GetProperty("Chain").GetProperty("Intervals").GetInt32() > 100, "PresentMon real presents");
        var last = System.Text.Json.JsonDocument.Parse(File.ReadLines(Path.Combine(testTelemetry.Folder, "samples.jsonl")).Last()).RootElement;
        Check(last.GetProperty("HyperionCpuMs").GetDouble() >= 0 &&
              last.GetProperty("PresentMonCpuMs").GetDouble() >= 0 &&
              last.GetProperty("HyperionWorkingSetBytes").GetInt64() > 0 &&
              last.GetProperty("PresentMonWorkingSetBytes").GetInt64() > 0,
              "desktop and PresentMon CPU and working set records");
        Check(!Process.GetProcesses().Any(p => p.Id == id), "helper exited");
    }
}






