#include "world/BiomeManager.h"
#include <raymath.h>
#include <algorithm>
#include <cmath>

class BiomeLayer {
public:
    explicit BiomeLayer(std::int64_t seedMixup)
        : m_seedMixup(seedMixup) {
        for (int i = 0; i < 3; ++i) {
            m_seedMixup *= m_seedMixup * 6364136223846793005LL + 1442695040888963407LL;
            m_seedMixup += seedMixup;
        }
    }
    virtual ~BiomeLayer() = default;

    void init(std::int64_t worldSeed) {
        m_seed = worldSeed;
        if (m_parent) m_parent->init(worldSeed);
        for (int i = 0; i < 3; ++i) {
            m_seed *= m_seed * 6364136223846793005LL + 1442695040888963407LL;
            m_seed += m_seedMixup;
        }
    }

    virtual std::vector<int> getArea(int xo, int yo, int w, int h) const = 0;

protected:
    void initRandom(std::int64_t x, std::int64_t y) const {
        m_rval = m_seed;
        m_rval *= m_rval * 6364136223846793005LL + 1442695040888963407LL;
        m_rval += x;
        m_rval *= m_rval * 6364136223846793005LL + 1442695040888963407LL;
        m_rval += y;
        m_rval *= m_rval * 6364136223846793005LL + 1442695040888963407LL;
        m_rval += x;
        m_rval *= m_rval * 6364136223846793005LL + 1442695040888963407LL;
        m_rval += y;
    }

    int nextRandom(int max) const {
        int result = static_cast<int>((m_rval >> 24) % max);
        if (result < 0) result += max;
        m_rval *= m_rval * 6364136223846793005LL + 1442695040888963407LL;
        m_rval += m_seed;
        return result;
    }

    int random(int a, int b) const { return nextRandom(2) == 0 ? a : b; }

    int modeOrRandom(int a, int b, int c, int d) const {
        if (b == c && c == d) return b;
        if (a == b && a == c) return a;
        if (a == b && a == d) return a;
        if (a == c && a == d) return a;
        if (a == b && c != d) return a;
        if (a == c && b != d) return a;
        if (a == d && b != c) return a;
        if (b == c && a != d) return b;
        if (b == d && a != c) return b;
        if (c == d && a != b) return c;
        const int r = nextRandom(4);
        if (r == 0) return a;
        if (r == 1) return b;
        if (r == 2) return c;
        return d;
    }

    std::shared_ptr<BiomeLayer> m_parent;

private:
    std::int64_t m_seed = 0;
    std::int64_t m_seedMixup = 0;
    mutable std::int64_t m_rval = 0;
};

namespace {

// Climate zones (matching neoLegacy AddSnowLayer / AddEdgeLayer):
// 1 = Hot (Desert/Warm), 2 = Warm/Temperate, 3 = Cool, 4 = Icy
class ClimateBaseLayer : public BiomeLayer {
public:
    explicit ClimateBaseLayer(std::int64_t seedMixup) : BiomeLayer(seedMixup) {}

    std::vector<int> getArea(int xo, int yo, int w, int h) const override {
        std::vector<int> out(static_cast<std::size_t>(w * h));
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                initRandom(xo + x, yo + y);
                const int r = nextRandom(20);
                int zone = 2; // Warm/Temperate (45%)
                if (r < 4) zone = 1;       // Hot (20%)
                else if (r < 8) zone = 3;  // Cool (20%)
                else if (r < 11) zone = 4; // Icy (15%)
                out[static_cast<std::size_t>(x + y * w)] = zone;
            }
        }
        return out;
    }
};

// Prevents Hot (1) from directly touching Cool (3) or Icy (4), and Icy (4) from touching Hot (1) or Warm (2).
class ClimateEdgeLayer : public BiomeLayer {
public:
    ClimateEdgeLayer(std::shared_ptr<BiomeLayer> parent, std::int64_t seedMixup, bool heatIceMode)
        : BiomeLayer(seedMixup), m_heatIce(heatIceMode) {
        m_parent = std::move(parent);
    }

