#include "zone_geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace s2m_zones
{

namespace
{
constexpr float kTau = 6.28318530718f;

float DistanceToPolygonEdges2DSq(float px, float py, const std::vector<Vec3>& poly)
{
    float best = std::numeric_limits<float>::max();
    const size_t n = poly.size();
    for (size_t i = 0; i < n; ++i)
    {
        const Vec3& a = poly[i];
        const Vec3& b = poly[(i + 1) % n];
        const float vx = b.x - a.x;
        const float vy = b.y - a.y;
        const float wx = px - a.x;
        const float wy = py - a.y;
        const float c1 = vx * wx + vy * wy;
        float distSq = 0.0f;
        if (c1 <= 0.0f)
        {
            distSq = wx * wx + wy * wy;
        }
        else
        {
            const float c2 = vx * vx + vy * vy;
            if (c2 <= c1)
            {
                const float dx = px - b.x;
                const float dy = py - b.y;
                distSq = dx * dx + dy * dy;
            }
            else
            {
                const float t = c1 / c2;
                const float projX = a.x + t * vx;
                const float projY = a.y + t * vy;
                const float dx = px - projX;
                const float dy = py - projY;
                distSq = dx * dx + dy * dy;
            }
        }
        if (distSq < best) best = distSq;
    }
    return best;
}

bool RayIntersectAABB(Vec3 origin, Vec3 dir, float maxDist, Vec3 bmin, Vec3 bmax, RayZoneHit& outHit)
{
    float tmin = 0.0f;
    float tmax = maxDist;
    int hitFace = -1;
    Vec3 hitNorm{};

    auto slab = [&](float o, float d, float mn, float mx, int negFace, int posFace, Vec3 negN, Vec3 posN) -> bool {
        if (std::fabs(d) < 1e-6f)
        {
            return o >= mn && o <= mx;
        }
        float inv = 1.0f / d;
        float t1 = (mn - o) * inv;
        float t2 = (mx - o) * inv;
        int f1 = negFace;
        Vec3 n1 = negN;
        if (t1 > t2)
        {
            std::swap(t1, t2);
            f1 = posFace;
            n1 = posN;
        }
        if (t1 > tmin)
        {
            tmin = t1;
            hitFace = f1;
            hitNorm = n1;
        }
        if (t2 < tmax)
            tmax = t2;
        return tmin <= tmax;
    };

    if (!slab(origin.x, dir.x, bmin.x, bmax.x, 0, 1, {-1, 0, 0}, {1, 0, 0})) return false;
    if (!slab(origin.y, dir.y, bmin.y, bmax.y, 2, 3, {0, -1, 0}, {0, 1, 0})) return false;
    if (!slab(origin.z, dir.z, bmin.z, bmax.z, 4, 5, {0, 0, -1}, {0, 0, 1})) return false;

    if (tmax < 0.0f || tmin > maxDist) return false;

    float t = tmin;
    if (hitFace < 0)
    {
        // Origin started inside the box; pick nearest exit face
        t = tmax;
        const Vec3 exitPt = origin + dir * t;
        const float dx0 = std::fabs(exitPt.x - bmin.x), dx1 = std::fabs(bmax.x - exitPt.x);
        const float dy0 = std::fabs(exitPt.y - bmin.y), dy1 = std::fabs(bmax.y - exitPt.y);
        const float dz0 = std::fabs(exitPt.z - bmin.z), dz1 = std::fabs(bmax.z - exitPt.z);
        float best = dx0; hitFace = 0; hitNorm = {-1, 0, 0};
        if (dx1 < best) { best = dx1; hitFace = 1; hitNorm = {1, 0, 0}; }
        if (dy0 < best) { best = dy0; hitFace = 2; hitNorm = {0, -1, 0}; }
        if (dy1 < best) { best = dy1; hitFace = 3; hitNorm = {0, 1, 0}; }
        if (dz0 < best) { best = dz0; hitFace = 4; hitNorm = {0, 0, -1}; }
        if (dz1 < best) { hitFace = 5; hitNorm = {0, 0, 1}; }
    }

    outHit.hit = true;
    outHit.distance = t;
    outHit.hitPoint = origin + dir * t;
    outHit.faceNormal = hitNorm;
    outHit.faceIndex = hitFace;
    return true;
}

void BuildBoxSegments(const ZoneDefinition& zone, ZoneBorderStyle style, std::vector<BeamSegment>& dest)
{
    const auto [mins, maxs] = ZoneGeometry::GetBoundingBox(zone);
    Vec3 c[8];
    for (int i = 0; i < 8; ++i)
    {
        c[i] = {
            (i & 1) == 0 ? mins.x : maxs.x,
            (i & 2) == 0 ? mins.y : maxs.y,
            (i & 4) == 0 ? mins.z : maxs.z
        };
    }

    if (style == ZoneBorderStyle::FloorOnly)
    {
        dest.push_back({c[0], c[1]});
        dest.push_back({c[1], c[3]});
        dest.push_back({c[3], c[2]});
        dest.push_back({c[2], c[0]});
        return;
    }
    if (style == ZoneBorderStyle::CornerPosts)
    {
        dest.push_back({c[0], c[4]});
        dest.push_back({c[1], c[5]});
        dest.push_back({c[2], c[6]});
        dest.push_back({c[3], c[7]});
        return;
    }

    static constexpr int kEdges[12][2] = {
        {0, 1}, {0, 2}, {3, 1}, {3, 2},
        {4, 5}, {4, 6}, {7, 5}, {7, 6},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };
    for (const auto& e : kEdges)
        dest.push_back({c[e[0]], c[e[1]]});
}

void BuildCylinderSegments(const ZoneDefinition& zone, ZoneBorderStyle style, std::vector<BeamSegment>& dest)
{
    const Vec3 c = zone.center;
    const float r = std::max(ZoneGeometry::MinSize, zone.radius);
    const float topZ = c.z + std::max(ZoneGeometry::MinSize, zone.height);
    constexpr int segs = 12;

    for (int i = 0; i < segs; ++i)
    {
        const float a0 = (static_cast<float>(i) / segs) * kTau;
        const float a1 = (static_cast<float>(i + 1) / segs) * kTau;
        const Vec3 p0{c.x + std::cos(a0) * r, c.y + std::sin(a0) * r, c.z};
        const Vec3 p1{c.x + std::cos(a1) * r, c.y + std::sin(a1) * r, c.z};
        const Vec3 t0{p0.x, p0.y, topZ};
        const Vec3 t1{p1.x, p1.y, topZ};

        if (style == ZoneBorderStyle::CornerPosts)
        {
            if (i % 3 == 0) dest.push_back({p0, t0});
            continue;
        }
        dest.push_back({p0, p1});
        if (style != ZoneBorderStyle::FloorOnly)
        {
            dest.push_back({t0, t1});
            if (i % 3 == 0) dest.push_back({p0, t0});
        }
    }
}

void BuildSphereSegments(const ZoneDefinition& zone, std::vector<BeamSegment>& dest)
{
    const Vec3 c = zone.center;
    const float r = std::max(ZoneGeometry::MinSize, zone.radius);
    constexpr int segs = 12;

    for (int i = 0; i < segs; ++i)
    {
        const float a0 = (static_cast<float>(i) / segs) * kTau;
        const float a1 = (static_cast<float>(i + 1) / segs) * kTau;
        const float c0 = std::cos(a0) * r, s0 = std::sin(a0) * r;
        const float c1 = std::cos(a1) * r, s1 = std::sin(a1) * r;

        dest.push_back({{c.x + c0, c.y + s0, c.z}, {c.x + c1, c.y + s1, c.z}});
        dest.push_back({{c.x + c0, c.y, c.z + s0}, {c.x + c1, c.y, c.z + s1}});
        dest.push_back({{c.x, c.y + c0, c.z + s0}, {c.x, c.y + c1, c.z + s1}});
    }
}

void BuildPolygonSegments(const ZoneDefinition& zone, ZoneBorderStyle style, std::vector<BeamSegment>& dest)
{
    const auto [mins, maxs] = ZoneGeometry::GetBoundingBox(zone);
    const size_t count = zone.polygonPoints.size();
    for (size_t i = 0; i < count; ++i)
    {
        const Vec3& cur = zone.polygonPoints[i];
        const Vec3& next = zone.polygonPoints[(i + 1) % count];
        const Vec3 p0{cur.x, cur.y, mins.z};
        const Vec3 p1{next.x, next.y, mins.z};
        const Vec3 t0{cur.x, cur.y, maxs.z};
        const Vec3 t1{next.x, next.y, maxs.z};

        if (style == ZoneBorderStyle::CornerPosts)
        {
            dest.push_back({p0, t0});
            continue;
        }
        dest.push_back({p0, p1});
        if (style != ZoneBorderStyle::FloorOnly)
        {
            dest.push_back({t0, t1});
            dest.push_back({p0, t0});
        }
    }
}
} // namespace

std::pair<Vec3, Vec3> ZoneGeometry::NormalizeBox(Vec3 a, Vec3 b)
{
    return {
        {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)},
        {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}
    };
}

