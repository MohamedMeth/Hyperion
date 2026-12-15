// Compile the exact patched manager method against deliberately small entity doubles.
// This test checks callback ordering and live invalidation, not gameplay or speed.
#include "CPolygonQueryExecutor.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <array>
#include <utility>
#include <algorithm>
enum Kind
{
    CCLIENTRADARMARKER,
    CCLIENTRADARAREA,
    CCLIENTTEAM,
    CCLIENTGUI,
    CCLIENTCOLSHAPE,
    CCLIENTDUMMY,
    SCRIPTFILE,
    CCLIENTDFF,
    CCLIENTCOL,
    CCLIENTTXD,
    CCLIENTIMG,
    CCLIENTSOUND,
    CCLIENTOBJECT,
    COLSHAPE_POLYGON
};
struct CVector
{
    float fX{}, fY{}, fZ{};
};
struct CSphere
{
    CVector vecPosition{};
    float   fRadius = 50;
};
template <typename T>
using CFastList = std::vector<T>;
struct CClientEntity
{
    CVector pos;
    int     id{};
    Kind    GetType() const { return CCLIENTOBJECT; }
    bool    GetParent() const { return true; }
    void    GetPosition(CVector& v) const { v = pos; }
};
struct CClientObject : CClientEntity
{
    CVector GetStreamPosition() const { return pos; }
};
using CClientEntityResult = std::vector<CClientEntity*>;
struct Database
{
    CClientEntityResult objects;
    void                SphereQuery(CClientEntityResult& out, CSphere) const { out = objects; }
} database;
Database* GetClientSpatialDatabase()
{
    return &database;
}
struct CClientColShape
{
    std::vector<CClientEntity*> existing;
    unsigned                    revision{};
    bool                        IsBeingDeleted() const { return false; }
    bool                        IsEnabled() const { return true; }
    Kind                        GetShapeType() const { return COLSHAPE_POLYGON; }
    CSphere                     GetWorldBoundingSphere() const { return {}; }
    auto                        CollidersBegin() { return existing.begin(); }
    auto                        CollidersEnd() { return existing.end(); }
    bool                        DoHitDetection(CVector pos, float) const { return pos.fX == 0 && revision == 0; }
};
struct CClientColPolygon : CClientColShape
{
    std::vector<CVector> outline;
    CClientColPolygon()
    {
        for (int i = 0; i < 16; i++)
            outline.push_back({40 * cosf(.392699f * i), 40 * sinf(.392699f * i), 0});
    }
    auto IterBegin() { return outline.begin(); }
    auto IterEnd() { return outline.end(); }
    void GetHeight(float& f, float& c) const
    {
        f = -1;
        c = 1;
    }
    unsigned GetGeometryRevision() const { return revision; }
    unsigned CountPoints() const { return static_cast<unsigned>(outline.size()); }
};
struct CClientColManager
{
    static const MtaPolygonProviderV1* GetReviewedProvider();
    static CPolygonQueryExecutor::Mode GetPolygonMode();
    CPolygonQueryExecutor              m_polygonExecutor{GetReviewedProvider(), GetPolygonMode()};
    std::vector<std::pair<int, bool>>  calls;
    bool                               mutate{};
    CClientObject*                     moving{};
    void                               DoHitDetectionForColShape(CClientColShape*);
    void                               HandleHitDetectionResult(bool hit, CClientColShape* shape, CClientEntity* object)
    {
        calls.emplace_back(object->id, hit);
        if (object->id == 0)
            moving->pos.fX = 100;
        if (mutate && object->id == 7)
            ++shape->revision;
    }
};
#include "owner.inc"
int main()
{
    std::array<CClientObject, 513> objects{};
    for (int i = 511; i >= 0; --i)
    {
        objects[i].id = i;
        database.objects.push_back(&objects[i]);
    }
    objects[512].id = 512;
    database.objects.push_back(&objects[0]);
    for (bool mutate : {false, true})
    {
        std::vector<std::pair<int, bool>> expected;
        for (const char* mode : {"off", "invalid", "verify", "enabled"})
        {
            assert(SetEnvironmentVariableA("MTA_POLYGON_PROVIDER_MODE", mode));
            CClientColManager owner;
            owner.moving = &objects[1];
            owner.mutate = mutate;
            CClientColPolygon shape;
            shape.existing = {&objects[0], &objects[512]};
            for (int repeat = 0; repeat < 30; ++repeat)
            {
                shape.revision = 0;
                objects[1].pos.fX = 0;
                owner.calls.clear();
                owner.DoHitDetectionForColShape(&shape);
                assert(owner.calls.size() == 513);
                if (expected.empty())
                    expected = owner.calls;
                assert(expected == owner.calls);
                assert(!owner.calls[1].second);
                assert(owner.calls[8].second == !mutate);
                assert(owner.calls[512].first == 512);
            }
            auto m = owner.m_polygonExecutor.GetMetrics();
            assert(m.mismatches == 0 && m.invalid == 0);
#ifdef MTA_WITH_POLYGON_PROVIDER_V1
            if (!strcmp(mode, "enabled"))
                assert(m.consumed > 0 && m.fallback > 0);
            else if (!strcmp(mode, "verify"))
                assert(m.compared > 0 && m.consumed == 0);
            else
                assert(m.sent == 0);
#else
            assert(m.sent == 0);
#endif
            printf("mutated=%d mode=%s sent=%llu consumed=%llu checked=%llu changed=%llu late=%llu\n", int(mutate), mode, m.sent, m.consumed, m.compared,
                   m.fallback, m.late);
        }
    }
    puts("PASS 240 contact batches including changed positions, revisions, duplicates and previous contacts");
}