    std::vector<int> getArea(int xo, int yo, int w, int h) const override {
        const std::vector<int> b = m_parent->getArea(xo - 1, yo - 1, w + 2, h + 2);
        std::vector<int> out(static_cast<std::size_t>(w * h));
        const int stride = w + 2;
        for (int iy = 0; iy < h; ++iy) {
            for (int ix = 0; ix < w; ++ix) {
                int center = b[static_cast<std::size_t>((ix + 1) + (iy + 1) * stride)];
                const int north = b[static_cast<std::size_t>((ix + 1) + (iy + 0) * stride)];
                const int east  = b[static_cast<std::size_t>((ix + 2) + (iy + 1) * stride)];
                const int west  = b[static_cast<std::size_t>((ix + 0) + (iy + 1) * stride)];
                const int south = b[static_cast<std::size_t>((ix + 1) + (iy + 2) * stride)];
                if (!m_heatIce) {
                    if (center == 1) {
                        const bool hasCold = (north == 3 || east == 3 || west == 3 || south == 3);
                        const bool hasIcy  = (north == 4 || east == 4 || west == 4 || south == 4);
                        if (hasCold || hasIcy) center = 2;
                    }
                } else {
                    if (center == 4) {
                        const bool nearWarm = (north == 2 || east == 2 || west == 2 || south == 2);
                        const bool nearHot  = (north == 1 || east == 1 || west == 1 || south == 1);
                        if (nearHot || nearWarm) center = 3;
                    }
                }
                out[static_cast<std::size_t>(ix + iy * w)] = center;
            }
        }
        return out;
    }

private:
    bool m_heatIce = false;
};

// Maps climate zones to actual BiomeType values (preserving climate zone in bits 8..11).
class BiomePickLayer : public BiomeLayer {
public:
    BiomePickLayer(std::shared_ptr<BiomeLayer> parent, std::int64_t seedMixup)
        : BiomeLayer(seedMixup) {
        m_parent = std::move(parent);
    }

    std::vector<int> getArea(int xo, int yo, int w, int h) const override {
        const std::vector<int> b = m_parent->getArea(xo, yo, w, h);
        std::vector<int> out(static_cast<std::size_t>(w * h));
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                initRandom(xo + x, yo + y);
                const int zone = b[static_cast<std::size_t>(x + y * w)];
                BiomeType picked = BiomeType::Plains;
                if (zone == 1) {
                    // Hot zone: mostly Desert, some Plains
                    const int r = nextRandom(5);
                    picked = (r < 3) ? BiomeType::Desert : BiomeType::Plains;
                } else if (zone == 2) {
                    // Temperate zone: Forest, Plains, Hills, Swamp
                    const int r = nextRandom(7);
                    if (r < 3) picked = BiomeType::Forest;
                    else if (r < 5) picked = BiomeType::Plains;
                    else if (r == 5) picked = BiomeType::Hills;
                    else picked = BiomeType::Swamp;
                } else if (zone == 3) {
                    // Cool zone: Pine Forest, Hills, Cool Plains
                    const int r = nextRandom(4);
                    if (r < 2) picked = BiomeType::Forest;
                    else if (r == 2) picked = BiomeType::Hills;
                    else picked = BiomeType::Plains;
                } else {
                    // Icy zone: Snowy Mountains / Cold Taiga
                    const int r = nextRandom(4);
                    picked = (r < 2) ? BiomeType::Mountains : BiomeType::Forest;
                }
                out[static_cast<std::size_t>(x + y * w)] = static_cast<int>(picked) | (zone << 8);
            }
        }
        return out;
    }
};

class ZoomBiomeLayer : public BiomeLayer {
public:
    ZoomBiomeLayer(std::shared_ptr<BiomeLayer> parent, std::int64_t seedMixup)
        : BiomeLayer(seedMixup) {
        m_parent = std::move(parent);
    }

