using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Threading;
using Hyperion.Monitor;

namespace Hyperion.Desktop;

public partial class MainWindow
{
    private readonly DispatcherTimer liveWatch=new(){Interval=TimeSpan.FromSeconds(1)};
    private readonly long watchStarted=Environment.TickCount64;
    private string Signal => Path.Combine(DataRoot,$"live-{Environment.ProcessId}.start");
    private Plan LivePlan => SelfCheck.IsEnabled ? new(Self:true) : new(true,true);
    private Plan? pair;
    private int phase;
    private long since,started,prior;
    private bool recording;
    private string runId="",phaseMode="";
    private long refreshAfter;

    // This mode only attaches to an existing, installation-matched client. It cannot launch a game.
    private void CheckLiveRequest()
    {
        if(Environment.TickCount64-watchStarted>1800000){liveWatch.Stop();return;}
        Run(()=>{
            if(monitoredProcess==null)
            {
                if(pendingLaunch!=null) return;
                if(SelectedGame().Game=="MTA:SA" && GameSession.FindRunning(SelectedGame()) is {} process)
                {
                    BeginMonitoring(process);
                    liveWatch.Interval=TimeSpan.FromSeconds(2);
                }
                return;
            }
            if(!File.Exists(Signal)) return;
            File.Delete(Signal);
            if(pair==null && active.Stock && SelectedGame().Game=="MTA:SA")
                BeginPair(LivePlan);
        });
    }
    private void StartPair(object sender,RoutedEventArgs e)=>Run(()=>BeginPair(ReadPlan()));
    private void BeginPair(Plan plan)
    {
        if(telemetry==null || liveFrames==null || !active.Stock || restoreError)
            throw new InvalidOperationException("Attach in stock mode with frame capture before starting.");
        if(plan.Stock) throw new InvalidOperationException("Stage a non-stock selection under Windows controls first.");
        Validate(new("Test",plan));
        runId=DateTime.UtcNow.ToString("HHmmss");
        pair=plan; phase=0; recording=false; since=prior=0; started=Environment.TickCount64;
        RunPair.IsEnabled=false; CancelPair.IsEnabled=true;
        TestStatus.Text="Waiting for game focus and frame data · B = "+plan.Label;
        telemetry.Mark("Settling");
        Log("Initialization",TestStatus.Text);
    }
    private void CancelTest()
    {
        if(pair==null)return;
        pair=null; TestStatus.Text="Test stopped"; CancelPair.IsEnabled=false; RunPair.IsEnabled=monitoredProcess!=null;
        telemetry?.Mark("");
    }
    private void AdvancePair(long now,bool frames)
    {
        if(refreshAfter!=0 && now>=refreshAfter) { RefreshBenchmarkHistory(); refreshAfter=0; }
        if(pair==null||telemetry==null) return;
        try
        {
            if(now-started>360000 || telemetry.Error?.Contains("MiB")==true) throw new InvalidOperationException("Test time or recording limit reached.");
            bool gap=prior!=0 && now-prior>3500;
            prior=now;
            if(!telemetry.Foreground||!frames||gap||(recording && phaseMode!=Mode))
            {
                if(recording || since!=0) {telemetry.Mark("Settling"); Log("Warning","Window interrupted. Waiting to restart this part.");}
                since=0; recording=false;
                if(!active.Stock) ReleasePlan();
                TestStatus.Text="Waiting for stable game focus and frames";
                return;
            }
            if(since==0)
            {
                if(phase is 1 or 2 && active.Stock) ActivatePlan(pair);
                if(phase is 0 or 3 && !active.Stock) ReleasePlan();
                if(restoreError) throw new InvalidOperationException("Could not verify stock.");
                if(phase is 1 or 2 && Changes==0 && !(pair.Background||pair.Memory))
                    throw new InvalidOperationException("Candidate caused no verified change. Check Diagnostics.");
                since=now;
            }
            var seconds=(now-since)/1000d;
            string id=new[]{"A1","B1","B2","A2"}[phase];
            TestStatus.Text=$"{id} · {(recording?"Capturing":"Settling")} · {seconds:F0} s · {Mode}";
            if(!recording && seconds>=5)
            {
                phaseMode=Mode;
                telemetry.Mark($"ABBA-{runId}-{id}");
                recording=true; since=now;
                Log("Policy",TestStatus.Text);
            }
            else if(recording && seconds>=30)
            {
                telemetry.Mark("Settling"); phase++; since=0; recording=false;
                refreshAfter=now+4000;
                if(phase==3) ReleasePlan();
                if(phase==4)
                {
                    CancelTest(); ReleasePlan();
                    TestStatus.Text="Four windows ended. Check capture history for qualified windows before comparing.";
                    Log("Policy",TestStatus.Text);
                }
            }
        }
        catch(Exception ex) when(Expected(ex))
        {
            CancelTest(); ReleasePlan(); TestStatus.Text="Test stopped. "+ex.Message; Log("Warning",TestStatus.Text);
        }
    }
}