std::pair<Vec3, Vec3> ZoneGeometry::BoxFromCorners(Vec3 a, Vec3 b, float defaultHeight)
{
    float minX = std::min(a.x, b.x), maxX = std::max(a.x, b.x);
    float minY = std::min(a.y, b.y), maxY = std::max(a.y, b.y);
    float minZ = std::min(a.z, b.z), maxZ = std::max(a.z, b.z);

    if (maxX - minX < MinSize) { const float p = (MinSize - (maxX - minX)) * 0.5f; minX -= p; maxX += p; }
    if (maxY - minY < MinSize) { const float p = (MinSize - (maxY - minY)) * 0.5f; minY -= p; maxY += p; }

    const float targetHeight = std::max(defaultHeight, MinSize);
    if (maxZ - minZ < targetHeight)
        maxZ = minZ + targetHeight;

    return {{minX, minY, minZ}, {maxX, maxY, maxZ}};
}

void ZoneGeometry::ApplyBox(ZoneDefinition& zone, Vec3 mins, Vec3 maxs)
{
    const auto [nMin, nMax] = NormalizeBox(mins, maxs);
    zone.mins = nMin;
    zone.maxs = nMax;
    zone.center = {(nMin.x + nMax.x) * 0.5f, (nMin.y + nMax.y) * 0.5f, nMin.z};
    zone.height = std::max(MinSize, nMax.z - nMin.z);
    zone.radius = std::max(MinSize, std::max(nMax.x - nMin.x, nMax.y - nMin.y) * 0.5f);
}

