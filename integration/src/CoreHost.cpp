#include "Wire.h"
#include "../frozen/CStreamOrder.h"
#include <cstdlib>
#include <numeric>
using namespace BridgeLab;

struct Item {
    float distance;
    std::uint32_t ordinal;
    float GetExpDistance() const { return distance; }
};

// Only the offline test process can supply this private channel. Exit on shutdown
// or the parent's death, even when an assertion ends the test without cleanup.
int wmain(int argc, wchar_t** argv) {
    if (argc!=6) return 2;
    HANDLE handles[5]{};
    for (unsigned i=0;i<5;++i) {
        wchar_t* end=nullptr;
        auto n=std::wcstoull(argv[i+1],&end,10);
        if(!n || n>UINTPTR_MAX || *end) return 3;
        handles[i]=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(n));
    }
    auto* box=static_cast<Mailbox*>(MapViewOfFile(handles[0],FILE_MAP_WRITE,0,0,sizeof(Mailbox)));
    if(!box) return 4;
    HANDLE waitFor[]{handles[4],handles[3],handles[1]};
    HANDLE ready=handles[2];
    CStreamOrder<Item> core;
    core.Configure(6); // Frozen adaptive ordering with existing instrumentation.
    std::vector<Item> items;
    std::list<Item*> active;
    std::uint64_t prior=0;
    box->output={};
    box->output.version=Version;
    box->output.pid=GetCurrentProcessId();
    if(!SetEvent(ready))return 5;
    for (;;) {
        auto signal=WaitForMultipleObjects(3,waitFor,FALSE,INFINITE);
        if(signal==WAIT_OBJECT_0 || signal==WAIT_OBJECT_0+1)break;
        if(signal!=WAIT_OBJECT_0+2)return 6;
        const auto& input=box->input;
        if(input.version!=Version || !input.count || input.count>MaxItems || input.ticket<=prior) return 7;
        prior=input.ticket;
        Result result{};
        result.start=Now();
        result.version=Version;
        result.ticket=input.ticket;
        result.generation=input.generation;
        result.pid=GetCurrentProcessId();
        result.tid=GetCurrentThreadId();
        try {
            items.resize(input.count);
            active.clear();
            for(std::uint32_t i=0;i<input.count;++i) {
                if(!Eligible(input.distance[i]))return 8;
                items[i]={input.distance[i],i};
                active.push_back(&items[i]);
            }
            auto before=core.stats;
            core.Sort(active,[](const Item* a,const Item* b){return a->distance<b->distance;});
            result.submitted=core.stats.sent-before.sent;
            result.consumed=core.stats.consumed-before.consumed;
            result.late=core.stats.late-before.late;
            const auto& sample=core.stats.last;
            if(result.consumed && sample.accepted && sample.id==core.stats.sent) {
                result.helperTid=sample.worker;
                result.helperBegin=sample.started;
                result.helperEnd=sample.finished;
            }
            for(const auto* e:active)box->order[result.count++]=e->ordinal;
        } catch(...) { result.count=0; }
        result.finish=Now();
        box->output=result;
        if(!SetEvent(ready))return 9;
    }
    core.Drain();
    UnmapViewOfFile(box);
    return 0;
}
