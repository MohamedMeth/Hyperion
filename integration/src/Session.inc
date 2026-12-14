#include "../proposal/StreamSession.h"
TEST(HyperionRestream, LocalPolicyOwnsLauncherConsent) {
    // This variable is changed only in the disposable Tests_Client process.
    auto key=L"HYPERION_STREAM_SESSION";
    ASSERT_TRUE(SetEnvironmentVariableW(key,L"v1.2"));
    for(unsigned m=0;m<8;++m)EXPECT_EQ(StreamSession::Resolve(std::to_string(m)),m);
    for(auto bad:{"","9","88"," 8","-1","8 "})EXPECT_EQ(StreamSession::Resolve(bad),0u);
    for(unsigned m=0;m<4;++m) {
        auto token=L"v1."+std::to_wstring(m);
        ASSERT_TRUE(SetEnvironmentVariableW(key,token.c_str()));
        EXPECT_EQ(StreamSession::Resolve("8"),4u+m);
    }
    for(auto bad:{L"v0.2",L"v1.2x",L"v1.4",L"V1.2",L"v1.",L"v1.-",L"v1.2 ",L""}) {
        ASSERT_TRUE(SetEnvironmentVariableW(key,bad));
        EXPECT_EQ(StreamSession::Resolve("8"),0u);
    }
    ASSERT_TRUE(SetEnvironmentVariableW(key,nullptr));
    EXPECT_EQ(StreamSession::Resolve("8"),0u);
}
// Run separately in a child test process with a process-local v1.2 request.
TEST(HyperionRestream, DISABLED_InheritedPolicyToConsumer) {
    ASSERT_EQ(StreamSession::Resolve("0"),0u);
    auto selected=StreamSession::Resolve("8");
    ASSERT_EQ(selected,6u);
    Core core;
    core.Configure(selected,true);
    CClientStreamer world,reference;
    for(unsigned i=0;i<8192;++i) {
        float key=float(i%8==0 ? i+7 : i);
        world.Add(key);
        reference.Add(key);
    }
    CClientTime::now=2500;
    reference.Pulse(false,nullptr);
    world.Pulse(false,&core);
    core.Drain();
    ASSERT_EQ(reference.owner.effects,world.owner.effects);
    ASSERT_EQ(Ids(reference.m_ActiveElements),Ids(world.m_ActiveElements));
    EXPECT_EQ(core.stats.compact,1u);
    EXPECT_EQ(world.owner.effects.size(),6u);
    std::printf("session version=1 policy=%u calls=%u published=%u late=%u effects=%zu\n",
        core.Policy(),core.stats.calls,core.stats.consumed,core.stats.late,world.owner.effects.size());
}