void ZoneGeometry::SyncEnvelope(ZoneDefinition& zone)
{
    switch (zone.shape)
    {
        case ZoneShape::Cylinder:
        {
            const Vec3 c = zone.center;
            const float r = std::max(MinSize, zone.radius);
            const float h = std::max(MinSize, zone.height);
            zone.mins = {c.x - r, c.y - r, c.z};
            zone.maxs = {c.x + r, c.y + r, c.z + h};
            break;
        }
        case ZoneShape::Sphere:
        {
            const Vec3 c = zone.center;
            const float r = std::max(MinSize, zone.radius);
            zone.mins = {c.x - r, c.y - r, c.z - r};
            zone.maxs = {c.x + r, c.y + r, c.z + r};
            break;
        }
        case ZoneShape::Polygon:
        {
            if (zone.polygonPoints.size() >= 3)
            {
                float minX = std::numeric_limits<float>::max();
                float minY = std::numeric_limits<float>::max();
                float minZ = std::numeric_limits<float>::max();
                float maxX = std::numeric_limits<float>::lowest();
                float maxY = std::numeric_limits<float>::lowest();
                for (const auto& pt : zone.polygonPoints)
                {
                    minX = std::min(minX, pt.x);
                    minY = std::min(minY, pt.y);
                    minZ = std::min(minZ, pt.z);
                    maxX = std::max(maxX, pt.x);
                    maxY = std::max(maxY, pt.y);
                }
                const float h = std::max(MinSize, zone.height);
                zone.mins = {minX, minY, minZ};
                zone.maxs = {maxX, maxY, minZ + h};
                zone.center = {(minX + maxX) * 0.5f, (minY + maxY) * 0.5f, minZ};
                zone.radius = std::max(MinSize, std::max(maxX - minX, maxY - minY) * 0.5f);
                break;
            }
            [[fallthrough]];
        }
        default:
            ApplyBox(zone, zone.mins, zone.maxs);
            break;
    }
}

std::pair<Vec3, Vec3> ZoneGeometry::GetBoundingBox(const ZoneDefinition& zone)
{
    return NormalizeBox(zone.mins, zone.maxs);
}

Vec3 ZoneGeometry::GetCenter(const ZoneDefinition& zone)
{
    if (zone.shape == ZoneShape::Cylinder || zone.shape == ZoneShape::Sphere)
        return zone.center;
    const auto [mins, maxs] = GetBoundingBox(zone);
    return {(mins.x + maxs.x) * 0.5f, (mins.y + maxs.y) * 0.5f, (mins.z + maxs.z) * 0.5f};
}

Vec3 ZoneGeometry::GetSize(const ZoneDefinition& zone)
{
    const auto [mins, maxs] = GetBoundingBox(zone);
    return {maxs.x - mins.x, maxs.y - mins.y, maxs.z - mins.z};
}

