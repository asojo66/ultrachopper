/*  Renders the artwork of the editor: a small path tracer over signed distance fields.

    Usage: ArtRenderer <output folder> [pixels per unit] [samples per pixel] [only this image] [x y width height]

    One unit is one pixel of the editor at its base size. x goes right, y down and z towards the viewer.
*/

#include "Layout.h"

#include <ArtRendererData.h>

#include <atomic>
#include <functional>
#include <thread>

namespace
{
constexpr float pi = 3.14159265f;

//==============================================================================
// Maths

struct V
{
    float x = 0, y = 0, z = 0;
    V operator+ (V o) const { return { x + o.x, y + o.y, z + o.z }; }
    V operator- (V o) const { return { x - o.x, y - o.y, z - o.z }; }
    V operator* (V o) const { return { x * o.x, y * o.y, z * o.z }; }
    V operator* (float s) const { return { x * s, y * s, z * s }; }
};

float dot (V a, V b)              { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length (V a)                { return std::sqrt (dot (a, a)); }
float length (float x, float y)   { return std::sqrt (x * x + y * y); }
V normalise (V a)                 { return a * (1.0f / std::max (1.0e-9f, length (a))); }
V mix (V a, V b, float t)         { return a + (b - a) * t; }
float mix (float a, float b, float t) { return a + (b - a) * t; }
float clamp01 (float v)           { return std::clamp (v, 0.0f, 1.0f); }
float smooth (float a, float b, float v) { const auto t = clamp01 ((v - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }

struct Random
{
    uint32_t s;
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float) (s >> 8) / 16777216.0f; }
    float centred() { return next() + next() - 1.0f; }
};

float hash (int x, int y, int z = 0)
{
    auto h = (uint32_t) x * 374761393u + (uint32_t) y * 668265263u + (uint32_t) z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 16)) * 2246822519u;
    return (float) ((h ^ (h >> 13)) & 0xffffff) / 16777216.0f;
}

float noise (float x, float y)
{
    const auto ix = (int) std::floor (x), iy = (int) std::floor (y);
    auto fx = x - (float) ix, fy = y - (float) iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    return mix (mix (hash (ix, iy), hash (ix + 1, iy), fx), mix (hash (ix, iy + 1), hash (ix + 1, iy + 1), fx), fy);
}

float fbm (float x, float y, int octaves)
{
    float sum = 0, scale = 0.5f;
    for (int i = 0; i < octaves; ++i, scale *= 0.5f, x = x * 2.03f + 17.1f, y = y * 2.03f + 9.7f)
        sum += scale * noise (x, y);
    return sum;
}

/** Distance to the nearest border between random cells: 0 on the border. */
float cells (float x, float y)
{
    const auto ix = (int) std::floor (x), iy = (int) std::floor (y);
    float first = 9, second = 9;

    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i)
        {
            const auto d = length ((float) (ix + i) + hash (ix + i, iy + j, 1) - x, (float) (iy + j) + hash (ix + i, iy + j, 2) - y);
            if (d < first) { second = first; first = d; }
            else if (d < second) second = d;
        }

    return second - first;
}

float toLinear (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); }
float toSrgb (float v)   { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow (v, 1.0f / 2.4f) - 0.055f; }

V rgb (uint32_t hex)
{
    return { toLinear ((float) (hex >> 16 & 255) / 255.0f), toLinear ((float) (hex >> 8 & 255) / 255.0f), toLinear ((float) (hex & 255) / 255.0f) };
}

//==============================================================================
// Distance fields

float sphere (V p, float r)                { return length (p) - r; }
float ellipsoid (V p, V r)
{
    const auto k0 = length (V { p.x / r.x, p.y / r.y, p.z / r.z });
    const auto k1 = length (V { p.x / (r.x * r.x), p.y / (r.y * r.y), p.z / (r.z * r.z) });
    return k0 * (k0 - 1.0f) / std::max (1.0e-6f, k1);
}
float box (V p, V half, float round)
{
    const V q { std::abs (p.x) - half.x + round, std::abs (p.y) - half.y + round, std::abs (p.z) - half.z + round };
    return length (V { std::max (q.x, 0.0f), std::max (q.y, 0.0f), std::max (q.z, 0.0f) }) + std::min (std::max ({ q.x, q.y, q.z }), 0.0f) - round;
}
float capsule (V p, V a, V b, float r)
{
    const auto pa = p - a, ba = b - a;
    return length (pa - ba * clamp01 (dot (pa, ba) / dot (ba, ba))) - r;
}
/** Around the z axis. */
float cylinder (V p, float r, float half, float round)
{
    const auto x = length (p.x, p.y) - r + round, y = std::abs (p.z) - half + round;
    return std::min (std::max (x, y), 0.0f) + length (std::max (x, 0.0f), std::max (y, 0.0f)) - round;
}
float torus (V p, float big, float small)  { return length (length (p.x, p.y) - big, p.z) - small; }
float roundedRect (float x, float y, float halfW, float halfH, float r)
{
    const auto qx = std::abs (x) - halfW + r, qy = std::abs (y) - halfH + r;
    return length (std::max (qx, 0.0f), std::max (qy, 0.0f)) + std::min (std::max (qx, qy), 0.0f) - r;
}
float hexagon (float x, float y, float r)
{
    x = std::abs (x); y = std::abs (y);
    return std::max (x * 0.8660254f + y * 0.5f, y) - r;
}
/** Five points, one of them up. */
float star (float x, float y, float r)
{
    const auto sector = 2.0f * pi / 5.0f;
    auto a = std::atan2 (x, -y);
    a = std::abs (a - sector * std::round (a / sector));
    const auto d = length (x, y), px = d * std::cos (a), py = d * std::sin (a);
    const auto ix = 0.40f * r * std::cos (sector * 0.5f), iy = 0.40f * r * std::sin (sector * 0.5f); // The inner corner
    const auto ex = ix - r, ey = iy, size = length (ex, ey);
    return ((px - r) * ey - py * ex) / size;
}
float join (float a, float b, float k)     { const auto h = std::max (k - std::abs (a - b), 0.0f) / k; return std::min (a, b) - h * h * k * 0.25f; }
float carve (float a, float b, float k)    { return -join (-a, b, k); }
V rotate (V p, float angle)                { const auto c = std::cos (angle), s = std::sin (angle); return { c * p.x + s * p.y, -s * p.x + c * p.y, p.z }; }

//==============================================================================
/** Distances to the edge of a 2D shape, negative inside. For letters and plates. */
class Shape
{
public:
    Shape (const juce::Path& path, juce::Rectangle<float> region, float resolution)
        : area (region), scale (resolution), w ((int) (region.getWidth() * resolution)), h ((int) (region.getHeight() * resolution))
    {
        juce::Image image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            g.setColour (juce::Colours::white);
            g.fillPath (path, juce::AffineTransform::translation (-region.getX(), -region.getY()).scaled (scale));
        }
        std::vector<float> in ((size_t) (w * h)), out (in.size());
        const juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readOnly);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto isInside = pixels.getPixelColour (x, y).getAlpha() > 127;
                in[index (x, y)]  = isInside ? 1.0e9f : 0.0f;
                out[index (x, y)] = isInside ? 0.0f : 1.0e9f;
            }

        transform (in);
        transform (out);
        distance.resize (in.size());

        for (size_t i = 0; i < in.size(); ++i)
            distance[i] = (std::sqrt (out[i]) - std::sqrt (in[i])) / scale;

        for (int pass = 0; pass < 8; ++pass)
            blur();
    }

    float at (float x, float y) const
    {
        const auto fx = std::clamp ((x - area.getX()) * scale - 0.5f, 0.0f, (float) w - 1.01f), fy = std::clamp ((y - area.getY()) * scale - 0.5f, 0.0f, (float) h - 1.01f);
        const auto ix = (int) fx, iy = (int) fy;
        return mix (mix (distance[index (ix, iy)], distance[index (ix + 1, iy)], fx - (float) ix),
                    mix (distance[index (ix, iy + 1)], distance[index (ix + 1, iy + 1)], fx - (float) ix), fy - (float) iy);
    }

    juce::Rectangle<float> area;

private:
    size_t index (int x, int y) const { return (size_t) (y * w + x); }

    /** Exact squared distances (Felzenszwalb and Huttenlocher). */
    void transform (std::vector<float>& f) const
    {
        const auto line = [] (std::vector<float>& v, std::vector<float>& result, std::vector<int>& hull, std::vector<float>& borders, int n)
        {
            int k = 0;
            hull[0] = 0;
            borders[0] = -1.0e20f;
            borders[1] = 1.0e20f;

            for (int q = 1; q < n; ++q)
            {
                const auto cross = [&] (int p) { return ((v[(size_t) q] + (float) q * (float) q) - (v[(size_t) p] + (float) p * (float) p)) / (2.0f * (float) (q - p)); };
                auto s = cross (hull[(size_t) k]);
                while (s <= borders[(size_t) k])
                    s = cross (hull[(size_t) --k]);
                hull[(size_t) ++k] = q;
                borders[(size_t) k] = s;
                borders[(size_t) k + 1] = 1.0e20f;
            }

            for (int q = 0, i = 0; q < n; ++q)
            {
                while (borders[(size_t) i + 1] < (float) q) ++i;
                const auto d = (float) (q - hull[(size_t) i]);
                result[(size_t) q] = d * d + v[(size_t) hull[(size_t) i]];
            }
        };

        const auto longest = (size_t) std::max (w, h) + 2;
        std::vector<float> v (longest), r (longest), borders (longest);
        std::vector<int> hull (longest);

        for (int x = 0; x < w; ++x)
        {
            for (int y = 0; y < h; ++y) v[(size_t) y] = f[index (x, y)];
            line (v, r, hull, borders, h);
            for (int y = 0; y < h; ++y) f[index (x, y)] = r[(size_t) y];
        }
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x) v[(size_t) x] = f[index (x, y)];
            line (v, r, hull, borders, w);
            for (int x = 0; x < w; ++x) f[index (x, y)] = r[(size_t) x];
        }
    }

    void blur()
    {
        auto copy = distance;
        for (int y = 1; y < h - 1; ++y)
            for (int x = 1; x < w - 1; ++x)
                copy[index (x, y)] = 0.25f * distance[index (x, y)]
                    + 0.125f * (distance[index (x - 1, y)] + distance[index (x + 1, y)] + distance[index (x, y - 1)] + distance[index (x, y + 1)])
                    + 0.0625f * (distance[index (x - 1, y - 1)] + distance[index (x + 1, y - 1)] + distance[index (x - 1, y + 1)] + distance[index (x + 1, y + 1)]);
        distance = std::move (copy);
    }

    float scale;
    int w, h;
    std::vector<float> distance;
};

//==============================================================================
// Materials

struct Surface
{
    V colour;
    float metal = 0.0f;       // 0 or 1, or a mix for dull metals.
    float roughness = 0.3f;
    float coat = 0.0f;        // A layer of clear lacquer.
    float slopeX = 0.0f, slopeY = 0.0f; // Fine relief.
    float brushed = 0.0f;     // Extra roughness across the brushing, which goes along x.
    V light;                  // Emitted.
};

