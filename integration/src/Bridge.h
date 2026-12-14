#pragma once
#include <SharedUtil.AsyncTaskScheduler.h>
#include "Channel.h"
#include <algorithm>
#include <memory>
#include <cstring>
#include <utility>
namespace BridgeLab {
struct Check {
    DWORD tid{};
    bool valid{};
    std::int64_t begin{},end{};
};
struct Pending {
    std::vector<float> keys;
    std::vector<std::uint32_t> order;
    std::uint64_t ticket{},generation{};
    DWORD pid{};
    std::int64_t sent{},received{},delivered{};
    Result result{};
    Check proof{};
    DWORD callback{};
    bool queued{},abandoned{};
    bool Valid() const noexcept {
        const auto& r=result;
        if(r.version!=Version || !pid || pid!=r.pid || ticket!=r.ticket || generation!=r.generation ||
           keys.empty() || keys.size()>MaxItems || keys.size()!=r.count || order.size()!=keys.size() ||
           r.start<sent || r.finish<r.start || r.finish>received) return false;
        // A strictly increasing sequence of N distinct (distance,ordinal) pairs
        // in an N-element domain proves the stable permutation without a bitset.
        for(size_t i=0;i<order.size();++i) {
            auto k=order[i];
            if(k>=keys.size() || !Eligible(keys[k]))return false;
            if(i) {
                auto prev=order[i-1];
                if(keys[prev]>keys[k] || (keys[prev]==keys[k] && prev>=k))return false;
            }
        }
        return true;
    }
};

// Owner only. The single slot remains occupied even after a missed deadline
// until its event is drained or the child exits. No wait during a pulse.
class Bridge {
    const DWORD owner=GetCurrentThreadId();
    Channel channel;
    std::shared_ptr<Pending> flight;
    std::uint64_t ticket{};
    bool open{};
public:
    bool Start(){ return open=channel.Open(); }
    bool Stop(){open=false;return channel.Stop();}
    DWORD Host() const{return channel.Pid();}
    bool Busy() const{return !!flight;}
    bool Submit(std::uint64_t gen,const std::vector<float>& keys) {
        if(GetCurrentThreadId()!=owner || !open || flight || !channel.Alive() || !gen ||
           ticket==UINT64_MAX || keys.empty() || keys.size()>MaxItems ||
           !std::all_of(keys.begin(),keys.end(),Eligible))return false;
        try {
            auto p=std::make_shared<Pending>();
            p->keys=keys;
            p->order.resize(keys.size());
            p->pid=Host();
            auto& in=channel.Box().input;
            in.version=Version;
            in.count=static_cast<std::uint32_t>(keys.size());
            in.ticket=p->ticket=++ticket;
            in.generation=p->generation=gen;
            std::copy(keys.begin(),keys.end(),in.distance);
            in.sent=p->sent=Now();
            if(!channel.Send())return false;
            flight=std::move(p);
            return true;
        }catch(const std::bad_alloc&){return false;}
    }
    void Poll(SharedUtil::CAsyncTaskScheduler& scheduler) {
        if(GetCurrentThreadId()!=owner || !flight)return;
        auto p=flight;
        if(!open || !channel.Alive()){flight.reset();open=false;return;}
        if(p->queued) {
            if(p->abandoned && p->callback)flight.reset();
            return;
        }
        if(!channel.Returned())return;
        if(p->abandoned){flight.reset();return;}
        p->received=Now();
        p->result=channel.Box().output;
        std::copy_n(channel.Box().order,p->keys.size(),p->order.begin());
        try {
            scheduler.PushTask([p]() noexcept {
                Check c{GetCurrentThreadId(),false,Now(),0};
                c.valid=p->Valid();
                c.end=Now();
                return c;
            },[p](Check c) noexcept {
                // No host access, list mutation, waits or engine calls under the result mutex.
                p->proof=c;
                p->delivered=Now();
                p->callback=GetCurrentThreadId();
            });
            p->queued=true;
        }catch(const std::bad_alloc&){flight.reset();}
    }
    bool Queued() const {return flight && flight->queued;}
    bool Ready() const {return flight && flight->callback;}
    std::shared_ptr<const Pending> Take(std::uint64_t gen,const std::vector<float>& keys) {
        if(GetCurrentThreadId()!=owner || !flight)return {};
        if(!Ready()){flight->abandoned=true;return {};}
        auto p=std::move(flight);
        if(!open || !channel.Alive() || p->abandoned || p->callback!=owner || !p->proof.valid ||
           p->proof.tid==owner || gen!=p->generation || keys.size()!=p->keys.size() ||
           std::memcmp(keys.data(),p->keys.data(),keys.size()*sizeof(float)))return {};
        return p;
    }
};
}