bool ZoneGeometry::ContainsPoint(const ZoneDefinition& zone, Vec3 point)
{
    switch (zone.shape)
    {
        case ZoneShape::Cylinder:
        {
            const Vec3 c = zone.center;
            const float h = std::max(MinSize, zone.height);
            if (point.z < c.z || point.z > c.z + h) return false;
            const float dx = point.x - c.x, dy = point.y - c.y;
            const float r = std::max(MinSize, zone.radius);
            return (dx * dx + dy * dy) <= r * r;
        }
        case ZoneShape::Sphere:
        {
            const Vec3 c = zone.center;
            const float dx = point.x - c.x, dy = point.y - c.y, dz = point.z - c.z;
            const float r = std::max(MinSize, zone.radius);
            return (dx * dx + dy * dy + dz * dz) <= r * r;
        }
        case ZoneShape::Polygon:
        {
            if (zone.polygonPoints.size() >= 3)
            {
                const auto [mins, maxs] = GetBoundingBox(zone);
                if (point.x < mins.x || point.x > maxs.x || point.y < mins.y || point.y > maxs.y ||
                    point.z < mins.z || point.z > maxs.z)
                    return false;
                return IsPointInPolygon2D(point.x, point.y, zone.polygonPoints);
            }
            [[fallthrough]];
        }
        default:
        {
            const auto [mins, maxs] = GetBoundingBox(zone);
            return point.x >= mins.x && point.x <= maxs.x &&
                   point.y >= mins.y && point.y <= maxs.y &&
                   point.z >= mins.z && point.z <= maxs.z;
        }
    }
}

bool ZoneGeometry::ContainsPlayer(const ZoneDefinition& zone, Vec3 feet, float horizontalPad)
{
    switch (zone.shape)
    {
        case ZoneShape::Cylinder:
        {
            const Vec3 c = zone.center;
            const float h = std::max(MinSize, zone.height);
            if (feet.z + PlayerHeight < c.z || feet.z - PlayerFloorPad > c.z + h) return false;
            const float dx = feet.x - c.x, dy = feet.y - c.y;
            const float r = std::max(MinSize, zone.radius) + horizontalPad;
            return (dx * dx + dy * dy) <= r * r;
        }
        case ZoneShape::Sphere:
        {
            const Vec3 c = zone.center;
            const Vec3 bodyCenter{feet.x, feet.y, feet.z + PlayerHeight * 0.5f};
            const float dx = bodyCenter.x - c.x, dy = bodyCenter.y - c.y, dz = bodyCenter.z - c.z;
            const float r = std::max(MinSize, zone.radius) + horizontalPad;
            return (dx * dx + dy * dy + dz * dz) <= r * r;
        }
        case ZoneShape::Polygon:
        {
            if (zone.polygonPoints.size() >= 3)
            {
                const auto [mins, maxs] = GetBoundingBox(zone);
                if (feet.x + horizontalPad < mins.x || feet.x - horizontalPad > maxs.x ||
                    feet.y + horizontalPad < mins.y || feet.y - horizontalPad > maxs.y ||
                    feet.z + PlayerHeight < mins.z || feet.z - PlayerFloorPad > maxs.z)
                    return false;
                if (IsPointInPolygon2D(feet.x, feet.y, zone.polygonPoints))
                    return true;
                return DistanceToPolygonEdges2DSq(feet.x, feet.y, zone.polygonPoints) <= horizontalPad * horizontalPad;
            }
            [[fallthrough]];
        }
        default:
        {
            const auto [mins, maxs] = GetBoundingBox(zone);
            return feet.x + horizontalPad >= mins.x && feet.x - horizontalPad <= maxs.x &&
                   feet.y + horizontalPad >= mins.y && feet.y - horizontalPad <= maxs.y &&
                   feet.z + PlayerHeight >= mins.z && feet.z - PlayerFloorPad <= maxs.z;
        }
    }
}