using Field = std::function<float (V)>;
using Material = std::function<Surface (V)>;

/** The slope of a height map. */
template <typename Height>
void addRelief (Surface& s, V p, float step, float strength, Height&& height)
{
    const auto here = height (p.x, p.y);
    s.slopeX += (height (p.x + step, p.y) - here) / step * strength;
    s.slopeY += (height (p.x, p.y + step) - here) / step * strength;
}

Material solid (V colour, float roughness, float coat = 0.0f)
{
    return [=] (V) { Surface s; s.colour = colour; s.roughness = roughness; s.coat = coat; return s; };
}

Material metal (V colour, float roughness)
{
    return [=] (V p)
    {
        Surface s;
        s.colour = colour;
        s.metal = 1.0f;
        s.roughness = roughness + 0.05f * smooth (0.45f, 0.75f, fbm (p.x * 0.09f, p.y * 0.09f, 4)); // Faint smudges
        return s;
    };
}

const V chromeColour { 0.86f, 0.87f, 0.89f };
const Material chrome = metal (chromeColour, 0.035f);
const Material steel = metal ({ 0.62f, 0.62f, 0.63f }, 0.22f);
const Material rubber = [] (V p)
{
    Surface s;
    s.colour = V { 0.022f, 0.021f, 0.021f } * (0.8f + 0.5f * fbm (p.x * 0.7f, p.y * 0.7f, 3));
    s.roughness = 0.45f;
    return s;
};
const V ivory = rgb (0xf3e8cf);
const V flagRed = rgb (0xc01a26), flagWhite = rgb (0xf7f2e6), flagBlue = rgb (0x20336f);

Surface leather (V p, V colour, float grain)
{
    const auto height = [grain] (float x, float y)
    {
        x /= grain; y /= grain;
        const auto wx = x + 0.9f * noise (x * 0.6f, y * 0.6f), wy = y + 0.9f * noise (x * 0.6f + 31.0f, y * 0.6f);
        const auto pebble = 1.0f - std::exp (-5.0f * cells (wx, wy));
        const auto crease = std::abs (fbm (x * 0.13f, y * 0.10f, 4) - 0.47f);
        return pebble * (0.75f + 0.25f * noise (x * 0.4f, y * 0.4f)) + 0.30f * fbm (x * 2.5f, y * 2.5f, 3) - 0.35f * std::exp (-crease * 90.0f);
    };
    Surface s;
    const auto h = height (p.x, p.y);
    const auto patina = fbm (p.x * 0.006f, p.y * 0.009f, 4);
    s.colour = colour * (0.74f + 0.26f * clamp01 (h)) * (0.70f + 0.62f * patina);
    s.roughness = 0.42f;
    addRelief (s, p, 0.25f, 0.20f * grain, height);
    return s;
}

//==============================================================================
/** What polished metal sees around it: a workshop with a big window above and a warm floor. */
V environment (V d)
{
    const auto angle = std::atan2 (-d.y, d.z); // 0 is towards the viewer, positive is up.
    const V sky = mix (V { 0.86f, 0.92f, 1.0f }, V { 0.42f, 0.50f, 0.62f }, smooth (0.9f, 2.6f, angle));
    const V floor = mix (V { 0.58f, 0.44f, 0.31f }, V { 0.16f, 0.11f, 0.08f }, smooth (-0.35f, -1.7f, angle));
    const V wall { 0.115f, 0.105f, 0.105f };
    auto c = mix (mix (floor, wall, smooth (-0.42f, -0.30f, angle)), sky, smooth (0.02f, 0.13f, angle));

    // The window panes and a strip light
    const auto pane = smooth (0.42f, 0.47f, angle) * smooth (1.15f, 1.08f, angle) * (1.0f - 0.75f * smooth (0.93f, 0.97f, std::abs (std::sin (d.x * 4.2f + 0.8f))));
    c = c + V { 1.9f, 1.95f, 2.0f } * pane;
    const auto level = smooth (0.45f, 0.25f, std::abs (angle)); // Tall lamps on both sides, for the upright tubes
    c = c + V { 1.5f, 1.55f, 1.65f } * (level * smooth (-0.86f, -0.80f, d.x) * smooth (-0.42f, -0.50f, d.x));
    c = c + V { 0.75f, 0.62f, 0.50f } * (level * smooth (0.60f, 0.66f, d.x) * smooth (0.92f, 0.86f, d.x));
    c = c + V { 0.8f, 0.62f, 0.42f } * (smooth (-1.25f, -1.10f, angle) * smooth (-0.72f, -0.78f, angle));
    return c;
}

const V keyDirection = normalise ({ -0.42f, -0.72f, 0.95f });
const V keyColour { 1.12f, 1.07f, 1.0f };

struct Object
{
    Field field;
    Material material;
    juce::Rectangle<float> bounds;
};

class Scene
{
public:
    /** With a see-through ground, only its shadows are kept. */
    bool transparentGround = false;
    bool castsShadow = true; // On that ground
    float top = 40.0f;

    void add (juce::Rectangle<float> bounds, Material m, Field f) { objects.push_back ({ std::move (f), std::move (m), bounds }); }

    juce::Image render (juce::Rectangle<float> view, float scale, int samples) const
    {
        const auto w = juce::roundToInt (view.getWidth() * scale), h = juce::roundToInt (view.getHeight() * scale);
        juce::Image image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Image::BitmapData pixels (image, juce::Image::BitmapData::writeOnly);
        constexpr int tile = 16;
        const auto columns = (w + tile - 1) / tile, rows = (h + tile - 1) / tile;
        std::atomic<int> next { 0 };

        const auto work = [&]
        {
            Nearby near;

            for (int t = next++; t < columns * rows; t = next++)
            {
                const auto x0 = t % columns * tile, y0 = t / columns * tile;
                const juce::Rectangle<float> area (view.getX() + (float) x0 / scale, view.getY() + (float) y0 / scale, tile / scale, tile / scale);
                near = {};

                for (const auto& o : objects)
                {
                    if (o.bounds.intersects (area.expanded (16.0f)))  near.touching.push_back (&o);
                    if (o.bounds.intersects (area.expanded (34.0f)))  near.reflected.push_back (&o);
                    // Only a stray smudge of the tall things in the header would reach the screen.
                    if (! transparentGround && area.getY() >= (float) layout::screen.getY() - 1.0f && o.bounds.getCentreY() < (float) layout::chain.getBottom())
                        continue;

                    if (o.bounds.intersects (area.withLeft (area.getX() - 65.0f).withTop (area.getY() - 90.0f).expanded (4.0f)))  near.shading.push_back (&o);
                }

                for (int y = y0; y < std::min (h, y0 + tile); ++y)
                    for (int x = x0; x < std::min (w, x0 + tile); ++x)
                    {
                        Random random { (uint32_t) (y * w + x) * 2654435761u + 12345u };
                        for (int i = 0; i < 4; ++i) random.next();
                        V sum;
                        float alpha = 0.0f;

                        for (int i = 0; i < samples; ++i)
                        {
                            const V from { view.getX() + ((float) x + random.next()) / scale, view.getY() + ((float) y + random.next()) / scale, top };
                            auto a = 1.0f;
                            auto c = trace (near, from, { 0, 0, -1 }, random, 0, a);
                            // Limits the sparkles that a few samples cannot average out.
                            c = { std::min (c.x, 4.0f), std::min (c.y, 4.0f), std::min (c.z, 4.0f) };
                            sum = sum + toneMap (c) * a;
                            alpha += a;
                        }

                        const auto byte = [] (float v) { return (juce::uint8) juce::roundToInt (255.0f * clamp01 (v)); };
                        const auto colour = sum * (1.0f / std::max (1.0e-6f, alpha));
                        pixels.setPixelColour (x, y, juce::Colour (byte (toSrgb (colour.x)), byte (toSrgb (colour.y)), byte (toSrgb (colour.z)), byte (alpha / (float) samples)));
                    }
            }
        };

        std::vector<std::thread> threads;
        for (unsigned i = 0; i < std::max (3u, std::thread::hardware_concurrency()) - 2; ++i) threads.emplace_back (work);
        for (auto& t : threads) t.join();
        return image;
    }

private:
    using Near = std::vector<const Object*>;

    /** The only objects that can matter to a tile of the image, for each kind of ray. */
    struct Nearby
    {
        Near touching, reflected, shading; // Seen directly, in reflections, or on the way to the lamp.
    };

    static V toneMap (V c)
    {
        const auto f = [] (float v) { return v < 0.72f ? v : 0.72f + 0.28f * (1.0f - std::exp (-(v - 0.72f) / 0.5f)); };
        return { f (c.x), f (c.y), f (c.z) };
    }

    static float distance (const Near& near, V p, const Object** closest = nullptr)
    {
        auto best = 1.0e9f;

        for (const auto* o : near)
        {
            const auto& b = o->bounds;
            const auto outside = std::max ({ b.getX() - p.x, p.x - b.getRight(), b.getY() - p.y, p.y - b.getBottom() });

            if (outside > best)
                continue;

            if (const auto d = o->field (p); d < best)
            {
                best = d;
                if (closest != nullptr) *closest = o;
            }
        }

        return best;
    }

    bool march (const Near& near, V from, V direction, float limit, float& t) const
    {
        for (int i = 0; i < 160 && t < limit; ++i)
        {
            const auto p = from + direction * t;
            if (p.z > top + 1.0f) return false;
            const auto d = distance (near, p);
            if (d < 0.015f) return true;
            t += d * 0.8f;
        }

        return false;
    }

