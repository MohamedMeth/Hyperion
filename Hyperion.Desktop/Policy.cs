using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Media;
using Hyperion.Monitor;

namespace Hyperion.Desktop;

public partial class MainWindow
{
    private Plan? armed;
    private Plan active = new();
    private ProcessorPlacementLease? gameLease,selfLease;
    private SessionTelemetry? telemetry;
    private long previousTick;
    private string? lastError,lastPolicy;
    private bool restoreError;
    private readonly Queue<double> trend=new();
    private int Changes => (executionEngine?.ActiveCount??0)+(gameLease?.Changed==true?1:0)+(selfLease?.Changed==true?1:0);
    private string Mode => restoreError ? "Unconfirmed restoration" : active.Stock ? "Stock" :
        $"{active.Label} · {Changes} changed · {executionEngine?.Status}".TrimEnd(' ','·');

    private static string CheckNative(GameInstallation game)
    {
        if (game.Game!="MTA:SA") return "Native Core inactive · standalone engine builds remain separate.";
        string root=Path.GetDirectoryName(game.Executable)!;
        string client=Path.Combine(root,"mods","deathmatch","client.dll");
        string core=Path.Combine(root,"MTA","core.dll");
        static string Fingerprint(string path)
        {
            using var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
            return Convert.ToHexString(SHA256.HashData(stream));
        }
        if(!File.Exists(client)||!File.Exists(core)) return "Native Core inactive · client or renderer not found.";
        var version=FileVersionInfo.GetVersionInfo(client).FileVersion;
        bool known=Fingerprint(client)=="9E96E83450C57A9FCA3EC974993E3931C4F1E1086A2D4450D39AD345ED66534A" &&
            Fingerprint(core)=="2ADD172644858F294AD23E8C05EBB8B9E6125ED4BEA427D9052298380BC66C13";
        return $"Native Core inactive · MTA {version} · "+ (known?"Reviewed stock client and renderer. No supported Hyperion dispatch or result interface.":"Unverified client pair. No documented Hyperion capability detected.");
    }

    private void Log(string category,string message)
    {
        Status.Text=message;
        var lines=EngineLog.Text.Split('\n',StringSplitOptions.RemoveEmptyEntries).TakeLast(149);
        EngineLog.Text=string.Join("\n",lines.Append($"{DateTime.Now:HH:mm:ss} [{category}] {message.ReplaceLineEndings(" ")}"));
        EngineLog.ScrollToEnd();
    }
    private void ApplyProfile(object sender,RoutedEventArgs e)=>Run(()=>{
        if(pair!=null) throw new InvalidOperationException("Cancel the test before changing settings.");
        var plan=ReadPlan();
        if(monitoredProcess==null)
        {
            armed=plan.Stock?null:plan;
            Log("Policy",armed==null?"Stock selected.":"Armed for the next attachment. "+plan.Label);
        }
        else ActivatePlan(plan);
        ShowPolicy();
    });

