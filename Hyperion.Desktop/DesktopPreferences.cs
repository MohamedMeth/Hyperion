using System.IO;
using System.Text.Json;

namespace Hyperion.Desktop;

internal sealed record DesktopPreferences(bool Dark = true, bool Tray = false, int Workers = 0,
    string? Game = null)
{
    private static string Location => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "Hyperion", "desktop-081.json");

    public static DesktopPreferences Load()
    {
        try
        {
            return JsonSerializer.Deserialize<DesktopPreferences>(File.ReadAllText(Location)) ?? new();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return new();
        }
    }

    public void Save()
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Location)!);
        var temporary = Location + "." + Environment.ProcessId + ".tmp";
        File.WriteAllText(temporary, JsonSerializer.Serialize(this));
        File.Move(temporary, Location, overwrite: true);
    }
}


