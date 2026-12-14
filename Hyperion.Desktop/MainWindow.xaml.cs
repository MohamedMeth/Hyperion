using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using Path = System.IO.Path;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Imaging;
using System.Windows.Shapes;
using System.Windows.Threading;
using Hyperion.Monitor;
using Microsoft.Win32;

namespace Hyperion.Desktop;

public sealed record CoreCardView(string CoreLabel, string ClassTag, string LogicalText, Brush BorderBrush, Brush TagBrush);

public sealed record ThreadRowView(
    int ThreadId,
    string Role,
    string CpuText,
    double SharePercent,
    string ShareText,
    string IntervalMsText,
    string TotalMsText,
    Brush BarBrush);

public partial class MainWindow : Window
{
    private const int MaxGraphSamples = 60;
    private const int MaxSessionSamples = 3600;
    private readonly DesktopPreferences preferences = DesktopPreferences.Load();
    private System.Windows.Forms.NotifyIcon? tray;
    private readonly Dictionary<string, Queue<double>> logicalHistory = [];

    private readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromMilliseconds(1000) };
    private readonly List<ProcessSample> sessions = [];
    private readonly List<double> totalCpuHistory = [];
    private readonly List<double> primaryCpuHistory = [];
    private readonly List<double> secondaryCpuHistory = [];
    private readonly List<double> memoryHistory = [];
    private readonly List<double> frameMeanHistory = [];
    private readonly List<double> frameTailHistory = [];
    private readonly CpuTopologySnapshot topology;

    private LiveFrames? liveFrames;
    private Process? monitoredProcess;
    private ProcessSampler? sampler;
    private HybridExecutionEngine? executionEngine;
    private int selectionVersion;
    private CancellationTokenSource? pendingLaunch;
    
    private bool isDarkTheme = true;

    public MainWindow()
    {
        InitializeComponent();
        PrepareControls();
        isDarkTheme = preferences.Dark;
        ApplyTheme();
        MinimizeToTray.IsChecked = preferences.Tray;
        
        RefreshBenchmarkHistory();
        StateChanged += (_, _) => UpdateWindowState();
        FrameChartCanvas.MouseMove += (_, e) => UpdateChartTooltip(FrameChartCanvas, frameMeanHistory, e.GetPosition(FrameChartCanvas).X, "ms mean");
        CpuChartCanvas.MouseMove += (_, e) => UpdateChartTooltip(CpuChartCanvas, totalCpuHistory, e.GetPosition(CpuChartCanvas).X, "% CPU", primaryCpuHistory, secondaryCpuHistory);
        MemChartCanvas.MouseMove += (_, e) => UpdateChartTooltip(MemChartCanvas, memoryHistory, e.GetPosition(MemChartCanvas).X, "MiB");
        Closing += (_, _) => { if (!Reviewing) SavePreferences(); };
        var args = Environment.GetCommandLineArgs();
        if (args is [_, "--ui-review", var reviewPath])
            ContentRendered += (_, _) => CaptureUiReview(reviewPath);
        topology = CpuTopologyService.Detect();
        PopulateTopology();
        _ = LoadHardwareInfoAsync();

        timer.Tick += (_, _) => ReadSample();
        Closed += (_, _) => { liveWatch.Stop(); tray?.Dispose(); EndMonitoring();  };
        

        try
        {
            var knownGta = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),
                "My Applications", "Grand Theft Auto San Andreas", "gta_sa.exe");
            var games = GameInstallation.Discover().Where(g => g.Game == "MTA:SA" || !File.Exists(Path.Combine(Path.GetDirectoryName(g.Executable)!, "mtasa.dll"))).OrderByDescending(g => g.Game == "MTA:SA").ToList();
            if (File.Exists(knownGta) && !games.Any(game => game.Executable.Equals(knownGta, StringComparison.OrdinalIgnoreCase)))
                games.Add( GameInstallation.FromPath(knownGta));
            foreach (var game in games)
                Installations.Items.Add(game);
            if (!liveTest && preferences.Game is { Length: > 0 } path && File.Exists(path))
            {
                var saved = games.FirstOrDefault(game => game.Executable.Equals(path, StringComparison.OrdinalIgnoreCase))
                    ?? GameInstallation.FromPath(path);
                if (!Installations.Items.Contains(saved)) Installations.Items.Add(saved);
                Installations.SelectedItem = saved;
            }
            else if (Installations.Items.Count > 0)
                Installations.SelectedIndex = 0;
            string? powerRecovery = Reviewing ? null : WindowsPowerRecovery.Recover();
            string? cpuRecovery = Reviewing ? null : string.Join(" ", new[] { ProcessorPlacementLease.RecoverInterrupted(), HybridExecutionEngine.RecoverInterrupted() }.Where(v => !string.IsNullOrWhiteSpace(v)));
            if (cpuRecovery == "") cpuRecovery = null;
            Status.Text = (powerRecovery, cpuRecovery) switch
            {
                ({ } power, { } cpu) => power + " " + cpu,
                ({ } power, null) => power,
                (null, { } cpu) => cpu,
                _ => "Runtime idle. External telemetry, topology mapping, and PresentMon analysis are ready."
            };
        }
        catch (Exception error) when (Expected(error))
        {
            Log("Warning", error.Message);
        }
    }

    private void PopulateTopology()
    {
        int pCount = topology.Cores.Count(c => c.IsPerformanceCore);
        int eCount = topology.Cores.Count - pCount;
        KpiTopologyValue.Text = $"{topology.PhysicalCores}C / {topology.LogicalProcessors}L";
        KpiTopologySub.Text = topology.IsHeterogeneous ? $"{pCount} P-core · {eCount} E-core" : "Homogeneous cores";
        TopologyBadge.Text = topology.IsHeterogeneous
            ? $"{topology.PhysicalCores} Physical ({pCount} P / {eCount} E) · {topology.LogicalProcessors} Logical"
            : $"{topology.PhysicalCores} Physical · {topology.LogicalProcessors} Logical";

        var pBorder = new SolidColorBrush(Color.FromRgb(0x38, 0xBD, 0xF8));
        var eBorder = new SolidColorBrush(Color.FromRgb(0x34, 0xD3, 0x99));
        var pTag = pBorder;
        var eTag = eBorder;

        CoreTopologyList.ItemsSource = topology.Cores.Select(c => new CoreCardView(
            $"Core {c.CoreIndex}",
            c.IsPerformanceCore ? "P-CORE" : "E-CORE",
            $"LP {string.Join(", ", c.LogicalIds)}",
            c.IsPerformanceCore ? pBorder : eBorder,
            c.IsPerformanceCore ? pTag : eTag)).ToArray();

    }

    private async Task LoadHardwareInfoAsync()
    {
        try
        {
        var hw = await Task.Run(() => SystemHardwareService.Detect());
        
        HwCpuText.Text = hw.CpuName;

        var primaryGpu = hw.Gpus
            .OrderByDescending(g => g.VramGiB ?? 0)
            .FirstOrDefault();
        HwGpuText.Text = primaryGpu is not null
            ? $"{primaryGpu.Name}{(primaryGpu.VramGiB is double v ? $" ({v:F1} GiB)" : "")}"
            : "No GPU detected";
        HwRamDiskText.Text = $"{hw.TotalRamGiB:F1} GiB RAM · {hw.StorageType}";
        }
        catch(Exception error) when(Expected(error) || error is ExternalException)
        {
            HwCpuText.Text = HwGpuText.Text = HwRamDiskText.Text = "Unavailable";
            Log("Warning",error.Message);
        }

    }
    private void NavChanged(object sender, RoutedEventArgs e)
    {
        if (DashboardView is null || ThreadsView is null || BoostsView is null || GameView is null || MilestonesView is null || OverviewView is null || BenchmarksView is null || DiagnosticsView is null)
            return;

        OverviewView.Visibility = NavOverview.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        BenchmarksView.Visibility = NavBenchmarks.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        DiagnosticsView.Visibility = NavDiagnostics.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        DashboardView.Visibility = NavDashboard.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        ThreadsView.Visibility = NavThreads.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        BoostsView.Visibility = NavBoosts.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        GameView.Visibility = NavGame.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        MilestonesView.Visibility = NavMilestones.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;

        if (NavBenchmarks.IsChecked==true) RefreshBenchmarkHistory();
        if (NavDashboard.IsChecked == true)
            RedrawCharts();
    }

    private void ToggleTheme(object sender, RoutedEventArgs e)
    {
        isDarkTheme = !isDarkTheme;
        ApplyTheme();
        SavePreferences();
    }

    private void ApplyTheme()
    {
        Resources.MergedDictionaries[0] = new ResourceDictionary
        {
            Source = new Uri(isDarkTheme ? "Themes/Dark.xaml" : "Themes/Light.xaml", UriKind.Relative)
        };
        ThemeToggleBtn.Content = isDarkTheme ? "Switch to Light Theme" : "Switch to Dark Theme";
        RedrawCharts();
    }

    private void SavePreferences()
    {
        Run(() => new DesktopPreferences(isDarkTheme, MinimizeToTray.IsChecked == true,
            0, (Installations.SelectedItem as GameInstallation)?.Executable).Save());
    }

    private void UpdateWindowState()
    {
        bool minimized = WindowState == WindowState.Minimized;
        timer.Interval = TimeSpan.FromMilliseconds(executionEngine?.UnderMemoryPressure == true ? 2000 : 1000);
        if (!minimized || MinimizeToTray.IsChecked != true)
            return;

        if (tray is null)
        {
            tray = new System.Windows.Forms.NotifyIcon { Text = "Hyperion", Icon = System.Drawing.SystemIcons.Application };
            var menu = new System.Windows.Forms.ContextMenuStrip();
            menu.Items.Add("Open Hyperion", null, (_, _) => Dispatcher.Invoke(RestoreWindow));
            menu.Items.Add("Exit", null, (_, _) => Dispatcher.Invoke(Close));
            tray.ContextMenuStrip = menu;
            tray.DoubleClick += (_, _) => Dispatcher.Invoke(RestoreWindow);
        }
        tray.Visible = true;
        Hide();
    }

    private void RestoreWindow()
    {
        Show();
        WindowState = WindowState.Normal;
        Activate();
        if (tray is not null) tray.Visible = false;
    }

    private void ExportDiagnostics(object sender, RoutedEventArgs e)
    {
        var dialog = new SaveFileDialog { Filter = "Diagnostic text (*.txt)|*.txt", FileName = "hyperion-diagnostics.txt" };
        if (dialog.ShowDialog(this) != true) return;
        Run(() =>
        {
            using var writer = new StreamWriter(dialog.FileName);
            writer.WriteLine(DateTimeOffset.Now);
            writer.WriteLine(ProfileLabel.Text);
            writer.WriteLine(Identity.Text);
            writer.WriteLine(EngineState.Text);
            writer.WriteLine(Status.Text);
            writer.WriteLine(LiveFrameText.Text);
            writer.WriteLine(AppliedBoostsLog.Text);
            writer.WriteLine(EngineLog.Text);
        });
    }

    private GameInstallation SelectedGame() => Installations.SelectedItem as GameInstallation
        ?? throw new InvalidOperationException("Select a game executable first.");

    private async void InstallationChanged(object sender, SelectionChangedEventArgs e)
    {
        EndMonitoring();
        armed = null;
        Stage(new());
        bool standalone = Installations.SelectedItem is GameInstallation entry && entry.Game == "GTA San Andreas";
        ProfileLabel.Text = standalone ? "Standalone GTA profile" : "Official MTA profile · Windows scheduling and external monitoring";
        int current = ++selectionVersion;
        Identity.Text = "Reading executable fingerprint…";
        try
        {
            var game = SelectedGame();
            NativeStatus.Text="Checking Native Core availability…";
            var identity = await Task.Run(game.Identify);
            var native = await Task.Run(()=>CheckNative(game));
            if (current == selectionVersion)
            {
                NativeStatus.Text=native;
                Log("Initialization",native);
                Identity.Text = $"File version {identity.FileVersion ?? "unavailable"} · SHA-256 {identity.Sha256}";
            }
        }
        catch (Exception error) when (Expected(error))
        {
            if (current == selectionVersion)
                NativeStatus.Text = Identity.Text = "Unverified. " + error.Message;
        }
    }

    private void Browse(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog { Filter = "Windows executable (*.exe)|*.exe" };
        if (dialog.ShowDialog(this) != true)
            return;

        Run(() =>
        {
            var game = GameInstallation.FromPath(dialog.FileName);
            foreach (GameInstallation entry in Installations.Items)
            {
                if (StringComparer.OrdinalIgnoreCase.Equals(entry.Executable, game.Executable))
                {
                    Installations.SelectedItem = entry;
                    return;
                }
            }
            Installations.Items.Add(game);
            Installations.SelectedItem = game;
        });
    }

    private void LaunchOriginal(object sender, RoutedEventArgs e) => Run(() =>
    {
        using var process = SelectedGame().Launch();
        Status.Text = $"Original launch requested. Windows returned PID {process.Id}.";
    });

    private async void LaunchMonitored(object sender, RoutedEventArgs e)
    {
        EndMonitoring();
        using var launch = new CancellationTokenSource();
        pendingLaunch = launch;
        SetMonitoringButtons(active: true);
        Status.Text = "Looking for the game process…";
        try
        {
            var process = await GameSession.OpenForMonitoring(SelectedGame(), launch.Token);
            if (launch.IsCancellationRequested)
            {
                process.Dispose();
                return;
            }
            pendingLaunch = null;
            BeginMonitoring(process);
        }
        catch (OperationCanceledException) when (launch.IsCancellationRequested) { }
        catch (Exception error) when (Expected(error))
        {
            if (pendingLaunch == launch)
                Log("Warning", error.Message);
        }
        finally
        {
            if (pendingLaunch == launch)
            {
                pendingLaunch = null;
                SetMonitoringButtons(active: false);
            }
        }
    }

    private void Attach(object sender, RoutedEventArgs e) => Run(() =>
    {
        var process = GameSession.FindRunning(SelectedGame())
            ?? throw new InvalidOperationException("No running game matches the selected installation.");
        BeginMonitoring(process);
    });

    private void BeginMonitoring(Process process)
    {
        var savedArm = armed;
        EndMonitoring();
        armed = savedArm;
        sessions.Clear();
        totalCpuHistory.Clear();
        primaryCpuHistory.Clear();
        secondaryCpuHistory.Clear();
        memoryHistory.Clear();
        frameMeanHistory.Clear();
        frameTailHistory.Clear();
        trend.Clear();

        ThreadsGrid.ItemsSource = null;
        ExportButton.IsEnabled = false;
        monitoredProcess = process;
        sampler = new ProcessSampler(process);
        
        SetMonitoringButtons(active: true);

        try
        {
            ProcessSchedReadout.Text = $"Affinity: 0x{process.ProcessorAffinity.ToInt64():X} · Priority: {process.PriorityClass}";
        }
        catch { ProcessSchedReadout.Text = "Affinity: unavailable"; }

        SidebarProcessText.Text = $"{process.ProcessName} (PID {process.Id})";
        SidebarSchedText.Text = "Stock";
        LiveStateLabel.Text = $"LIVE · PID {process.Id}";
        LiveStateLabel.Foreground = new SolidColorBrush(Color.FromRgb(0x34, 0xD3, 0x99));
        LiveDot.Fill = new SolidColorBrush(Color.FromRgb(0x34, 0xD3, 0x99));


        Status.Text = $"Monitoring {process.ProcessName} (PID {process.Id}).";
        try
        {
            var tool = Path.Combine(AppContext.BaseDirectory, "PresentMon-2.6.1-x64.exe");
            if (!File.Exists(tool) || Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(tool))) !=
                "809C339627136CB618B1C702A330045614D90BED42A9A4C74F0D817D8142845A")
                throw new InvalidDataException("Bundled PresentMon missing or hash mismatch.");
            liveFrames = new LiveFrames(tool, process.Id);
        }
        catch (Exception error) when (Expected(error)) { Log("Warning", "Frame capture unavailable. " + error.Message); }
        telemetry = new SessionTelemetry(process.Id, liveFrames);
        PresentMonPidBox.Text = process.Id.ToString();
        EngineState.Text = $"PID {process.Id} · external monitoring · {telemetry.Folder}";
        Log("Initialization", EngineState.Text);
        if (armed is { } profile)
        {
            armed = null;
            Run(() => ActivatePlan(profile));
        }
        ShowPolicy();
        timer.Start();
        ReadSample();
    }

    private void ReadSample()
    {
        try
        {
            var sample = sampler?.Read();
            if (sample is null)
            {
                EndMonitoring();
                liveWatch.Stop();
                Status.Text = "The monitored process exited. Recorded samples remain available for export.";
                return;
            }

            if (telemetry is null) return;
            var now = Environment.TickCount64;
            if (now - previousTick >= 950)
            {
                previousTick = now;
                executionEngine?.Tick();
                ShowPolicy();
            }
            telemetry.Record(sample, Mode);
            if (telemetry.Error is { } errorMessage && lastError != errorMessage)
                Log("Warning", lastError = errorMessage);
            var limit = executionEngine?.UnderMemoryPressure == true ? 120 : MaxSessionSamples;
            timer.Interval = TimeSpan.FromMilliseconds(limit == 120 ? 2000 : 1000);
            if (sessions.Count >= limit) sessions.RemoveRange(0, sessions.Count - limit + 1);
            HwLiveGpuText.Text = telemetry.GpuPercent is double gpu ? $"{gpu:F1}%" : "No counter yet";
            RefreshCpu();
            sessions.Add(sample);

            var frames = liveFrames?.Status();
            LiveFrameText.Text = frames?.Text ?? "Present FPS and frame time unavailable.";
            if (frames is { MeanMs: double mean, P99Ms: double p99 })
            {
                PushHistory(frameMeanHistory, mean);
                PushHistory(frameTailHistory, p99);
            }
            UpdateMetricsAndThreads(sample);
            ExportButton.IsEnabled = true;

            AdvancePair(now, frames?.MeanMs != null);
        }
        catch (Exception error) when (Expected(error))
        {
            EndMonitoring();
            Log("Warning", error.Message);
        }
    }


    private void RefreshCpu()
    {
        var samples = telemetry!.LogicalCpu;
        LogicalCpuStatus.Text = samples.Count == 0 ? "Waiting for processor counters" :
            $"System load · {samples.Count} LPs · current / recent mean";
        foreach (var (id, load) in samples)
        {
            if (!logicalHistory.TryGetValue(id, out var history))
                logicalHistory[id] = history = new Queue<double>();
            history.Enqueue(load);
            if (history.Count > 60) history.Dequeue();
        }
        if (DashboardView.IsVisible)
            LogicalCpuList.ItemsSource = samples.Select(s =>
                $"Group {s.Id.Replace(",", " · CPU ")}   {s.Load:F1}% / {logicalHistory[s.Id].Average():F1}%").ToArray();
    }
    private void UpdateMetricsAndThreads(ProcessSample sample)
    {
        double totalCpuPct = sample.CpuPercentOfOneLogicalProcessor ?? 0.0;
        double totalIntervalMs = sample.Threads.Sum(t => Math.Max(0, t.CpuMillisecondsSinceLastSample ?? 0));
        var ordered = sample.Threads
            .OrderByDescending(t => t.CpuMillisecondsSinceLastSample ?? -1)
            .ThenByDescending(t => t.CpuMilliseconds)
            .ToArray();

        ThreadSample? primary = ordered.FirstOrDefault();
        double interval = sessions.Count > 1 ? sample.ElapsedMilliseconds - sessions[^2].ElapsedMilliseconds : 0;

        double primaryIntervalMs = Math.Max(0, primary?.CpuMillisecondsSinceLastSample ?? 0);
        double primarySharePct = totalIntervalMs > 0.01 ? (primaryIntervalMs / totalIntervalMs) * 100.0 : 0.0;
        double secondarySharePct = totalIntervalMs > 0.01 ? Math.Max(0.0, 100.0 - primarySharePct) : 0.0;

        double primaryCpuPct = interval > 0 ? primaryIntervalMs * 100 / interval : 0;
        double secondaryCpuPct = Math.Max(0.0, totalCpuPct - primaryCpuPct);

        KpiCpuValue.Text = sample.CpuPercentOfOneLogicalProcessor is double p ? $"{p:F1}%" : "sampling";
        KpiMainShare.Text = totalIntervalMs > 0.01 ? $"{primarySharePct:F1}%" : "--%";
        KpiMainTid.Text = primary is not null ? $"TID {primary.ThreadId}" : "TID --";
        KpiMemoryValue.Text = $"{sample.WorkingSetBytes / 1048576.0:F1} MiB";
        KpiPrivateMemory.Text = $"Private {sample.PrivateBytes / 1048576.0:F1} MiB";
        KpiThreadsValue.Text = $"{sample.Threads.Count} / {sample.ReportedThreadCount}";

        if (totalIntervalMs > 0.01)
        {
            PrimaryShareCol.Width = new GridLength(Math.Max(1, primarySharePct), GridUnitType.Star);
            SecondaryShareCol.Width = new GridLength(Math.Max(0, secondarySharePct), GridUnitType.Star);
            IdleShareCol.Width = new GridLength(0, GridUnitType.Star);
            ThreadSplitSummary.Text = $"Busy TID {primary?.ThreadId}: {primarySharePct:F1}% ({primaryCpuPct:F1}% CPU) · Other ({ordered.Length - 1} threads): {secondarySharePct:F1}% ({secondaryCpuPct:F1}% CPU)";
            UpdateBottleneckBanner(primary?.ThreadId ?? 0, primaryCpuPct, primarySharePct, totalCpuPct);
        }
        else
        {
            PrimaryShareCol.Width = new GridLength(1, GridUnitType.Star);
            SecondaryShareCol.Width = new GridLength(0, GridUnitType.Star);
            IdleShareCol.Width = new GridLength(99, GridUnitType.Star);
        }

        var primaryBrush = new SolidColorBrush(Color.FromRgb(0xF5, 0x9E, 0x0B));
        var secondaryBrush = new SolidColorBrush(Color.FromRgb(0x34, 0xD3, 0x99));

        if (ThreadsView.IsVisible) ThreadsGrid.ItemsSource = ordered.Select((t, idx) =>
        {
            double delta = Math.Max(0, t.CpuMillisecondsSinceLastSample ?? 0);
            double share = totalIntervalMs > 0.01 ? (delta / totalIntervalMs) * 100.0 : 0.0;
            bool isMain = idx == 0 && totalIntervalMs > 0.01;
            return new ThreadRowView(
                t.ThreadId,
                isMain ? "Busiest" : "Other",
                interval > 0 && t.CpuMillisecondsSinceLastSample.HasValue ? $"{delta * 100 / interval:F1}%" : "—",
                share,
                $"{share:F1}%",
                t.CpuMillisecondsSinceLastSample is double d ? $"{d:F2}" : "—",
                $"{t.CpuMilliseconds:F1}",
                isMain ? primaryBrush : secondaryBrush);
        }).ToArray();

        PushHistory(totalCpuHistory, totalCpuPct);
        PushHistory(primaryCpuHistory, primaryCpuPct);
        PushHistory(secondaryCpuHistory, secondaryCpuPct);
        PushHistory(memoryHistory, sample.WorkingSetBytes / 1048576.0);
        RedrawCharts();
    }

    private static void PushHistory(List<double> list, double value)
    {
        list.Add(value);
        if (list.Count > MaxGraphSamples)
            list.RemoveAt(0);
    }

    private void ChartsSizeChanged(object sender, SizeChangedEventArgs e) => RedrawCharts();

    private void RedrawCharts()
    {
        if (DashboardView is null || !DashboardView.IsVisible || WindowState == WindowState.Minimized) return;
        DrawCpuChart();
        DrawMemoryChart();
        DrawFrameChart();
    }

    private static void UpdateChartTooltip(Canvas canvas, List<double> points, double x, string unit,
        List<double>? busiest = null, List<double>? remaining = null)
    {
        if (points.Count == 0 || canvas.ActualWidth <= 0) return;
        int index = Math.Clamp((int)Math.Round(x / canvas.ActualWidth * (MaxGraphSamples - 1)) - (MaxGraphSamples - points.Count), 0, points.Count - 1);
        string value = $"Sample {index + 1}/{points.Count} · {points[index]:F1} {unit}";
        if (busiest is not null && remaining is not null)
            value += $" · Busiest {busiest[index]:F1}% · Other {remaining[index]:F1}%";
        canvas.ToolTip = value;
    }

    private Color ChartColor(string key, Color fallback) =>
        TryFindResource(key) is SolidColorBrush brush ? brush.Color : fallback;

    private void DrawCpuChart()
    {
        double w = CpuChartCanvas.ActualWidth;
        double h = CpuChartCanvas.ActualHeight;
        CpuChartCanvas.Children.Clear();
        if (w < 20 || h < 20)
            return;

        DrawGridLines(CpuChartCanvas, w, h, 4);
        if (totalCpuHistory.Count < 2)
            return;

        double maxY = Math.Max(100.0, Math.Ceiling(totalCpuHistory.Max() / 25.0) * 25.0);
        CpuChartPeak.Text = $"Scale: 0–{maxY:F0}%";

        DrawSeries(CpuChartCanvas, totalCpuHistory, w, h, maxY, ChartColor("GraphCpuBrush", Colors.SkyBlue), fillAlpha: 38);
        DrawSeries(CpuChartCanvas, primaryCpuHistory, w, h, maxY, ChartColor("GraphMainBrush", Colors.Orange), fillAlpha: 28);
        DrawSeries(CpuChartCanvas, secondaryCpuHistory, w, h, maxY, ChartColor("GraphSecondaryBrush", Colors.MediumSeaGreen), fillAlpha: 22);
    }

    private void DrawFrameChart()
    {
        if (FrameChartCanvas is not { ActualWidth: >= 20, ActualHeight: >= 20 } canvas) return;
        var width = canvas.ActualWidth;
        var height = canvas.ActualHeight;
        canvas.Children.Clear();
        DrawGridLines(canvas, width, height, 4);
        if (frameMeanHistory.Count < 2) return;
        double scale = Math.Max(20, Math.Ceiling(frameTailHistory.Max() / 10) * 10);
        FrameChartScale.Text = $"0–{scale:F0} ms · rolling mean / P99";
        DrawSeries(canvas, frameMeanHistory, width, height, scale, ChartColor("GraphCpuBrush", Colors.SkyBlue), 22);
        DrawSeries(canvas, frameTailHistory, width, height, scale, ChartColor("GraphMainBrush", Colors.Orange), 0);
    }

    private void DrawMemoryChart()
    {
        double w = MemChartCanvas.ActualWidth;
        double h = MemChartCanvas.ActualHeight;
        MemChartCanvas.Children.Clear();
        if (w < 20 || h < 20)
            return;

        DrawGridLines(MemChartCanvas, w, h, 4);
        if (memoryHistory.Count < 2)
            return;

        double maxMem = Math.Max(64.0, Math.Ceiling(memoryHistory.Max() / 64.0) * 64.0);
        MemChartPeak.Text = $"Scale: 0–{maxMem:F0} MiB";
        DrawSeries(MemChartCanvas, memoryHistory, w, h, maxMem, ChartColor("GraphMemoryBrush", Colors.MediumPurple), fillAlpha: 45);
    }

    private void DrawGridLines(Canvas canvas, double w, double h, int rows)
    {
        var stroke = new SolidColorBrush(isDarkTheme ? Color.FromRgb(0x1E, 0x29, 0x3B) : Color.FromRgb(0xE2, 0xE8, 0xF0));
        for (int i = 1; i < rows; i++)
        {
            double y = h * i / rows;
            canvas.Children.Add(new Line { X1 = 0, X2 = w, Y1 = y, Y2 = y, Stroke = stroke, StrokeThickness = 1 });
        }
    }

    private static void DrawSeries(Canvas canvas, IReadOnlyList<double> values, double w, double h, double maxY, Color color, byte fillAlpha)
    {
        var linePoints = new PointCollection(values.Count);
        var areaPoints = new PointCollection(values.Count + 2);
        double stepX = w / Math.Max(1, MaxGraphSamples - 1);
        double startX = w - (values.Count - 1) * stepX;

        areaPoints.Add(new Point(startX, h));
        for (int i = 0; i < values.Count; i++)
        {
            double x = startX + i * stepX;
            double norm = Math.Clamp(values[i] / maxY, 0.0, 1.0);
            double y = h - (norm * (h - 10)) - 4;
            var pt = new Point(x, y);
            linePoints.Add(pt);
            areaPoints.Add(pt);
        }
        areaPoints.Add(new Point(w, h));

        canvas.Children.Add(new Polygon
        {
            Points = areaPoints,
            Fill = new SolidColorBrush(Color.FromArgb(fillAlpha, color.R, color.G, color.B))
        });
        canvas.Children.Add(new Polyline
        {
            Points = linePoints,
            Stroke = new SolidColorBrush(color),
            StrokeThickness = 2.0,
            StrokeLineJoin = PenLineJoin.Round
        });
    }

    private void RefreshBenchmarkHistory()
    {
        if (FindName("BenchmarkHistoryList") is ListBox history)
            history.ItemsSource = BenchmarkHistory.Read();
    }

    private void LoadPresentMonCsv(object sender, RoutedEventArgs e) => Run(() =>
    {
        if (!int.TryParse(PresentMonPidBox.Text.Trim(), out int pid) || pid <= 0)
            throw new InvalidOperationException("Enter a positive numeric PID.");
        var dialog = new OpenFileDialog { Filter = "PresentMon CSV (*.csv)|*.csv" };
        if (dialog.ShowDialog(this) != true)
            return;

        var chains = PresentMonReport.Read(dialog.FileName, pid);
        if (chains.Count == 0) throw new InvalidDataException("No frame intervals for that PID.");
        BenchmarkHistory.Add(Path.GetFileName(dialog.FileName), pid, chains[0]);
        RefreshBenchmarkHistory();
        PresentMonGrid.ItemsSource = chains;
        Status.Text = $"Loaded {chains.Count} swap chain(s) for PID {pid} from {System.IO.Path.GetFileName(dialog.FileName)}.";
    });

    private void Stop(object sender, RoutedEventArgs e)
    {
        liveWatch.Stop();
        armed = null;
        EndMonitoring();
        if (!restoreError) Status.Text = "Monitoring stopped. The game process can continue.";
    }

    private void SetMonitoringButtons(bool active)
    {
        StopButton.IsEnabled = active;
        QuickStopBtn.IsEnabled = active;
        SchedDefaultBtn.IsEnabled = active;

        QuickAttach.IsEnabled = AttachButton.IsEnabled = LaunchButton.IsEnabled = OriginalButton.IsEnabled =
            BrowseButton.IsEnabled = Installations.IsEnabled = !active;
        RunPair.IsEnabled = monitoredProcess is not null;
    }

    private void EndMonitoring()
    {
        pendingLaunch?.Cancel();
        pendingLaunch = null;
        timer.Stop();
        logicalHistory.Clear();
        if (FindName("LogicalCpuList") is ListBox cpuList) cpuList.ItemsSource = null;
        if (FindName("LogicalCpuStatus") is TextBlock cpuStatus) cpuStatus.Text = "Attach to a process to start sampling.";

        CancelTest();
        ReleasePlan();
        if (monitoredProcess is { } prior)
            Run(() => Log("Initialization", prior.HasExited ? $"Exit 0x{prior.ExitCode:X8}" : "Detached"));
        if (telemetry is not null) Run(telemetry.Dispose);
        telemetry = null;
        RefreshBenchmarkHistory();
        HwLiveGpuText.Text = KpiCpuValue.Text = KpiMainShare.Text = KpiMainTid.Text = KpiMemoryValue.Text =
            KpiPrivateMemory.Text = KpiThreadsValue.Text = "—";
        ThreadsGrid.ItemsSource = null;
        ThreadSplitSummary.Text = "No live samples";
        EngineState.Text = "External monitoring idle";
        if (liveFrames != null) Run(liveFrames.Dispose);
        liveFrames = null;
        LiveFrameText.Text = "Waiting for game presents";
        sampler = null;
        executionEngine?.Dispose();
        executionEngine = null;
        monitoredProcess?.Dispose();
        monitoredProcess = null;
        SetMonitoringButtons(active: false);

        
        LiveDot.Opacity = 1.0;
        LiveDot.Fill = new SolidColorBrush(Color.FromRgb(0x64, 0x74, 0x8B));
        LiveStateLabel.Text = "IDLE · READY";
        LiveStateLabel.Foreground = new SolidColorBrush(Color.FromRgb(0x94, 0xA3, 0xB8));
        SidebarProcessText.Text = "None attached";
        ShowPolicy();
        ProcessSchedReadout.Text = "Affinity: -- · Priority: --";
        BottleneckTag.Text = "IDLE";
        BottleneckTag.Foreground = new SolidColorBrush(Color.FromRgb(0x94, 0xA3, 0xB8));
        BottleneckBadge.Background = new SolidColorBrush(Color.FromRgb(0x1E, 0x29, 0x3B));
        BottleneckTitle.Text = "No game process attached";
        BottleneckDetail.Text = "Choose an installation under Engine, then attach or launch to monitor it.";
    }

    private void Export(object sender, RoutedEventArgs e)
    {
        if (sessions.Count == 0)
            return;

        var dialog = new SaveFileDialog { Filter = "CSV file (*.csv)|*.csv", FileName = "hyperion-samples.csv" };
        if (dialog.ShowDialog(this) != true)
            return;

        Run(() =>
        {
            using var writer = new StreamWriter(dialog.FileName);
            writer.WriteLine("ElapsedMs,CpuPercentOfOneCore,WorkingSetBytes,PrivateBytes,ReadableThreads,ReportedThreads");
            foreach (var s in sessions)
                writer.WriteLine(FormattableString.Invariant($"{s.ElapsedMilliseconds:F2},{s.CpuPercentOfOneLogicalProcessor:F2},{s.WorkingSetBytes},{s.PrivateBytes},{s.Threads.Count},{s.ReportedThreadCount}"));
            Status.Text = $"Exported {sessions.Count} samples to {dialog.FileName}.";
        });
    }

    private void Run(Action action)
    {
        try
        {
            action();
        }
        catch (Exception error) when (Expected(error))
        {
            Log("Warning", error.Message);
        }
    }

    private static bool Expected(Exception error) => error is InvalidOperationException
        or IOException or UnauthorizedAccessException or Win32Exception or InvalidDataException or ArgumentException
        or System.Text.Json.JsonException or NotSupportedException or System.Security.SecurityException;
}