    V trace (const Nearby& all, V from, V direction, Random& random, int depth, float& alpha) const
    {
        const auto& near = depth == 0 ? all.touching : all.reflected;
        auto t = depth == 0 ? 0.0f : 0.25f;

        if (! march (near, from, direction, depth == 0 ? 400.0f : 32.0f, t))
        {
            alpha = depth == 0 && transparentGround ? 0.0f : 1.0f;
            return environment (direction);
        }

        const auto p = from + direction * t;
        const Object* object = nullptr;
        distance (near, p, &object);

        constexpr float e = 0.06f;
        auto n = normalise ({ distance (near, p + V { e, 0, 0 }) - distance (near, p - V { e, 0, 0 }),
                              distance (near, p + V { 0, e, 0 }) - distance (near, p - V { 0, e, 0 }),
                              distance (near, p + V { 0, 0, e }) - distance (near, p - V { 0, 0, e }) });
        const auto flat = n;
        const auto s = object->material (p);
        n = normalise (n - V { s.slopeX, s.slopeY, 0.0f });

        // How open the surroundings are, and whether the lamp is visible. The jitter makes shadows soft.
        auto open = 1.0f;
        for (const auto reach : { 1.0f, 3.0f, 7.0f, 14.0f })
            open -= std::max (0.0f, reach - distance (near, p + flat * reach)) / reach * 0.23f;
        open = std::max (0.05f, open);

        const auto lamp = normalise (keyDirection + V { random.centred(), random.centred(), random.centred() } * 0.16f);
        auto lit = std::max (0.0f, dot (n, lamp));
        auto shadowDistance = 0.3f;

        if (lit > 0.0f && dot (flat, lamp) > 0.0f && march (all.shading, p + flat * 0.05f, lamp, 130.0f, shadowDistance))
            lit = 0.0f;

        if (depth == 0 && transparentGround && object == near.front())
        {
            const auto facing = std::max (0.0f, dot (flat, keyDirection));
            const auto light = ((lit > 0.0f ? facing : 0.0f) + 0.35f * open) / (facing + 0.35f);
            alpha = castsShadow ? clamp01 (0.94f - light) * 0.9f : 0.0f; // Nothing at all where the ground is clear
            return {};
        }

        const auto ambient = V { 0.40f, 0.42f, 0.46f } * (open * (0.62f + 0.38f * n.z));
        auto result = s.colour * (keyColour * lit + ambient) * (1.0f - s.metal) + s.light;

        const auto reflect = [&] (float roughness, float brushed)
        {
            const auto r = roughness * 0.9f;
            const auto m = normalise (n + V { random.centred() * r, random.centred() * (r + brushed), random.centred() * r });
            auto d = direction - m * (2.0f * dot (direction, m));
            if (dot (d, flat) < 0.02f) d = normalise (d + flat * (0.04f - dot (d, flat)));
            if (depth >= 1) return environment (d) * open;
            auto ignored = 1.0f;
            return trace (all, p + flat * 0.05f, d, random, depth + 1, ignored);
        };
        const auto fresnel = std::pow (clamp01 (1.0f + dot (direction, n)), 5.0f);
        const auto highlight = [&] (float roughness)
        {
            const auto half = normalise (lamp - direction);
            const auto a = std::max (0.03f, roughness * roughness), c = std::max (0.0f, dot (n, half));
            const auto k = c * c * (a * a - 1.0f) + 1.0f;
            return lit > 0.0f ? std::min (6.0f, a * a / (pi * k * k)) : 0.0f;
        };

        if (s.metal > 0.0f)
            result = result + reflect (s.roughness, s.brushed) * mix (s.colour, V { 1, 1, 1 }, fresnel) * s.metal
                            + keyColour * s.colour * (highlight (s.roughness + s.brushed) * 0.12f * s.metal);
        else if (s.coat <= 0.0f)
        {
            const auto shine = 0.04f + 0.96f * fresnel;
            result = result * (1.0f - shine) + reflect (s.roughness, 0.0f) * (shine * (1.0f - 0.6f * s.roughness)) + keyColour * (highlight (s.roughness) * 0.04f);
        }

        if (s.coat > 0.0f)
        {
            const auto shine = (0.04f + 0.96f * fresnel) * s.coat;
            result = result * (1.0f - shine) + reflect (0.11f, 0.0f) * shine + keyColour * (highlight (0.12f) * 0.03f * s.coat);
        }

        return result;
    }

    std::vector<Object> objects;
};

//==============================================================================
// Parts

juce::Rectangle<float> around (float x, float y, float r) { return { x - r, y - r, 2 * r, 2 * r }; }

/** A round-headed bolt with a hexagonal socket. */
void addBolt (Scene& scene, float x, float y, float z, float r)
{
    const auto turn = hash ((int) x, (int) y) * 3.0f;
    scene.add (around (x, y, r + 2.0f), steel, [=] (V p) { return cylinder (p - V { x, y, z }, r * 1.28f, 0.7f, 0.3f); });
    scene.add (around (x, y, r + 1.0f), chrome, [=] (V p)
    {
        const auto q = rotate (p - V { x, y, z }, turn);
        const auto dome = std::max (cylinder (q - V { 0, 0, r * 0.3f }, r, r * 0.55f, r * 0.3f), sphere (q + V { 0, 0, r * 0.9f }, r * 1.85f));
        return std::max (dome, -std::max (hexagon (q.x, q.y, r * 0.48f), r * 0.1f - q.z));
    });
}

/** A chrome half-round frame around an area. */
void addBezel (Scene& scene, juce::Rectangle<float> inside, float thickness, float corner)
{
    const auto c = inside.getCentre();
    const auto r = thickness * 0.5f;
    scene.add (inside.expanded (thickness + 1.0f), chrome, [=] (V p)
    {
        const auto d = roundedRect (p.x - c.x, p.y - c.y, inside.getWidth() * 0.5f + r, inside.getHeight() * 0.5f + r, corner);
        return length (d, (p.z - 2.0f) * 0.7f) - r;
    });
}

/** Points along a curve, joined by round tubes. */
Field tube (std::vector<V> points, float radius)
{
    return [points = std::move (points), radius] (V p)
    {
        auto d = 1.0e9f;
        for (size_t i = 1; i < points.size(); ++i)
            d = std::min (d, capsule (p, points[i - 1], points[i], radius));
        return d;
    };
}

void addCurve (std::vector<V>& points, V a, V b, V c, V d, int steps)
{
    for (int i = points.empty() ? 0 : 1; i <= steps; ++i)
    {
        const auto t = (float) i / (float) steps, u = 1.0f - t;
        points.push_back (a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t));
    }
}

juce::Rectangle<float> getBounds (const std::vector<V>& points, float margin)
{
    juce::Rectangle<float> r (points[0].x, points[0].y, 0, 0);
    for (const auto& p : points) r = r.getUnion ({ p.x - 0.01f, p.y - 0.01f, 0.02f, 0.02f });
    return r.expanded (margin);
}

float getTankHeight (float y) { const auto t = (y - 104.0f) / 120.0f; return 24.0f * (1.0f - t * t); }

//==============================================================================
juce::Path createFlames (juce::Rectangle<float> r, int numLicks)
{
    constexpr float tips[] { 0.78f, 1.0f, 0.66f, 0.92f, 0.72f, 0.97f };
    constexpr float gaps[] { 0.34f, 0.10f, 0.42f, 0.16f, 0.36f, 0.12f };
    const auto step = r.getHeight() / (float) numLicks;
    juce::Path p;
    p.startNewSubPath (r.getTopLeft());
    auto from = r.getTopLeft();

    for (int i = 0; i < numLicks; ++i)
    {
        const auto y = r.getY() + (float) i * step;
        const juce::Point<float> tip { r.getX() + r.getWidth() * tips[i % 6], y + step * (i % 2 == 0 ? 0.12f : 0.42f) };
        const auto isLast = i == numLicks - 1;
        const juce::Point<float> gap { isLast ? r.getX() : r.getX() + r.getWidth() * gaps[i % 6], y + step * (isLast ? 1.0f : 0.86f) };
        const auto reach = tip.x - from.x;
        p.cubicTo (from.x + reach * 0.30f, y - step * 0.28f, from.x + reach * 0.52f, y + step * 0.72f, tip.x, tip.y);
        p.cubicTo (from.x + reach * 0.62f, y + step * 1.12f, gap.x + (tip.x - gap.x) * 0.34f, y + step * 0.52f, gap.x, gap.y);

        if (! isLast)
        {
            const juce::Point<float> next { gap.x + step * 0.10f, y + step * 1.10f };
            p.cubicTo (gap.x - step * 0.30f, gap.y + step * 0.04f, gap.x - step * 0.26f, next.y + step * 0.02f, next.x, next.y);
            from = next;
        }
    }

    p.closeSubPath();
    return p;
}

/** Old Glory in the wind, with the union towards the front, as on the right side of any vehicle. */
void paintFlag (juce::Graphics& g, juce::Rectangle<float> area)
{
    const auto wave = [] (float x) { return 7.0f * std::sin (x * 0.021f + 0.6f) + 3.0f * std::sin (x * 0.047f + 2.0f); };
    const auto stripe = (area.getHeight() + 24.0f) / 13.0f;
    const auto top = area.getY() - 12.0f;
    const auto band = [&] (float from, float to, float y0, float y1)
    {
        juce::Path p;
        p.startNewSubPath (from, y0 + wave (from));
        for (auto x = from; x < to; x += 4.0f) p.lineTo (x, y0 + wave (x));
        p.lineTo (to, y0 + wave (to));
        p.lineTo (to, y1 + wave (to));
        for (auto x = to; x > from; x -= 4.0f) p.lineTo (x, y1 + wave (x));
        p.lineTo (from, y1 + wave (from));
        p.closeSubPath();
        return p;
    };

    g.fillAll (juce::Colour (0xfff7f2e6));
    g.setColour (juce::Colour (0xffc01a26));

    for (int i = 0; i < 13; i += 2)
        g.fillPath (band (area.getX() - 5.0f, area.getRight() + 5.0f, top + (float) i * stripe, top + (float) (i + 1) * stripe));

    const auto left = area.getX() + 742.0f, unionHeight = stripe * 7.0f;
    g.setColour (juce::Colour (0xff20336f));
    g.fillPath (band (left, area.getRight() + 5.0f, top - 6.0f, top + unionHeight));
    g.setColour (juce::Colour (0xfff7f2e6));
    const auto stepX = (area.getRight() - left) / 12.0f, stepY = unionHeight / 10.0f;

    for (int row = 0; row < 9; ++row)
        for (int column = row % 2; column < 11; column += 2)
        {
            const auto x = left + (float) (column + 1) * stepX;
            juce::Path s;
            s.addStar ({ x, top + (float) (row + 1) * stepY + wave (x) }, 5, 2.6f, 6.4f, 0.0f);
            g.fillPath (s);
        }

    // The folds: light where the cloth rises, shade where it falls.
    for (float x = area.getX(); x < area.getRight(); x += 1.0f)
    {
        const auto slope = (wave (x + 2.0f) - wave (x - 2.0f)) / 4.0f;
        g.setColour (slope < 0.0f ? juce::Colours::white.withAlpha (juce::jmin (0.35f, -slope * 1.3f)) : juce::Colour (0xff0c0618).withAlpha (juce::jmin (0.55f, slope * 2.0f)));
        g.fillRect (x, area.getY(), 1.0f, area.getHeight());
    }
}

/** The airbrushed artwork that goes under the lacquer of the tank. */
juce::Image paintTank (float scale)
{
    const auto area = layout::header.toFloat();
    juce::Image image (juce::Image::RGB, (int) (area.getWidth() * scale), (int) (area.getHeight() * scale), true, juce::SoftwareImageType());
    juce::Graphics g (image);
    g.addTransform (juce::AffineTransform::scale (scale));
    paintFlag (g, area);

    const auto r = area.withWidth (area.getWidth() * 0.66f).withTrimmedBottom (8.0f).translated (-8.0f, 0.0f);
    const auto outer = createFlames (r, 5);

    for (int i = 6; i > 0; --i) // A soft shadow, as from an airbrush
    {
        g.setColour (juce::Colour (0xff3a0000).withAlpha (0.10f));
        g.strokePath (outer, juce::PathStrokeType ((float) i * 2.4f), juce::AffineTransform::translation (2.0f, 3.0f));
    }

    auto fire = juce::ColourGradient::horizontal (juce::Colour (0xffffb51c), r.getX(), juce::Colour (0xffd81c06), r.getRight());
    fire.addColour (0.25, juce::Colour (0xffff8c0e));
    fire.addColour (0.55, juce::Colour (0xfff24a08));
    g.setGradientFill (fire);
    g.fillPath (outer);

    const auto inner = createFlames (r.withTrimmedRight (r.getWidth() * 0.3f), 5);
    g.setGradientFill (juce::ColourGradient::horizontal (juce::Colour (0xd0ffe27a), r.getX(), juce::Colour (0x00ffd040), r.getX() + r.getWidth() * 0.62f));
    g.fillPath (inner);
    g.setColour (juce::Colour (0xffd8f0ff));
    g.strokePath (outer, juce::PathStrokeType (1.3f));
    return image;
}