    std::vector<int> getArea(int xo, int yo, int w, int h) const override {
        const int px = xo >> 1;
        const int py = yo >> 1;
        const int pw = (w >> 1) + 2;
        const int ph = (h >> 1) + 2;
        const std::vector<int> p = m_parent->getArea(px, py, pw, ph);
        const int tmpW = (pw - 1) << 1;
        const int tmpH = (ph - 1) << 1;
        std::vector<int> tmp(static_cast<std::size_t>(tmpW * tmpH));

        for (int y = 0; y < ph - 1; ++y) {
            int p00 = p[static_cast<std::size_t>(0 + y * pw)];
            int p01 = p[static_cast<std::size_t>(0 + (y + 1) * pw)];
            for (int x = 0; x < pw - 1; ++x) {
                initRandom((x + px) << 1, (y + py) << 1);
                const int p10 = p[static_cast<std::size_t>((x + 1) + y * pw)];
                const int p11 = p[static_cast<std::size_t>((x + 1) + (y + 1) * pw)];
                const int ry = y << 1;
                const int rx = x << 1;
                tmp[static_cast<std::size_t>(rx + ry * tmpW)] = p00;
                tmp[static_cast<std::size_t>(rx + (ry + 1) * tmpW)] = random(p00, p01);
                tmp[static_cast<std::size_t>((rx + 1) + ry * tmpW)] = random(p00, p10);
                tmp[static_cast<std::size_t>((rx + 1) + (ry + 1) * tmpW)] = modeOrRandom(p00, p10, p01, p11);
                p00 = p10;
                p01 = p11;
            }
        }

        std::vector<int> out(static_cast<std::size_t>(w * h));
        const int offX = xo & 1;
        const int offY = yo & 1;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                out[static_cast<std::size_t>(x + y * w)] =
                    tmp[static_cast<std::size_t>((x + offX) + (y + offY) * tmpW)];
            }
        }
        return out;
    }
};

class SmoothBiomeLayer : public BiomeLayer {
public:
    SmoothBiomeLayer(std::shared_ptr<BiomeLayer> parent, std::int64_t seedMixup)
        : BiomeLayer(seedMixup) {
        m_parent = std::move(parent);
    }

    std::vector<int> getArea(int xo, int yo, int w, int h) const override {
        const std::vector<int> b = m_parent->getArea(xo - 1, yo - 1, w + 2, h + 2);
        std::vector<int> out(static_cast<std::size_t>(w * h));
        const int stride = w + 2;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int c = b[static_cast<std::size_t>((x + 1) + (y + 1) * stride)];
                const int l = b[static_cast<std::size_t>((x + 0) + (y + 1) * stride)];
                const int r = b[static_cast<std::size_t>((x + 2) + (y + 1) * stride)];
                const int u = b[static_cast<std::size_t>((x + 1) + (y + 0) * stride)];
                const int d = b[static_cast<std::size_t>((x + 1) + (y + 2) * stride)];
                if (l == r && u == d) {
                    initRandom(xo + x, yo + y);
                    c = (nextRandom(2) == 0) ? l : u;
                } else {
                    if (l == r) c = l;
                    if (u == d) c = u;
                }
                out[static_cast<std::size_t>(x + y * w)] = c;
            }
        }
        return out;
    }
};

// 4x Voronoi zoom for organic curved biome boundaries (like neoLegacy VoronoiZoom).
class VoronoiBiomeZoomLayer : public BiomeLayer {
public:
    VoronoiBiomeZoomLayer(std::shared_ptr<BiomeLayer> parent, std::int64_t seedMixup)
        : BiomeLayer(seedMixup) {
        m_parent = std::move(parent);
    }

