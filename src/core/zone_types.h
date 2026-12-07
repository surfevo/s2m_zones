#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace s2m_zones
{

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }

    float LengthSq() const { return x * x + y * y + z * z; }
    float Length() const { return std::sqrt(LengthSq()); }

    float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }

    Vec3 Normalized() const
    {
        const float len = Length();
        if (len <= 1e-6f) return {0.0f, 0.0f, 0.0f};
        return {x / len, y / len, z / len};
    }

    static float DistanceSq(const Vec3& a, const Vec3& b) { return (a - b).LengthSq(); }
};

struct Angles3
{
    float pitch = 0.0f;
    float yaw = 0.0f;
    float roll = 0.0f;
};

struct ColorRGBA
{
    uint8_t r = 0;
    uint8_t g = 200;
    uint8_t b = 255;
    uint8_t a = 220;

    constexpr bool operator==(const ColorRGBA& o) const
    {
        return r == o.r && g == o.g && b == o.b && a == o.a;
    }
    constexpr bool operator!=(const ColorRGBA& o) const { return !(*this == o); }
};

struct BeamSegment
{
    Vec3 a;
    Vec3 b;
};

struct RayZoneHit
{
    bool hit = false;
    float distance = 0.0f;
    Vec3 hitPoint;
    Vec3 faceNormal;
    int faceIndex = -1; // 0:-X, 1:+X, 2:-Y, 3:+Y, 4:-Z, 5:+Z, 6:Radial/Side
};

inline int HexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline ColorRGBA ParseColorHex(std::string_view hex, uint8_t defaultAlpha = 220)
{
    while (!hex.empty() && std::isspace(static_cast<unsigned char>(hex.front()))) hex.remove_prefix(1);
    while (!hex.empty() && std::isspace(static_cast<unsigned char>(hex.back()))) hex.remove_suffix(1);
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);

    if (hex.size() == 6 || hex.size() == 8)
    {
        auto byteAt = [&](size_t idx, int& out) -> bool {
            int hi = HexNibble(hex[idx]);
            int lo = HexNibble(hex[idx + 1]);
            if (hi < 0 || lo < 0) return false;
            out = (hi << 4) | lo;
            return true;
        };
        int r = 0, g = 0, b = 0, a = defaultAlpha;
        if (byteAt(0, r) && byteAt(2, g) && byteAt(4, b))
        {
            if (hex.size() == 8) byteAt(6, a);
            return {static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), static_cast<uint8_t>(a)};
        }
    }
    return {0, 200, 255, defaultAlpha};
}

inline ColorRGBA HsvToColor(float h, float s, float v, uint8_t alpha)
{
    h = h - std::floor(h);
    const int i = static_cast<int>(std::floor(h * 6.0f));
    const float f = h * 6.0f - static_cast<float>(i);
    const float p = v * (1.0f - s);
    const float q = v * (1.0f - f * s);
    const float t = v * (1.0f - (1.0f - f) * s);
    float r = 0.0f, g = 0.0f, b = 0.0f;
    switch (i % 6)
    {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        case 5: r = v; g = p; b = q; break;
    }
    auto toByte = [](float x) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(x * 255.0f)), 0, 255));
    };
    return {toByte(r), toByte(g), toByte(b), alpha};
}

} // namespace s2m_zones