juce::Font displayFont (float height)
{
    static const auto face = juce::Typeface::createSystemTypefaceFor (ArtRendererData::NewRockerRegular_ttf, ArtRendererData::NewRockerRegular_ttfSize);
    return juce::Font (juce::FontOptions (face).withHeight (height));
}

juce::Path createText (const juce::String& text, float height, juce::Rectangle<float> fitInto)
{
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText (displayFont (height), text, 0.0f, 0.0f);
    juce::Path p;
    glyphs.createPath (p);

    if (fitInto.getWidth() > 0.0f)
        p.applyTransform (p.getTransformToScaleToFit (fitInto, false));
    else
        p.applyTransform (juce::AffineTransform::translation (fitInto.getX(), fitInto.getY()));

    return p;
}

//==============================================================================
void addTank (Scene& scene)
{
    const auto area = layout::header.toFloat();
    auto art = std::make_shared<juce::Image> (paintTank (3.0f));
    auto pixels = std::make_shared<juce::Image::BitmapData> (*art, juce::Image::BitmapData::readOnly);

    scene.add (area.expanded (30.0f, 0.0f).withTop (-30.0f),
        [art, pixels] (V p)
        {
            const auto c = pixels->getPixelColour (std::clamp ((int) (p.x * 3.0f), 0, art->getWidth() - 1), std::clamp ((int) (p.y * 3.0f), 0, art->getHeight() - 1));
            Surface s;
            s.colour = V { toLinear (c.getFloatRed()), toLinear (c.getFloatGreen()), toLinear (c.getFloatBlue()) };
            // Metal flake: tiny mirrors at random angles
            const auto fx = (int) std::floor (p.x * 2.2f), fy = (int) std::floor (p.y * 2.2f);
            s.colour = s.colour * (0.85f + 0.55f * std::pow (hash (fx, fy, 5), 6.0f));
            s.roughness = 0.35f;
            s.coat = 1.0f;
            return s;
        },
        [] (V p) { return std::max ((p.z - getTankHeight (p.y)) * 0.85f, p.y - (float) layout::header.getBottom() + 2.0f); });

    // The name: chiselled chrome on a black plate with an orange edge.
    const auto path = createText ("UltraChopper", 100.0f, { 26.0f, 18.0f, 552.0f, 118.0f });
    const juce::Rectangle<float> region { 8.0f, 0.0f, 590.0f, 156.0f };
    auto letters = std::make_shared<Shape> (path, region, 6.0f);
    const auto plate = [letters] (float grow, float height)
    {
        return [=] (V p)
        {
            const auto d = letters->at (p.x, p.y) - grow, z = p.z - getTankHeight (p.y) - height;
            return (std::min (std::max (d, z), 0.0f) + length (std::max (d, 0.0f), std::max (z, 0.0f)) - 0.5f) * 0.8f;
        };
    };
    scene.add (region, solid ({ 0.012f, 0.011f, 0.012f }, 0.2f, 1.0f), plate (6.0f, 1.0f));
    scene.add (region, solid (rgb (0xff6a0c), 0.3f, 1.0f), plate (3.6f, 2.0f));
    scene.add (region, solid ({ 0.012f, 0.011f, 0.012f }, 0.2f, 1.0f), plate (1.9f, 2.8f));
    scene.add (region, chrome, [letters] (V p)
    {
        const auto d = letters->at (p.x, p.y);
        constexpr float slope = 0.62f;
        const auto rise = std::min (std::max (-d, 0.0f), 7.0f) * slope;
        return std::max (d, (p.z - getTankHeight (p.y) - 3.6f - rise) / std::sqrt (1.0f + slope * slope)) * 0.8f;
    });
}

void addHandlebars (Scene& scene)
{
    const auto c = layout::gaugeCentre;
    const auto bottom = (float) layout::header.getBottom();

    for (const auto side : { -1.0f, 1.0f })
    {
        const auto at = [&] (float x, float y, float z) { return V { c.x + side * x, y, z }; };
        const auto gripStart = at (152, 21, 46), gripEnd = at (202, 33, 46);
        std::vector<V> bar;
        addCurve (bar, at (18, bottom - 10, 34), at (70, bottom + 2, 34), at (112, bottom - 14, 36), at (116, bottom - 48, 40), 14);
        addCurve (bar, at (116, bottom - 48, 40), at (120, 60, 44), at (104, 12, 46), gripStart, 14);
        bar.push_back (gripEnd);
        scene.add (getBounds (bar, 9.0f), chrome, tube (bar, 6.2f));

        const auto axis = normalise (gripEnd - gripStart);
        scene.add (getBounds ({ gripStart, gripEnd }, 13.0f), rubber, [=] (V p)
        {
            const auto along = dot (p - gripStart, axis);
            return (capsule (p, gripStart + axis * 4.0f, gripEnd, 8.8f) - 0.9f * smooth (-0.3f, 0.5f, std::sin (along * 1.15f))) * 0.7f;
        });
        const auto cap = gripEnd + axis * 9.0f;
        scene.add (around (cap.x, cap.y, 11.0f), chrome, [=] (V p) { return ellipsoid (p - cap, { 6.5f, 8.8f, 8.8f }); });
        const auto clamp = at (116, bottom - 48, 40);
        scene.add (around (clamp.x, clamp.y, 12.0f), steel, [=] (V p) { return box (p - clamp, { 8.6f, 5.0f, 8.6f }, 1.6f); });

        for (int i = 0; i < 11; ++i) // Tassels
        {
            const auto k = (float) i;
            const auto start = cap + V { side * ((float) (i % 3) - 1.0f) * 1.6f, 4.0f, -2.0f - (float) (i % 4) };
            std::vector<V> strand;
            const auto end = V { start.x - side * (k * 3.6f - 16.0f), 104.0f + (float) ((i * 7) % 5) * 6.0f, 33.0f - (float) (i % 3) * 2.0f };
            addCurve (strand, start, start + V { side * (2.0f + k * 0.6f), 26, 0 }, end + V { side * (k * 1.8f - 9.0f), -26, 4 }, end, 9);
            scene.add (getBounds (strand, 3.0f), solid (i % 3 == 0 ? flagRed : i % 3 == 1 ? flagWhite : flagBlue, 0.25f, 0.6f), tube (strand, 1.35f));
        }
    }
}

void addGauge (Scene& scene)
{
    const auto c = layout::gaugeCentre;
    const auto r = layout::gaugeRadius;
    scene.add (around (c.x, c.y, r + 2.0f), chrome, [=] (V p)
    {
        const auto q = p - V { c.x, c.y, 0 };
        const auto body = cylinder (q - V { 0, 0, 25.0f }, r * 0.99f, 24.0f, 3.0f);
        const auto rim = torus (q - V { 0, 0, 50.0f }, r * 0.925f, r * 0.075f);
        return std::max (join (body, rim, 3.0f), -cylinder (q - V { 0, 0, 58.0f }, r * 0.86f, 14.0f, 0.5f));
    });
    scene.add (around (c.x, c.y, r), [=] (V p)
    {
        Surface s;
        const auto d = length (p.x - c.x, p.y - c.y) / r;
        s.colour = ivory * (1.0f - 0.18f * smooth (0.5f, 0.88f, d)) * (0.97f + 0.06f * fbm (p.x * 0.15f, p.y * 0.15f, 4));
        s.roughness = 0.4f;
        return s;
    },
    [=] (V p) { return cylinder (p - V { c.x, c.y, 34.0f }, r * 0.88f, 11.5f, 0.2f); });
}

const Material bone = [] (V p)
{
    const auto q = (p - V { layout::skullCentre.x, layout::skullCentre.y, 0 }) * (1.0f / layout::skullScale);
    const V m { std::abs (q.x), q.y, 0 };
    Surface s;
    const auto stains = fbm (p.x * 0.07f, p.y * 0.07f, 5);
    s.colour = mix (rgb (0xf6ecd2), rgb (0xb08f5c), smooth (0.42f, 0.72f, stains)) * (0.9f + 0.12f * noise (p.x * 1.3f, p.y * 1.3f));
    // Grime deep in the sockets and between the teeth
    const auto eye = rotate (m - V { 0.36f, 0.13f, 0 }, -0.30f), nose = rotate (m - V { 0.075f, 0.44f, 0 }, 0.22f);
    s.colour = s.colour * mix (0.03f, 1.0f, smooth (0.72f, 1.04f, length (eye.x / 0.27f, eye.y / 0.215f)))
                        * mix (0.05f, 1.0f, smooth (0.6f, 1.05f, length (nose.x / 0.085f, nose.y / 0.18f)));
    s.roughness = 0.38f;
    addRelief (s, p, 0.3f, 0.9f, [] (float x, float y)
    {
        const auto crack = std::abs (fbm (x * 0.035f + 3.0f, y * 0.05f, 5) - 0.47f);
        return 0.25f * fbm (x * 0.9f, y * 0.9f, 3) - 0.9f * smooth (0.004f, 0.0f, crack) * smooth (0.5f, 0.7f, noise (x * 0.04f + 7.0f, y * 0.04f));
    });
    return s;
};

/** Seen from the front, 2 units wide, with y down and z towards the viewer. */
float skull (V p)
{
    const V m { std::abs (p.x), p.y, p.z };
    auto d = ellipsoid (p - V { 0, -0.38f, -0.05f }, { 0.94f, 0.90f, 1.0f });
    d = join (d, ellipsoid (p - V { 0, 0.22f, 0.22f }, { 0.66f, 0.58f, 0.62f }), 0.28f);
    d = join (d, ellipsoid (m - V { 0.60f, 0.24f, 0.36f }, { 0.23f, 0.15f, 0.34f }), 0.16f);                  // Cheekbones
    d = join (d, capsule (m, { 0.10f, 0.0f, 0.88f }, { 0.66f, -0.24f, 0.58f }, 0.10f), 0.13f);                // Brow
    d = join (d, box (p - V { 0, 0.66f, 0.40f }, { 0.36f, 0.20f, 0.36f }, 0.16f), 0.14f);                     // Upper jaw
    d = join (d, capsule (m, { 0.62f, 0.36f, 0.08f }, { 0.47f, 0.98f, 0.22f }, 0.12f), 0.08f);                // Lower jaw
    d = join (d, box (p - V { 0, 1.10f, 0.38f }, { 0.42f, 0.16f, 0.34f }, 0.14f), 0.12f);
    d = carve (d, ellipsoid (m - V { 1.02f, 0.02f, 0.30f }, { 0.20f, 0.34f, 0.44f }), 0.16f);                 // Temples
    d = carve (d, ellipsoid (rotate (m - V { 0.36f, 0.13f, 0.88f }, -0.30f), { 0.27f, 0.215f, 0.50f }), 0.06f); // Eyes
    d = carve (d, ellipsoid (rotate (m - V { 0.075f, 0.44f, 0.90f }, 0.22f), { 0.085f, 0.18f, 0.34f }), 0.04f); // Nose
    d = carve (d, box (p - V { 0, 0.89f, 0.74f }, { 0.35f, 0.12f, 0.24f }, 0.05f), 0.03f);                    // Mouth

    for (int i = 0; i < 4; ++i)
    {
        const auto x = 0.055f + 0.103f * (float) i, z = 0.72f - x * x * 0.75f;
        d = std::min (d, ellipsoid (m - V { x, 0.82f, z }, { 0.054f, 0.115f, 0.07f }));
        d = std::min (d, ellipsoid (m - V { x * 0.97f, 1.0f, z - 0.02f }, { 0.050f, 0.095f, 0.07f }));
    }

    return d;
}