Vec3 ZoneGeometry::OutwardDirection(const ZoneDefinition& zone, Vec3 pos)
{
    if (zone.shape == ZoneShape::Cylinder || zone.shape == ZoneShape::Sphere)
    {
        const Vec3 c = zone.center;
        const float dx = pos.x - c.x, dy = pos.y - c.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        return len > 0.01f ? Vec3{dx / len, dy / len, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    }

    const auto [mins, maxs] = GetBoundingBox(zone);
    float best = std::fabs(pos.x - mins.x);
    Vec3 dir{-1.0f, 0.0f, 0.0f};

    const float dMaxX = std::fabs(maxs.x - pos.x);
    if (dMaxX < best) { best = dMaxX; dir = {1.0f, 0.0f, 0.0f}; }

    const float dMinY = std::fabs(pos.y - mins.y);
    if (dMinY < best) { best = dMinY; dir = {0.0f, -1.0f, 0.0f}; }

    const float dMaxY = std::fabs(maxs.y - pos.y);
    if (dMaxY < best) { dir = {0.0f, 1.0f, 0.0f}; }

    return dir;
}

Vec3 ZoneGeometry::GetPushOutTarget(const ZoneDefinition& zone, Vec3 pos, float margin)
{
    if (zone.shape == ZoneShape::Cylinder || zone.shape == ZoneShape::Sphere)
    {
        const Vec3 c = zone.center;
        const Vec3 dir = OutwardDirection(zone, pos);
        const float r = std::max(MinSize, zone.radius) + margin + PlayerHalfWidth;
        return {c.x + dir.x * r, c.y + dir.y * r, pos.z};
    }

    const auto [mins, maxs] = GetBoundingBox(zone);
    const float pad = margin + PlayerHalfWidth;
    const Vec3 boxDir = OutwardDirection(zone, pos);
    if (boxDir.x < -0.5f) return {mins.x - pad, pos.y, pos.z};
    if (boxDir.x > 0.5f) return {maxs.x + pad, pos.y, pos.z};
    if (boxDir.y < -0.5f) return {pos.x, mins.y - pad, pos.z};
    return {pos.x, maxs.y + pad, pos.z};
}

void ZoneGeometry::Offset(ZoneDefinition& zone, float dx, float dy, float dz)
{
    const auto [mins, maxs] = GetBoundingBox(zone);
    zone.mins = {mins.x + dx, mins.y + dy, mins.z + dz};
    zone.maxs = {maxs.x + dx, maxs.y + dy, maxs.z + dz};
    zone.center = {zone.center.x + dx, zone.center.y + dy, zone.center.z + dz};
    for (auto& pt : zone.polygonPoints)
    {
        pt.x += dx;
        pt.y += dy;
        pt.z += dz;
    }
}

void ZoneGeometry::ResizeBox(ZoneDefinition& zone, float widthX, float lengthY, float heightZ)
{
    widthX = std::max(widthX, MinSize);
    lengthY = std::max(lengthY, MinSize);
    heightZ = std::max(heightZ, MinSize);

    if (zone.shape == ZoneShape::Cylinder || zone.shape == ZoneShape::Sphere)
    {
        zone.radius = std::max(MinSize, std::max(widthX, lengthY) * 0.5f);
        zone.height = heightZ;
        SyncEnvelope(zone);
        return;
    }

    const auto [mins, maxs] = GetBoundingBox(zone);
    const float cx = (mins.x + maxs.x) * 0.5f;
    const float cy = (mins.y + maxs.y) * 0.5f;
    ApplyBox(zone,
             {cx - widthX * 0.5f, cy - lengthY * 0.5f, mins.z},
             {cx + widthX * 0.5f, cy + lengthY * 0.5f, mins.z + heightZ});
}

void ZoneGeometry::NudgeFace(ZoneDefinition& zone, Vec3 faceNormal, float amount)
{
    auto [mins, maxs] = GetBoundingBox(zone);
    if (std::fabs(faceNormal.x) >= std::fabs(faceNormal.y) && std::fabs(faceNormal.x) >= std::fabs(faceNormal.z))
    {
        if (faceNormal.x > 0.0f) maxs.x = std::max(mins.x + MinSize, maxs.x + amount);
        else mins.x = std::min(maxs.x - MinSize, mins.x - amount);
    }
    else if (std::fabs(faceNormal.y) >= std::fabs(faceNormal.z))
    {
        if (faceNormal.y > 0.0f) maxs.y = std::max(mins.y + MinSize, maxs.y + amount);
        else mins.y = std::min(maxs.y - MinSize, mins.y - amount);
    }
    else
    {
        if (faceNormal.z > 0.0f) maxs.z = std::max(mins.z + MinSize, maxs.z + amount);
        else mins.z = std::min(maxs.z - MinSize, mins.z - amount);
    }

    if (zone.shape == ZoneShape::Cylinder || zone.shape == ZoneShape::Sphere)
    {
        if (std::fabs(faceNormal.z) > 0.5f)
        {
            zone.height = std::max(MinSize, maxs.z - mins.z);
            if (faceNormal.z < 0.0f && zone.shape == ZoneShape::Cylinder)
                zone.center.z = mins.z;
        }
        else
        {
            zone.radius = std::max(MinSize, zone.radius + amount * 0.5f);
        }
        SyncEnvelope(zone);
    }
    else if (zone.shape == ZoneShape::Polygon && zone.polygonPoints.size() >= 3)
    {
        if (std::fabs(faceNormal.z) > 0.5f)
        {
            if (faceNormal.z > 0.0f)
            {
                zone.height = std::max(MinSize, zone.height + amount);
            }
            else
            {
                const float prevH = std::max(MinSize, zone.height);
                const float nextH = std::max(MinSize, prevH + amount);
                const float deltaZ = prevH - nextH;
                for (auto& pt : zone.polygonPoints) pt.z += deltaZ;
                zone.height = nextH;
            }
        }
        else
        {
            const auto [oldMins, oldMaxs] = GetBoundingBox(zone);
            const float oldSpanX = std::max(MinSize, oldMaxs.x - oldMins.x);
            const float oldSpanY = std::max(MinSize, oldMaxs.y - oldMins.y);
            const float newSpanX = std::max(MinSize, maxs.x - mins.x);
            const float newSpanY = std::max(MinSize, maxs.y - mins.y);
            for (auto& pt : zone.polygonPoints)
            {
                const float tx = (pt.x - oldMins.x) / oldSpanX;
                const float ty = (pt.y - oldMins.y) / oldSpanY;
                pt.x = mins.x + tx * newSpanX;
                pt.y = mins.y + ty * newSpanY;
            }
        }
        SyncEnvelope(zone);
    }
    else
    {
        ApplyBox(zone, mins, maxs);
    }
}

void ZoneGeometry::ShrinkTowards(ZoneDefinition& zone, float deltaSeconds)
{
    if (!zone.shrinkEnabled || zone.shrinkSpeedPerSecond <= 0.0f)
        return;

    const float step = zone.shrinkSpeedPerSecond * deltaSeconds;
    const float minR = std::max(MinSize, zone.shrinkMinRadius);
    const Vec3 target = (zone.shrinkTargetCenter.LengthSq() > 1e-4f) ? zone.shrinkTargetCenter : GetCenter(zone);

    if (zone.shape == ZoneShape::Cylinder || zone.shape == ZoneShape::Sphere)
    {
        const Vec3 cur = zone.center;
        const float dx = target.x - cur.x;
        const float dy = target.y - cur.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > 1.0f)
        {
            const float move = std::min(dist, step * 0.5f);
            zone.center.x += (dx / dist) * move;
            zone.center.y += (dy / dist) * move;
        }
        if (zone.radius > minR)
            zone.radius = std::max(minR, zone.radius - step);
        SyncEnvelope(zone);
        return;
    }

    const auto [mins, maxs] = GetBoundingBox(zone);
    const float minSpan = minR * 2.0f;
    const float spanX = maxs.x - mins.x;
    const float spanY = maxs.y - mins.y;
    const float newSpanX = std::max(minSpan, spanX - step * 2.0f);
    const float newSpanY = std::max(minSpan, spanY - step * 2.0f);
    float cx = (mins.x + maxs.x) * 0.5f;
    float cy = (mins.y + maxs.y) * 0.5f;
    const float dxC = target.x - cx;
    const float dyC = target.y - cy;
    const float distC = std::sqrt(dxC * dxC + dyC * dyC);
    if (distC > 1.0f)
    {
        const float move = std::min(distC, step * 0.5f);
        cx += (dxC / distC) * move;
        cy += (dyC / distC) * move;
    }
    ApplyBox(zone,
             {cx - newSpanX * 0.5f, cy - newSpanY * 0.5f, mins.z},
             {cx + newSpanX * 0.5f, cy + newSpanY * 0.5f, maxs.z});
}