    std::vector<int> getArea(int xo, int yo, int w, int h) const override {
        const int ax = xo - 2;
        const int ay = yo - 2;
        const int px = ax >> 2;
        const int py = ay >> 2;
        const int pw = ((ax + w) >> 2) - px + 2;
        const int ph = ((ay + h) >> 2) - py + 2;
        const std::vector<int> p = m_parent->getArea(px, py, pw, ph);

        const int tmpW = (pw - 1) << 2;
        const int tmpH = (ph - 1) << 2;
        std::vector<int> tmp(static_cast<std::size_t>(tmpW * tmpH));

        for (int y = 0; y < ph - 1; ++y) {
            for (int x = 0; x < pw - 1; ++x) {
                const int s00 = p[static_cast<std::size_t>(x + y * pw)];
                const int s10 = p[static_cast<std::size_t>((x + 1) + y * pw)];
                const int s01 = p[static_cast<std::size_t>(x + (y + 1) * pw)];
                const int s11 = p[static_cast<std::size_t>((x + 1) + (y + 1) * pw)];

                auto jitter = [&](int gx, int gy) -> std::pair<double, double> {
                    initRandom(gx, gy);
                    const double jx = (nextRandom(1024) / 1024.0 - 0.5) * 3.6;
                    const double jy = (nextRandom(1024) / 1024.0 - 0.5) * 3.6;
                    return {jx, jy};
                };

                const auto [x00, y00] = jitter((x + px) << 2, (y + py) << 2);
                const auto [x10, y10] = jitter((x + 1 + px) << 2, (y + py) << 2);
                const auto [x01, y01] = jitter((x + px) << 2, (y + 1 + py) << 2);
                const auto [x11, y11] = jitter((x + 1 + px) << 2, (y + 1 + py) << 2);

                const double p00x = x00 + 0.0, p00y = y00 + 0.0;
                const double p10x = x10 + 4.0, p10y = y10 + 0.0;
                const double p01x = x01 + 0.0, p01y = y01 + 4.0;
                const double p11x = x11 + 4.0, p11y = y11 + 4.0;

                for (int sy = 0; sy < 4; ++sy) {
                    for (int sx = 0; sx < 4; ++sx) {
                        const double d00 = (sx - p00x) * (sx - p00x) + (sy - p00y) * (sy - p00y);
                        const double d10 = (sx - p10x) * (sx - p10x) + (sy - p10y) * (sy - p10y);
                        const double d01 = (sx - p01x) * (sx - p01x) + (sy - p01y) * (sy - p01y);
                        const double d11 = (sx - p11x) * (sx - p11x) + (sy - p11y) * (sy - p11y);
                        int best = s00;
                        double bestD = d00;
                        if (d10 < bestD) { bestD = d10; best = s10; }
                        if (d01 < bestD) { bestD = d01; best = s01; }
                        if (d11 < bestD) { best = s11; }
                        tmp[static_cast<std::size_t>(((x << 2) + sx) + ((y << 2) + sy) * tmpW)] = best;
                    }
                }
            }
        }

        std::vector<int> out(static_cast<std::size_t>(w * h));
        const int offX = ax - (px << 2);
        const int offY = ay - (py << 2);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                out[static_cast<std::size_t>(x + y * w)] =
                    tmp[static_cast<std::size_t>((x + offX) + (y + offY) * tmpW)];
            }
        }
        return out;
    }
};

} // namespace

BiomeManager::BiomeManager() {
}

BiomeManager::~BiomeManager() = default;

void BiomeManager::Initialize(unsigned int seed) {
    m_seed = seed;
    SetupDefaultBiomes();

    std::shared_ptr<BiomeLayer> layer = std::make_shared<ClimateBaseLayer>(1);
    layer = std::make_shared<ClimateEdgeLayer>(layer, 2, false); // coolWarm
    layer = std::make_shared<ClimateEdgeLayer>(layer, 3, true);  // heatIce
    layer = std::make_shared<ZoomBiomeLayer>(layer, 2001);
    layer = std::make_shared<BiomePickLayer>(layer, 200);
    layer = std::make_shared<ZoomBiomeLayer>(layer, 1000);
    layer = std::make_shared<SmoothBiomeLayer>(layer, 1001);
    layer = std::make_shared<ZoomBiomeLayer>(layer, 1002);
    layer = std::make_shared<SmoothBiomeLayer>(layer, 1003);
    layer = std::make_shared<ZoomBiomeLayer>(layer, 1004);
    layer = std::make_shared<SmoothBiomeLayer>(layer, 1005);
    layer = std::make_shared<VoronoiBiomeZoomLayer>(layer, 10);
    layer->init(static_cast<std::int64_t>(seed));
    m_biomeLayer = std::move(layer);
}

BiomeType BiomeManager::GetBiome(float height, float temperature, float humidity) const {
    // Layered Minecraft-style biome selection using real terrain height + smooth climate zones.
    if (height < 4.0f) {
        return BiomeType::Ocean;
    }
    if (height <= 5.0f && humidity < 0.72f && temperature >= 0.28f) {
        return BiomeType::Beach;
    }
    if (height >= 13.0f || (height >= 11.0f && temperature < 0.35f)) {
        return BiomeType::Mountains;
    }
    if (height >= 10.0f) {
        return BiomeType::Hills;
    }

    // Hot climate zone
    if (temperature >= 0.65f) {
        if (humidity < 0.45f) return BiomeType::Desert;
        if (humidity >= 0.72f && height <= 7.0f) return BiomeType::Swamp;
        return BiomeType::Plains;
    }

    // Cold climate zone
    if (temperature < 0.35f) {
        if (humidity >= 0.48f) return BiomeType::Forest; // cold pine forest
        if (height >= 7.5f) return BiomeType::Hills;
        return BiomeType::Plains;
    }

    // Temperate climate zone
    if (humidity >= 0.74f && height <= 6.5f) {
        return BiomeType::Swamp;
    }
    if (humidity >= 0.48f) {
        return BiomeType::Forest;
    }
    return BiomeType::Plains;
}