void addSkull (Scene& scene)
{
    const auto c = layout::skullCentre;
    const auto k = layout::skullScale;

    for (const auto angle : { 0.95f, -0.95f })
    {
        const auto place = [=] (V p) { return rotate (p - V { c.x, c.y + 4.0f, 34.0f }, angle); };
        scene.add (around (c.x, c.y, 78.0f), steel, [=] (V p)
        {
            const auto q = place (p);
            const auto beam = std::max (box (q, { 6.5f, 52.0f, 4.0f }, 1.2f), -box (q - V { 0, 0, 5.0f }, { 3.2f, 36.0f, 2.6f }, 1.0f));
            const auto end = q - V { 0, 55.0f, 0 };
            return std::max (join (beam, cylinder (end, 14.0f, 5.5f, 1.4f), 4.0f), -cylinder (end, 8.2f, 20.0f, 0.1f));
        });
        scene.add (around (c.x, c.y, 82.0f), chrome, [=] (V p)
        {
            const auto q = place (p) - V { 0, -57.0f, 0 };
            const V along { q.x, q.z, q.y };
            auto d = cylinder (along, 15.5f, 12.0f, 1.2f);
            for (const auto y : { -8.0f, -4.4f, -0.8f })
                d = std::max (d, -(length (length (q.x, q.z) - 15.8f, q.y - y) - 1.0f));
            return d;
        });
    }

    scene.add (around (c.x, c.y, k * 1.42f), bone, [=] (V p) { return skull ((p - V { c.x, c.y, 48.0f }) * (1.0f / k)) * k * 0.75f; });

    // A bandana of stars and stripes
    const auto place = [=] (V p) { return (p - V { c.x, c.y, 48.0f }) * (1.0f / k); };
    const auto head = [] (V q)
    {
        const auto folds = 0.012f * std::sin (q.x * 9.0f + q.y * 5.0f + 2.0f * noise (q.x * 3.0f, q.y * 3.0f));
        return ellipsoid (q - V { 0, -0.38f, -0.05f }, { 0.985f, 0.95f, 1.05f }) + folds;
    };
    const auto edge = [] (V q) { return q.y + 0.42f + 0.10f * q.x * q.x; };
    const auto cloth = [] (Surface s, V p)
    {
        s.roughness = 0.75f;
        addRelief (s, p, 0.2f, 0.25f, [] (float x, float y) { return std::sin (x * 4.0f) * std::sin (y * 4.0f); });
        return s;
    };
    scene.add (around (c.x, c.y, k * 1.45f), [=] (V p)
    {
        const auto q = place (p);
        const auto row = std::round (q.y / 0.17f);
        const auto shift = (int) row % 2 == 0 ? 0.0f : 0.15f;
        const auto x = q.x - shift - 0.30f * std::round ((q.x - shift) / 0.30f), y = q.y - 0.17f * row;
        Surface s;
        s.colour = mix (flagWhite, flagBlue, smooth (-0.008f, 0.008f, star (x, y, 0.082f)));
        return cloth (s, p);
    },
    [=] (V p) { const auto q = place (p); return std::max (head (q), edge (q)) * k * 0.7f; });
    scene.add (around (c.x, c.y, k * 1.45f), [=] (V p)
    {
        const auto q = place (p);
        Surface s;
        s.colour = mix (flagRed, flagWhite, smooth (-0.12f, 0.12f, std::sin ((q.x + q.y * 0.6f) * 21.0f)));
        return cloth (s, p);
    },
    [=] (V p)
    {
        const auto q = place (p);
        auto d = length (head (q), edge (q)) - 0.075f;
        d = std::min (d, ellipsoid (q - V { 0.98f, -0.47f, 0.25f }, { 0.13f, 0.12f, 0.13f }));                               // Knot
        d = std::min (d, ellipsoid (rotate (q - V { 1.08f, -0.20f, 0.22f }, 1.25f), { 0.27f, 0.085f, 0.05f }));              // Tails
        d = std::min (d, ellipsoid (rotate (q - V { 1.20f, -0.33f, 0.20f }, 0.55f), { 0.24f, 0.075f, 0.05f }));
        return d * k * 0.7f;
    });
}

