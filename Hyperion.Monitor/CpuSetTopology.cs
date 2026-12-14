using System.Runtime.InteropServices;

namespace Hyperion.Monitor;

public sealed record CpuSetProcessor(
    uint Id, ushort Group, byte LogicalIndex, byte CoreIndex, byte LastLevelCacheIndex,
    byte NumaNodeIndex, byte EfficiencyClass, bool Parked, bool Allocated, bool AllocatedHere, bool RealTime)
{
    public bool Eligible => !RealTime && (!Allocated || AllocatedHere);
    public string Identifier => $"G{Group}:{LogicalIndex}";
}

public sealed record PhysicalCore(
    int Index, byte EfficiencyClass, bool IsPerformance, int[] LogicalIds, uint[] CpuSetIds);

public sealed class CpuSetTopology
{
    public IReadOnlyList<PhysicalCore> Cores { get; }
    public IReadOnlyList<CpuSetProcessor> Processors { get; }
    public uint[] AllCpuSets { get; }
    public uint[] PerformanceCpuSets { get; }
    public uint[] PerformanceNoCore0CpuSets { get; }
    public uint[] PerformancePrimaryThreadOnlyCpuSets { get; }
    public uint[] EfficiencyCpuSets { get; }

    private CpuSetTopology(CpuSetProcessor[] processors)
    {
        Processors = processors;
        byte highestClass = processors.Length == 0 ? (byte)0 : processors.Max(item => item.EfficiencyClass);
        Cores = processors.GroupBy(item => (item.Group, item.CoreIndex))
            .Select((core, ordinal) => new PhysicalCore(
                ordinal, core.Max(item => item.EfficiencyClass),
                core.Any(item => item.EfficiencyClass == highestClass),
                core.Select(item => (int)item.LogicalIndex).ToArray(),
                core.Where(item => item.Eligible).Select(item => item.Id).ToArray()))
            .ToArray();
        AllCpuSets = processors.Where(item => item.Eligible).Select(item => item.Id).ToArray();
        PerformanceCpuSets = Cores.Where(c => c.IsPerformance).SelectMany(c => c.CpuSetIds).ToArray();
        PerformanceNoCore0CpuSets = Cores.Where(c => c.IsPerformance && c.Index > 0).SelectMany(c => c.CpuSetIds).ToArray();
        PerformancePrimaryThreadOnlyCpuSets = Cores.Where(c => c.IsPerformance && c.Index > 0 && c.CpuSetIds.Length > 0)
            .Select(c => c.CpuSetIds[0]).ToArray();
        EfficiencyCpuSets = Cores.Where(c => !c.IsPerformance).SelectMany(c => c.CpuSetIds).ToArray();
    }

    public static CpuSetTopology Detect() => FromProcessorSets(ReadProcessorSets());

    internal static CpuSetTopology FromProcessorSets(IEnumerable<CpuSetProcessor> processors) =>
        new(processors.OrderBy(item => item.Group).ThenBy(item => item.LogicalIndex).ToArray());

    public static CpuSetProcessor[] ReadProcessorSets(IntPtr process = default)
    {
        try
        {
            GetSystemCpuSetInformation(IntPtr.Zero, 0, out uint needed, process, 0);
            if (needed is 0 or > 1_048_576) return [];
            IntPtr buffer = Marshal.AllocHGlobal((int)needed);
            try
            {
                if (!GetSystemCpuSetInformation(buffer, needed, out uint returned, process, 0) || returned > needed)
                    return [];
                var bytes = new byte[returned];
                Marshal.Copy(buffer, bytes, 0, (int)returned);
                return Decode(bytes);
            }
            finally { Marshal.FreeHGlobal(buffer); }
        }
        catch (EntryPointNotFoundException) { return []; }
    }

    internal static CpuSetProcessor[] Decode(ReadOnlySpan<byte> bytes)
    {
        var result = new List<CpuSetProcessor>();
        for (int offset = 0; offset <= bytes.Length - 8;)
        {
            var record = new CpuSetRecord(bytes[offset..]);
            uint length = record.Length;
            if (length < 8 || length > bytes.Length - offset) return [];
            if (record.IsCpuSet && length >= 20)
                result.Add(record.Processor);
            offset += (int)length;
        }
        return result.ToArray();
    }

    private readonly ref struct CpuSetRecord
    {
        private readonly ReadOnlySpan<byte> bytes;
        public CpuSetRecord(ReadOnlySpan<byte> bytes) => this.bytes = bytes;

        private uint UInt32(int offset) => System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(bytes[offset..]);
        public uint Length => UInt32(0);
        public bool IsCpuSet => UInt32(4) == 0;
        public CpuSetProcessor Processor => new(
            UInt32(8), System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(bytes[12..]),
            bytes[14], bytes[15], bytes[16], bytes[17], bytes[18],
            (bytes[19] & 1) != 0, (bytes[19] & 2) != 0, (bytes[19] & 4) != 0, (bytes[19] & 8) != 0);
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetSystemCpuSetInformation(IntPtr information, uint length,
        out uint returned, IntPtr process, uint flags);
}

