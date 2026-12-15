#include "CPolygonQueryExecutor.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <algorithm>
using Engine = CPolygonQueryExecutor;
using Mode = Engine::Mode;
using Query = Engine::Query;

static bool Reference(const MtaPolygonBatchV1& b, MtaPositionV1 v)
{
    float x = v.x - b.centerX, y = v.y - b.centerY;
    float distance = sqrt(x * x + y * y);
    if (distance > b.radius || v.z > b.ceilingZ || v.z < b.floorZ)
        return false;
    bool     hit = false;
    unsigned j = b.vertexCount - 1;
    for (unsigned i = 0; i < b.vertexCount; j = i++)
    {
        auto a = b.vertices[i], c = b.vertices[j];
        if ((a.y < v.y && c.y >= v.y) || (c.y < v.y && a.y >= v.y))
            if (a.x + (v.y - a.y) / (c.y - a.y) * (c.x - a.x) < v.x)
                hit = !hit;
    }
    return hit;
}

static void Parity(const MtaPolygonProviderV1& provider)
{
    std::mt19937                          rng(859);
    std::uniform_real_distribution<float> f(-100, 100);
    size_t                                tests = 0;
    for (unsigned shape = 0; shape < 128; shape++)
    {
        std::vector<MtaVertexV1>   vs;
        std::vector<MtaPositionV1> ps;
        const unsigned             n = 16 + rng() % 170;
        for (unsigned i = 0; i < n; i++)
        {
            float a = 6.2831853f * i / n, r = 65 + f(rng) * .32f;
            vs.push_back({cosf(a) * r, (shape % 4 == 0) ? roundf(sinf(a) * r / 10) * 10 : sinf(a) * r});
        }
        for (auto v : vs)
            for (float z : {-1.01f, -1.f, 0.f, 1.f, 1.01f})
                for (float x : {v.x, nextafterf(v.x, INFINITY), nextafterf(v.x, -INFINITY)})
                    ps.push_back({x, v.y, z});
        for (int i = 0; i < 2048; i++)
            ps.push_back({f(rng), f(rng), 0});
        for (int i = -16; i <= 16; i++)
            ps.push_back({0, i * 6.25f, 0});
        MtaPolygonBatchV1    b{sizeof(MtaPolygonBatchV1), n, static_cast<uint32_t>(ps.size()), 0, 0, 100, -1, 1, vs.data(), ps.data()};
        std::vector<uint8_t> out(ps.size(), 255);
        assert(provider.evaluate(&b, out.data(), b.positionCount - 1) == 0);
        assert(provider.evaluate(&b, out.data(), b.positionCount) == b.positionCount);
        for (size_t i = 0; i < ps.size(); ++i)
        {
            assert(out[i] == static_cast<unsigned>(Reference(b, ps[i])));
            ++tests;
        }
    }
    printf("%zu numeric decisions match the independent crossing test\n", tests);
}
static bool Start(Query& q)
{
    if (!q.Begin(21, 0, 0, 50, -1, 1, 16, 384))
        return false;
    for (int i = 0; i < 16; ++i)
        assert(q.AddVertex(40 * cosf(i * .392699f), 40 * sinf(i * .392699f)));
    for (int i = 0; i < 384; ++i)
        assert(q.AddPosition(0, 0, 0) == i + 1);
    return q.Submit();
}
static HANDLE           entered, releaseWorker;
static DWORD            owner;
static uint32_t __cdecl Blocked(const MtaPolygonBatchV1* b, uint8_t* out, uint32_t n)
{
    assert(owner != GetCurrentThreadId());
    SetEvent(entered);
    assert(WaitForSingleObject(releaseWorker, 5000) == WAIT_OBJECT_0);
    return MtaGetPolygonProviderV1()->evaluate(b, out, n);
}
static uint32_t __cdecl Incomplete(const MtaPolygonBatchV1*, uint8_t* out, uint32_t n)
{
    out[0] = 1;
    return n;
}
static uint32_t __cdecl Wrong(const MtaPolygonBatchV1*, uint8_t* out, uint32_t n)
{
    std::fill_n(out, n, uint8_t{0});
    return n;
}
static uint32_t __cdecl Decline(const MtaPolygonBatchV1*, uint8_t*, uint32_t)
{
    return 0;
}
int main()
{
    const auto provider = *MtaGetPolygonProviderV1();
    assert(provider.version == 1 && provider.size == sizeof(provider));
    Parity(provider);
    auto bad = provider;
    ++bad.version;
    assert(!Engine(&bad, Mode::Enabled).Enabled());
    bad = provider;
    --bad.size;
    assert(!Engine(&bad, Mode::Enabled).Enabled());
    bad = provider;
    bad.evaluate = nullptr;
    assert(!Engine(&bad, Mode::Enabled).Enabled());
    assert(!Engine(nullptr, Mode::Enabled).Enabled() && !Engine(&provider).Enabled());
    owner = GetCurrentThreadId();
    entered = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    releaseWorker = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    {
        auto delayed = provider;
        delayed.evaluate = Blocked;
        Engine e(&delayed, Mode::Enabled);
        {
            Query q(e);
            assert(!q.Begin(1, 0, 0, 50, -1, 1, 16, 383));
            assert(Start(q));
            assert(WaitForSingleObject(entered, 5000) == WAIT_OBJECT_0);
            q.Collect();
            assert(!q.Resolve(1, 21, 0, 0, 0, [] { return false; }));
            assert(e.GetMetrics().late == 1);
        }
        Query busy(e);
        assert(!Start(busy));
        SetEvent(releaseWorker);
        e.Drain();
        assert(!e.Enabled());
    }
    CloseHandle(entered);
    CloseHandle(releaseWorker);
    for (int test = 0; test < 5; ++test)
    {
        auto module = provider;
        if (test == 2)
            module.evaluate = Wrong;
        if (test == 3)
            module.evaluate = Incomplete;
        if (test == 4)
            module.evaluate = Decline;
        Engine e(&module, (test == 1 || test == 2) ? Mode::Verify : Mode::Enabled);
        bool   done = false;
        for (int attempt = 0; attempt < 20 && !done; ++attempt)
        {
            Query q(e);
            if (!Start(q))
            {
                Sleep(2);
                continue;
            }
            Query nested(e);
            assert(!Start(nested));
            // Only this test delays collection. The actual host never waits for output.
            Sleep(5);
            const auto late = e.GetMetrics().late;
            q.Collect();
            if (e.GetMetrics().late != late)
                continue;
            int  calls = 0;
            auto stock = [&]()
            {
                ++calls;
                return test == 1 || test == 2;
            };
            bool result = q.Resolve(1, 21, 0, 0, 0, stock);
            if (test == 0)
            {
                assert(result && !calls && e.GetMetrics().consumed == 1);
                assert(!q.Resolve(1, 22, 0, 0, 0, stock));
                assert(!q.Resolve(1, 21, 1, 0, 0, stock));
                assert(!q.Resolve(0, 21, 0, 0, 0, stock));
                assert(!q.Resolve(385, 21, 0, 0, 0, stock));
                assert(calls == 4);
            }
            if (test == 1)
                assert(result && calls == 1 && e.GetMetrics().compared == 1 && e.Enabled());
            if (test == 2)
                assert(result && calls == 1 && e.GetMetrics().mismatches == 1 && !e.Enabled());
            if (test >= 3)
                assert(!result && calls == 1 && e.GetMetrics().invalid == 1 && !e.Enabled());
            done = true;
        }
        assert(done);
    }
    puts("PASS ABI gating, independent worker, deadline miss, busy, drain, reentry, consume, live revalidation, shadow, mismatch and malformed output");
}