std::vector<int> BiomeManager::GetRawBiomeArea(int worldX, int worldZ, int width, int height) const {
    if (!m_biomeLayer || width <= 0 || height <= 0) {
        return std::vector<int>(static_cast<std::size_t>(std::max(0, width * height)),
                                static_cast<int>(BiomeType::Plains) | (2 << 8));
    }
    return m_biomeLayer->getArea(worldX, worldZ, width, height);
}

std::vector<BiomeType> BiomeManager::GetBiomeArea(int worldX, int worldZ, int width, int height) const {
    std::vector<BiomeType> result(static_cast<std::size_t>(width * height), BiomeType::Plains);
    if (!m_biomeLayer || width <= 0 || height <= 0) return result;
    const std::vector<int> raw = m_biomeLayer->getArea(worldX, worldZ, width, height);
    for (std::size_t i = 0; i < raw.size() && i < result.size(); ++i) {
        const int id = raw[i] & 0xFF;
        if (id >= 0 && id < static_cast<int>(BiomeType::COUNT)) {
            result[i] = static_cast<BiomeType>(id);
        }
    }
    return result;
}

BiomeType BiomeManager::GetLayeredBiomeAt(int worldX, int worldZ, int terrainLevel, bool isWater, float& outTemperature) const {
    if (isWater || terrainLevel < 4) {
        outTemperature = 0.5f;
        return BiomeType::Ocean;
    }

    int zone = 2;
    BiomeType baseBiome = BiomeType::Plains;
    if (m_biomeLayer) {
        const std::vector<int> raw = m_biomeLayer->getArea(worldX, worldZ, 1, 1);
        if (!raw.empty()) {
            const int id = raw[0] & 0xFF;
            zone = (raw[0] >> 8) & 0xF;
            if (id >= 0 && id < static_cast<int>(BiomeType::COUNT)) {
                baseBiome = static_cast<BiomeType>(id);
            }
        }
    }

    // Coherent climate temperature from the layer zone: 1=Hot, 2=Warm, 3=Cool, 4=Icy
    if (zone == 1) outTemperature = 0.85f;
    else if (zone == 3) outTemperature = 0.28f;
    else if (zone == 4) outTemperature = 0.12f;
    else outTemperature = 0.52f;

    if (terrainLevel >= 13 || (terrainLevel >= 11 && zone >= 3)) {
        return BiomeType::Mountains;
    }
    if (terrainLevel <= 5 && baseBiome != BiomeType::Swamp && zone != 4) {
        return BiomeType::Beach;
    }
    if (terrainLevel >= 10 && baseBiome != BiomeType::Mountains) {
        return BiomeType::Hills;
    }
    return baseBiome;
}

const BiomeData& BiomeManager::GetBiomeData(BiomeType type) const {
    int index = static_cast<int>(type);
    if (index >= 0 && index < m_biomes.size()) {
        return m_biomes[index];
    }
    return m_biomes[static_cast<int>(BiomeType::Plains)]; // Default fallback
}

Color BiomeManager::GetBiomeColor(BiomeType type, float variation) const {
    const BiomeData& biome = GetBiomeData(type);

    // Blend between base and variant color based on variation
    float blend = Clamp(variation, 0.0f, 1.0f);

    return {
        static_cast<unsigned char>(Lerp(biome.baseColor.r, biome.variantColor.r, blend)),
        static_cast<unsigned char>(Lerp(biome.baseColor.g, biome.variantColor.g, blend)),
        static_cast<unsigned char>(Lerp(biome.baseColor.b, biome.variantColor.b, blend)),
        255
    };
}

Color BiomeManager::BlendBiomeColors(BiomeType biome1, BiomeType biome2, float blend) const {
    const BiomeData& b1 = GetBiomeData(biome1);
    const BiomeData& b2 = GetBiomeData(biome2);

    blend = Clamp(blend, 0.0f, 1.0f);

    return {
        static_cast<unsigned char>(Lerp(b1.baseColor.r, b2.baseColor.r, blend)),
        static_cast<unsigned char>(Lerp(b1.baseColor.g, b2.baseColor.g, blend)),
        static_cast<unsigned char>(Lerp(b1.baseColor.b, b2.baseColor.b, blend)),
        255
    };
}

