#include "Bridge.h"
TEST(HyperionRestream, ExternalPermutationFeedsOriginalConsumer) {
    using namespace BridgeLab;
    SharedUtil::CAsyncTaskScheduler scheduler(2);
    Bridge b;
    ASSERT_TRUE(b.Start());
    ASSERT_NE(b.Host(),GetCurrentProcessId());
    Pair p;
    std::vector<float> keys;
    for(unsigned i=0;i<8192;++i)keys.push_back(float((1337u*i+51u)%503u));
    p.Both([&](auto& w){for(auto value:keys)w.Add(value);});
    ASSERT_TRUE(b.Submit(77,keys));
    const auto end=Now()+5*Frequency();
    unsigned pulses=0;
    while(Now()<end && !b.Ready()) {
        b.Poll(scheduler);
        scheduler.CollectResults();
        ++pulses;
        Sleep(1);
    }
    std::vector<float> current;
    for(auto* e:p.native.m_ActiveElements)current.push_back(e->GetDistanceToBoundingBoxSquared(0));
    auto result=b.Take(77,current);
    ASSERT_TRUE(result);
    ASSERT_EQ(result->callback,GetCurrentThreadId());
    ASSERT_NE(result->proof.tid,GetCurrentThreadId());
    p.Pulse(false,&result->order);
    EXPECT_EQ(p.native.owner.effects.size(),6u);
    EXPECT_EQ(p.core.stats.calls,0u);
    auto& r=result->result;
    std::printf("ipc pid=%lu tid=%lu host=%u hostTid=%u helperTid=%u hostSubmitted=%u hostAccepted=%u validationTid=%lu callbackTid=%lu testPolls=%u applied=%u callbacks=%zu qpcHz=%lld sent=%lld start=%lld finish=%lld received=%lld validated=%lld delivered=%lld\n",
        GetCurrentProcessId(),GetCurrentThreadId(),r.pid,r.tid,r.helperTid,r.submitted,r.consumed,result->proof.tid,result->callback,pulses,
        r.count,p.native.owner.effects.size(),Frequency(),result->sent,r.start,r.finish,result->received,result->proof.end,result->delivered);
    EXPECT_TRUE(b.Stop());
}
