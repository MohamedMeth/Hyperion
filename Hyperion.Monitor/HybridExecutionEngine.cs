using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace Hyperion.Monitor;

public enum OptimizationProfile
{
    Baseline,
    CpuSetsPCores,
    SmtIsolated,
    BackgroundQuarantine,
    PowerAndGameMode,
    HybridOptionE
}

/// <summary>One scoped external Windows profile. All calls belong to the monitoring dispatcher.</summary>
public sealed class HybridExecutionEngine : IDisposable
{
    private readonly CpuSetTopology topology;
    private readonly int targetPid;
    private readonly List<Action> revertActions = [];
    private bool configured, disposed, adaptiveBackground, memoryGuard, yielding;
    private int threshold, busy, calm, fixedChanges;
    private long lastIdle, lastTotal;
    private string? warning;

    public List<string> AppliedActions { get; } = [];
    public bool UnderMemoryPressure { get; private set; }
    public int ActiveCount => fixedChanges + (yielding ? 1 : 0) + (UnderMemoryPressure ? 1 : 0);
    public string Status => warning ?? string.Join(" · ", new[]
    {
        adaptiveBackground ? (yielding ? "Hyperion below normal" : "CPU guard watching") : null,
        memoryGuard ? (UnderMemoryPressure ? "RAM backoff active" : "RAM guard watching") : null
    }.OfType<string>());

    public HybridExecutionEngine(int targetPid, CpuSetTopology? topology = null)
    {
        this.targetPid = targetPid;
        this.topology = topology ?? CpuSetTopology.Detect();
    }

    public static string? RecoverInterrupted() => ProcessorPlacementLease.RecoverPriorities();

    public void Apply(OptimizationProfile profile, int? mainThreadId = null)
    {
        if (profile == OptimizationProfile.SmtIsolated)
        {
            AppliedActions.Add("Thread pinning skipped. Use process CPU sets to avoid overriding engine thread policy.");
            return;
        }
        bool power = profile is OptimizationProfile.PowerAndGameMode or OptimizationProfile.HybridOptionE;
        Configure(power, power, false, profile == OptimizationProfile.CpuSetsPCores,
            profile == OptimizationProfile.BackgroundQuarantine, false);
    }

    public void ApplyCustom(bool powerAndGameMode, bool highPriority, bool cpuSetsPCores, bool bgQuarantine) =>
        Configure(powerAndGameMode, powerAndGameMode, highPriority, cpuSetsPCores, bgQuarantine, false);

    public void Configure(bool power, bool gameMode, bool highPriority, bool pCores, bool adaptiveBackground,
        bool memoryGuard, int pressurePercent = 85)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        if (configured) throw new InvalidOperationException("Restore this profile before reconfiguring.");
        if (pressurePercent is < 50 or > 99)
            throw new ArgumentOutOfRangeException(nameof(pressurePercent), "RAM threshold must be 50–99%.");
        configured = true;
        if (power || gameMode)
            fixedChanges += WindowsPowerRecovery.Apply(AppliedActions, revertActions, power, gameMode);

        if (highPriority || pCores)
        {
            try
            {
                using var process = Process.GetProcessById(targetPid);
                long creation = process.StartTime.ToFileTimeUtc();
                if (highPriority)
                {
                    try
                    {
                        var undo = ProcessorPlacementLease.RaisePriority(targetPid, creation, AppliedActions);
                        if (undo is not null) { revertActions.Add(undo); fixedChanges++; }
                    }
                    catch (Exception ex) when (Expected(ex)) { AppliedActions.Add($"Priority skipped. {ex.Message}"); }
                }
                if (pCores)
                {
                    if (topology.Processors.Select(p => p.EfficiencyClass).Distinct().Count() < 2)
                        AppliedActions.Add("P-core preset skipped. Windows reports no distinct performance class.");
                    else
                    {
                        var lease = ProcessorPlacementLease.ApplyRecommended(targetPid, topology.PerformanceCpuSets, creation);
                        revertActions.Add(lease.Dispose);
                        if (lease.Changed) fixedChanges++;
                        AppliedActions.Add($"PID {targetPid} · P-core defaults {(lease.Changed ? "applied" : "already selected")} ({lease.AppliedCpuSets.Count} logical processors).");
                    }
                }
            }
            catch (Exception ex) when (Expected(ex)) { AppliedActions.Add($"Process profile incomplete. {ex.Message}"); }
        }