ZoneDefinition ZoneGeometry::MirrorZone(
    const ZoneDefinition& src,
    bool mirrorX,
    Vec3 pivot,
    std::string newId,
    std::string newName)
{
    ZoneDefinition copy = src;
    copy.id = std::move(newId);
    copy.name = std::move(newName);
    copy.isTransient = false;

    auto mirrorPoint = [&](Vec3 p) -> Vec3 {
        if (mirrorX) p.x = 2.0f * pivot.x - p.x;
        else p.y = 2.0f * pivot.y - p.y;
        return p;
    };

    const Vec3 mMin = mirrorPoint(src.mins);
    const Vec3 mMax = mirrorPoint(src.maxs);
    const auto [normMin, normMax] = NormalizeBox(mMin, mMax);
    copy.mins = normMin;
    copy.maxs = normMax;
    copy.center = mirrorPoint(src.center);

    for (auto& pt : copy.polygonPoints)
        pt = mirrorPoint(pt);

    if (copy.teleportEnabled)
    {
        copy.teleportTarget = mirrorPoint(copy.teleportTarget);
        copy.teleportAngles.yaw = mirrorX ? (180.0f - copy.teleportAngles.yaw) : (-copy.teleportAngles.yaw);
    }

    if (mirrorX)
        copy.forceFieldDirection.x = -copy.forceFieldDirection.x;
    else
        copy.forceFieldDirection.y = -copy.forceFieldDirection.y;

    copy.shrinkTargetCenter = mirrorPoint(copy.shrinkTargetCenter);

    if (copy.team == ZoneTeam::T) copy.team = ZoneTeam::CT;
    else if (copy.team == ZoneTeam::CT) copy.team = ZoneTeam::T;

    if (copy.ctfFlagTeam == ZoneTeam::T) copy.ctfFlagTeam = ZoneTeam::CT;
    else if (copy.ctfFlagTeam == ZoneTeam::CT) copy.ctfFlagTeam = ZoneTeam::T;

    SyncEnvelope(copy);
    return copy;
}

