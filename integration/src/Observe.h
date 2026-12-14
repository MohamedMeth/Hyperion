#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <vector>

// For one diagnostic run in the offline fixture. Never linked into a game.
// Sampling bracket: switch count -> CPU -> QPC -> sort -> QPC -> CPU -> switch count.
namespace Observe {
struct Window {
    DWORD thread{}, error{}, before{}, after{};
    unsigned job{};
    PROCESSOR_NUMBER first{}, last{};
    LONGLONG start{}, end{};
    bool Stable() const {
        return !error && first.Group==last.Group && first.Number==last.Number &&
               before==after && end>start;
    }
};
inline LONGLONG Now() { LARGE_INTEGER t{}; QueryPerformanceCounter(&t); return t.QuadPart; }
inline DWORD Count(HANDLE h, DWORD& count) {
    PERFORMANCE_DATA data{};
    data.Size=sizeof(data);
    data.Version=PERFORMANCE_DATA_VERSION;
    auto rc=ReadThreadProfilingData(h, READ_THREAD_PROFILING_FLAG_DISPATCHING, &data);
    count=data.ContextSwitchCount;
    return rc;
}
template<class Work> Window Measure(Work fn) {
    Window w{};
    w.thread=GetCurrentThreadId();
    HANDLE handle{};
    w.error=EnableThreadProfiling(GetCurrentThread(), THREAD_PROFILING_FLAG_DISPATCH, 0, &handle);
    bool enabled=!w.error;
    if (enabled) w.error=Count(handle,w.before);
    GetCurrentProcessorNumberEx(&w.first);
    w.start=Now();
    fn();
    w.end=Now();
    GetCurrentProcessorNumberEx(&w.last);
    if (!w.error) w.error=Count(handle,w.after);
    if (enabled) {
        auto rc=DisableThreadProfiling(handle);
        if (!w.error) w.error=rc;
    }
    return w;
}
inline thread_local bool controlPassed=false;
inline bool Control() {
    auto w=Measure([](){Sleep(3);});
    controlPassed=!w.error && w.after>w.before;
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    std::printf("dispatch control tid=%lu qpcHz=%lld error=%lu count=%lu->%lu pass=%d\n",
        w.thread,f.QuadPart,w.error,w.before,w.after,int(controlPassed));
    return controlPassed;
}
inline int CoreId(PROCESSOR_NUMBER cpu) {
    // Decline ambiguous WOW64 topology and sibling mappings.
    if (GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)>sizeof(KAFFINITY)*8 ||
        cpu.Number>=sizeof(KAFFINITY)*8) return -1;
    DWORD bytes=0;
    GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&bytes);
    if (!bytes) return -1;
    std::vector<BYTE> buffer(bytes);
    using Entry=PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX;
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore,reinterpret_cast<Entry>(buffer.data()),&bytes)) return -1;
    int index=0, found=-1;
    for (DWORD offset=0;offset<bytes;++index) {
        const auto p=reinterpret_cast<Entry>(buffer.data()+offset);
        if (!p->Size || p->Size>bytes-offset || p->Relationship!=RelationProcessorCore) return -1;
        for (WORD i=0;i<p->Processor.GroupCount;++i) {
            auto& mask=p->Processor.GroupMask[i];
            if (mask.Group==cpu.Group && (mask.Mask & (KAFFINITY(1)<<cpu.Number))) {
                if (found!=-1) return -1;
                found=index;
            }
        }
        offset+=p->Size;
    }
    return found;
}
// One running worker per fixture. An unrelated sample can only suppress a classification.
// Report must match the accepted job, both thread IDs and the enclosing QPC windows.
inline std::mutex guard;
inline Window helper;
inline thread_local Window owner;
template<class Iter> void Sort(bool onHelper,unsigned id,Iter first,Iter last) {
    auto w=Measure([&](){std::sort(first,last);});
    w.job=id;
    if (onHelper) { std::lock_guard<std::mutex> lock(guard); helper=w; }
    else owner=w;
}
template<class Sample> bool Report(const Sample& s) {
    Window a=owner, b{};
    { std::lock_guard<std::mutex> lock(guard); b=helper; }
    const int c=CoreId(a.first), d=CoreId(b.first);
    const auto overlap=(std::min)(a.end,b.end)-(std::max)(a.start,b.start);
    const bool matched=s.accepted && s.id && a.job==s.id && b.job==s.id &&
        a.thread==s.owner && b.thread==s.worker && a.thread!=b.thread &&
        s.submitted<=a.start && a.end<=s.end && s.submitted<=s.started &&
        s.started<=b.start && b.end<=s.finished && s.finished<=s.end;
    const bool distinct=controlPassed && matched && c>=0 && d>=0 && c!=d &&
                        a.Stable() && b.Stable() && overlap>1;
    auto show=[](const char* label,const Window& w,int core) {
        std::printf("%s tid=%lu qpc=%lld..%lld cpu=%u/%u->%u/%u core=%d switches=%lu->%lu error=%lu ",
            label,w.thread,w.start,w.end,unsigned(w.first.Group),unsigned(w.first.Number),
            unsigned(w.last.Group),unsigned(w.last.Number),core,w.before,w.after,w.error);
    };
    std::printf("observed id=%u matched=%d ",s.id,int(matched));
    show("owner",a,c);
    show("helper",b,d);
    std::printf("overlapTicks=%lld distinctCoreOverlap=%d\n",(std::max)(0LL,overlap),int(distinct));
    return distinct;
}
}