/** A bald eagle landing on the headlight. */
void addEagle (Scene& scene)
{
    const auto c = layout::eagleCentre;
    constexpr float k = 0.80f, z = 58.0f;
    const auto place = [=] (V p) { return (p - V { c.x, c.y, z }) * (1.0f / k); };
    const auto brown = rgb (0x5a3517), tan = rgb (0xa87440), yellow = rgb (0xf5a80e);

    const auto addFeather = [&] (V base, float angle, float size, float width, V colour, V edgeColour)
    {
        const V tip { base.x + std::cos (angle) * size, base.y + std::sin (angle) * size, base.z };
        const auto bounds = getBounds ({ { c.x + base.x * k, c.y + base.y * k, 0 }, { c.x + tip.x * k, c.y + tip.y * k, 0 } }, width * k * 0.6f + 1.5f);
        const auto along = [=] (V p) { return rotate (place (p) - base, angle); };

        scene.add (bounds, [=] (V p)
        {
            const auto q = along (p);
            const auto side = std::abs (q.y) / (width * 0.5f), end = q.x / size;
            Surface s;
            s.colour = mix (colour, edgeColour, smooth (0.45f, 0.95f, std::max (side, (end - 0.55f) * 2.1f))) * (0.85f + 0.3f * noise (q.x * 0.5f, q.y * 2.0f));
            s.colour = mix (edgeColour, s.colour, smooth (0.4f, 0.9f, std::abs (q.y))); // The shaft
            s.roughness = 0.5f;
            const auto barbs = std::cos ((q.x - std::abs (q.y) * 1.3f) * 2.2f) * 0.10f;
            s.slopeX = barbs * std::cos (angle);
            s.slopeY = barbs * std::sin (angle);
            return s;
        },
        [=] (V p)
        {
            const auto q = along (p);
            const auto t = clamp01 (q.x / size);
            const auto half = width * 0.5f * std::pow (std::max (0.0f, 1.0f - std::pow (std::abs (t * 1.75f - 0.75f), 3.2f)), 0.5f);
            const auto outline = std::max (std::abs (q.y) - half, std::max (-q.x, q.x - size));
            const auto roof = std::abs (q.z + std::abs (q.y) * 0.22f + t * t * 2.0f) - 0.55f;
            return (length (std::max (outline, 0.0f), std::max (roof, 0.0f)) + std::min (std::max (outline, roof), 0.0f) - 0.35f) * k * 0.6f;
        });
    };

    for (const auto side : { 1.0f, -1.0f })
    {
        const auto feather = [&] (float x, float y, float height, float degrees, float size, float width, V colour, V edge)
        {
            const auto a = degrees * pi / 180.0f;
            addFeather ({ side * x, y, height }, side > 0.0f ? a : pi - a, size, width, colour, edge);
        };

        for (int i = 0; i < 10; ++i)    // Primaries
        {
            const auto t = (float) i / 9.0f;
            feather (76.0f - 14.0f * t, -34.0f + 5.0f * t, 2.0f + 3.0f * t, mix (-20.0f, 68.0f, t), 62.0f - 16.0f * t, 10.5f, brown * 0.55f, brown);
        }
        for (int i = 0; i < 9; ++i)     // Secondaries
        {
            const auto t = (float) i / 8.0f;
            feather (62.0f - 50.0f * t, -27.0f + 25.0f * t, 5.5f + 2.0f * t, mix (72.0f, 98.0f, t), 42.0f - 10.0f * t, 11.0f, brown * 0.75f, tan);
        }
        for (int i = 0; i < 12; ++i)    // Coverts, in two rows
        {
            const auto t = (float) i / 11.0f;
            feather (80.0f - 68.0f * t, -36.0f + 26.0f * t + 7.0f * std::sin (t * pi), 9.0f, mix (-8.0f, 98.0f, std::pow (t, 0.6f)), 27.0f, 10.5f, brown, tan);
        }
        for (int i = 0; i < 12; ++i)
        {
            const auto t = (float) i / 11.0f;
            feather (78.0f - 66.0f * t, -38.0f + 24.0f * t, 11.5f, mix (0.0f, 96.0f, std::pow (t, 0.6f)), 15.0f, 9.0f, brown * 1.2f, tan * 1.15f);
        }

        const std::vector<V> arm { { side * 10.0f, -13.0f, 11.0f }, { side * 42.0f, -29.0f, 12.0f }, { side * 80.0f, -39.0f, 10.0f } };
        scene.add ({ c.x - 90 * k, c.y - 50 * k, 180 * k, 60 * k }, solid (brown, 0.5f), [=, f = tube (arm, 3.0f)] (V p) { return f (place (p)) * k * 0.9f; });

        for (int toe = -1; toe <= 1; ++toe) // Talons
        {
            const auto x = side * 9.0f + (float) toe * 4.0f;
            scene.add (around (c.x + x * k, c.y + 26 * k, 13 * k), [=] (V p) { return solid (place (p).y > 30.5f ? V { 0.02f, 0.02f, 0.02f } : yellow, 0.3f, 0.5f) (p); }, [=] (V p)
            {
                const auto q = place (p);
                return std::min (capsule (q, { side * 9.0f, 21, 8 }, { x, 28, 9 }, 2.1f), capsule (q, { x, 28, 9 }, { x, 34, 5 }, 1.5f)) * k * 0.9f;
            });
        }
    }

    for (int row = 0; row < 6; ++row) // Breast
        for (int i = 0; i <= 5 - row % 2; ++i)
        {
            const auto x = ((float) i - (row % 2 == 0 ? 2.5f : 2.0f)) * 5.6f * (row < 5 ? 1.0f : 0.8f);
            addFeather ({ x, 14.0f - (float) row * 4.6f, 15.0f - x * x * 0.03f + (float) row * 0.5f }, pi * 0.5f - x * 0.02f, 12.0f, 8.0f, brown, tan);
        }
    scene.add (around (c.x, c.y + 6 * k, 30 * k), solid (brown, 0.6f), [=] (V p) { return ellipsoid (place (p) - V { 0, 6, 4 }, { 14, 21, 9 }) * k * 0.8f; });

    // The arm of each wing, under a last row of small feathers
    for (const auto side : { 1.0f, -1.0f })
        for (int i = 0; i < 17; ++i)
        {
            const auto t = (float) i / 16.0f, a = mix (12.0f, 82.0f, std::pow (t, 0.7f)) * pi / 180.0f;
            addFeather ({ side * (82.0f - 70.0f * t), -41.0f + 25.0f * t * t + 3.0f * t, 13.6f }, side > 0.0f ? a : pi - a, 11.0f, 7.0f, brown * 1.3f, tan * 1.2f);
        }

    // The head looks to the left. It is drawn in its own units, bigger than those of the body.
    constexpr float headSize = 1.36f;
    const V neck { 3.0f, -8.0f, 12.0f };
    const auto toHead = [=] (V p) { return (place (p) - neck) * (1.0f / headSize) + neck; };
    constexpr float hk = k * headSize;

    // Loose white feathers that end the neck, over the brown breast
    for (int row = 0; row < 3; ++row)
        for (int i = 0; i <= 6 + row % 2; ++i)
        {
            const auto x = ((float) i - (row % 2 == 0 ? 3.0f : 3.5f)) * 5.3f;
            addFeather ({ 4.0f + x * (1.0f - 0.05f * (float) row), -1.5f - (float) row * 4.5f + std::abs (x) * -0.12f, 17.5f - x * x * 0.022f + (float) row * 0.9f },
                        pi * 0.5f - x * 0.030f, 14.0f - (float) (i % 2) * 2.0f, 7.0f, flagWhite, flagWhite * 0.86f);
        }

    // Rows of pointed feathers that flow back from the beak. Gives the height and, through the reference, the shade.
    const auto plumage = [] (V q, float& shade)
    {
        const auto dx = q.x + 13.0f, dy = q.y + 27.0f;
        const auto distance = std::max (3.0f, length (dx, dy)), angle = std::atan2 (dy, dx) + 0.10f * std::sin (distance * 0.16f);
        constexpr float rowsPerLog = 6.6f, columns = 38.0f;
        const auto s = std::log (distance) * rowsPerLog, a = angle / (2.0f * pi) * columns;
        const auto first = (int) std::floor (s) - 1;

        for (int row = first; row <= first + 1; ++row)
        {
            const auto shifted = a + (row & 1 ? 0.5f : 0.0f);
            const auto column = std::floor (shifted);
            const auto random = hash (row, (int) column, 7);
            const auto across = std::abs (shifted - column - 0.5f + 0.16f * (random - 0.5f)) * 2.0f;
            const auto along = (s - (float) row) * (0.98f + 0.14f * random) * 0.5f;
            const auto half = 1.08f * std::sqrt (std::max (0.0f, 1.0f - std::pow (std::max (0.0f, along * 1.9f - 0.9f), 1.7f)));

            if (across < half || row == first + 1)
            {
                const auto edge = clamp01 ((half - across) * 3.0f);
                shade = mix (0.80f, 1.0f, edge) * (0.94f + 0.08f * random) * (0.90f + 0.10f * smooth (0.0f, 0.5f, along));
                return 0.25f + 0.55f * along + 0.22f * edge - 0.10f * std::exp (-across * across * 90.0f);
            }
        }

        return 0.0f;
    };

    const auto headArea = juce::Rectangle<float> (c.x - 36 * k, c.y - 56 * k, 72 * k, 66 * k);
    scene.add (headArea, [=] (V p)
    {
        const auto q = toHead (p);
        auto shade = 1.0f;
        plumage (q, shade);
        Surface s;
        const auto lores = smooth (7.5f, 3.0f, length ((q.x + 9.5f) * 0.8f, q.y + 26.5f)); // Greyish between the eye and the beak
        s.colour = mix (flagWhite, rgb (0xb9b2a2), 0.65f * lores) * shade;
        s.roughness = 0.65f;
        addRelief (s, p, 0.12f, 0.12f, [] (float x, float y) { return fbm (x * 2.2f, y * 2.2f, 2); });
        return s;
    },
    [=] (V p)
    {
        const auto q = toHead (p);
        auto d = join (ellipsoid (q - V { 2, -28.8f, 17 }, { 13.0f, 8.3f, 9 }), ellipsoid (q - V { -6, -28.2f, 18 }, { 9, 6.8f, 7.4f }), 4.0f);
        d = join (d, ellipsoid (q - V { -2, -23.5f, 17 }, { 10, 7.6f, 8 }), 4.0f);
        d = join (d, ellipsoid (q - V { 5.5f, -17, 14 }, { 11.0f, 13, 10.5f }), 6.0f);
        d = join (d, ellipsoid (q - V { 4, -7.5f, 11 }, { 15, 9, 8.5f }), 7.0f);

        if (d < 3.0f)
        {
            auto shade = 0.0f;
            d -= plumage (q, shade) * smooth (3.5f, 9.0f, length (q.x + 13.0f, q.y + 27.0f)) * 1.1f;
            d = carve (d, ellipsoid (q - V { -5.8f, -27.8f, 26.6f }, { 4.6f, 3.0f, 3.6f }), 1.6f);     // The eye socket
            d = join (d, capsule (q, { -12.2f, -29.2f, 24.6f }, { -1.0f, -31.8f, 27.0f }, 1.7f), 1.2f); // The frown
        }

        return d * hk * 0.7f;
    });

    // The beak, from its outline
    const auto inflate = [=] (std::shared_ptr<Shape> shape, float middle, float thickness)
    {
        return [=] (V p)
        {
            const auto q = toHead (p);
            const auto d = shape->at (q.x, q.y), z0 = std::abs (q.z - middle);
            const auto result = d >= 0.0f ? length (d, z0) : std::max (d, z0 - thickness * std::sqrt (std::min (1.0f, -d / 5.0f)));
            return result * hk * 0.5f;
        };
    };
    const juce::Rectangle<float> beakArea { -32, -40, 32, 30 };

    juce::Path upper;
    upper.startNewSubPath (-8.0f, -32.0f);
    upper.cubicTo (-12.5f, -34.0f, -17.5f, -34.0f, -21.5f, -31.8f);
    upper.cubicTo (-26.5f, -29.0f, -28.6f, -23.0f, -27.0f, -14.8f);
    upper.cubicTo (-25.6f, -18.0f, -24.0f, -20.6f, -20.5f, -21.4f);
    upper.cubicTo (-16.5f, -22.3f, -12.0f, -21.0f, -6.0f, -22.4f);
    upper.closeSubPath();

    juce::Path lower;
    lower.startNewSubPath (-6.0f, -22.2f);
    lower.cubicTo (-12.0f, -20.8f, -17.0f, -21.8f, -22.0f, -20.4f);
    lower.cubicTo (-22.0f, -18.2f, -18.5f, -17.4f, -15.0f, -17.6f);
    lower.cubicTo (-11.5f, -17.8f, -8.5f, -18.4f, -6.0f, -19.0f);
    lower.closeSubPath();

    const auto horn = [=] (V p)
    {
        const auto q = toHead (p);
        const auto cere = smooth (-16.4f, -15.4f, q.x - (q.y + 27.0f) * 0.15f); // The soft skin at the root
        Surface s;
        s.colour = mix (rgb (0xf2a010), rgb (0xffc72e), cere);
        s.colour = mix (s.colour, rgb (0xd98a1c), smooth (-20.5f, -15.0f, q.y) * smooth (-24.0f, -25.5f, q.x));
        s.colour = s.colour * (0.95f + 0.1f * fbm (q.x * 0.5f, q.y * 1.2f, 3));
        s.colour = mix (V { 0.05f, 0.022f, 0.008f }, s.colour, smooth (0.55f, 1.0f, length ((q.x + 14.2f) * 0.55f, q.y + 28.0f - (q.x + 14.2f) * 0.25f))); // The nostril
        s.roughness = mix (0.26f, 0.42f, cere);
        s.coat = mix (0.7f, 0.2f, cere);
        addRelief (s, p, 0.1f, 0.16f, [] (float x, float y) { return fbm (x * 0.9f, y * 0.9f, 2); });
        return s;
    };
    scene.add (headArea, horn, inflate (std::make_shared<Shape> (upper, beakArea, 16.0f), 19.5f, 5.4f));
    scene.add (headArea, horn, inflate (std::make_shared<Shape> (lower, beakArea, 16.0f), 19.0f, 4.2f));

    // The yellow corner of the mouth, below the eye
    scene.add (headArea, solid (rgb (0xf2a818), 0.4f, 0.3f), [=] (V p)
    {
        const auto q = toHead (p);
        return std::min (capsule (q, { -13, -21.9f, 22.4f }, { -8.0f, -22.3f, 24.6f }, 0.65f), capsule (q, { -8.0f, -22.3f, 24.6f }, { -3.5f, -23.6f, 25.2f }, 0.5f)) * hk * 0.9f;
    });

    scene.add (headArea, [=] (V p)
    {
        const auto q = toHead (p);
        const auto r = length (q.x + 6.1f, q.y + 28.0f);
        const auto iris = mix (rgb (0xffe25a), rgb (0xd98f10), smooth (1.3f, 2.2f, r));
        return solid (r < 1.12f ? V { 0.004f, 0.004f, 0.004f } : r > 2.25f ? V { 0.015f, 0.010f, 0.008f } : iris, 0.05f, 1.0f) (p);
    },
    [=] (V p) { return sphere (toHead (p) - V { -5.6f, -28.0f, 23.6f }, 2.75f) * hk; });
}

