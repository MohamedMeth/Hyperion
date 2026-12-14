// The three included function bodies are from mtasa-blue dbd06997 or 64cb8b3a (GPL, see LICENSE).
// Only their dependencies are doubles. No game, network or world objects are created.
#include <gtest/gtest.h>
#include "../build/Options.inc"
#ifdef TEST_OBSERVE
#include "../build/ObservedOrder.h"
#endif
#include "../proposal/StreamSession.h"
#ifdef TEST_STABLE16
constexpr unsigned Delay=1200;
#else
constexpr unsigned Delay=100;
#endif
#include <memory>
#include <cstdio>

namespace {
using std::list;
using uint = unsigned int;
using Clock = std::uint32_t;
struct CClientTime {
    static inline Clock now = 1000;
    static Clock GetTime() { return now; }
};
struct Owner {
    const DWORD tid = GetCurrentThreadId();
    std::atomic<bool> wrongThread{false};
    uint resident = 0, cap = 50000;
    std::vector<int> effects;
    void Check() { if (GetCurrentThreadId() != tid) wrongThread.store(true); }
};
struct CClientStreamElement {
    Owner& owner;
    const int id;
    float input = 1, distance = 0;
    int refs = 0, dimension = 0;
    bool global = false, inside = false;
    Clock lastOut = 0;
    CClientStreamElement* parent = nullptr;
    CClientStreamElement(Owner& o, int key) : owner(o), id(key) {}
    virtual ~CClientStreamElement() = default;
    float GetDistanceToBoundingBoxSquared(int) const { owner.Check(); return input; }
    float GetExpDistance() const { return distance; }
    void SetExpDistance(float v) { owner.Check(); distance = v; }
    int GetTotalStreamReferences() const { return refs; }
    int GetDimension() const { return dimension; }
    bool IsVisibleInAllDimensions() const { return global; }
    bool IsStreamedIn() const { return inside; }
    Clock GetLastStreamOutTime() const { return lastOut; }
    CClientStreamElement* GetAttachedTo() const { return parent; }
    void InternalStreamOut() {
        owner.Check();
        owner.effects.push_back(-id);
        if (inside) --owner.resident;
        inside = false;
        lastOut = CClientTime::now;
    }
    void InternalStreamIn(bool instant) {
        owner.Check();
        owner.effects.push_back(id + (instant ? 100000 : 0));
        if (!inside) ++owner.resident;
        inside = true;
    }
};
constexpr int PURESYNC_TYPE_LIGHTSYNC = 1;
struct CClientPlayer : CClientStreamElement {
    using CClientStreamElement::CClientStreamElement;
    int sync = 0;
    int GetLastPuresyncType() const { return sync; }
};
struct CClientVehicle : CClientStreamElement {
    using CClientStreamElement::CClientStreamElement;
    CClientPlayer* driver = nullptr;
    CClientVehicle* tow = nullptr;
    CClientPlayer* GetOccupant() const { return driver; }
    CClientVehicle* GetTowedByVehicle() const { return tow; }
};
struct CClientObject : CClientStreamElement {
    using CClientStreamElement::CClientStreamElement;
    bool low = false;
    bool IsLowLod() const { return low; }
};
template<typename T> T* DynamicCast(CClientStreamElement* e) { return dynamic_cast<T*>(e); }
#define IS_PLAYER(e) (DynamicCast<CClientPlayer>(e) != nullptr)
#define IS_VEHICLE(e) (DynamicCast<CClientVehicle>(e) != nullptr)
using Core = StreamSession::Order<CClientStreamElement>;
#ifdef TEST_STABLE16
#include "Sector16.inc"
#endif
struct CClientStreamer {
#ifdef TEST_STABLE16
    Core* m_pOrder{};
    CClientStreamSector* m_pSector{};
    void OnEnterSector(CClientStreamSector*);
    void CandidateSector(CClientStreamSector*);
#endif
    Owner owner;
    std::vector<std::unique_ptr<CClientStreamElement>> objects;
    list<CClientStreamElement*> m_ActiveElements, m_ToStreamOut;
    float m_fMaxDistanceExp = 10000, m_fMaxDistanceThreshold = 22500;
    int m_usDimension = 0, m_vecPosition = 0;
    bool ReachedLimit() { owner.Check(); return owner.resident >= owner.cap; }
    static bool CompareExpDistance(CClientStreamElement*, CClientStreamElement*);
    void SetExpDistances(list<CClientStreamElement*>*);
    void Restream(bool);
    template<class T = CClientStreamElement> T& Add(float value, bool resident = false) {
        auto item = std::make_unique<T>(owner, int(objects.size()) + 1);
        T& ref = *item;
        ref.input = value;
        ref.inside = resident;
        owner.resident += resident;
        m_ActiveElements.push_back(item.get());
        objects.push_back(std::move(item));
        return ref;
    }
    void Pulse(bool movedFar, Core* core, const std::vector<std::uint32_t>* order = nullptr) {
        owner.effects.clear();
        SetExpDistances(&m_ActiveElements);
        if (order) {
            ASSERT_EQ(m_ActiveElements.size(), order->size());
            std::vector<list<CClientStreamElement*>::iterator> indices;
            for (auto it=m_ActiveElements.begin();it!=m_ActiveElements.end();++it)
                indices.push_back(it);
            std::vector<bool> used(indices.size());
            for (auto idx:*order) {
                ASSERT_LT(idx, indices.size());
                ASSERT_FALSE(used[idx]);
                used[idx]=true;
            }
            for (auto idx:*order)
                m_ActiveElements.splice(m_ActiveElements.end(),m_ActiveElements,indices[idx]);
        }
        else if (core) core->Sort(m_ActiveElements, CompareExpDistance);
        else m_ActiveElements.sort(CompareExpDistance);
        Restream(movedFar);
    }
};
#include "../build/Restream.inc"
#undef IS_PLAYER
#undef IS_VEHICLE

std::vector<int> Ids(const list<CClientStreamElement*>& elements) {
    std::vector<int> ids;
    for (auto* p : elements) ids.push_back(p->id);
    return ids;
}
struct Pair {
    CClientStreamer stock, native;
    Core core;
    explicit Pair(bool session=false) { CClientTime::now = 2500; core.Configure(6,session); }
    template<class F> void Both(F fn) { fn(stock); fn(native); }
    void Pulse(bool moved = false, const std::vector<std::uint32_t>* order = nullptr) {
        std::vector<CClientStreamElement* const*> nodes(native.objects.size());
        for (auto& p : native.m_ActiveElements) nodes[p->id - 1] = &p;
        stock.Pulse(moved, nullptr);
        native.Pulse(moved, &core, order);
        EXPECT_FALSE(native.owner.wrongThread.load());
        EXPECT_EQ(stock.owner.effects, native.owner.effects);
        EXPECT_EQ(stock.owner.resident, native.owner.resident);
        EXPECT_EQ(Ids(stock.m_ToStreamOut), Ids(native.m_ToStreamOut));
        EXPECT_EQ(Ids(stock.m_ActiveElements), Ids(native.m_ActiveElements));
        for (auto& p : native.m_ActiveElements) {
            const auto& oracle = *stock.objects[p->id - 1];
            if (nodes[p->id - 1] != &p || oracle.inside != p->inside ||
                oracle.lastOut != p->lastOut || oracle.distance != p->distance)
                FAIL() << "Node or state mismatch for id " << p->id;
        }
    }
};

#ifdef TEST_STABLE16
#include "Test16.inc"
#endif
TEST(HyperionRestream, StableTiesDimensionsAndStreamBudget) {
    Pair p;
    p.Both([](auto& w) {
        w.Add(1).dimension = 1;
        auto& all = w.Add(2);
        all.dimension = 1;
        all.global = true;
        w.Add(3).lastOut = 2501-Delay;
        for (int i=0;i<180;++i) w.Add(i % 2 ? 5.f : 15.f);
    });
    p.Pulse();
    EXPECT_EQ(p.native.owner.effects, (std::vector<int>{2,5,7,9,11,13}));
    CClientTime::now++;
    p.Pulse();
    ASSERT_FALSE(p.native.owner.effects.empty());
    EXPECT_EQ(p.native.owner.effects.front(), 3);
    p.Pulse(true);
    EXPECT_EQ(p.native.owner.effects.size(), 170u);
    EXPECT_EQ(p.native.owner.resident, 182u);
}
TEST(HyperionRestream, SwapHysteresisAndReferences) {
    Pair p;
    p.Both([](auto& w) {
        w.owner.cap = 2;
        w.Add(200, true);
        w.Add(700, true).refs = 1;
        w.Add(100);
    });
    p.Pulse();
    EXPECT_TRUE(p.native.owner.effects.empty());
    p.Both([](auto& w) { w.objects[2]->input = 99; });
    p.Pulse();
    EXPECT_EQ(p.native.owner.effects, (std::vector<int>{-1,3}));
}
TEST(HyperionRestream, QueueRemainderAndStreamOutProtection) {
    Pair p;
    p.Both([](auto& w) {
        for (int i=0;i<12;++i) {
            auto& e=w.Add(11000, true);
            w.m_ToStreamOut.push_back(&e);
            if (i==1) e.refs = 1;
        }
    });
    p.Pulse();
    EXPECT_EQ(p.native.owner.effects, (std::vector<int>{-1,-3,-4,-5,-6,-7}));
    EXPECT_EQ(Ids(p.native.m_ToStreamOut), (std::vector<int>{8,9,10,11,12}));
    p.Pulse();
    EXPECT_TRUE(p.native.m_ToStreamOut.empty());
    EXPECT_EQ(p.native.owner.resident, 1u);
}
TEST(HyperionRestream, LightSyncTowingAndAttachedLod) {
    Pair p;
    p.Both([](CClientStreamer& w) {
        auto& player=w.Add<CClientPlayer>(10);
        player.sync=PURESYNC_TYPE_LIGHTSYNC;
        auto& car=w.Add<CClientVehicle>(10);
        car.driver=&player;
        w.Add<CClientVehicle>(10).tow=&car;
        auto& parent=w.Add<CClientObject>(30000);
        w.Add<CClientObject>(10).parent=&parent;
        auto& child=w.Add<CClientObject>(10);
        child.parent=&parent;
        child.low=true;
        w.Add<CClientPlayer>(10,true).sync=PURESYNC_TYPE_LIGHTSYNC;
    });
    p.Pulse();
    EXPECT_EQ(p.native.owner.effects, (std::vector<int>{6}));
    EXPECT_EQ(Ids(p.native.m_ToStreamOut), (std::vector<int>{7}));
    p.Pulse();
    EXPECT_EQ(p.native.owner.effects, (std::vector<int>{-7}));
}
TEST(HyperionRestream, LargePopulationChangingKeysAndDrain) {
    Pair p(true);
    p.Both([](auto& w) {
        w.owner.cap = 96;
        for (uint i=0;i<8192;++i) w.Add(1);
    });
#ifdef TEST_OBSERVE
    Observe::Control();
#endif
    uint acceptedPulsesWithEffects=0;
    for (uint frame=0;frame<12;++frame) {
        SCOPED_TRACE(frame);
        CClientTime::now += 33;
        p.Both([frame](auto& w) {
            for (auto& e:w.objects) {
                const auto v = uint(e->id) + ((uint(e->id)+frame)%16==0 ? 389u : 0u);
                e->input = float(v);
            }
        });
        const auto accepted = p.core.stats.consumed;
        p.Pulse(frame==6);
#ifdef TEST_OBSERVE
        if(p.core.stats.consumed>accepted)Observe::Report(p.core.stats.last);
#endif
        if (p.core.stats.consumed > accepted && !p.native.owner.effects.empty()) ++acceptedPulsesWithEffects;
    }
    p.core.Drain();
    auto& s=p.core.stats;
    EXPECT_EQ(s.completed,s.sent);
    EXPECT_EQ(s.sent,s.consumed+s.late);
    EXPECT_EQ(s.calls,12u); EXPECT_EQ(p.core.bypassed,0u);
    EXPECT_EQ(s.compact,12u);
    std::printf("direct Restream pulses=%u sent=%u accepted=%u late=%u acceptedPulsesWithCallbacks=%u ownerTid=%lu lastWorkerTid=%lu\n",
                s.calls,s.sent,s.consumed,s.late,acceptedPulsesWithEffects,GetCurrentThreadId(),s.last.worker);
}
#include "Matched.inc"
} // anonymous namespace



#include "Delivered.inc"

#include "Session.inc"

