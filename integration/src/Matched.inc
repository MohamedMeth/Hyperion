// Release-only integration replay. The entire refresh -> order -> Restream
// interval is charged to the owner. State generation and oracle checks are outside.
#if !defined(TEST_OBSERVE) && !defined(_DEBUG)
TEST(HyperionRestream, MatchedOwnerDecisions) {
    static constexpr unsigned rows[] = {256,4096,8192};
    for(auto n:rows) {
        for(unsigned motion=0;motion<4;++motion) {
            CClientStreamer worlds[4];
            Core cores[4];
            for(unsigned m=0;m<4;++m) {
                cores[m].Configure(m==3?6:4+m,m==3);
                worlds[m].owner.cap=96;
                for(unsigned i=0;i<n;++i)worlds[m].Add(0);
            }
            LARGE_INTEGER hz{};
            QueryPerformanceFrequency(&hz);
            for(unsigned frame=0;frame<54;++frame) {
                SCOPED_TRACE(frame);
                CClientTime::now=3000+frame*33;
                for(unsigned i=0;i<n;++i) {
                    // Local motion preserves most relative order. The other
                    // input intentionally redistributes all squared distances.
                    unsigned base=(i*2113u+73u)%30001u;
                    unsigned x=motion ? ((i*(2311u+frame*47u)+frame*371u)%997u)*27u :
                        base+((i*7+frame*13)%83u);
                    // Two additional distributions reserved for the final routing check.
                    if(motion==2) {
                        unsigned y=i+0x9e3779b9u*(frame+1);
                        y^=y>>16; y*=0x7feb352du; y^=y>>15; y*=0x846ca68bu; y^=y>>16;
                        x=y%30001u;
                    } else if(motion==3) x=i+((i+frame)%16==0 ? 389u : 0u);
                    for(auto& w:worlds)w.objects[i]->input=float(x);
                }
                for(unsigned turn=0;turn<4;++turn) {
                    unsigned m=(frame+turn)%4;
                    auto& c=cores[m];
                    auto& w=worlds[m];
                    auto old=c.stats;
                    auto bypass=c.bypassed;
                    ULONG64 a{},z{};
                    LARGE_INTEGER t{},u{};
                    auto ok=QueryThreadCycleTime(GetCurrentThread(),&a);
                    QueryPerformanceCounter(&t);
                    w.Pulse(false,&c);
                    QueryPerformanceCounter(&u);
                    auto done=QueryThreadCycleTime(GetCurrentThread(),&z);
                    ASSERT_TRUE(ok && done);
                    if(frame>=6)std::printf("replay n=%u motion=%u frame=%u mode=%u ownerCycles=%llu ownerTicks=%lld hz=%lld sent=%u used=%u late=%u bypass=%u effects=%zu\n",
                        n,motion,frame,m,z-a,u.QuadPart-t.QuadPart,hz.QuadPart,c.stats.sent-old.sent,
                        c.stats.consumed-old.consumed,c.stats.late-old.late,c.bypassed-bypass,w.owner.effects.size());
                }
                for(unsigned m=1;m<4;++m) {
                    ASSERT_EQ(Ids(worlds[0].m_ActiveElements),Ids(worlds[m].m_ActiveElements));
                    ASSERT_EQ(Ids(worlds[0].m_ToStreamOut),Ids(worlds[m].m_ToStreamOut));
                    ASSERT_EQ(worlds[0].owner.effects,worlds[m].owner.effects);
                    ASSERT_EQ(worlds[0].owner.resident,worlds[m].owner.resident);
                    for(unsigned i=0;i<n;++i) {
                        auto& x=*worlds[0].objects[i];
                        auto& y=*worlds[m].objects[i];
                        if(x.inside!=y.inside || x.lastOut!=y.lastOut || x.distance!=y.distance)FAIL()<<"state at "<<i;
                    }
                }
            }
            for(auto& c:cores)c.Drain();
        }
    }
}
#endif
