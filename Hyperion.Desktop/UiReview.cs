using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace Hyperion.Desktop;

public partial class MainWindow
{
    private async void CaptureUiReview(string directory)
    {
        try
        {
            Directory.CreateDirectory(directory);
            var pages = new (System.Windows.Controls.RadioButton Button, FrameworkElement Page)[]
            {
                (NavOverview, OverviewView), (NavDashboard, DashboardView), (NavGame, GameView),
                (NavThreads, ThreadsView), (NavBoosts, BoostsView), (NavBenchmarks, BenchmarksView),
                (NavDiagnostics, DiagnosticsView), (NavMilestones, MilestonesView)
            };
            foreach (var (button, page) in pages)
            {
                button.IsChecked = true;
                await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                if (pages.Count(entry => entry.Page.IsVisible) != 1 || !page.IsVisible)
                    throw new InvalidOperationException("Navigation did not show the expected page.");
            }


            for (int i=0;i<64;i++)
            {
                var profile=new Plan((i&1)!=0,(i&2)!=0,85,(i&4)!=0 && SelfCheck.IsEnabled,(i&8)!=0,(i&16)!=0,(i&32)!=0);
                Stage(profile);
                if (ReadPlan()!=profile) throw new InvalidOperationException("Profile round-trip failed.");
            }
            if (CustomChoice.IsEnabled)
            {
                var first=choices.First(c=>c.Value.IsEnabled).Key;
                Stage(new(Placement:3,Logical:[first],Cpu:Signature));
                if (ReadPlan().Logical!.Single()!=first) throw new InvalidOperationException("CPU selection failed.");
            }
            foreach(var invalid in new[]{new Plan(Threshold:20),new Plan(Placement:3),new Plan(Placement:6),new Plan(Placement:3,Logical:["G0:0"],Cpu:"wrong")})
            {
                bool rejected=false;
                try{Stage(invalid);}catch(InvalidDataException){rejected=true;}
                if(!rejected)throw new InvalidOperationException("Invalid profile accepted.");
            }
            if(SelfCheck.IsEnabled)
            {
                using var fixture=System.Diagnostics.Process.GetCurrentProcess();
                using var lease=Hyperion.Monitor.ProcessorPlacementLease.Apply(fixture.Id, EligibleEfficiency(fixture));
                if(!lease.Restore()) throw new InvalidOperationException("Self-only CPU set restoration failed.");
            }
            StageAutomatic(this,new());
            NavBoosts.IsChecked=true;
            using var counterTest = new LogicalCpuSampler();
            counterTest.Read();
            await Task.Delay(350);
            var processorCount = counterTest.Read().Count;
            var originalTheme = isDarkTheme;
            Rect? logo = null;
            foreach (bool dark in new[] { true, false })
            {
                isDarkTheme = dark;
                ApplyTheme();
                await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                UpdateLayout();
                var origin = BrandLogo.TranslatePoint(new Point(), this);
                var bounds = new Rect(origin, new Size(BrandLogo.ActualWidth, BrandLogo.ActualHeight));
                if (logo is Rect previous && bounds != previous)
                    throw new InvalidOperationException("The logo moved or resized when changing theme.");
                logo = bounds;

                var image = new RenderTargetBitmap((int)Math.Ceiling(ActualWidth), (int)Math.Ceiling(ActualHeight),
                    96, 96, PixelFormats.Pbgra32);
                image.Render(this);
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(image));
                using var file = File.Create(Path.Combine(directory, dark ? "hyperion-dark.png" : "hyperion-light.png"));
                encoder.Save(file);
            }
            isDarkTheme = originalTheme;
            ApplyTheme();
            NavOverview.IsChecked = true;
            File.WriteAllText(Path.Combine(directory, "ui-review.txt"),
                $"Eight pages passed. Self CPU-set restoration checked on supported hardware. 64 profile round trips, custom LP selection and invalid-profile rejection passed. Logo bounds identical in both themes: {logo}. Windows logical CPU samples: {processorCount}. No game actions invoked.");
        }
        catch (Exception error)
        {
            File.WriteAllText(Path.Combine(directory, "ui-review-error.txt"), error.ToString());
        }
        finally { Close(); }
    }
}





