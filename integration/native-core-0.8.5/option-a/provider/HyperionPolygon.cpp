// Adapted from Hyperion Native Core WorldPolygon. V1 never touches game objects.
#include "MtaPolygonProviderV1.h"
#include <algorithm>
#include <cmath>
#include <vector>
namespace
{
    struct WorldPolygon
    {
        using Point = MtaPositionV1;
        using Vertex = MtaVertexV1;
        static constexpr unsigned Bands = 32;
        struct Outline
        {
            const Vertex* vertices;
            unsigned      count;
            unsigned      size() const { return count; }
            const Vertex& operator[](size_t i) const { return vertices[i]; }
        } outline;
        float                 cx{}, cy{}, radius{}, floor{}, ceil{}, cuts[Bands - 1]{};
        std::vector<unsigned> index[Bands];
        bool                  useIndex{};
        void                  Build()
        {
            if (!useIndex)
                return;
            for (unsigned b = 0; b + 1 < Bands; ++b)
                cuts[b] = cy + radius * (float(b + 1) * (2.f / Bands) - 1.f);
            for (auto& v : index)
                v.clear();
            for (unsigned i = 0, j = unsigned(outline.size()) - 1; i < outline.size(); j = i++)
            {
                float y0 = outline[i].y, y1 = outline[j].y;
                if (y0 == y1)
                    continue;
                if (y0 > y1)
                    std::swap(y0, y1);
                unsigned first = unsigned(std::lower_bound(cuts, cuts + Bands - 1, y0) - cuts);
                unsigned last = unsigned(std::lower_bound(cuts, cuts + Bands - 1, y1) - cuts);
                for (unsigned b = first; b <= last; ++b)
                    index[b].push_back(i);
            }
        }
        bool Hit(Point p) const
        {
            const float dx = p.x - cx, dy = p.y - cy;
            const float distance = sqrt(dx * dx + dy * dy);
            if (!(distance <= radius) || p.z > ceil || p.z < floor)
                return false;
            bool hit = false;
            auto edge = [&](unsigned i)
            {
                const auto& a = outline[i];
                const auto& b = outline[i ? i - 1 : outline.size() - 1];
                if ((a.y < p.y && b.y >= p.y) || (b.y < p.y && a.y >= p.y))
                    if (a.x + (p.y - a.y) / (b.y - a.y) * (b.x - a.x) < p.x)
                        hit = !hit;
            };
            if (useIndex)
            {
                const auto bucket = std::lower_bound(cuts, cuts + Bands - 1, p.y) - cuts;
                for (auto i : index[bucket])
                    edge(i);
            }
            else
                for (unsigned i = 0; i < outline.size(); ++i)
                    edge(i);
            return hit;
        }
    };

    uint32_t __cdecl Evaluate(const MtaPolygonBatchV1* q, uint8_t* out, uint32_t capacity) noexcept
    {
        if (!q || q->size != sizeof(*q) || !q->positions || !q->vertices || !out || q->positionCount == 0 || q->positionCount > 32768 ||
            capacity < q->positionCount || q->vertexCount < 3 || q->vertexCount > 1024 || !std::isfinite(q->radius) || q->radius <= 0 ||
            !std::isfinite(q->centerX) || !std::isfinite(q->centerY) || !std::isfinite(q->floorZ) || !std::isfinite(q->ceilingZ) || q->floorZ > q->ceilingZ)
            return 0;
        try
        {
            WorldPolygon p;
            p.outline = {q->vertices, q->vertexCount};
            p.cx = q->centerX;
            p.cy = q->centerY;
            p.radius = q->radius;
            p.floor = q->floorZ;
            p.ceil = q->ceilingZ;
            for (unsigned i = 0; i < q->vertexCount; ++i)
                if (!std::isfinite(q->vertices[i].x) || !std::isfinite(q->vertices[i].y))
                    return 0;
            p.useIndex = true;
            p.Build();
            for (unsigned i = 0; i < q->positionCount; ++i)
            {
                const auto pos = q->positions[i];
                if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
                    return 0;
                out[i] = p.Hit(pos) ? 1 : 0;
            }
            return q->positionCount;
        }
        catch (...)
        {
            return 0;
        }
    }
}
extern "C" const MtaPolygonProviderV1* __cdecl MtaGetPolygonProviderV1(void)
{
    static const MtaPolygonProviderV1 provider{sizeof(MtaPolygonProviderV1), 1, Evaluate};
    return &provider;
}
