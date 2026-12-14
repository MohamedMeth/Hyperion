using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace Hyperion.Monitor;

public sealed partial class ProcessorPlacementLease : IDisposable
{
    private readonly SafeProcessHandle process;
    private readonly uint[] original;
    private readonly uint[] applied;
    private readonly string? journal;
    private bool disposed;

    private ProcessorPlacementLease(SafeProcessHandle process, uint[] original, uint[] applied, string? journal)
    {
        this.process = process;
        this.original = original;
        this.applied = applied;
        this.journal = journal;
    }

    public static ProcessorPlacementLease Apply(int pid, IReadOnlyCollection<uint> requested)
        => Apply(pid, requested, allowEligibleSubset: false);

    internal static ProcessorPlacementLease ApplyRecommended(int pid, IReadOnlyCollection<uint> requested, long expectedCreation)
        => Apply(pid, requested, allowEligibleSubset: true, expectedCreation);

    private static ProcessorPlacementLease Apply(int pid, IReadOnlyCollection<uint> requested, bool allowEligibleSubset, long? expectedCreation = null)
    {
        var ids = requested.Distinct().Order().ToArray();
        if (ids.Length == 0 || ids.Length != requested.Count)
            throw new ArgumentException("Select at least one distinct eligible logical processor.");

        var target = OpenProcess(SetProcessInformation | QueryProcess | Synchronize, false, pid);
        if (target.IsInvalid)
        {
            target.Dispose();
            throw new Win32Exception("Windows declined CPU-set access to the selected process.");
        }

        try
        {
            var groups = new ushort[64];
            ushort groupCount = (ushort)groups.Length;
            if (!GetProcessGroupAffinity(target, ref groupCount, groups) || groupCount != 1 ||
                !GetProcessAffinityMask(target, out UIntPtr mask, out _))
                throw new InvalidOperationException("Manual placement requires one queryable processor group.");
            var eligible = CpuSetTopology.ReadProcessorSets(target.DangerousGetHandle())
                .Where(cpu => cpu.Eligible && !cpu.Parked && cpu.Group == groups[0] &&
                    cpu.LogicalIndex < UIntPtr.Size * 8 && (mask.ToUInt64() & (1UL << cpu.LogicalIndex)) != 0)
                .Select(cpu => cpu.Id).ToHashSet();
            var incompatible = ids.Where(id => !eligible.Contains(id)).ToArray();
            if (incompatible.Length != 0 && !allowEligibleSubset)
                throw new InvalidOperationException($"CPU set {incompatible[0]} is outside the process's eligible, unparked processors.");
            ids = ids.Where(eligible.Contains).ToArray();
            if (ids.Length == 0)
                throw new InvalidOperationException("There are no eligible, unparked processors in the requested subset.");

            return WithRecoveryLock(() =>
            {
                var original = Read(target).Order().ToArray();
                var created = CreationTime(target);
                if (expectedCreation.HasValue && expectedCreation != created) throw new InvalidOperationException("Target PID has been reused.");
                var journal = JournalFor(pid, created);
                if (File.Exists(journal))
                    throw new InvalidOperationException("A previous Hyperion session owns CPU placement for this process.");
                if (original.SequenceEqual(ids))
                    return new ProcessorPlacementLease(target, original, ids, null);
                WriteRecovery(journal, new PlacementSnapshot(pid, created, Environment.ProcessId,
                    CurrentOwnerCreationTime(), original, ids));
                if (!Read(target).Order().SequenceEqual(original))
                {
                    File.Delete(journal);
                    throw new InvalidOperationException("CPU placement changed before application.");
                }
                if (!SetProcessDefaultCpuSets(target, ids, (uint)ids.Length))
                {
                    var error = new Win32Exception("Windows could not apply the chosen CPU sets.");
                    if (Read(target).Order().SequenceEqual(original)) File.Delete(journal);
                    throw error;
                }
                if (!Read(target).Order().SequenceEqual(ids))
                {
                    File.Delete(journal);
                    throw new InvalidOperationException("CPU set readback differs. External placement preserved.");
                }
                return new ProcessorPlacementLease(target, original, ids, journal);
            });
        }
        catch
        {
            target.Dispose();
            throw;
        }
    }

    internal IReadOnlyList<uint> AppliedCpuSets => applied;
    public bool Changed => !disposed && journal is not null;

    public bool Restore()
    {
        if (disposed) return true;
        if (journal is null)
        {
            DisposeHandle();
            return true;
        }
        return WithRecoveryLock(RestoreOwnedPlacement);
    }

    private bool RestoreOwnedPlacement()
    {
        if (WaitForSingleObject(process, 0) == 0)
        {
            File.Delete(journal!);
            DisposeHandle();
            return true;
        }

        if (!Read(process).Order().SequenceEqual(applied))
        {
            File.Delete(journal!);
            DisposeHandle();
            return false;
        }

        if (!SetProcessDefaultCpuSets(process, original, (uint)original.Length) || !Read(process).Order().SequenceEqual(original))
            throw new Win32Exception("Windows could not restore the previous CPU sets.");
        File.Delete(journal!);
        DisposeHandle();
        return true;
    }

    public void Dispose()
    {
        try { Restore(); }
        finally { DisposeHandle(); }
    }

    private void DisposeHandle()
    {
        if (disposed) return;
        disposed = true;
        process.Dispose();
    }

    private static uint[] Read(SafeProcessHandle target)
    {
        if (GetProcessDefaultCpuSets(target, null, 0, out uint required) && required == 0) return [];
        if (required is < 1 or > 4096)
            throw new Win32Exception("The existing CPU-set state could not be read safely.");
        var current = new uint[required];
        if (!GetProcessDefaultCpuSets(target, current, required, out uint count) || count > current.Length)
            throw new Win32Exception("The existing CPU sets changed while being queried.");
        return current[..(int)count];
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeProcessHandle OpenProcess(uint rights, [MarshalAs(UnmanagedType.Bool)] bool inherit, int pid);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint WaitForSingleObject(SafeProcessHandle process, uint timeout);
    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessGroupAffinity(SafeProcessHandle process, ref ushort count, [Out] ushort[] groups);
    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessAffinityMask(SafeProcessHandle process, out UIntPtr processMask, out UIntPtr systemMask);
    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessDefaultCpuSets(SafeProcessHandle process, [Out] uint[]? sets, uint count, out uint required);
    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetProcessDefaultCpuSets(SafeProcessHandle process, uint[] sets, uint count);
}