BiomeType BiomeManager::GetDominantBiome(int worldX, int worldZ, float height, float temperature, float humidity, float* blendFactor) const {
    BiomeType dominant = GetBiome(height, temperature, humidity);
    if (blendFactor) {
        *blendFactor = 1.0f;
    }
    return dominant;
}

void BiomeManager::SetupDefaultBiomes() {
    m_biomes.resize(static_cast<int>(BiomeType::COUNT));

    // Ocean
    m_biomes[static_cast<int>(BiomeType::Ocean)] = {
        BiomeType::Ocean, "Ocean",
        BLUE, DARKBLUE,
        -10.0f, -2.0f, 0.0f, 1.0f, 0.8f, 1.0f,
        0.0f, 0.0f, 0.0f, 0.1f, 0.0f
    };

    // Beach
    m_biomes[static_cast<int>(BiomeType::Beach)] = {
        BiomeType::Beach, "Beach",
        BEIGE, BROWN,
        -2.0f, 0.5f, 0.3f, 0.8f, 0.2f, 0.6f,
        0.1f, 0.05f, 0.2f, 0.1f, 0.01f
    };

    // Plains
    m_biomes[static_cast<int>(BiomeType::Plains)] = {
        BiomeType::Plains, "Plains",
        GREEN, LIME,
        0.0f, 3.0f, 0.2f, 0.8f, 0.3f, 0.7f,
        0.6f, 0.1f, 0.8f, 0.05f, 0.02f
    };

    // Forest
    m_biomes[static_cast<int>(BiomeType::Forest)] = {
        BiomeType::Forest, "Forest",
        DARKGREEN, GREEN,
        1.0f, 5.0f, 0.4f, 0.9f, 0.6f, 1.0f,
        0.9f, 0.7f, 0.3f, 0.2f, 0.01f
    };

    // Hills
    m_biomes[static_cast<int>(BiomeType::Hills)] = {
        BiomeType::Hills, "Hills",
        BROWN, DARKBROWN,
        3.0f, 6.0f, 0.1f, 0.6f, 0.2f, 0.6f,
        0.4f, 0.3f, 0.2f, 0.3f, 0.03f
    };

    // Mountains
    m_biomes[static_cast<int>(BiomeType::Mountains)] = {
        BiomeType::Mountains, "Mountains",
        GRAY, LIGHTGRAY,
        5.0f, 15.0f, 0.0f, 0.3f, 0.1f, 0.4f,
        0.1f, 0.05f, 0.1f, 0.4f, 0.05f
    };

    // Desert
    m_biomes[static_cast<int>(BiomeType::Desert)] = {
        BiomeType::Desert, "Desert",
        YELLOW, GOLD,
        0.5f, 3.0f, 0.6f, 1.0f, 0.0f, 0.2f,
        0.05f, 0.01f, 0.05f, 0.1f, 0.02f
    };

    // Swamp
    m_biomes[static_cast<int>(BiomeType::Swamp)] = {
        BiomeType::Swamp, "Swamp",
        DARKGREEN, BROWN,
        -1.0f, 1.0f, 0.3f, 0.7f, 0.8f, 1.0f,
        0.8f, 0.4f, 0.9f, 0.1f, 0.01f
    };
}

float BiomeManager::CalculateBiomeScore(const BiomeData& biome, float height, float temperature, float humidity) const {
    float score = 0.0f;

    // Height score
    if (height >= biome.heightMin && height <= biome.heightMax) {
        score += 1.0f;
    } else {
        float heightDist = std::min(
            std::abs(height - biome.heightMin),
            std::abs(height - biome.heightMax)
        );
        score += std::max(0.0f, 1.0f - heightDist * 0.2f);
    }

    // Temperature score
    if (temperature >= biome.temperatureMin && temperature <= biome.temperatureMax) {
        score += 1.0f;
    } else {
        float tempDist = std::min(
            std::abs(temperature - biome.temperatureMin),
            std::abs(temperature - biome.temperatureMax)
        );
        score += std::max(0.0f, 1.0f - tempDist * 2.0f);
    }

    // Humidity score
    if (humidity >= biome.humidityMin && humidity <= biome.humidityMax) {
        score += 1.0f;
    } else {
        float humidityDist = std::min(
            std::abs(humidity - biome.humidityMin),
            std::abs(humidity - biome.humidityMax)
        );
        score += std::max(0.0f, 1.0f - humidityDist * 2.0f);
    }

    return score / 3.0f; // Normalize to 0-1 range
}