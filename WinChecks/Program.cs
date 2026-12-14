using System.Diagnostics;
using System.Runtime.InteropServices;
using Hyperion.Monitor;
using Microsoft.Win32.SafeHandles;

if (args is ["fixture"]) { Thread.Sleep(90000); return; }
string root = args.Length == 0 ? Directory.CreateTempSubdirectory("HyperionWinChecks-").FullName : args[1];
ProcessorPlacementLease.RecoveryDirectory = Path.Combine(root, "placement");
WindowsPowerRecovery.Journal = Path.Combine(root, "power.json");
var fake = new Preferences();
WindowsPowerRecovery.Settings = fake;
var topology = CpuSetTopology.Detect();
var selection = topology.Processors.First(x => x.Eligible && !x.Parked).Id;
if (args is ["owner", _, var pid])
{
    var engine = new HybridExecutionEngine(int.Parse(pid));
    engine.Configure(true, true, true, false, false, false);
    var placement = ProcessorPlacementLease.Apply(int.Parse(pid), [selection]);
    Console.WriteLine(string.Join(" | ", engine.AppliedActions));
    Environment.Exit(engine.ActiveCount == 3 && placement.Changed ? 17 : 18);
    return;
}

Process Child(params string[] arguments)
{
    var info = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = false, CreateNoWindow = true };
    foreach (var arg in arguments) info.ArgumentList.Add(arg);
    return Process.Start(info)!;
}
int checks = 0;
void Check(bool result, string message)
{
    if (!result) throw new Exception("FAILED " + message);
    checks++;
    Console.WriteLine("PASS " + message);
}
using var fixture = Child("fixture");
try
{
    fixture.PriorityClass = ProcessPriorityClass.Normal;
    var prior = Defaults(fixture);
    var overlay = fake.Overlay;
    Check(topology.Processors.Count > 0 && topology.AllCpuSets.Distinct().Count() == topology.AllCpuSets.Length,
        $"Detected {topology.Processors.Count} logical processors across {topology.Cores.Count} physical cores");
    using (var placement = ProcessorPlacementLease.Apply(fixture.Id, [selection]))
    {
        Check(placement.Changed && Defaults(fixture).SequenceEqual([selection]), "Manual process CPU-set readback");
        Check(ProcessorPlacementLease.RecoverInterrupted() is null, "Live owner not recovered");
        try { using var again = ProcessorPlacementLease.Apply(fixture.Id, [selection]); throw new Exception("Double lease"); }
        catch (InvalidOperationException) { Check(true, "Concurrent CPU lease rejected"); }
    }
    Check(Defaults(fixture).SequenceEqual(prior), "CPU-set restoration");
    try { using var lease = ProcessorPlacementLease.Apply(fixture.Id, [uint.MaxValue]); throw new Exception("Invalid CPU"); }
    catch (InvalidOperationException) { Check(true, "Invalid processor rejected"); }

    using (var engine = new HybridExecutionEngine(fixture.Id))
    {
        engine.Configure(true, true, true, topology.EfficiencyCpuSets.Length > 0, false, false);
        Console.WriteLine(string.Join(" | ", engine.AppliedActions));
        fixture.Refresh();
        Check(fixture.PriorityClass == ProcessPriorityClass.High, "Manual priority confirmed on fixture");
        Check(fake.GameMode == 1 && fake.Overlay != overlay, "Independent preference writes (mock)");
        if (topology.EfficiencyCpuSets.Length > 0)
            Check(Defaults(fixture).Length > 0 && Defaults(fixture).All(topology.PerformanceCpuSets.Contains), "Hybrid P-core preset");
        Check(HybridExecutionEngine.RecoverInterrupted() is null && WindowsPowerRecovery.Recover() is null,
            "Live priority and power sessions preserved");
    }
    fixture.Refresh();
    Check(fixture.PriorityClass == ProcessPriorityClass.Normal && Defaults(fixture).SequenceEqual(prior),
        "Normal teardown restored external scheduling");
    Check(fake.GameMode == null && fake.Overlay == overlay, "Missing Game Mode value restored (mock)");
    fake.GameMode = 0;
    using (var engine = new HybridExecutionEngine(fixture.Id))
    {
        engine.Configure(false, true, true, false, false, false);
        Check(fake.Overlay == overlay && fake.GameMode == 1, "Separate Game Mode switch (mock)");
        fixture.PriorityClass = ProcessPriorityClass.BelowNormal;
    }
    fixture.Refresh();
    Check(fixture.PriorityClass == ProcessPriorityClass.BelowNormal && fake.GameMode == 0, "New writer preserved, prior Game Mode DWORD restored (mock)");
    fixture.PriorityClass = ProcessPriorityClass.Normal;
    fake.GameMode = null;
    using (var child = Child("owner", root, fixture.Id.ToString()))
    {
        Check(child.WaitForExit(10000) && child.ExitCode == 17, "Separate owner terminated without disposal");
    }
    fixture.Refresh();
    Check(fixture.PriorityClass == ProcessPriorityClass.High && Defaults(fixture).SequenceEqual([selection]), "Abandoned settings survived owner exit");
    fake.GameMode = 1;
    fake.Overlay = Guid.Parse("DED574B5-45A0-4F42-8737-46345C09C238");
    Console.WriteLine(WindowsPowerRecovery.Recover());
    Console.WriteLine(HybridExecutionEngine.RecoverInterrupted());
    Console.WriteLine(ProcessorPlacementLease.RecoverInterrupted());
    fixture.Refresh();
    Check(fixture.PriorityClass == ProcessPriorityClass.Normal && Defaults(fixture).SequenceEqual(prior),
        "Post-crash CPU set and priority restoration");
    Check(fake.GameMode == null && fake.Overlay == Guid.Empty, "Post-crash power recovery (mock)");
    Check(!Directory.EnumerateFiles(root,"*",SearchOption.AllDirectories).Any(), "No leftover journals");

    fake.DenyOverlay = true;
    using (var engine = new HybridExecutionEngine(fixture.Id))
    {
        engine.Configure(true, true, false, false, false, false);
        Check(engine.ActiveCount == 1 && fake.GameMode == 1, "Denied overlay excluded from active count");
        fake.DenyOverlay = false;
        fake.Overlay = Guid.Parse("DED574B5-45A0-4F42-8737-46345C09C238");
    }
    Check(fake.GameMode == null && fake.Overlay != Guid.Empty, "Denied overlay does not claim subsequent external setting");
    fake.Overlay = Guid.Empty;
    using (var engine = new HybridExecutionEngine(fixture.Id))
    {
        engine.Configure(true, false, false, false, false, false);
        Check(engine.ActiveCount == 1 && fake.GameMode == null, "Independent overlay switch (mock)");
        fake.Overlay = Guid.NewGuid();
    }
    Check(fake.Overlay != Guid.Empty, "Externally replaced overlay preserved");
    using (var engine = new HybridExecutionEngine(fixture.Id))
    {
        try { engine.Configure(true, true, false, false, false, true, 101); throw new Exception("Invalid threshold"); }
        catch (ArgumentOutOfRangeException) { Check(engine.ActiveCount == 0, "Invalid threshold rejected before applying"); }
    }

    using var me = Process.GetCurrentProcess();
    me.PriorityClass = ProcessPriorityClass.Normal;
    using (var engine = new HybridExecutionEngine(fixture.Id))
    {
        engine.Configure(false, false, false, false, true, true, 85);
        engine.Observe(10, 80);
        engine.Observe(90, 86);
        engine.Observe(90, 81);
        me.Refresh();
        Check(engine.UnderMemoryPressure && me.PriorityClass == ProcessPriorityClass.Normal, "RAM hysteresis and CPU transient suppressed");
        engine.Observe(90, 79);
        me.Refresh();
        Check(!engine.UnderMemoryPressure && me.PriorityClass == ProcessPriorityClass.BelowNormal, "Hyperion yielded after sustained CPU contention");
        for (int i = 0; i < 5; i++) engine.Observe(50, 70);
        me.Refresh();
        Check(me.PriorityClass == ProcessPriorityClass.Normal && engine.ActiveCount == 0, "Self priority restored after cooldown");
        for (int i = 0; i < 3; i++) engine.Observe(90, 90);
    }
    me.Refresh();
    Check(me.PriorityClass == ProcessPriorityClass.Normal, "Teardown during pressure restored self priority");
    Console.WriteLine($"PASS {checks} checks. Preferences mocked. OS scheduling exercised on disposable processes.");
}
finally
{
    if (!fixture.HasExited) fixture.Kill();
    fixture.WaitForExit();
    if (!Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories).Any())
    {
        foreach (var subdir in Directory.EnumerateDirectories(root, "*", SearchOption.AllDirectories).OrderByDescending(x => x.Length))
            Directory.Delete(subdir);
        Directory.Delete(root);
    }
}

static uint[] Defaults(Process process)
{
    var ids = new uint[1024];
    if (!GetProcessDefaultCpuSets(process.SafeHandle, ids, (uint)ids.Length, out uint needed))
        throw new System.ComponentModel.Win32Exception();
    return ids[..(int)needed].Order().ToArray();
}

[DllImport("kernel32.dll", SetLastError = true)]
static extern bool GetProcessDefaultCpuSets(SafeProcessHandle target, [Out] uint[] ids, uint count, out uint needed);

class Preferences : WindowsPowerRecovery.ISettings
{
    public int? GameMode { get; set; }
    public bool DenyOverlay;
    private Guid overlay;
    public Guid Overlay
    {
        get => overlay;
        set
        {
            if (DenyOverlay) throw new UnauthorizedAccessException();
            overlay = value;
        }
    }
}