    private void ActivatePlan(Plan plan)
    {
        Validate(new("Selection",plan));
        ReleasePlan();
        if(restoreError) throw new InvalidOperationException("Previous restoration is unconfirmed. Review Diagnostics and reopen Hyperion.");
        if(plan.Stock) return;
        var target=monitoredProcess;
        if(target==null || target.HasExited) throw new InvalidOperationException("Game exited.");
        try
        {
            if(plan.Placement>=2)
            {
                var ids=plan.Placement==2?EligibleEfficiency(target):
                    sets.Processors.Where(p=>plan.Logical!.Contains(p.Identifier)).Select(p=>p.Id).ToArray();
                gameLease=ProcessorPlacementLease.Apply(target.Id,ids);
            }
            if(plan.Self)
            {
                using var me=Process.GetCurrentProcess();
                selfLease=ProcessorPlacementLease.Apply(me.Id,EligibleEfficiency(me));
            }
            executionEngine=new HybridExecutionEngine(target.Id);
            executionEngine.Configure(plan.Overlay,plan.GameMode,plan.High,plan.Placement==1,plan.Background,plan.Memory,plan.Threshold);
            active=plan;
            foreach(var action in executionEngine.AppliedActions)
                Log(action.Contains("skipped")||action.Contains("unconfirmed")?"Warning":"Policy",action);
            ShowPolicy();
        }
        catch { ReleasePlan(); throw; }
    }
    private uint[] EligibleEfficiency(Process target)
    {
        ulong mask=(ulong)target.ProcessorAffinity.ToInt64();
        var list=CpuSetTopology.ReadProcessorSets().Where(p=>sets.EfficiencyCpuSets.Contains(p.Id) && p.Eligible &&
            !p.Parked && (mask&(1UL<<p.LogicalIndex))!=0).Select(p=>p.Id).ToArray();
        if(list.Length==0) throw new InvalidOperationException("No unparked E-cores available within existing affinity.");
        return list;
    }
    private void ReleasePlan()
    {
        void Restore(Action callback)
        {
            try {callback();}
            catch(Exception ex) when(Expected(ex)){ restoreError=true; Log("Warning","Restoration incomplete. "+ex.Message); }
        }
        if(executionEngine is {} engine)
        {
            var before=engine.AppliedActions.Count;
            Restore(engine.Dispose);
            foreach(var item in engine.AppliedActions.Skip(before))
            {
                if(item.Contains("incomplete")||item.Contains("retained",StringComparison.OrdinalIgnoreCase)) restoreError=true;
                Log("Policy",item);
            }
            executionEngine=null;
        }
        foreach(var lease in new[]{selfLease,gameLease})
            if(lease!=null) Restore(()=>{ if(!lease.Restore()) Log("Warning","CPU selection changed outside Hyperion. Left untouched."); });
        selfLease=gameLease=null;
        active=new();
        ShowPolicy();
    }
    private void ShowPolicy()
    {
        var display=armed!=null&&monitoredProcess==null?"Armed · "+armed.Label:Mode;
        var status=display+(executionEngine?.AppliedActions is {Count:>0} items?"\n"+string.Join("\n",items):"");
        AppliedBoostsLog.Text=status;
        SidebarSchedText.Text=display;
        SidebarSchedText.ToolTip=status;
        if(lastPolicy!=status) { lastPolicy=status; Log("Policy",status); }
        if(monitoredProcess is {} proc && !proc.HasExited)
            try { proc.Refresh(); ProcessSchedReadout.Text=$"Affinity 0x{proc.ProcessorAffinity.ToInt64():X} · {proc.PriorityClass}"; }
            catch(Exception ex) when(Expected(ex)){ProcessSchedReadout.Text="Windows scheduling details unavailable";}
    }
    private void RestoreStock(object sender,RoutedEventArgs e)
    {
        CancelTest(); armed=null; ReleasePlan(); Stage(new()); telemetry?.Mark("");
        if(!restoreError) Log("Policy","Stock selected. No Hyperion overrides held.");
    }
    private void UpdateBottleneckBanner(int tid,double busy,double share,double total)
    {
        trend.Enqueue(busy); if(trend.Count>10) trend.Dequeue();
        var (tag,title,detail)=telemetry?.Foreground!=true?("BACKGROUND","Waiting for the game to regain focus","Background frames are excluded from comparison windows."):
            executionEngine?.UnderMemoryPressure==true ? ("MEMORY","RAM pressure detected","Monitoring every two seconds with a smaller in-memory history. Close unused applications if frame spikes persist."):
            telemetry.GpuPercent>=95?("GPU","High GPU engine activity","Check whether lowering graphics load improves tail frame times before changing CPU placement."):
            trend.Count>=5 && trend.Average()>85?("CPU","One thread is consistently busy",$"Current busiest TID {tid}. CPU sets cannot split its work. Keep stock unless matched tests improve frame times."):
            telemetry.LogicalCpu.Count>0 && telemetry.LogicalCpu.Average(c=>c.Load)>80?("LOAD","High system CPU demand","Try automatic controls and compare P99 frame times. Avoid high priority under contention."):
            ("LIVE","Keep Windows scheduling unless measurements favor a change","Use Benchmarks to compare the same scene. A busy thread alone does not identify a bottleneck.");
        BottleneckTag.Text=tag; BottleneckTitle.Text=title; BottleneckDetail.Text=detail;
        BottleneckTag.SetResourceReference(System.Windows.Controls.TextBlock.ForegroundProperty,"GraphCpuBrush");
        BottleneckBadge.SetResourceReference(System.Windows.Controls.Border.BackgroundProperty,"SubSurfaceBgBrush");
    }
}
