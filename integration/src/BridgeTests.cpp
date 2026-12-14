#include <gtest/gtest.h>
#include "Bridge.h"
#include <limits>
#include <thread>
using namespace BridgeLab;
using Scheduler=SharedUtil::CAsyncTaskScheduler;

// Only the test driver waits between owner pulses. Production decisions never wait.
template<class Done> bool Drive(Bridge& b,Scheduler& s,Done done,bool collect=true) {
    auto until=Now()+Frequency()*4;
    while(Now()<until) {
        b.Poll(s);
        if(collect)s.CollectResults();
        if(done())return true;
        Sleep(1);
    }
    return false;
}
TEST(HyperionBridge, SameTickMissNeverReplayed) {
    Scheduler s(2);
    Bridge b;
    ASSERT_TRUE(b.Start());
    std::vector<float> keys{3,1,1,2};
    ASSERT_TRUE(b.Submit(9,keys));
    ASSERT_FALSE(b.Submit(10,keys));
    ASSERT_TRUE(Drive(b,s,[&]{return b.Queued();},false));
    // UpdateStreamers precedes CollectResults. Even if the host already
    // responded, there can be no new scheduler receipt at this boundary.
    EXPECT_FALSE(b.Take(9,keys));
    EXPECT_FALSE(b.Submit(10,keys));
    ASSERT_TRUE(Drive(b,s,[&]{return !b.Busy();}));
    EXPECT_FALSE(b.Take(9,keys));
    ASSERT_TRUE(b.Submit(10,keys));
    ASSERT_TRUE(Drive(b,s,[&]{return b.Ready();}));
    auto good=b.Take(10,keys);
    ASSERT_TRUE(good);
    EXPECT_EQ(good->ticket,2u);
    EXPECT_EQ(good->order,(std::vector<std::uint32_t>{1,2,3,0}));
    EXPECT_FALSE(b.Take(10,keys));
    EXPECT_TRUE(b.Stop());
}
TEST(HyperionBridge, SnapshotAndMembershipInvalidate) {
    Scheduler s(2);
    Bridge b;
    ASSERT_TRUE(b.Start());
    const std::vector<float> keys{2,2,1,3};
    for(unsigned i=0;i<4;++i) {
        ASSERT_TRUE(b.Submit(1,keys));
        ASSERT_TRUE(Drive(b,s,[&]{return b.Ready();}));
        auto current=keys;
        if(i==0)current[3]=0;
        if(i==1)current.pop_back();
        if(i==2)std::swap(current[0],current[2]);
        EXPECT_FALSE(b.Take(i==3?2:1,current));
    }
    EXPECT_TRUE(b.Stop());
}
TEST(HyperionBridge, FailClosedOnHostExitAndInvalidInputs) {
    Scheduler s(2);
    Bridge b;
    EXPECT_FALSE(b.Submit(1,{1}));
    ASSERT_TRUE(b.Start());
    EXPECT_FALSE(b.Submit(1,{}));
    EXPECT_FALSE(b.Submit(0,{1}));
    EXPECT_FALSE(b.Submit(1,std::vector<float>(MaxItems+1,1)));
    for(float x:{-1.f,-0.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),
                std::numeric_limits<float>::denorm_min()})EXPECT_FALSE(b.Submit(1,{x}));
    bool wrong=true;
    std::thread other([&]{wrong=b.Submit(1,{1});});
    other.join();
    EXPECT_FALSE(wrong);
    ASSERT_TRUE(b.Submit(1,{1}));
    ASSERT_TRUE(b.Stop());
    b.Poll(s);
    EXPECT_FALSE(b.Take(1,{1}));
    EXPECT_FALSE(b.Submit(2,{2}));
}
TEST(HyperionBridge, NoOwnerCaptureAfterDestruction) {
    Scheduler s(2);
    {
        Bridge b;
        ASSERT_TRUE(b.Start());
        ASSERT_TRUE(b.Submit(1,{1,3,2}));
        ASSERT_TRUE(Drive(b,s,[&]{return b.Queued();},false));
    }
    // Collect after the bridge and mapping no longer exist.
    bool done=false;
    s.PushTask([]{return true;},[&](bool ok){done=ok;});
    for(int i=0;i<1000 && !done;++i){s.CollectResults();Sleep(1);}
    EXPECT_TRUE(done);
    s.CollectResults();
}
TEST(HyperionBridge, RejectCorruptOrUnstableReplies) {
    Pending p;
    p.keys={3,2,2,1};
    p.order={3,1,2,0};
    p.result.version=Version;
    p.result.pid=p.pid=55;
    p.result.ticket=p.ticket=4;
    p.result.generation=p.generation=9;
    p.result.count=4;
    ASSERT_TRUE(p.Valid());
    for(auto bad:std::vector<std::vector<std::uint32_t>>{{3,1,1,0},{3,2,1,0},{3,1,2,4},{1,2,3,0},{0,2,3}}){
        auto copy=p;copy.order=bad;EXPECT_FALSE(copy.Valid());
    }
    auto copy=p;copy.result.pid++;EXPECT_FALSE(copy.Valid());
    copy=p;copy.result.count=0xffffffff;EXPECT_FALSE(copy.Valid());
    copy=p;copy.result.generation++;EXPECT_FALSE(copy.Valid());
    copy=p;copy.result.version++;EXPECT_FALSE(copy.Valid());
    copy=p;copy.result.ticket++;EXPECT_FALSE(copy.Valid());
    copy=p;copy.result.start++;EXPECT_FALSE(copy.Valid());
}
