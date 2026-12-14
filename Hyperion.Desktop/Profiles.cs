using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Windows;
using System.Windows.Controls;
using Hyperion.Monitor;
using Microsoft.Win32;

namespace Hyperion.Desktop;

internal sealed record Plan(bool Background=false, bool Memory=false, int Threshold=85, bool Self=false,
    bool Overlay=false, bool GameMode=false, bool High=false, int Placement=0, string[]? Logical=null, string? Cpu=null)
{
    [JsonIgnore] public bool Stock => !(Background || Memory || Self || Overlay || GameMode || High || Placement!=0);
    [JsonIgnore] public string Label => Stock ? "Stock" : string.Join(" + ", new[] {
        Background ? "CPU guard" : null, Memory ? $"RAM guard {Threshold}%" : null, Self ? "Hyperion on E" : null,
        Overlay ? "Power" : null, GameMode ? "Game Mode" : null, High ? "High" : null,
        Placement switch { 1=>"Game on P", 2=>"Game on E", 3=>"Game "+ string.Join(" ",Logical ?? []), _=>null }
    }.OfType<string>());
}

internal sealed record Saved(string Name, Plan Settings, int Schema=1);

public partial class MainWindow
{
    private static readonly string DataRoot = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"Hyperion");
    private static readonly string ProfilesPath = Path.Combine(DataRoot, "profiles-081.json");
    private static readonly JsonSerializerOptions Json = new() { WriteIndented=true, UnmappedMemberHandling=JsonUnmappedMemberHandling.Disallow };
    private readonly List<Saved> profiles = [];
    private readonly CpuSetTopology sets = CpuSetTopology.Detect();
    private readonly Dictionary<string,CheckBox> choices = [];
    private string Signature => string.Join("/", sets.Processors.Select(p => $"{p.Identifier}.{p.CoreIndex}.{p.EfficiencyClass}"));
    private bool editing;
    private bool Hybrid => sets.EfficiencyCpuSets.Length>0 && sets.PerformanceCpuSets.Length>0;
    private static readonly bool Reviewing = Environment.GetCommandLineArgs() is [_, "--ui-review", _];
    private static readonly bool liveTest = Environment.GetCommandLineArgs() is [_, "--live-test"];
    private void LoadDesktopWorkflows(object sender,RoutedEventArgs e)
    {
        Log("Initialization", $"Desktop 0.8.1 · {Status.Text}");
        if (!Reviewing && File.Exists(ProfilesPath)) Run(() => {
            if (new FileInfo(ProfilesPath).Length > 2097152) throw new InvalidDataException("Profile file exceeds 2 MiB.");
            var saved = JsonSerializer.Deserialize<List<Saved>>(File.ReadAllText(ProfilesPath),Json) ?? throw new InvalidDataException("Empty profile library.");
            foreach(var s in saved)
            {
                try { Validate(s); if (!Exists(s.Name)) profiles.Add(s); }
                catch (Exception ex) when (Expected(ex)) { Log("Warning", "Profile skipped. "+ex.Message); }
            }
            RefreshProfiles();
        });
        if (liveTest)
        {
            var target = Installations.Items.OfType<GameInstallation>().FirstOrDefault(g => g.Game=="MTA:SA" &&
                g.Executable.Equals(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),"MTA San Andreas 1.6","Multi Theft Auto.exe"),StringComparison.OrdinalIgnoreCase));
            if (target == null) { Log("Warning","Standard MTA installation not found."); return; }
            Installations.SelectedItem = target;
            Stage(LivePlan);
            liveWatch.Start();
        }
        ShowPolicy();
    }

    private void PrepareControls()
    {
        var single = sets.Processors.Select(p=>p.Group).Distinct().Count()==1;
        SelfCheck.IsEnabled=PChoice.IsEnabled=EChoice.IsEnabled=Hybrid && single;
        CustomChoice.IsEnabled=LogicalPlan.IsEnabled=single && sets.Processors.Count>0;
        var top=sets.Processors.Select(p=>p.EfficiencyClass).DefaultIfEmpty().Max();
        foreach(var p in sets.Processors)
        {
            var type=Hybrid ? (p.EfficiencyClass==top?"P":"E") : "CPU";
            var box=new CheckBox {Content=$"{p.Identifier}  {type}{p.CoreIndex}"+(p.Parked?" · parked":""), IsEnabled=single && p.Eligible && !p.Parked,Margin=new Thickness(0,4,15,4)};
            choices.Add(p.Identifier,box);
            CpuChoices.Children.Add(box);
            box.Click+=(_,_)=> { Placement.SelectedIndex=3; UpdateDraft(); };
        }
        ProcessorStatus.Text=single ? $"{sets.Cores.Count} cores · {sets.Processors.Count} logical processors · " +
            (Hybrid ? "P and E classes detected" : "No separate efficiency class") : "Manual placement requires a single Windows processor group.";
        foreach(var c in new[]{BackgroundCheck,MemoryCheck,SelfCheck,PowerCheck,ModeCheck,PriorityCheck}) c.Click+=(_,_)=>UpdateDraft();
        Placement.SelectionChanged+=(_,_)=> { LogicalPlan.IsExpanded=Placement.SelectedIndex==3; UpdateDraft(); };
        Pressure.TextChanged+=(_,_)=>UpdateDraft();
        Stage(new());
        liveWatch.Tick+=(_,_)=>CheckLiveRequest();
    }
    private void UpdateDraft()
    {
        if (editing) return;
        try { Draft.Text="Selection · "+ReadPlan().Label+"   |   Apply to activate or arm"; }
        catch(Exception ex) when(Expected(ex)){ Draft.Text=ex.Message; }
    }
    private void Validate(Saved? saved)
    {
        if(saved is not {Schema:1,Settings:{} p} || string.IsNullOrWhiteSpace(saved.Name) || saved.Name.Length>64 || saved.Name.Any(char.IsControl))
            throw new InvalidDataException("A name of 1–64 characters and a desktop profile are required.");
        if(p.Threshold is <60 or >95 || p.Placement is <0 or >3) throw new InvalidDataException("Invalid CPU selection or RAM threshold. Use 60–95%.");
        if((p.Self || p.Placement is 1 or 2) && !SelfCheck.IsEnabled) throw new InvalidDataException("This profile requires P and E cores in one group.");
        if(p.Placement==3)
        {
            if(!CustomChoice.IsEnabled || p.Cpu!=Signature || p.Logical is not {Length:>0} ids || ids.Length!=ids.Distinct().Count() ||
                ids.Any(id=>id==null || !choices.TryGetValue(id,out var b) || !b.IsEnabled))
                throw new InvalidDataException("Select eligible logical processors on the current hardware.");
        }
        else if(p.Logical!=null || p.Cpu!=null) throw new InvalidDataException("Unexpected custom processor information.");
    }
    private Plan ReadPlan()
    {
        if(!int.TryParse(Pressure.Text,out int threshold)) throw new InvalidDataException("Enter a RAM threshold of 60–95%.");
        bool custom=Placement.SelectedIndex==3;
        Plan p=new(BackgroundCheck.IsChecked==true,MemoryCheck.IsChecked==true,threshold,SelfCheck.IsChecked==true,
            PowerCheck.IsChecked==true,ModeCheck.IsChecked==true,PriorityCheck.IsChecked==true,Placement.SelectedIndex,
            custom?choices.Where(c=>c.Value.IsChecked==true).Select(c=>c.Key).ToArray():null,custom?Signature:null);
        Validate(new("Selection",p));
        return p;
    }
    private void Stage(Plan p)
    {
        Validate(new("Selection",p));
        editing=true;
        BackgroundCheck.IsChecked=p.Background; MemoryCheck.IsChecked=p.Memory; Pressure.Text=p.Threshold.ToString();
        SelfCheck.IsChecked=p.Self; PowerCheck.IsChecked=p.Overlay; ModeCheck.IsChecked=p.GameMode;
        PriorityCheck.IsChecked=p.High; Placement.SelectedIndex=p.Placement;
        foreach(var (key,c) in choices) c.IsChecked=p.Logical?.Contains(key)==true;
        editing=false; UpdateDraft();
    }
    private void StageAutomatic(object sender,RoutedEventArgs e)=>Stage(new(true,true));
    private void SelectCpu(object sender,RoutedEventArgs e)
    {
        string? tag=(sender as Button)?.Tag as string;
        var used=new HashSet<(ushort,byte)>();
        foreach(var p in sets.Processors)
        {
            var b=choices[p.Identifier];
            b.IsChecked=b.IsEnabled && (tag=="All" || (tag=="Physical" && used.Add((p.Group,p.CoreIndex))));
        }
        Placement.SelectedIndex=3; UpdateDraft();
    }
    private void GoControls(object sender,RoutedEventArgs e)=>NavBoosts.IsChecked=true;
    private void GoProfiles(object sender,RoutedEventArgs e){ NavGame.IsChecked=true; GameView.ScrollToEnd(); }
    private void OpenSessions(object sender,RoutedEventArgs e)=>Run(()=>{
        var dir=Path.Combine(DataRoot,"sessions"); Directory.CreateDirectory(dir);
        using var folder=System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(dir){UseShellExecute=true});
    });
    private void ReloadHistory(object sender,RoutedEventArgs e)=>RefreshBenchmarkHistory();
    private Saved Pick()=>SavedProfilePicker.SelectedItem as Saved ?? throw new InvalidOperationException("Choose a saved profile.");
    private bool Exists(string name)=>profiles.Any(s=>s.Name.Equals(name,StringComparison.OrdinalIgnoreCase));
    private void RefreshProfiles(Saved? selected=null)
    {
        SavedProfilePicker.ItemsSource=profiles.ToArray();
        SavedProfilePicker.SelectedItem=selected??profiles.FirstOrDefault();
        SavedProfileStatus.Text=$"{profiles.Count} profiles · Load stages a selection for review.";
    }
    private void SaveChange(Saved? entry,Saved? remove=null)
    {
        if(entry!=null)
        {
            Validate(entry);
            if(Exists(entry.Name) && !entry.Name.Equals(remove?.Name,StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("Name in use. Choose a different name.");
        }
        var next=profiles.Where(s=>s!=remove).ToList();
        if(entry!=null) next.Add(entry);
        var data=JsonSerializer.SerializeToUtf8Bytes(next,Json);
        if (data.Length>2097152) throw new InvalidDataException("Profile library exceeds 2 MiB.");
        Directory.CreateDirectory(DataRoot);
        var temp=ProfilesPath+"."+Environment.ProcessId+".tmp";
        File.WriteAllBytes(temp,data); File.Move(temp,ProfilesPath,true);
        profiles.Clear(); profiles.AddRange(next); RefreshProfiles(entry);
    }
    private void SavedProfileChanged(object sender,SelectionChangedEventArgs e)
    {
        if(SavedProfileName!=null && SavedProfilePicker.SelectedItem is Saved s) SavedProfileName.Text=s.Name;
    }
    private void SaveCurrentProfile(object sender,RoutedEventArgs e)=>Run(()=>SaveChange(new(SavedProfileName.Text.Trim(),ReadPlan())));
    private void DuplicateSavedProfile(object sender,RoutedEventArgs e)=>Run(()=>SaveChange(Pick() with{Name=SavedProfileName.Text.Trim()}));
    private void RenameSavedProfile(object sender,RoutedEventArgs e)=>Run(()=>SaveChange(Pick() with{Name=SavedProfileName.Text.Trim()},Pick()));
    private void LoadSavedProfile(object sender,RoutedEventArgs e)=>Run(()=>{ Stage(Pick().Settings); GoControls(sender,e); });
    private void RemoveSavedProfile(object sender,RoutedEventArgs e)=>Run(()=>{
        if(MessageBox.Show(this,$"Remove {Pick().Name}?","Saved profiles",MessageBoxButton.YesNo)==MessageBoxResult.Yes) SaveChange(null,Pick());
    });
    private void ImportSavedProfile(object sender,RoutedEventArgs e)=>Run(()=>{
        var d=new OpenFileDialog{Filter="Desktop profile (*.json)|*.json"};
        if(d.ShowDialog(this)!=true) return;
        if(new FileInfo(d.FileName).Length>65536) throw new InvalidDataException("Profile exceeds 64 KiB.");
        var item=JsonSerializer.Deserialize<Saved>(File.ReadAllText(d.FileName),Json) ?? throw new InvalidDataException("Empty profile.");
        SaveChange(item);
    });
    private void ExportSavedProfile(object sender,RoutedEventArgs e)=>Run(()=>{
        var item=Pick(); var d=new SaveFileDialog{Filter="Desktop profile (*.json)|*.json",FileName="hyperion-profile.json"};
        if(d.ShowDialog(this)==true) File.WriteAllText(d.FileName,JsonSerializer.Serialize(item,Json));
    });
}
