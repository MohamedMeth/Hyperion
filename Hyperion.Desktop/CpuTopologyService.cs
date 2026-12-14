using System.Runtime.InteropServices;

namespace Hyperion.Desktop;

public sealed record CoreInfo(int CoreIndex, bool IsPerformanceCore, byte EfficiencyClass, ulong LogicalMask, int[] LogicalIds);

public sealed record CpuTopologySnapshot(
    int PhysicalCores,
    int LogicalProcessors,
    bool IsHeterogeneous,
    ulong AllLogicalMask,
    ulong PerformanceCoreMask,
    IReadOnlyList<CoreInfo> Cores);

public static class CpuTopologyService
{
    private const int RelationProcessorCore = 0;

    public static CpuTopologySnapshot Detect()
    {
        int size = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, IntPtr.Zero, ref size);
        if (size <= 0)
            return Fallback();

        IntPtr buffer = Marshal.AllocHGlobal(size);
        try
        {
            if (!GetLogicalProcessorInformationEx(RelationProcessorCore, buffer, ref size))
                return Fallback();

            var rawCores = new List<(byte Eff, ulong Mask, int[] Ids)>();
            int offset = 0;
            while (offset < size)
            {
                IntPtr ptr = IntPtr.Add(buffer, offset);
                int relationship = Marshal.ReadInt32(ptr, 0);
                int structSize = Marshal.ReadInt32(ptr, 4);
                if (structSize <= 0)
                    break;

                if (relationship == RelationProcessorCore)
                {
                    // SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX:
                    // +0: Relationship (4), +4: Size (4), +8: Processor.Flags (1), +9: EfficiencyClass (1), +10: Reserved[20], +30: GroupCount (2), +32: GroupMask[0].Mask (nuint)
                    byte efficiencyClass = Marshal.ReadByte(ptr, 9);
                    ushort groupCount = (ushort)Marshal.ReadInt16(ptr, 30);
                    if (groupCount > 0)
                    {
                        ulong mask = (ulong)Marshal.ReadIntPtr(ptr, 32).ToInt64();
                        var ids = new List<int>();
                        for (int bit = 0; bit < 64; bit++)
                        {
                            if ((mask & (1UL << bit)) != 0)
                                ids.Add(bit);
                        }
                        if (ids.Count > 0)
                            rawCores.Add((efficiencyClass, mask, ids.ToArray()));
                    }
                }

                offset += structSize;
            }

            if (rawCores.Count == 0)
                return Fallback();

            byte maxEff = rawCores.Max(c => c.Eff);
            byte minEff = rawCores.Min(c => c.Eff);
            bool heterogeneous = maxEff != minEff;

            var cores = new List<CoreInfo>(rawCores.Count);
            ulong allMask = 0;
            ulong pMask = 0;
            for (int i = 0; i < rawCores.Count; i++)
            {
                var c = rawCores[i];
                bool isP = !heterogeneous || c.Eff == maxEff;
                allMask |= c.Mask;
                if (isP)
                    pMask |= c.Mask;
                cores.Add(new CoreInfo(i, isP, c.Eff, c.Mask, c.Ids));
            }

            int logicalCount = cores.Sum(c => c.LogicalIds.Length);
            return new CpuTopologySnapshot(cores.Count, logicalCount, heterogeneous, allMask, pMask, cores);
        }
        finally
        {
            Marshal.FreeHGlobal(buffer);
        }
    }

    private static CpuTopologySnapshot Fallback()
    {
        int count = Math.Clamp(Environment.ProcessorCount, 1, 64);
        ulong all = count == 64 ? ulong.MaxValue : (1UL << count) - 1;
        var cores = Enumerable.Range(0, count)
            .Select(i => new CoreInfo(i, true, 0, 1UL << i, [i]))
            .ToArray();
        return new CpuTopologySnapshot(count, count, false, all, all, cores);
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetLogicalProcessorInformationEx(int relationshipType, IntPtr buffer, ref int returnedLength);
}