//==============================================================================
void addPipes (Scene& scene)
{
    constexpr float z = 11.0f;

    for (int i = 0; i < 2; ++i)
    {
        const auto y = layout::pipeHeights[i], end = layout::pipeEnds[i], r = layout::pipeRadius;
        const auto tinted = [end] (V p) // Heat leaves gold, purple and blue on chrome.
        {
            auto s = chrome (p);
            const auto stain = [&] (float t)
            {
                t += (fbm (p.x * 0.03f, p.y * 0.06f, 3) - 0.45f) * 0.35f;
                auto c = mix (V { 0.80f, 0.60f, 0.30f }, V { 0.62f, 0.30f, 0.52f }, smooth (0.15f, 0.40f, t));
                c = mix (c, V { 0.28f, 0.42f, 0.82f }, smooth (0.40f, 0.65f, t));
                return mix (c, chromeColour, smooth (0.68f, 1.0f, t));
            };
            s.colour = p.x < 500.0f ? stain (p.x / 330.0f) : mix (stain ((end - p.x) / 120.0f), chromeColour, 0.35f);
            return s;
        };
        scene.add ({ -40.0f, y - 18.0f, end + 44.0f, 36.0f }, tinted, [=] (V p)
        {
            const auto across = length (p.y - y, p.z - z);
            const auto radius = r + 6.4f * std::pow (clamp01 ((p.x - end + 58.0f) / 58.0f), 1.7f);
            const auto shell = std::max ((across - radius) * 0.85f, p.x - end);
            return std::max (shell, -std::max (across - radius + 1.3f, end - 30.0f - p.x));
        });

        const auto middle = 532.0f + (float) i * 60.0f;
        scene.add ({ middle - 184.0f, y - 14.0f, 368.0f, 28.0f }, chrome, [=] (V p) // Heat shield
        {
            const auto shell = std::abs (capsule (p, { middle - 172.0f, y, z }, { middle + 172.0f, y, z }, r + 2.2f)) - 0.6f;
            const auto sx = p.x - middle + (p.y - y) * 0.6f;
            const auto slot = sx - 24.0f * std::clamp (std::round (sx / 24.0f), -6.0f, 6.0f);
            return std::max (shell, -std::max (roundedRect (slot, p.y - y, 8.4f, 4.2f, 4.2f), z - p.z)) * 0.9f;
        });

        for (const auto x : { 62.0f + (float) i * 26.0f, 322.0f + (float) i * 40.0f, 790.0f + (float) i * 24.0f }) // Clamps
        {
            scene.add (around (x, y, 15.0f), steel, [=] (V p) { return std::max (length (p.y - y, p.z - z) - r - 1.8f, std::abs (p.x - x) - 4.0f) - 0.4f; });
            addBolt (scene, x, y, z + r + 1.8f, 2.6f);
        }
    }
}

void addPanel (Scene& scene, juce::Rectangle<int> bounds, const juce::String& title)
{
    const auto area = bounds.toFloat();
    const auto c = area.getCentre();
    scene.add (area.expanded (3.0f), [=] (V p) // Brushed aluminium
    {
        Surface s;
        const auto streak = 0.6f * noise (p.x * 0.012f, p.y * 2.6f) + 0.4f * noise (p.x * 0.05f + 40.0f, p.y * 5.5f);
        s.colour = V { 0.80f, 0.805f, 0.80f } * (0.90f + 0.16f * streak);
        s.metal = 0.50f;
        s.roughness = 0.18f;
        s.brushed = 0.42f;
        s.slopeY = (streak - 0.5f) * 0.30f - 0.14f * (p.y - c.y) / area.getHeight();
        return s;
    },
    [=] (V p)
    {
        const auto d = roundedRect (p.x - c.x, p.y - c.y, area.getWidth() * 0.5f, area.getHeight() * 0.5f, 10.0f) + 1.4f, h = p.z - 4.6f;
        return std::min (std::max (d, h), 0.0f) + length (std::max (d, 0.0f), std::max (h, 0.0f)) - 1.4f;
    });

    for (const auto corner : { area.getTopRight().translated (-12, 12), area.getBottomLeft().translated (12, -12), area.getBottomRight().translated (-12, -12) })
        addBolt (scene, corner.x, corner.y, 6.0f, 4.6f);

    // The badge: red enamel in a chrome frame.
    const auto type = displayFont (21.0f);
    const juce::Rectangle<float> badge { area.getX() - 6.0f, area.getY() - 8.0f, juce::GlyphArrangement::getStringWidth (type, title) + 50.0f, 26.0f };
    juce::Path outline;
    outline.startNewSubPath (badge.getTopLeft());
    outline.lineTo (badge.getRight(), badge.getY());
    outline.lineTo (badge.getRight() - 9.0f, badge.getCentreY());
    outline.lineTo (badge.getBottomRight());
    outline.lineTo (badge.getBottomLeft());
    outline.closeSubPath();
    const auto region = badge.expanded (5.0f);
    auto plate = std::make_shared<Shape> (outline, region, 8.0f);
    auto writing = createText (title, 21.0f, { badge.getX() + 28.0f, badge.getCentreY() + 6.6f, 0.0f, 0.0f });
    writing.addStar ({ badge.getX() + 16.0f, badge.getCentreY() + 0.4f }, 5, 3.1f, 7.6f, 0.0f);
    auto letters = std::make_shared<Shape> (writing, region, 10.0f);
    scene.add (region, chrome, [=] (V p)
    {
        const auto d = plate->at (p.x, p.y);
        const auto ridge = length (std::abs (d + 1.3f), p.z - 9.0f) - 1.3f;
        return std::min (ridge, std::max (d + 0.4f, p.z - 9.0f)) * 0.85f;
    });
    scene.add (region, solid (rgb (0xc4150c), 0.25f, 1.0f), [=] (V p) { return std::max (plate->at (p.x, p.y) + 2.2f, p.z - 9.4f) * 0.85f; });
    scene.add (region, solid (rgb (0xfff6e0), 0.3f, 0.6f), [=] (V p)
    {
        const auto d = letters->at (p.x, p.y);
        return std::max (d, p.z - 9.5f - 0.9f * smooth (0.0f, 1.0f, -d)) * 0.7f;
    });
}

Scene createBackdrop()
{
    Scene scene;
    scene.top = 112.0f;
    const juce::Rectangle<float> page { 0, 0, (float) layout::width, (float) layout::height };
    const juce::Rectangle<float> seamArea { 6.0f, 234.0f, 1148.0f, 640.0f };

    const auto seam = [=] (V p) { return roundedRect (p.x - seamArea.getCentreX(), p.y - seamArea.getCentreY(), seamArea.getWidth() * 0.5f, seamArea.getHeight() * 0.5f, 10.0f); };
    scene.add (page.expanded (60.0f), [] (V p) { return leather (p, rgb (0xd08a4c), 3.0f); },
               [=] (V p) { return (p.z + 1.6f * std::exp (-std::pow (seam (p) / 1.7f, 2.0f))) * 0.8f; });

    // Stitches along the edge
    const auto thread = solid (rgb (0xf4e6c4), 0.6f);
    const auto addStitch = [&] (V a, V b) { scene.add (getBounds ({ a, b }, 2.5f), thread, [=] (V p) { return capsule (p, a, b, 1.0f); }); };

    for (auto x = seamArea.getX() + 14.0f; x < seamArea.getRight() - 18.0f; x += 9.0f)
        for (const auto y : { seamArea.getY(), seamArea.getBottom() })
            addStitch ({ x, y, -0.4f }, { x + 5.4f, y, -0.4f });

    for (auto y = seamArea.getY() + 14.0f; y < seamArea.getBottom() - 18.0f; y += 9.0f)
        for (const auto x : { seamArea.getX(), seamArea.getRight() })
            addStitch ({ x, y, -0.4f }, { x, y + 5.4f, -0.4f });

    addTank (scene);
    addHandlebars (scene);
    addGauge (scene);
    addEagle (scene);
    addSkull (scene);

    // The channel for the chain
    scene.add (layout::chain.toFloat().expanded (30.0f, 0.0f), solid ({ 0.012f, 0.011f, 0.011f }, 0.9f), [] (V p) { return box (p - V { 580, layout::chain.toFloat().getCentreY(), 0 }, { 640, 9, 1.0f }, 0.5f); });

    // The screen: enamel behind a chrome frame
    const auto addScreen = [&] (juce::Rectangle<int> r, float thickness)
    {
        const auto a = r.toFloat();
        scene.add (a.expanded (1.0f), [] (V p)
        {
            Surface s;
            s.colour = ivory * (0.97f + 0.05f * fbm (p.x * 0.05f, p.y * 0.05f, 4));
            s.roughness = 0.35f;
            return s;
        },
        [=] (V p) { return box (p - V { a.getCentreX(), a.getCentreY(), 0 }, { a.getWidth() * 0.5f + 1.0f, a.getHeight() * 0.5f + 1.0f, 0.6f }, 0.1f); });
        addBezel (scene, a, thickness, 5.0f);
    };
    addScreen (layout::screen, 7.0f);
    addScreen (layout::keyboard, 4.5f);
    addPipes (scene);

    addPanel (scene, layout::repeat, "Repeat");
    addPanel (scene, layout::window, "Window");
    addPanel (scene, layout::play, "Play");
    addPanel (scene, layout::vibrato, "Vibrato");
    addPanel (scene, layout::level, "Level");
    return scene;
}

//==============================================================================
// Sprites. The first object is the ground, of which only the shadow remains.

Scene createSprite (float top)
{
    Scene s;
    s.transparentGround = true;
    s.top = top;
    s.add ({ -1000, -1000, 2000, 2000 }, solid ({ 0.5f, 0.5f, 0.5f }, 0.5f), [] (V p) { return p.z; });
    return s;
}

/** Tyre, rim and brake disc. All the wheels are 100 units in radius. */
Scene createWheel()
{
    auto s = createSprite (90.0f);
    const auto all = around (0, 0, 104);
    s.add (all, [] (V p)
    {
        const auto r = length (p.x, p.y);
        if (r < 71.5f || r > 86.5f) return rubber (p);
        Surface white;
        white.colour = rgb (0xf5efe2) * (0.96f + 0.06f * fbm (p.x * 0.08f, p.y * 0.08f, 3));
        white.roughness = 0.4f;
        return white;
    },
    [] (V p)
    {
        const auto r = length (p.x, p.y), a = std::atan2 (p.y, p.x);
        const auto tread = 2.2f * smooth (0.1f, 0.5f, std::sin (a * 44.0f + (r > 93.0f ? 1.2f : 0.0f))) * smooth (89.0f, 93.0f, r);
        const auto line = 0.9f * std::exp (-std::pow ((r - 71.0f) / 0.9f, 2.0f)) + 0.9f * std::exp (-std::pow ((r - 87.0f) / 0.9f, 2.0f));
        return (length ((r - 79.0f) / 1.12f, (p.z - 17.0f) / 0.95f) - 17.0f + tread + line) * 0.75f;
    });
    s.add (all, chrome, [] (V p)
    {
        const auto r = length (p.x, p.y);
        const auto rim = length ((r - 58.5f) / 1.25f, p.z - 14.0f) - 6.0f;
        return std::min (rim, length (r - 66.0f, p.z - 21.0f) - 2.2f) * 0.8f;
    });
    s.add (around (0, 0, 42), steel, [] (V p)
    {
        const auto r = length (p.x, p.y), a = std::atan2 (p.y, p.x);
        auto disc = std::max (std::max (r - 38.0f, 22.0f - r), std::abs (p.z - 5.0f) - 1.4f);
        for (const auto ring : { 27.0f, 33.0f })
        {
            const auto step = 2.0f * pi / 14.0f, turn = std::fmod (a + 20.0f * step + (ring > 30.0f ? step * 0.5f : 0.0f), step) - step * 0.5f;
            disc = std::max (disc, 1.7f - length (r * std::cos (turn) - ring, r * std::sin (turn)));
        }
        return disc;
    });
    return s;
}

