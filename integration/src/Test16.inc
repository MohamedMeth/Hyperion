#include "../build/Sector.inc"
TEST(HyperionRestream, SectorEntryBeforeOrdinaryPulse16) {
    Pair p;
    CClientStreamSector old[2],next[2];
    int index=0;
    p.Both([&](auto& w){
        auto& a=old[index];
        auto& b=next[index++];
        a.active=true;
        a.items.push_back(&w.Add(1,true));
        a.items.push_back(&w.Add(11,true));
        w.m_pSector=&a;
        for(int i=0;i<300;++i){
            auto& e=w.Add(float((211*i)%41));
            b.items.push_back(&e);
            w.m_ActiveElements.pop_back();
        }
    });
    p.stock.OnEnterSector(&next[0]);
    p.native.m_pOrder=&p.core;
    p.native.CandidateSector(&next[1]);
    ASSERT_EQ(p.core.stats.calls,1u);
    ASSERT_EQ(Ids(p.stock.m_ActiveElements),Ids(p.native.m_ActiveElements));
    ASSERT_EQ(Ids(p.native.m_ToStreamOut),(std::vector<int>{1,2}));
    ASSERT_EQ(Ids(p.stock.m_ToStreamOut),Ids(p.native.m_ToStreamOut));
    p.Pulse();
    EXPECT_EQ(p.core.stats.ordered,1u);
    EXPECT_EQ(p.native.owner.effects.size(),8u);
}
