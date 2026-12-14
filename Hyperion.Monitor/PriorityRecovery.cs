using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace Hyperion.Monitor;

public sealed partial class ProcessorPlacementLease
{
    private const uint ChangePriority = 0x0200;
    private sealed record PrioritySnapshot(int TargetPid, long TargetCreated, int OwnerPid, long OwnerCreated,
        ProcessPriorityClass Original, ProcessPriorityClass Applied);

    private static string PriorityDirectory => Path.Combine(RecoveryDirectory, "priority");
    private static string PriorityPath(int pid, long created) => Path.Combine(PriorityDirectory, $"{pid}-{created}.json");

    internal static Action? RaisePriority(int pid, long expectedCreation, List<string> log)
    {
        return WithRecoveryLock<Action?>(() =>
        {
            using var target = OpenProcess(ChangePriority | QueryProcess | Synchronize, false, pid);
            if (target.IsInvalid || CreationTime(target) != expectedCreation || WaitForSingleObject(target, 0) != 258)
                throw new InvalidOperationException("Priority skipped. Target identity or permissions changed.");
            var original = ReadPriority(target);
            if (original is not (ProcessPriorityClass.Normal or ProcessPriorityClass.AboveNormal))
            {
                log.Add($"Priority unchanged. Windows already reports {original}.");
                return null;
            }
            var path = PriorityPath(pid, expectedCreation);
            var snapshot = new PrioritySnapshot(pid, expectedCreation, Environment.ProcessId, CurrentOwnerCreationTime(),
                original, ProcessPriorityClass.High);
            WriteRecovery(path, snapshot);
            if (ReadPriority(target) != original || !SetPriorityClass(target, (uint)snapshot.Applied))
            {
                File.Delete(path);
                throw new InvalidOperationException("Windows declined priority or another application changed it.");
            }
            if (ReadPriority(target) != snapshot.Applied)
            {
                File.Delete(path);
                throw new InvalidOperationException("High priority did not persist.");
            }
            log.Add($"PID {pid} · High priority confirmed.");
            return () => WithRecoveryLock(() => RestorePriority(path, snapshot));
        });
    }

    private static bool RestorePriority(string path, PrioritySnapshot snapshot)
    {
        using var target = OpenProcess(ChangePriority | QueryProcess | Synchronize, false, snapshot.TargetPid);
        if (target.IsInvalid && Marshal.GetLastPInvokeError() != InvalidParameter)
            throw new Win32Exception("Cannot verify target priority. Recovery retained.");
        bool restored = false;
        if (!target.IsInvalid && CreationTime(target) == snapshot.TargetCreated &&
            WaitForSingleObject(target, 0) == 258 && ReadPriority(target) == snapshot.Applied)
        {
            if (!SetPriorityClass(target, (uint)snapshot.Original) || ReadPriority(target) != snapshot.Original)
                throw new Win32Exception("Windows declined priority restoration. Recovery retained.");
            restored = true;
        }
        File.Delete(path);
        return restored;
    }

    internal static string? RecoverPriorities()
    {
        try
        {
            return WithRecoveryLock(() =>
            {
                if (!Directory.Exists(PriorityDirectory)) return null;
                var messages = new List<string>();
                foreach (var path in Directory.EnumerateFiles(PriorityDirectory, "*.json"))
                {
                    try
                    {
                        if (new FileInfo(path).Length > 2048) throw new InvalidDataException("Oversized priority snapshot.");
                        var data = JsonSerializer.Deserialize<PrioritySnapshot>(File.ReadAllText(path));
                        if (data is null || data.TargetPid <= 0 || data.TargetCreated <= 0 ||
                            data.OwnerPid <= 0 || data.OwnerCreated <= 0 ||
                            data.Original is not (ProcessPriorityClass.Normal or ProcessPriorityClass.AboveNormal) ||
                            data.Applied != ProcessPriorityClass.High ||
                            !path.Equals(PriorityPath(data.TargetPid, data.TargetCreated), StringComparison.OrdinalIgnoreCase))
                            throw new InvalidDataException("Invalid priority snapshot.");
                        using var owner = OpenProcess(QueryProcess | Synchronize, false, data.OwnerPid);
                        if (owner.IsInvalid && Marshal.GetLastPInvokeError() != InvalidParameter)
                            throw new Win32Exception("Cannot verify previous priority session.");
                        if (!owner.IsInvalid && CreationTime(owner) == data.OwnerCreated && WaitForSingleObject(owner, 0) != 0)
                            continue;
                        if (RestorePriority(path, data))
                            messages.Add($"Restored priority for PID {data.TargetPid}.");
                    }
                    catch (Exception e) when (IsRecoveryError(e)) { messages.Add(e.Message); }
                }
                return messages.Count == 0 ? null : string.Join(" ", messages);
            });
        }
        catch (Exception e) when (IsRecoveryError(e)) { return e.Message; }
    }

    private static ProcessPriorityClass ReadPriority(SafeProcessHandle process)
    {
        uint value = GetPriorityClass(process);
        if (value == 0) throw new Win32Exception("Windows declined priority query.");
        return (ProcessPriorityClass)value;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint GetPriorityClass(SafeProcessHandle process);
    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetPriorityClass(SafeProcessHandle process, uint priority);
}
