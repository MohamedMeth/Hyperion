using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace Hyperion.Monitor;

public sealed record ThreadSample(int ThreadId, double CpuMilliseconds, double? CpuMillisecondsSinceLastSample, long StartTimeFileTime);
public sealed record ProcessSample(double ElapsedMilliseconds, double? CpuPercentOfOneLogicalProcessor,
    long WorkingSetBytes, long PrivateBytes, int ReportedThreadCount, IReadOnlyList<ThreadSample> Threads);

public sealed class ProcessSampler(Process process)
{
    private readonly Stopwatch clock = Stopwatch.StartNew();
    private double? previousElapsed;
    private TimeSpan previousCpu;
    private Dictionary<(int Id, long Start), long> previousThreads = [];

    public ProcessSample? Read()
    {
        process.Refresh();
        if (process.HasExited)
            return null;

        try
        {
            double elapsed = clock.Elapsed.TotalMilliseconds;
            TimeSpan cpu = process.TotalProcessorTime;
            long workingSet = process.WorkingSet64;
            long privateBytes = process.PrivateMemorySize64;
            var threads = process.Threads;
            var samples = new List<ThreadSample>(threads.Count);
            var currentThreads = new Dictionary<(int Id, long Start), long>(threads.Count);

            foreach (ProcessThread thread in threads)
            {
                using (thread)
                {
                    int id = thread.Id;
                    using var handle = OpenThread(0x0800, false, id); // THREAD_QUERY_LIMITED_INFORMATION
                    if (handle.IsInvalid || GetProcessIdOfThread(handle) != process.Id ||
                        !GetThreadTimes(handle, out long start, out _, out long kernel, out long user))
                        continue;

                    long threadCpu = kernel + user;
                    var identity = (id, start);
                    currentThreads[identity] = threadCpu;
                    samples.Add(new(id, threadCpu / (double)TimeSpan.TicksPerMillisecond,
                        previousThreads.TryGetValue(identity, out long before)
                            ? (threadCpu - before) / (double)TimeSpan.TicksPerMillisecond : null,
                        start));
                }
            }

            double? percent = previousElapsed is double previous && elapsed > previous
                ? (cpu - previousCpu).TotalMilliseconds / (elapsed - previous) * 100 : null;
            previousElapsed = elapsed;
            previousCpu = cpu;
            previousThreads = currentThreads;
            return new(elapsed, percent, workingSet, privateBytes, threads.Count, samples);
        }
        catch (Exception error) when (error is InvalidOperationException or Win32Exception)
        {
            process.Refresh();
            if (process.HasExited)
                return null;
            throw;
        }
    }

    private sealed class ThreadHandle : Microsoft.Win32.SafeHandles.SafeHandleZeroOrMinusOneIsInvalid
    {
        private ThreadHandle() : base(true) { }
        protected override bool ReleaseHandle() => CloseHandle(handle);
    }

    [DllImport("kernel32.dll")]
    private static extern ThreadHandle OpenThread(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, int id);

    [DllImport("kernel32.dll")]
    private static extern int GetProcessIdOfThread(ThreadHandle thread);

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetThreadTimes(ThreadHandle thread, out long creation, out long exit, out long kernel, out long user);

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandle(IntPtr handle);
}