        this.adaptiveBackground = adaptiveBackground;
        this.memoryGuard = memoryGuard;
        threshold = pressurePercent;
        if (adaptiveBackground) AppliedActions.Add("CPU guard armed. Only Hyperion yields under sustained CPU load.");
        if (memoryGuard) AppliedActions.Add($"RAM guard armed at {threshold}% physical memory use.");
        Tick();
    }

    public void Tick()
    {
        if (disposed || !(adaptiveBackground || memoryGuard)) return;
        var state = new MemoryStatus { Length = (uint)Marshal.SizeOf<MemoryStatus>() };
        int? load = null;
        double? cpu = null;
        if (memoryGuard)
        {
            if (GlobalMemoryStatusEx(ref state)) load = (int)state.Load;
            else warning = "RAM sampling unavailable.";
        }
        if (adaptiveBackground)
        {
            if (GetSystemTimes(out var idle, out var kernel, out var user))
            {
                long total = kernel + user;
                if (lastTotal > 0 && total > lastTotal)
                    cpu = Math.Clamp(100.0 - 100.0 * (idle - lastIdle) / (total - lastTotal), 0, 100);
                lastTotal = total;
                lastIdle = idle;
            }
            else warning = "CPU sampling unavailable.";
        }
        Observe(cpu, load);
    }

    internal void Observe(double? cpu, int? memory)
    {
        if (memoryGuard && memory.HasValue)
            UnderMemoryPressure = memory >= (UnderMemoryPressure ? threshold - 5 : threshold);
        if (!adaptiveBackground || !cpu.HasValue) return;
        busy = cpu >= 80 ? Math.Min(3, busy + 1) : 0;
        calm = cpu <= 65 ? Math.Min(5, calm + 1) : 0;
        try
        {
            using var self = Process.GetCurrentProcess();
            if (yielding && self.PriorityClass != ProcessPriorityClass.BelowNormal)
            {
                yielding = adaptiveBackground = false;
                warning = "CPU guard released. Hyperion priority changed externally.";
            }
            else if (yielding && calm == 5)
                StopYielding();
            else if (!yielding && busy == 3 && self.PriorityClass == ProcessPriorityClass.Normal)
            {
                self.PriorityClass = ProcessPriorityClass.BelowNormal;
                yielding = true;
            }
        }
        catch (Exception ex) when (Expected(ex))
        {
            adaptiveBackground = false;
            warning = $"CPU guard paused. {ex.Message}";
        }
    }

    private void StopYielding()
    {
        if (!yielding) return;
        using var self = Process.GetCurrentProcess();
        if (self.PriorityClass == ProcessPriorityClass.BelowNormal)
            self.PriorityClass = ProcessPriorityClass.Normal;
        yielding = false;
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        revertActions.Add(StopYielding);
        for (int i = revertActions.Count - 1; i >= 0; i--)
        {
            try { revertActions[i](); }
            catch (Exception ex) when (Expected(ex))
            {
                warning = $"Restoration incomplete. {ex.Message}";
                AppliedActions.Add(warning);
            }
        }
        revertActions.Clear();
        fixedChanges = 0;
        adaptiveBackground = memoryGuard = UnderMemoryPressure = false;
    }

    private static bool Expected(Exception ex) => ex is Win32Exception or ArgumentException or InvalidOperationException or
        IOException or UnauthorizedAccessException or EntryPointNotFoundException or DllNotFoundException;

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatus
    {
        public uint Length, Load;
        public ulong Physical, Available, PageFile, AvailablePageFile, Virtual, AvailableVirtual, Extended;
    }

    [DllImport("kernel32.dll")]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatus state);

    [DllImport("kernel32.dll")]
    private static extern bool GetSystemTimes(out long idle, out long kernel, out long user);
}
