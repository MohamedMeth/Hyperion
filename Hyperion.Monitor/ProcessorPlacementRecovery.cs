using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace Hyperion.Monitor;

public sealed partial class ProcessorPlacementLease
{
    private const int InvalidParameter = 87;
    private const uint QueryProcess = 0x1000;
    private const uint Synchronize = 0x100000;
    private const uint SetProcessInformation = 0x2000;
    internal static string RecoveryDirectory { get; set; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Hyperion", "cpu-placement");

    private sealed record PlacementSnapshot(int TargetPid, long TargetCreated, int OwnerPid, long OwnerCreated,
        uint[] Original, uint[] Applied);

    private static string JournalFor(int pid, long created) => Path.Combine(RecoveryDirectory, $"{pid}-{created}.json");

    private static T WithRecoveryLock<T>(Func<T> action)
    {
        using var gate = new Mutex(false, @"Local\Hyperion.ProcessorPlacementRecovery");
        try
        {
            if (!gate.WaitOne(300)) throw new InvalidOperationException("CPU placement recovery is busy.");
        }
        catch (AbandonedMutexException) { }
        try { return action(); }
        finally { gate.ReleaseMutex(); }
    }

    private static long CreationTime(SafeProcessHandle process)
    {
        if (!GetProcessTimes(process, out long created, out _, out _, out _))
            throw new Win32Exception("Could not verify the identity of the CPU placement process.");
        return created;
    }

    private static long CurrentOwnerCreationTime()
    {
        using var owner = OpenProcess(QueryProcess, false, Environment.ProcessId);
        return CreationTime(owner);
    }

    private static void WriteRecovery<T>(string path, T snapshot)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write,
                FileShare.None, 4096, FileOptions.WriteThrough))
            {
                JsonSerializer.Serialize(stream, snapshot);
                stream.Flush(flushToDisk: true);
            }
            File.Move(temporary, path);
        }
        finally { File.Delete(temporary); }
    }

    public static string? RecoverInterrupted()
    {
        try
        {
            return WithRecoveryLock(() =>
            {
                if (!Directory.Exists(RecoveryDirectory)) return null;
                var messages = new List<string>();
                foreach (var journal in Directory.EnumerateFiles(RecoveryDirectory, "*.json"))
                {
                    try
                    {
                        if (RecoverPlacement(journal)) messages.Add("Restored CPU placement from an interrupted Hyperion session.");
                    }
                    catch (Exception error) when (IsRecoveryError(error)) { messages.Add(error.Message); }
                }
                return messages.Count == 0 ? null : string.Join(" ", messages.Distinct());
            });
        }
        catch (Exception error) when (IsRecoveryError(error))
        {
            return $"CPU placement recovery unavailable. {error.Message}";
        }
    }

    private static bool RecoverPlacement(string journal)
    {
        using var stream = File.OpenRead(journal);
        if (stream.Length > 128_000)
            throw new InvalidDataException("A CPU placement recovery record exceeds its size limit.");
        var snapshot = JsonSerializer.Deserialize<PlacementSnapshot>(stream);
        if (snapshot is null || snapshot.TargetPid <= 0 || snapshot.OwnerPid <= 0 ||
            snapshot.TargetCreated <= 0 || snapshot.OwnerCreated <= 0 ||
            snapshot.Original is null or { Length: > 4096 } ||
            snapshot.Applied is null or { Length: 0 or > 4096 } ||
            !snapshot.Original.SequenceEqual(snapshot.Original.Distinct().Order()) ||
            !snapshot.Applied.SequenceEqual(snapshot.Applied.Distinct().Order()) ||
            !JournalFor(snapshot.TargetPid, snapshot.TargetCreated).Equals(journal, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("A CPU placement recovery record is malformed.");
        stream.Close();

        using var owner = OpenProcess(QueryProcess | Synchronize, false, snapshot.OwnerPid);
        if (owner.IsInvalid && Marshal.GetLastPInvokeError() != InvalidParameter)
            throw new Win32Exception("Could not verify whether the previous CPU placement session is still active.");
        if (!owner.IsInvalid && CreationTime(owner) == snapshot.OwnerCreated && WaitForSingleObject(owner, 0) != 0)
            return false;

        using var target = OpenProcess(QueryProcess | Synchronize | SetProcessInformation, false, snapshot.TargetPid);
        if (target.IsInvalid && Marshal.GetLastPInvokeError() != InvalidParameter)
            throw new Win32Exception("Could not verify the process recorded in the CPU placement journal.");
        bool restored = false;
        if (!target.IsInvalid && CreationTime(target) == snapshot.TargetCreated && WaitForSingleObject(target, 0) != 0 &&
            Read(target).Order().SequenceEqual(snapshot.Applied))
        {
            if (!SetProcessDefaultCpuSets(target, snapshot.Original, (uint)snapshot.Original.Length) || !Read(target).Order().SequenceEqual(snapshot.Original))
                throw new Win32Exception("Could not restore the previous CPU placement.");
            restored = true;
        }
        File.Delete(journal);
        return restored;
    }

    private static bool IsRecoveryError(Exception error) => error is IOException or InvalidDataException or
        UnauthorizedAccessException or JsonException or Win32Exception or InvalidOperationException or
        DllNotFoundException or EntryPointNotFoundException;

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessTimes(SafeProcessHandle process, out long created, out long exited,
        out long kernel, out long user);
}


