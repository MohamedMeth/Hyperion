using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Win32;

namespace Hyperion.Monitor;

public static class WindowsPowerRecovery
{
    private static readonly Guid BestPerformance = new("DED574B5-45A0-4F42-8737-46345C09C238");
    internal static string Journal { get; set; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Hyperion", "windows-power.json");
    private sealed record Snapshot(int ProcessId, long Started, bool RestoreGameBar, int? OriginalGameBar, Guid? OriginalOverlay);

    internal interface ISettings
    {
        int? GameMode { get; set; }
        Guid Overlay { get; set; }
    }

    internal static ISettings Settings { get; set; } = new WindowsSettings();

    private sealed class WindowsSettings : ISettings
    {
        private const string GameBar = @"Software\Microsoft\GameBar";
        private const string Setting = "AutoGameModeEnabled";
        public int? GameMode
        {
            get
            {
                using var key = Registry.CurrentUser.OpenSubKey(GameBar)
                    ?? throw new InvalidOperationException("Game Bar settings unavailable.");
                var raw = key.GetValue(Setting);
                if (raw is null) return null;
                if (raw is not int value || key.GetValueKind(Setting) != RegistryValueKind.DWord)
                    throw new InvalidOperationException("Unexpected Game Mode value type.");
                return value;
            }
            set
            {
                using var key = Registry.CurrentUser.OpenSubKey(GameBar, writable: true)
                    ?? throw new InvalidOperationException("Game Bar settings unavailable.");
                if (value.HasValue) key.SetValue(Setting, value.Value, RegistryValueKind.DWord);
                else key.DeleteValue(Setting, false);
            }
        }

        public Guid Overlay
        {
            get
            {
                uint result = PowerGetActualOverlayScheme(out var current);
                if (result != 0) throw new Win32Exception((int)result);
                return current;
            }
            set
            {
                uint result = PowerSetActiveOverlayScheme(ref value);
                if (result != 0) throw new Win32Exception((int)result);
            }
        }
    }

    public static string? Recover() => WithLock(() => Restore(abandonedOnly: true));

    internal static int Apply(List<string> actions, List<Action> revert, bool power, bool gameMode)
    {
        int changed = 0;
        var result = WithLock(() =>
        {
            var recovery = Restore(abandonedOnly: true);
            if (File.Exists(Journal))
                return recovery ?? "An existing Hyperion session owns Windows preferences.";
            if (recovery != null) actions.Add(recovery);

            using var process = Process.GetCurrentProcess();
            int? previous = null;
            Guid? overlay = null;
            bool gameBar = false;
            if (gameMode)
            {
                try
                {
                    previous = Settings.GameMode;
                    gameBar = previous is null or 0;
                    if (!gameBar) actions.Add("Game Mode unchanged. Existing preference retained.");
                }
                catch (Exception ex) when (Expected(ex)) { actions.Add($"Game Mode skipped. {ex.Message}"); }
            }
            if (power)
            {
                try
                {
                    Guid current = Settings.Overlay;
                    if (current != BestPerformance) overlay = current;
                    else actions.Add("Best Performance overlay already selected.");
                }
                catch (Exception ex) when (Expected(ex)) { actions.Add($"Overlay skipped. {ex.Message}"); }
            }
            if (!gameBar && !overlay.HasValue) return null;

            var data = new Snapshot(process.Id, process.StartTime.ToUniversalTime().Ticks, gameBar, previous, overlay);
            WriteJournal(data, false);
            bool wroteGame = false, wroteOverlay = false;
            if (gameBar)
            {
                try
                {
                    if (Settings.GameMode != previous) throw new InvalidOperationException("Preference changed externally.");
                    Settings.GameMode = 1;
                    wroteGame = true;
                    if (Settings.GameMode != 1) throw new InvalidOperationException("Could not confirm Game Mode.");
                    changed++;
                    actions.Add("Windows Game Mode preference enabled.");
                }
                catch (Exception ex) when (Expected(ex)) { actions.Add($"Game Mode unconfirmed. {ex.Message}"); }
            }
            if (overlay.HasValue)
            {
                try
                {
                    if (Settings.Overlay != overlay) throw new InvalidOperationException("Power overlay changed externally.");
                    Settings.Overlay = BestPerformance;
                    wroteOverlay = true;
                    if (Settings.Overlay != BestPerformance) throw new InvalidOperationException("Could not confirm overlay.");
                    changed++;
                    actions.Add("Best Performance power overlay selected.");
                }
                catch (Exception ex) when (Expected(ex)) { actions.Add($"Power overlay unconfirmed. {ex.Message}"); }
            }
            if (!wroteGame && !wroteOverlay)
                File.Delete(Journal);
            else
            {
                revert.Add(() =>
                {
                    string? error = WithLock(() => Restore(abandonedOnly: false));
                    if (error != null) throw new InvalidOperationException(error);
                });
                // A denied write must never claim a later user-selected value.
                if (wroteGame != gameBar || wroteOverlay != overlay.HasValue)
                    WriteJournal(data with { RestoreGameBar = wroteGame, OriginalOverlay = wroteOverlay ? overlay : null }, true);
            }
            return null;
        });
        if (result is not null) actions.Add(result);
        return changed;
    }

    private static void WriteJournal(Snapshot data, bool replace)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Journal)!);
        var temporary = Journal + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write,
                FileShare.None, 4096, FileOptions.WriteThrough))
            {
                JsonSerializer.Serialize(stream, data);
                stream.Flush(true);
            }
            File.Move(temporary, Journal, replace);
        }
        finally { File.Delete(temporary); }
    }

    private static bool Expected(Exception ex) => ex is IOException or JsonException or UnauthorizedAccessException or
        System.Security.SecurityException or Win32Exception or DllNotFoundException or EntryPointNotFoundException or
        InvalidOperationException or ArgumentException;

    private static string? WithLock(Func<string?> action)
    {
        try
        {
            using var gate = new Mutex(false, @"Local\Hyperion.WindowsPowerRecovery");
            try
            {
                if (!gate.WaitOne(200)) return "Windows power recovery is busy.";
            }
            catch (AbandonedMutexException) { }
            try { return action(); }
            finally { gate.ReleaseMutex(); }
        }
        catch (Exception error) when (Expected(error)) { return $"Windows power recovery unavailable. {error.Message}"; }
    }

    private static string? Restore(bool abandonedOnly)
    {
        if (!File.Exists(Journal)) return null;
        if (new FileInfo(Journal).Length > 2048) throw new JsonException("Oversized Windows preference record.");
        var data = JsonSerializer.Deserialize<Snapshot>(File.ReadAllText(Journal));
        if (data is null || data.ProcessId <= 0 || data.Started <= 0 || data.OriginalGameBar is not (null or 0))
            throw new JsonException("Invalid Windows preference record.");
        if (abandonedOnly ? WasOwnerRunning(data) : data.ProcessId != Environment.ProcessId) return null;
        var errors = new List<string>();
        if (data.RestoreGameBar)
        {
            try
            {
                if (Settings.GameMode == 1)
                {
                    Settings.GameMode = data.OriginalGameBar;
                    if (Settings.GameMode != data.OriginalGameBar) errors.Add("Game Mode restore unconfirmed.");
                }
            }
            catch (Exception ex) when (Expected(ex)) { errors.Add(ex.Message); }
        }
        if (data.OriginalOverlay is Guid prior)
        {
            try
            {
                if (Settings.Overlay == BestPerformance)
                {
                    Settings.Overlay = prior;
                    if (Settings.Overlay != prior) errors.Add("Overlay restore unconfirmed.");
                }
            }
            catch (Exception ex) when (Expected(ex)) { errors.Add(ex.Message); }
        }
        if (errors.Count != 0) return "Windows recovery retained. " + string.Join(" ", errors);
        File.Delete(Journal);
        return abandonedOnly ? "Closed an interrupted Hyperion Windows preference session." : null;
    }

    private static bool WasOwnerRunning(Snapshot data)
    {
        try
        {
            using var process = Process.GetProcessById(data.ProcessId);
            return !process.HasExited && process.StartTime.ToUniversalTime().Ticks == data.Started;
        }
        catch (ArgumentException) { return false; }
        catch (InvalidOperationException) { return false; }
        catch (Win32Exception) { return true; }
    }

    [DllImport("powrprof.dll")]
    private static extern uint PowerGetActualOverlayScheme(out Guid active);
    [DllImport("powrprof.dll")]
    private static extern uint PowerSetActiveOverlayScheme(ref Guid target);
}

