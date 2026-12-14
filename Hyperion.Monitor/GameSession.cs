using System.ComponentModel;
using System.Diagnostics;

namespace Hyperion.Monitor;

public static class GameSession
{
    private static readonly string[] GtaProcessNames = ["gta_sa", "gta-sa"];

    public static Process? FindRunning(GameInstallation game, DateTime? startedAfterUtc = null)
    {
        bool mta = game.Game == "MTA:SA";
        string runtimeModule = Path.Combine(Path.GetDirectoryName(game.Executable)!, "MTA", "game_sa.dll");
        var names = mta ? GtaProcessNames : [Path.GetFileNameWithoutExtension(game.Executable)];
        var candidates = names.SelectMany(name => Process.GetProcessesByName(name)).ToArray();
        Process? result = null;
        try
        {
            foreach (var candidate in candidates)
            {
                if (!Matches(candidate, startedAfterUtc, mta, game.Executable, runtimeModule))
                    continue;
                if (result is not null)
                    throw new InvalidOperationException("Multiple game processes match. Leave only the intended instance running.");
                result = candidate;
            }
            return result;
        }
        catch
        {
            result = null;
            throw;
        }
        finally
        {
            foreach (var candidate in candidates)
            {
                if (!ReferenceEquals(candidate, result))
                    candidate.Dispose();
            }
        }
    }

    public static async Task<Process> OpenForMonitoring(GameInstallation game,
        CancellationToken cancellation = default, Action<string>? report = null)
    {
        cancellation.ThrowIfCancellationRequested();
        if (FindRunning(game) is { } existing)
        {
            report?.Invoke($"Attaching to the running game (PID {existing.Id}).");
            return existing;
        }
        if (game.Game != "MTA:SA")
            return game.Launch();

        var requestedAt = DateTime.UtcNow;
        using var launcher = game.Launch();
        report?.Invoke($"MTA launcher started (PID {launcher.Id}). Waiting for the game.");
        var wait = Stopwatch.StartNew();
        while (wait.Elapsed < TimeSpan.FromSeconds(90))
        {
            cancellation.ThrowIfCancellationRequested();
            if (FindRunning(game, requestedAt) is { } process)
            {
                report?.Invoke($"MTA game process found (PID {process.Id}).");
                return process;
            }
            if (launcher.HasExited && launcher.ExitCode != 0 && wait.Elapsed >= TimeSpan.FromSeconds(30))
                throw new InvalidOperationException($"MTA launcher exited with code {launcher.ExitCode}; no game process was identified.");
            await Task.Delay(250, cancellation).ConfigureAwait(false);
        }
        throw new InvalidOperationException("No MTA game process was identified within 90 seconds.");
    }

    private static bool Matches(Process process, DateTime? startedAfterUtc, bool mta, string executable, string runtimeModule)
    {
        try
        {
            if (process.HasExited || (startedAfterUtc is { } cutoff && process.StartTime.ToUniversalTime() < cutoff))
                return false;
            return mta
                ? process.Modules.Cast<ProcessModule>().Any(module =>
                    StringComparer.OrdinalIgnoreCase.Equals(module.FileName, runtimeModule))
                : StringComparer.OrdinalIgnoreCase.Equals(process.MainModule?.FileName, executable);
        }
        catch (Exception error) when (error is InvalidOperationException or Win32Exception or NotSupportedException)
        {
            return false;
        }
    }
}

