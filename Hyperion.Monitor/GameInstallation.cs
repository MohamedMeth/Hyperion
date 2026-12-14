using System.Diagnostics;
using System.Security.Cryptography;
using Microsoft.Win32;

namespace Hyperion.Monitor;

public sealed record GameInstallation(string Game, string Executable)
{
    private static readonly string[] GtaExecutables = ["gta_sa.exe", "gta-sa.exe"];
    private const string MtaExecutable = "Multi Theft Auto.exe";
    private const string MtaKey = @"SOFTWARE\Multi Theft Auto: San Andreas All\1.6";
    private const string MtaCommonKey = @"SOFTWARE\Multi Theft Auto: San Andreas All\Common";
    private const string GtaKey = @"SOFTWARE\Rockstar Games\GTA San Andreas\Installation";

    public static GameInstallation FromPath(string path)
    {
        path = Path.GetFullPath(path);
        string name = Path.GetFileName(path);
        string game = GtaExecutables.Contains(name, StringComparer.OrdinalIgnoreCase)
            ? "GTA San Andreas"
            : name.Equals(MtaExecutable, StringComparison.OrdinalIgnoreCase)
                ? "MTA:SA" : throw new ArgumentException("Select a GTA San Andreas or MTA executable.");
        if (!File.Exists(path))
            throw new FileNotFoundException("Game executable not found.", path);
        return new(game, path);
    }

    private static IEnumerable<string> RegistryPaths(string key, string value)
    {
        foreach (var hive in new[] { RegistryHive.LocalMachine, RegistryHive.CurrentUser })
        foreach (var view in new[] { RegistryView.Registry32, RegistryView.Registry64 })
        {
            using var root = RegistryKey.OpenBaseKey(hive, view);
            using var entry = root.OpenSubKey(key);
            if (entry?.GetValue(value) is string path && Path.IsPathFullyQualified(path))
                yield return path;
        }
    }

    public static IReadOnlyList<GameInstallation> Discover()
    {
        var folders = RegistryPaths(MtaKey, "Last Install Location")
            .Concat(RegistryPaths(MtaKey, "Last Run Location"))
            .Concat(RegistryPaths(MtaKey, "GTA:SA Path"))
            .Concat(RegistryPaths(MtaCommonKey, "GTA:SA Path"))
            .Concat(RegistryPaths(GtaKey, "ExePath"))
            .Append(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "MTA San Andreas 1.6"))
            .Append(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Rockstar Games", "GTA San Andreas"))
            .Append(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "MTA San Andreas All", "1.6", "GTA San Andreas"));

        return folders.SelectMany(folder => File.Exists(folder)
                ? new[] { folder }
                : GtaExecutables.Append(MtaExecutable).Select(name => Path.Combine(folder, name)))
            .Where(File.Exists)
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Select(FromPath)
            .ToArray();
    }

    public Process Launch() => Process.Start(new ProcessStartInfo(Executable)
    {
        WorkingDirectory = Path.GetDirectoryName(Executable),
        UseShellExecute = true
    }) ?? throw new InvalidOperationException("Windows returned no process for this launch.");

    public GameIdentity Identify()
    {
        var version = FileVersionInfo.GetVersionInfo(Executable);
        using var stream = File.OpenRead(Executable);
        return new(Game, Path.GetFileName(Executable), version.FileVersion, version.ProductVersion,
            stream.Length, Convert.ToHexString(SHA256.HashData(stream)));
    }

    public override string ToString() => $"{Game} · {Executable}";
}

public sealed record GameIdentity(string Game, string ExecutableName, string? FileVersion,
    string? ProductVersion, long FileSizeBytes, string Sha256);