bool ZoneGeometry::RayIntersectZone(
    Vec3 origin,
    Vec3 dir,
    float maxDist,
    const ZoneDefinition& zone,
    RayZoneHit& outHit)
{
    outHit = {};
    const Vec3 nDir = dir.Normalized();
    if (nDir.LengthSq() < 0.5f) return false;

    switch (zone.shape)
    {
        case ZoneShape::Sphere:
        {
            const Vec3 c = zone.center;
            const float r = std::max(MinSize, zone.radius);
            const Vec3 oc = origin - c;
            const float b = oc.Dot(nDir);
            const float cTerm = oc.Dot(oc) - r * r;
            const float disc = b * b - cTerm;
            if (disc < 0.0f) return false;
            const float sqrtD = std::sqrt(disc);
            float t = -b - sqrtD;
            if (t < 0.0f) t = -b + sqrtD;
            if (t < 0.0f || t > maxDist) return false;
            outHit.hit = true;
            outHit.distance = t;
            outHit.hitPoint = origin + nDir * t;
            outHit.faceNormal = (outHit.hitPoint - c).Normalized();
            outHit.faceIndex = 6;
            return true;
        }
        case ZoneShape::Cylinder:
        {
            const Vec3 c = zone.center;
            const float r = std::max(MinSize, zone.radius);
            const float minZ = c.z;
            const float maxZ = c.z + std::max(MinSize, zone.height);

            float bestT = maxDist + 1.0f;
            Vec3 bestN{};
            int bestFace = -1;

            // Side cylinder
            const float ox = origin.x - c.x, oy = origin.y - c.y;
            const float a = nDir.x * nDir.x + nDir.y * nDir.y;
            if (a > 1e-6f)
            {
                const float b = 2.0f * (ox * nDir.x + oy * nDir.y);
                const float cc = ox * ox + oy * oy - r * r;
                const float disc = b * b - 4.0f * a * cc;
                if (disc >= 0.0f)
                {
                    const float sd = std::sqrt(disc);
                    const float ts[2] = {(-b - sd) / (2.0f * a), (-b + sd) / (2.0f * a)};
                    for (float t : ts)
                    {
                        if (t >= 0.0f && t < bestT)
                        {
                            const float z = origin.z + nDir.z * t;
                            if (z >= minZ && z <= maxZ)
                            {
                                bestT = t;
                                const Vec3 hp = origin + nDir * t;
                                bestN = Vec3{hp.x - c.x, hp.y - c.y, 0.0f}.Normalized();
                                bestFace = 6;
                            }
                        }
                    }
                }
            }

            // Bottom & top caps
            if (std::fabs(nDir.z) > 1e-6f)
            {
                auto checkCap = [&](float capZ, int fIdx, Vec3 norm) {
                    const float t = (capZ - origin.z) / nDir.z;
                    if (t >= 0.0f && t < bestT)
                    {
                        const float hx = origin.x + nDir.x * t - c.x;
                        const float hy = origin.y + nDir.y * t - c.y;
                        if (hx * hx + hy * hy <= r * r)
                        {
                            bestT = t;
                            bestN = norm;
                            bestFace = fIdx;
                        }
                    }
                };
                checkCap(minZ, 4, {0, 0, -1});
                checkCap(maxZ, 5, {0, 0, 1});
            }

            if (bestFace < 0 || bestT > maxDist) return false;
            outHit.hit = true;
            outHit.distance = bestT;
            outHit.hitPoint = origin + nDir * bestT;
            outHit.faceNormal = bestN;
            outHit.faceIndex = bestFace;
            return true;
        }
        case ZoneShape::Polygon:
        {
            const auto [mins, maxs] = GetBoundingBox(zone);
            RayZoneHit boxHit;
            if (!RayIntersectAABB(origin, nDir, maxDist, mins, maxs, boxHit)) return false;
            if (zone.polygonPoints.size() < 3)
            {
                outHit = boxHit;
                return true;
            }
            if (IsPointInPolygon2D(boxHit.hitPoint.x, boxHit.hitPoint.y, zone.polygonPoints))
            {
                outHit = boxHit;
                return true;
            }
            // Fallback: test vertical wall quads of polygon
            float bestT = maxDist + 1.0f;
            Vec3 bestN{};
            const size_t n = zone.polygonPoints.size();
            for (size_t i = 0; i < n; ++i)
            {
                const Vec3 p0 = zone.polygonPoints[i];
                const Vec3 p1 = zone.polygonPoints[(i + 1) % n];
                const float ex = p1.x - p0.x, ey = p1.y - p0.y;
                const float denom = nDir.x * ey - nDir.y * ex;
                if (std::fabs(denom) < 1e-6f) continue;
                const float rx = p0.x - origin.x, ry = p0.y - origin.y;
                const float t = (rx * ey - ry * ex) / denom;
                const float u = (rx * nDir.y - ry * nDir.x) / denom;
                if (t >= 0.0f && t < bestT && u >= 0.0f && u <= 1.0f)
                {
                    const float z = origin.z + nDir.z * t;
                    if (z >= mins.z && z <= maxs.z)
                    {
                        bestT = t;
                        bestN = Vec3{ey, -ex, 0.0f}.Normalized();
                    }
                }
            }
            if (bestT <= maxDist)
            {
                outHit.hit = true;
                outHit.distance = bestT;
                outHit.hitPoint = origin + nDir * bestT;
                outHit.faceNormal = bestN;
                outHit.faceIndex = 6;
                return true;
            }
            return false;
        }
        default:
        {
            const auto [mins, maxs] = GetBoundingBox(zone);
            return RayIntersectAABB(origin, nDir, maxDist, mins, maxs, outHit);
        }
    }
}