/** The part that turns: spokes and a red pointer, pointing up. */
Scene createSpokes()
{
    auto s = createSprite (90.0f);
    s.castsShadow = false; // It would turn with the wheel.
    std::vector<std::pair<V, V>> spokes;

    for (int i = 0; i < 24; ++i)
    {
        const auto out = (float) i * 2.0f * pi / 24.0f + 0.13f, in = out + (i % 2 == 0 ? 1.05f : -1.05f);
        spokes.push_back ({ { std::cos (in) * 15.0f, std::sin (in) * 15.0f, i % 4 < 2 ? 25.0f : 18.0f }, { std::cos (out) * 58.0f, std::sin (out) * 58.0f, 15.0f } });
    }

    s.add (around (0, 0, 62), chrome, [spokes] (V p)
    {
        auto d = 1.0e9f;
        for (const auto& [a, b] : spokes) d = std::min (d, capsule (p, a, b, 1.15f));
        return d;
    });
    s.add ({ -14, -74, 28, 76 }, solid (rgb (0xe01a0c), 0.22f, 1.0f), [] (V p)
    {
        const auto width = mix (5.2f, 7.4f, clamp01 ((-p.y - 14.0f) / 50.0f));
        const auto side = std::max ({ std::abs (p.x) - width, p.y + 8.0f, -p.y - 69.0f });
        return (length (std::max (side + 2.0f, 0.0f), std::max (std::abs (p.z - 29.0f) - 2.0f, 0.0f)) + std::min (std::max (side + 2.0f, std::abs (p.z - 29.0f) - 2.0f), 0.0f) - 2.0f) * 0.85f;
    });
    return s;
}

Scene createHub()
{
    auto s = createSprite (90.0f);
    s.add (around (0, 0, 22), chrome, [] (V p)
    {
        const auto r = length (p.x, p.y);
        const auto dome = std::max (sphere (p - V { 0, 0, 22.0f }, 17.0f), 12.0f - p.z);
        const auto nut = std::max (hexagon (p.x, p.y, 8.5f), std::abs (p.z - 38.0f) - 5.0f) - 0.8f;
        return std::min ({ join (dome, length (r - 16.0f, p.z - 24.0f) - 2.4f, 2.0f), nut });
    });
    return s;
}

/** Two links of roller chain. Repeats every 2 * layout::chainPitch. */
Scene createChain()
{
    auto s = createSprite (30.0f);
    constexpr auto pitch = layout::chainPitch;
    const auto wrap = [] (float x) { return x - 2.0f * pitch * std::round (x / (2.0f * pitch)); };
    const juce::Rectangle<float> all { -200, -20, 400, 40 };
    const auto plate = [] (float x, float y, float r)
    {
        const auto ends = length (std::abs (x) - pitch * 0.5f, y) - r;
        return join (ends, std::max (std::abs (x) - pitch * 0.5f, std::abs (y) - r * 0.45f), 3.5f);
    };
    const auto plateSteel = [] (float brightness)
    {
        return [=] (V p)
        {
            Surface m;
            m.colour = V { 0.80f, 0.81f, 0.83f } * (brightness * (0.85f + 0.25f * noise (p.x * 0.15f, p.y * 3.0f)));
            m.metal = 0.5f;
            m.roughness = 0.2f;
            m.brushed = 0.3f;
            m.slopeY = -0.03f * p.y;
            return m;
        };
    };
    s.add (all, plateSteel (0.55f), [=] (V p) { return std::max (plate (wrap (p.x - pitch), p.y, 6.0f), std::abs (p.z - 3.2f) - 1.0f) - 0.3f; });
    s.add (all, plateSteel (1.0f), [=] (V p) { return std::max (plate (wrap (p.x), p.y, 7.2f), std::abs (p.z - 6.6f) - 0.8f) - 0.5f; });
    s.add (all, steel, [=] (V p)
    {
        const V q { std::abs (wrap (p.x)) - pitch * 0.5f, p.y, p.z };
        return std::max (sphere (q - V { 0, 0, 5.6f }, 4.0f), length (q.x, q.y) - 2.9f);
    });
    return s;
}

/** Standing up, with the electrode down. 100 units tall. */
Scene createSparkPlug()
{
    auto s = createSprite (60.0f);
    constexpr float z = 16.0f;
    const auto round = [] (V p) { return length (p.x, p.z - z); };
    const auto all = juce::Rectangle<float> { -26, -52, 52, 106 };
    const auto part = [=] (float from, float to, float radius, float soft)
    {
        return [=] (V p)
        {
            const auto a = round (p) - radius + soft, b = std::max (from - p.y, p.y - to) + soft;
            return std::min (std::max (a, b), 0.0f) + length (std::max (a, 0.0f), std::max (b, 0.0f)) - soft;
        };
    };
    s.add (all, steel, part (-50, -36, 6.0f, 1.5f));
    s.add (all, [] (V p) { return solid (p.y > -20.0f && p.y < -14.0f ? rgb (0xc4150c) : rgb (0xfbf8f0), 0.15f, 1.0f) (p); }, [=] (V p)
    {
        return part (-38, 0, 10.5f, 2.0f) (p) - 0.9f * smooth (-0.2f, 0.8f, std::sin (p.y * 1.1f)) * smooth (-22.0f, -24.0f, p.y);
    });
    s.add (all, chrome, [] (V p) { return std::max (hexagon (p.z - z, p.x, 15.0f), std::abs (p.y - 6.0f) - 8.0f) - 0.8f; });
    s.add (all, steel, [=] (V p) { return (part (14, 38, 10.0f, 1.0f) (p) - 0.9f * std::sin (p.y * 1.9f + std::atan2 (p.x, p.z - z))) * 0.75f; });
    s.add (all, steel, [=] (V p) { return std::min (part (36, 44, 2.4f, 0.8f) (p), std::min (capsule (p, { 7, 37, z }, { 7, 47, z }, 1.7f), capsule (p, { 7, 47, z }, { -1, 47, z }, 1.7f))); });
    return s;
}

/** A satin steel button, to be stretched from its middle. */
Scene createButton()
{
    auto s = createSprite (30.0f);
    s.add (around (0, 0, 60), [] (V p)
    {
        Surface m;
        const auto streak = noise (p.x * 0.03f, p.y * 3.0f);
        m.colour = V { 0.90f, 0.90f, 0.895f } * (0.94f + 0.10f * streak);
        m.metal = 0.45f;
        m.roughness = 0.10f;
        m.brushed = 0.30f;
        m.slopeY = (streak - 0.5f) * 0.12f - 0.012f * p.y;
        return m;
    },
    [] (V p)
    {
        const auto d = roundedRect (p.x, p.y, 38, 13, 6.5f) + 2.2f, h = p.z - 2.6f;
        return std::min (std::max (d, h), 0.0f) + length (std::max (d, 0.0f), std::max (h, 0.0f)) - 2.2f;
    });
    return s;
}

/** An ivory field in a thin chrome frame, to be stretched from its middle. */
Scene createField()
{
    auto s = createSprite (30.0f);
    s.add (around (0, 0, 60), solid (ivory, 0.35f), [] (V p) { return std::max (roundedRect (p.x, p.y, 37, 12, 4.0f), p.z - 0.4f); });
    s.add (around (0, 0, 60), chrome, [] (V p) { return length (roundedRect (p.x, p.y, 37, 12, 5.0f), p.z - 0.8f) - 1.5f; });
    return s;
}

Scene createLamp (bool isOn)
{
    auto s = createSprite (60.0f);
    s.add (around (0, 0, 46), chrome, [] (V p) { return join (torus (p - V { 0, 0, 9 }, 34, 7.5f), std::max (cylinder (p, 38, 8, 1), 28.0f - length (p.x, p.y)), 3.0f); });
    s.add (around (0, 0, 30), [isOn] (V p)
    {
        Surface m;
        const auto r = length (p.x, p.y) / 29.0f;
        m.colour = isOn ? rgb (0xffa21a) : rgb (0x8a3d10);
        m.roughness = 0.1f;
        m.coat = 1.0f;
        addRelief (m, p, 0.5f, 0.55f, [] (float x, float y) { return std::sin (x * 0.75f) + 0.0f * y; }); // The ribs of the lens
        if (isOn) m.light = mix (V { 1.5f, 1.05f, 0.42f }, V { 0.55f, 0.16f, 0.01f }, smooth (0.1f, 1.0f, r));
        return m;
    },
    [] (V p) { return std::max (ellipsoid (p - V { 0, 0, 6 }, { 30, 30, 15 }), 2.0f - p.z) * 0.9f; });
    return s;
}

} // namespace

//==============================================================================
int main (int argc, char* argv[])
{
    if (argc < 2)
    {
        std::printf ("Usage: ArtRenderer <output folder> [pixels per unit] [samples per pixel] [only this image]\n");
        return 1;
    }

    const juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[1]));
    const auto scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f;
    const auto samples = argc > 3 ? std::atoi (argv[3]) : 48;
    const juce::String only (argc > 4 ? argv[4] : "");
    const auto crop = [&] (int i) { return (float) std::atof (argv[5 + i]); }; // To try things out on a small part.
    folder.createDirectory();

    const auto save = [&] (const char* name, juce::Rectangle<float> view, float spriteScale, const std::function<Scene()>& create)
    {
        if (only.isNotEmpty() && only != name)
            return;

        if (argc > 8)
            view = { crop (0), crop (1), crop (2), crop (3) };

        const auto before = juce::Time::getMillisecondCounterHiRes();
        auto image = create().render (view, spriteScale * scale * 0.5f, samples);
        const auto isPhoto = juce::String (name) == "backdrop";
        const auto file = folder.getChildFile (juce::String (name) + (isPhoto ? ".jpg" : ".png"));
        file.deleteFile();
        juce::FileOutputStream stream (file);

        if (isPhoto)
        {
            juce::JPEGImageFormat jpeg;
            jpeg.setQuality (0.9f);
            jpeg.writeImageToStream (image.convertedToFormat (juce::Image::RGB), stream);
        }
        else
        {
            juce::PNGImageFormat().writeImageToStream (image, stream);
        }

        std::printf ("%-10s %d x %d, %.1f s\n", name, image.getWidth(), image.getHeight(), (juce::Time::getMillisecondCounterHiRes() - before) / 1000.0);
        std::fflush (stdout);
    };

    // The sizes give about twice the pixels that the editor needs at its base size.
    save ("backdrop", { 0, 0, (float) layout::width, (float) layout::height }, 2.0f, createBackdrop);
    save ("wheel",   { -128, -128, 256, 256 }, 1.0f, createWheel);
    save ("spokes",  { -128, -128, 256, 256 }, 1.0f, createSpokes);
    save ("hub",     { -128, -128, 256, 256 }, 1.0f, createHub);
    save ("chain",   { -layout::chainPitch, -9, layout::chainPitch * 2, 18 }, 4.0f, createChain);
    save ("plug",    { -32, -52, 64, 112 }, 1.0f, createSparkPlug);
    save ("button",  { -44, -20, 88, 40 }, 2.0f, createButton);
    save ("field",   { -44, -20, 88, 40 }, 2.0f, createField);
    save ("lampOff", { -52, -52, 104, 104 }, 0.5f, [] { return createLamp (false); });
    save ("lampOn",  { -52, -52, 104, 104 }, 0.5f, [] { return createLamp (true); });
    return 0;
}