void ZoneGeometry::BuildRenderSegments(
    const ZoneDefinition& zone,
    ZoneBorderStyle style,
    std::vector<BeamSegment>& dest)
{
    dest.clear();
    if (zone.shape == ZoneShape::Cylinder) { BuildCylinderSegments(zone, style, dest); return; }
    if (zone.shape == ZoneShape::Sphere) { BuildSphereSegments(zone, dest); return; }
    if (zone.shape == ZoneShape::Polygon && zone.polygonPoints.size() >= 3)
    {
        BuildPolygonSegments(zone, style, dest);
        return;
    }
    BuildBoxSegments(zone, style, dest);
}

bool ZoneGeometry::IsPointInPolygon2D(float x, float y, const std::vector<Vec3>& poly)
{
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++)
    {
        const float xi = poly[i].x, yi = poly[i].y;
        const float xj = poly[j].x, yj = poly[j].y;
        const float dy = (yj - yi) == 0.0f ? 1e-6f : (yj - yi);
        const bool intersect = ((yi > y) != (yj > y)) && (x < (xj - xi) * (y - yi) / dy + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

float ZoneGeometry::DistancePointToSegmentSq(Vec3 p, Vec3 a, Vec3 b)
{
    const float abx = b.x - a.x, aby = b.y - a.y, abz = b.z - a.z;
    const float apx = p.x - a.x, apy = p.y - a.y, apz = p.z - a.z;
    const float abLenSq = abx * abx + aby * aby + abz * abz;
    if (abLenSq <= 1e-5f) return apx * apx + apy * apy + apz * apz;
    const float t = std::clamp((apx * abx + apy * aby + apz * abz) / abLenSq, 0.0f, 1.0f);
    const float cx = a.x + abx * t - p.x;
    const float cy = a.y + aby * t - p.y;
    const float cz = a.z + abz * t - p.z;
    return cx * cx + cy * cy + cz * cz;
}

} // namespace s2m_zones
