#include "world/Chunk.h"
#include "world/TerrainGenerator.h"
#include "world/World.h"
#include "world/WorldFeatureGenerator.h"
#include "world/BiomeManager.h"
#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#include <vector>
#include <cmath>
#include <algorithm>

static Color LerpCol(Color a, Color b, float t) {
    t = Clamp(t, 0.0f, 1.0f);
    return { (unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
             (unsigned char)(a.b + (b.b - a.b) * t), (unsigned char)(a.a + (b.a - a.a) * t) };
}

Chunk::Chunk(int x, int z, int size, float tileSize)
    : m_x(x), m_z(z), m_size(size), m_tileSize(tileSize)
 , m_generated(false), m_hasMesh(false)
{
    m_tiles.resize(size * size);
}
Chunk::~Chunk() { Unload(); }
void Chunk::Generate(const TerrainGenerator& terrainGenerator, World* world) {
    m_world = world;
    if (m_generated) return;
    GenerateTerrain(terrainGenerator, world);
    GenerateForestTrees(terrainGenerator, world);
    GenerateRocks(world);
    GenerateColors();
    m_generated = true;
}
void Chunk::BuildMesh() {
    if (!m_generated) return;
    if (m_hasMesh)      { UnloadModel(m_model);      m_hasMesh = false; }
    if (m_hasWaterMesh) { UnloadModel(m_waterModel); m_hasWaterMesh = false; }
    CreateTerrainMesh();   // opachi: terra + fondale sabbia + lati
    CreateWaterMesh();     // trasparenti: solo top acqua
    BuildGridLines();
    m_hasMesh = true;
}

void Chunk::BuildGridLines() {
    m_gridLines.clear();
    m_gridLines.reserve(m_size * m_size * 8);
    float s = m_tileSize;
    for (int z = 0; z < m_size; z++) {
        for (int x = 0; x < m_size; x++) {
            const TerrainTile& tile = GetTile(x, z);
            if (tile.hasWater) continue;  // niente griglia in acqua, basta
            int hh = (int)tile.height; if (hh < 1) hh = 1;
            float y = hh * s + 0.02f;
            float minX = x * s, maxX = (x + 1) * s;
            float minZ = z * s, maxZ = (z + 1) * s;
            m_gridLines.push_back({minX, y, minZ}); m_gridLines.push_back({maxX, y, minZ});
            m_gridLines.push_back({maxX, y, minZ}); m_gridLines.push_back({maxX, y, maxZ});
            m_gridLines.push_back({maxX, y, maxZ}); m_gridLines.push_back({minX, y, maxZ});
            m_gridLines.push_back({minX, y, maxZ}); m_gridLines.push_back({minX, y, minZ});
        }
    }
}

void Chunk::Render() {
    if (m_hasMesh) DrawModel(m_model, GetWorldPosition(), 1.0f, WHITE);
    RenderGrid();
}

void Chunk::RenderTrees(Model* roundTree, Model* pineTree) const {
    if ((!roundTree || roundTree->meshCount == 0) && (!pineTree || pineTree->meshCount == 0)) return;
    for (const ForestTreeInstance& tree : m_trees) {
        Model* model = tree.isPine ? pineTree : roundTree;
        if (!model || model->meshCount == 0) {
            model = tree.isPine ? roundTree : pineTree;
        }
        if (!model || model->meshCount == 0) continue;

        const Matrix matScale = MatrixScale(tree.scale, tree.scale, tree.scale);
        const Matrix matRot = MatrixRotateY(tree.yawDegrees * DEG2RAD);
        const Matrix matTrans = MatrixTranslate(tree.position.x, tree.position.y, tree.position.z);
        const Matrix matWorld = MatrixMultiply(MatrixMultiply(matScale, matRot), matTrans);
        const Matrix transform = MatrixMultiply(model->transform, matWorld);

        for (int i = 0; i < model->meshCount; ++i) {
            const int matIdx = model->meshMaterial[i];
            Material& mat = model->materials[matIdx];
            Color& diffuse = mat.maps[MATERIAL_MAP_DIFFUSE].color;
            const Color origColor = diffuse;

            // Green-dominant materials are foliage; bark and mushroom caps keep their original colors.
            const bool isLeaf = (origColor.g > origColor.r && origColor.g >= origColor.b);
            if (isLeaf) {
                const bool isDarkLayer = (origColor.g < 110);
                const float shade = isDarkLayer ? 0.78f : 1.0f;
                diffuse = {
                    static_cast<unsigned char>(tree.leafColor.r * shade),
                    static_cast<unsigned char>(tree.leafColor.g * shade),
                    static_cast<unsigned char>(tree.leafColor.b * shade),
                    255
                };
            }

            DrawMesh(model->meshes[i], mat, transform);
            diffuse = origColor;
        }
    }
}

void Chunk::RenderRocks(const std::vector<Model*>& rockModels, const std::vector<Vector3>& rockOffsets) const {
    if (rockModels.empty() || m_rocks.empty()) return;
    for (const RockInstance& rock : m_rocks) {
        const std::size_t idx = static_cast<std::size_t>(rock.variant) % rockModels.size();
        Model* model = rockModels[idx];
        if (!model || model->meshCount <= 0) continue;
        const Vector3 offset = (idx < rockOffsets.size()) ? rockOffsets[idx] : Vector3{ 0.0f, 0.0f, 0.0f };
        const Matrix matCenter = MatrixTranslate(offset.x, offset.y, offset.z);
        const Matrix matScale = MatrixScale(rock.scale, rock.scale, rock.scale);
        const Matrix matRot = MatrixRotateY(rock.yawDegrees * DEG2RAD);
        const Matrix matTrans = MatrixTranslate(rock.position.x, rock.position.y, rock.position.z);
        const Matrix worldMat = MatrixMultiply(MatrixMultiply(MatrixMultiply(matCenter, matScale), matRot), matTrans);
        for (int i = 0; i < model->meshCount; ++i) {
            const int matIdx = model->meshMaterial[i];
            DrawMesh(model->meshes[i], model->materials[matIdx], worldMat);
        }
    }
}

void Chunk::FilterRocks(const World* world) {
    if (!world || m_rocks.empty()) return;
    m_rocks.erase(
        std::remove_if(m_rocks.begin(), m_rocks.end(), [&](const RockInstance& rock) {
            const int fp = std::max(1, rock.footprint);
            const int baseTX = static_cast<int>(std::floor(rock.position.x / m_tileSize - (fp - 1) * 0.5f));
            const int baseTZ = static_cast<int>(std::floor(rock.position.z / m_tileSize - (fp - 1) * 0.5f));

            bool remove = false;
            for (int fz = 0; fz < fp && !remove; ++fz) {
                for (int fx = 0; fx < fp && !remove; ++fx) {
                    const int tx = baseTX + fx;
                    const int tz = baseTZ + fz;
                    float flatH = 0.0f;
                    if (world->GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH)) {
                        remove = true;
                        break;
                    }
                    for (int dz = -1; dz <= 1 && !remove; ++dz) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (world->IsRoadTile(tx + dx, tz + dz)) {
                                remove = true;
                                break;
                            }
                        }
                    }
                    const int lx = tx - m_x * m_size;
                    const int lz = tz - m_z * m_size;
                    if (!remove && lx >= 0 && lx < m_size && lz >= 0 && lz < m_size) {
                        const TerrainTile& tile = GetTile(lx, lz);
                        if (tile.isRoad || tile.isBridge) remove = true;
                    }
                }
            }
            if (remove) {
                for (int fz = 0; fz < fp; ++fz) {
                    for (int fx = 0; fx < fp; ++fx) {
                        const int lx = (baseTX + fx) - m_x * m_size;
                        const int lz = (baseTZ + fz) - m_z * m_size;
                        if (lx >= 0 && lx < m_size && lz >= 0 && lz < m_size) {
                            GetTile(lx, lz).hasRock = false;
                        }
                    }
                }
            }
            return remove;
        }),
        m_rocks.end());
}

void Chunk::GenerateRocks(World* world) {
    m_rocks.clear();
    for (TerrainTile& t : m_tiles) {
        t.hasRock = false;
    }

    const int baseX = m_x * m_size;
    const int baseZ = m_z * m_size;

    // Le rocce prima non avevano seed: ora seguono il sotto-seed Rocks
    // (0 per il mondo storico, quindi le rocce vecchie restano dov'erano).
    const uint32_t rockSalt = world ? worldseed::SeedSalt(world->GetSeed(), worldseed::System::Rocks) : 0u;
    auto hash2D = [rockSalt](int x, int z, uint32_t salt) -> uint32_t {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u + salt * 2147483647u + rockSalt;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    };

    auto isTileValidForRock = [&](int lx, int lz) -> bool {
        if (lx < 0 || lx >= m_size || lz < 0 || lz >= m_size) return false;
        const TerrainTile& tile = GetTile(lx, lz);
        if (tile.hasWater || tile.hasVegetation || tile.hasRock || tile.isRoad || tile.isBridge) return false;
        const int wx = baseX + lx;
        const int wz = baseZ + lz;
        if (world) {
            float flatH = 0.0f;
            if (world->GetFlattenedHeight(wx + 0.5f, wz + 0.5f, flatH)) return false;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (world->IsRoadTile(wx + dx, wz + dz)) return false;
                }
            }
        }
        return true;
    };

    // Low-frequency cluster map so rocks form natural outcrops instead of uniform scatter.
    auto clusterDensity = [&](int wx, int wz) -> float {
        const float rockPhase = static_cast<float>(rockSalt & 0xFFFFu) * 0.001f;
        const float n1 = std::sin(static_cast<float>(wx) * 0.14f + rockPhase + std::cos(static_cast<float>(wz) * 0.11f) * 1.3f);
        const float n2 = std::cos(static_cast<float>(wz) * 0.16f - std::sin(static_cast<float>(wx) * 0.12f) * 1.1f);
        return (n1 * 0.5f + n2 * 0.5f) * 0.5f + 0.5f; // 0..1
    };

    auto isFlatAt = [&](int lx, int lz) -> bool {
        if (lx <= 0 || lx >= m_size - 1 || lz <= 0 || lz >= m_size - 1) return false;
        const float h = GetTile(lx, lz).height;
        return std::fabs(h - GetTile(lx - 1, lz).height) < 0.01f &&
               std::fabs(h - GetTile(lx + 1, lz).height) < 0.01f &&
               std::fabs(h - GetTile(lx, lz - 1).height) < 0.01f &&
               std::fabs(h - GetTile(lx, lz + 1).height) < 0.01f;
    };

    auto isFlat2x2 = [&](int lx, int lz) -> bool {
        if (lx <= 0 || lx >= m_size - 2 || lz <= 0 || lz >= m_size - 2) return false;
        const float h = GetTile(lx, lz).height;
        for (int fz = 0; fz < 2; ++fz) {
            for (int fx = 0; fx < 2; ++fx) {
                if (!isTileValidForRock(lx + fx, lz + fz)) return false;
                if (!isFlatAt(lx + fx, lz + fz)) return false;
                if (std::fabs(GetTile(lx + fx, lz + fz).height - h) >= 0.01f) return false;
            }
        }
        return true;
    };

    auto placeSmallRock = [&](int lx, int lz, float scale, int variant, uint32_t seedHash, float jitterScale) {
        TerrainTile& tile = GetTile(lx, lz);
        tile.hasRock = true;

        const int wx = baseX + lx;
        const int wz = baseZ + lz;
        const float jx = ((static_cast<float>(seedHash & 0xFFu) / 255.0f) - 0.5f) * jitterScale * m_tileSize;
        const float jz = ((static_cast<float>((seedHash >> 8) & 0xFFu) / 255.0f) - 0.5f) * jitterScale * m_tileSize;
        const float yaw = static_cast<float>((seedHash >> 16) & 0xFFu) / 255.0f * 360.0f;

        RockInstance rock;
        rock.position = {
            (static_cast<float>(wx) + 0.5f) * m_tileSize + jx,
            static_cast<float>(tile.height) - 0.10f * m_tileSize,
            (static_cast<float>(wz) + 0.5f) * m_tileSize + jz
        };
        rock.yawDegrees = yaw;
        rock.scale = scale;
        rock.variant = variant;
        rock.footprint = 1;
        m_rocks.push_back(rock);
    };

    auto placeLargeBoulder = [&](int lx, int lz, float scale, int variant, uint32_t seedHash) {
        const float groundY = static_cast<float>(GetTile(lx, lz).height) - 0.10f * m_tileSize;
        for (int fz = 0; fz < 2; ++fz) {
            for (int fx = 0; fx < 2; ++fx) {
                GetTile(lx + fx, lz + fz).hasRock = true;
            }
        }

        const int wx = baseX + lx;
        const int wz = baseZ + lz;
        const float yaw = static_cast<float>((seedHash >> 16) & 0xFFu) / 255.0f * 360.0f;

        RockInstance rock;
        rock.position = {
            (static_cast<float>(wx) + 1.0f) * m_tileSize,
            groundY,
            (static_cast<float>(wz) + 1.0f) * m_tileSize
        };
        rock.yawDegrees = yaw;
        rock.scale = scale;
        rock.variant = variant;
        rock.footprint = 2;
        m_rocks.push_back(rock);
    };

    // Pass 1: Large 2x2 boulders & monoliths in rocky outcrop zones.
    for (int lz = 2; lz < m_size - 2; lz += 5) {
        for (int lx = 2; lx < m_size - 2; lx += 5) {
            if (!isFlat2x2(lx, lz)) continue;

            const int wx = baseX + lx;
            const int wz = baseZ + lz;
            const float density = clusterDensity(wx, wz);
            if (density < 0.55f) continue;

            const uint32_t h = hash2D(wx, wz, 29u);
            const float roll = static_cast<float>(h & 0xFFFFu) / 65535.0f;
            if (roll > 0.30f) continue;

            const int variant = 3 + static_cast<int>((h >> 24) % 3u); // 3, 4, 5
            const float scale = 0.96f + (static_cast<float>((h >> 16) & 0xFFu) / 255.0f) * 0.22f;
            placeLargeBoulder(lx, lz, scale, variant, h);

            // Scatter 1..2 smaller companion rocks right around the boulder.
            static constexpr int kRing[12][2] = {
                {-1, 0}, {-1, 1}, {2, 0}, {2, 1},
                {0, -1}, {1, -1}, {0, 2}, {1, 2},
                {-1, -1}, {2, -1}, {-1, 2}, {2, 2}
            };
            const int companions = 1 + static_cast<int>((h >> 8) & 0x1u);
            int placed = 0;
            const int startIdx = static_cast<int>((h >> 4) % 12u);
            for (int k = 0; k < 12 && placed < companions; ++k) {
                const int idx = (startIdx + k) % 12;
                const int nlx = lx + kRing[idx][0];
                const int nlz = lz + kRing[idx][1];
                if (!isTileValidForRock(nlx, nlz) || !isFlatAt(nlx, nlz)) continue;
                const uint32_t ch = hash2D(baseX + nlx, baseZ + nlz, 83u + static_cast<uint32_t>(k));
                const float cScale = 0.62f + (static_cast<float>((ch >> 16) & 0xFFu) / 255.0f) * 0.35f;
                const int cVar = static_cast<int>((ch >> 24) % 3u);
                placeSmallRock(nlx, nlz, cScale, cVar, ch, 0.10f);
                ++placed;
            }
        }
    }

    // Pass 2: Small/medium 1x1 rock clusters.
    for (int lz = 1; lz < m_size - 1; lz += 3) {
        for (int lx = 1; lx < m_size - 1; lx += 3) {
            if (!isTileValidForRock(lx, lz) || !isFlatAt(lx, lz)) continue;

            const int wx = baseX + lx;
            const int wz = baseZ + lz;
            const float density = clusterDensity(wx, wz);
            const float chance = (density > 0.60f) ? 0.22f : 0.03f;

            const uint32_t h = hash2D(wx, wz, 13u);
            const float roll = static_cast<float>(h & 0xFFFFu) / 65535.0f;
            if (roll > chance) continue;

            const float mainScale = 0.92f + (static_cast<float>((h >> 16) & 0xFFu) / 255.0f) * 0.30f;
            const int mainVar = static_cast<int>((h >> 24) % 3u);
            placeSmallRock(lx, lz, mainScale, mainVar, h, 0.08f);

            const int companions = 1 + static_cast<int>((h >> 20) & 0x1u);
            static constexpr int kOffsets[8][2] = {
                {1, 0}, {-1, 0}, {0, 1}, {0, -1},
                {1, 1}, {-1, 1}, {1, -1}, {-1, -1}
            };
            int placed = 0;
            const int startIdx = static_cast<int>((h >> 4) & 0x7u);
            for (int k = 0; k < 8 && placed < companions; ++k) {
                const int idx = (startIdx + k) & 7;
                const int nlx = lx + kOffsets[idx][0];
                const int nlz = lz + kOffsets[idx][1];
                if (!isTileValidForRock(nlx, nlz) || !isFlatAt(nlx, nlz)) continue;
                const uint32_t ch = hash2D(baseX + nlx, baseZ + nlz, 71u + static_cast<uint32_t>(k));
                const float compScale = 0.55f + (static_cast<float>((ch >> 16) & 0xFFu) / 255.0f) * 0.28f;
                const int compVar = static_cast<int>((ch >> 24) % 3u);
                placeSmallRock(nlx, nlz, compScale, compVar, ch, 0.10f);
                ++placed;
            }
        }
    }
}

void Chunk::FilterTrees(const World* world) {
    if (!world || m_trees.empty()) return;
    m_trees.erase(
        std::remove_if(m_trees.begin(), m_trees.end(), [&](const ForestTreeInstance& tree) {
            const int tx = static_cast<int>(std::floor(tree.position.x / m_tileSize));
            const int tz = static_cast<int>(std::floor(tree.position.z / m_tileSize));
            float flatH = 0.0f;
            bool remove = world->GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH);
            if (!remove) {
                for (int dz = -1; dz <= 1 && !remove; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (world->IsRoadTile(tx + dx, tz + dz)) {
                            remove = true;
                            break;
                        }
                    }
                }
            }
            if (remove) {
                const int lx = tx - m_x * m_size;
                const int lz = tz - m_z * m_size;
                if (lx >= 0 && lx < m_size && lz >= 0 && lz < m_size) {
                    GetTile(lx, lz).hasVegetation = false;
                }
            }
            return remove;
        }),
        m_trees.end());
}

void Chunk::RenderWater() {
    if (m_hasWaterMesh) DrawModel(m_waterModel, GetWorldPosition(), 1.0f, WHITE);
}

void Chunk::RenderGrid() const {
    if (m_gridLines.empty()) return;
    Vector3 wp = GetWorldPosition();
    rlPushMatrix(); rlTranslatef(wp.x, wp.y, wp.z);
    rlBegin(RL_LINES); rlColor4ub(80, 80, 80, 90);
    for (auto& v : m_gridLines) rlVertex3f(v.x, v.y, v.z);
    rlEnd(); rlPopMatrix();
}
void Chunk::Unload() {
    if (m_hasMesh)      { UnloadModel(m_model);      m_hasMesh = false; }
    if (m_hasWaterMesh) { UnloadModel(m_waterModel); m_hasWaterMesh = false; }
    m_trees.clear(); m_trees.shrink_to_fit();
    m_rocks.clear(); m_rocks.shrink_to_fit();
    m_gridLines.clear(); m_gridLines.shrink_to_fit();
    m_generated = false;
}
Vector3 Chunk::GetWorldPosition() const { return { m_x * m_size * m_tileSize, 0.0f, m_z * m_size * m_tileSize }; }

float Chunk::GetHeightAt(float localX, float localZ) const {
    if (!m_generated) return 0.0f;
    int tileX = (int)(localX / m_tileSize);
    int tileZ = (int)(localZ / m_tileSize);
    if (tileX < 0 || tileX >= m_size || tileZ < 0 || tileZ >= m_size) return 0.0f;
    const TerrainTile& t = GetTile(tileX, tileZ);
    return t.hasWater ? t.waterHeight : t.height;
}

void Chunk::GenerateTerrain(const TerrainGenerator& terrainGenerator, World* world) {
    const int chunkOffsetX = m_x * m_size;
    const int chunkOffsetZ = m_z * m_size;

    // Solo se qualcuno genera un chunk senza World (nel gioco non succede).
    // Va reinizializzato se il seed cambia, altrimenti resta il primo mondo.
    static BiomeManager fallbackBiome;
    static unsigned int fallbackSeed = 0;
    static bool fallbackReady = false;
    if (!fallbackReady || fallbackSeed != terrainGenerator.GetSeed()) {
        fallbackBiome.Initialize(terrainGenerator.GetSeed());
        fallbackSeed = terrainGenerator.GetSeed();
        fallbackReady = true;
    }
    const BiomeManager& biomeManager = world ? world->GetBiomeManager() : fallbackBiome;
    const std::vector<int> rawBiomes = biomeManager.GetRawBiomeArea(chunkOffsetX, chunkOffsetZ, m_size, m_size);

    for (int z = 0; z < m_size; z++) {
        for (int x = 0; x < m_size; x++) {
            int index = z * m_size + x;
            TerrainTile& tile = m_tiles[index];
            int worldX = chunkOffsetX + x;
            int worldZ = chunkOffsetZ + z;

            int level = terrainGenerator.GenerateHeightLevel(worldX, worldZ);

            // Acqua = terreno sotto il livello del mare
            tile.height = (float)level;
            if (level < TerrainGenerator::SEA_LEVEL) {
                tile.hasWater    = true;
                tile.waterHeight = (float)TerrainGenerator::SEA_LEVEL;
                tile.waterFeature = 1;
            } else {
                tile.hasWater    = false;
                tile.waterHeight = 0.0f;
                tile.waterFeature = 0;
            }

            int roadH = 0;
            tile.isRoad = world ? world->GetRoadHeight(worldX, worldZ, roadH) : false;
            tile.isBridge = false;

            // Override: dentro un villaggio, appiattisci e asciuga
            if (world) {
                float flatH = 0.0f;
                if (world->GetFlattenedHeight(worldX + 0.5f, worldZ + 0.5f, flatH)) {
                    tile.height      = flatH;
                    tile.hasWater    = false;
                    tile.waterHeight = 0.0f;
                    tile.waterFeature = 0;
                } else if (tile.isRoad) {
                    tile.isBridge     = (level < TerrainGenerator::SEA_LEVEL);
                    tile.height       = static_cast<float>(roadH);
                    tile.hasWater     = false;
                    tile.waterHeight  = 0.0f;
                    tile.waterFeature = 0;
                }
            }

            const int rawVal = rawBiomes[static_cast<std::size_t>(index)];
            const int zone = (rawVal >> 8) & 0xF;
            const int rawId = rawVal & 0xFF;
            BiomeType biome = (rawId >= 0 && rawId < static_cast<int>(BiomeType::COUNT))
                ? static_cast<BiomeType>(rawId)
                : BiomeType::Plains;

            float layerTemp = 0.52f;
            if (zone == 1) layerTemp = 0.85f;
            else if (zone == 3) layerTemp = 0.28f;
            else if (zone == 4) layerTemp = 0.12f;

            if (tile.hasWater) {
                biome = BiomeType::Ocean;
            } else if (level >= 13 || (level >= 11 && zone >= 3)) {
                biome = BiomeType::Mountains;
            } else if (level <= TerrainGenerator::SEA_LEVEL + 1 && biome != BiomeType::Swamp && zone != 4) {
                biome = BiomeType::Beach;
            } else if (level >= 10 && biome != BiomeType::Mountains) {
                biome = BiomeType::Hills;
            }

            tile.temperature = layerTemp;
            tile.humidity    = terrainGenerator.GenerateHumidity(worldX, worldZ);
            tile.biomeType   = static_cast<int>(biome);
            tile.hasVegetation = false;
        }
    }
}

void Chunk::GenerateForestTrees(const TerrainGenerator& terrainGenerator, World* world) {
    m_trees.clear();
    const int chunkOffsetX = m_x * m_size;
    const int chunkOffsetZ = m_z * m_size;
    const unsigned int seed = world ? worldseed::SubSeed(world->GetSeed(), worldseed::System::Vegetation) : terrainGenerator.GetSeed();

    auto hashFloat = [seed](int x, int z, unsigned int salt) -> float {
        unsigned int h = seed ^ salt;
        h ^= static_cast<unsigned int>(x) * 374761393u;
        h ^= static_cast<unsigned int>(z) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= (h >> 16);
        return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
    };

    // Place at most 1 tree per 2x2 tile cell so forests stay dense yet walkable.
    for (int z = 0; z < m_size; z += 2) {
        for (int x = 0; x < m_size; x += 2) {
            const int cellX = (chunkOffsetX + x) >> 1;
            const int cellZ = (chunkOffsetZ + z) >> 1;
            const float cellPick = hashFloat(cellX, cellZ, 0x13579BDFu);
            const int subIdx = static_cast<int>(cellPick * 4.0f) & 3;
            const int lx = std::min(m_size - 1, x + (subIdx & 1));
            const int lz = std::min(m_size - 1, z + ((subIdx >> 1) & 1));

            const TerrainTile& tile = GetTile(lx, lz);
            if (tile.hasWater || tile.isRoad || tile.isBridge) continue;

            float density = 0.0f;
            float pineRatio = 0.35f;
            switch (tile.biomeType) {
                case 3: // Forest
                    density = 0.78f;
                    pineRatio = (tile.temperature < 0.55f || tile.height >= 9.0f) ? 0.65f : 0.35f;
                    break;
                case 4: // Hills
                    density = 0.32f;
                    pineRatio = 0.75f;
                    break;
                case 7: // Swamp
                    density = 0.28f;
                    pineRatio = 0.45f;
                    break;
                case 2: // Plains
                    density = 0.10f;
                    pineRatio = 0.15f;
                    break;
                default:
                    continue;
            }

            const int worldX = chunkOffsetX + lx;
            const int worldZ = chunkOffsetZ + lz;
            if (hashFloat(cellX, cellZ, 0x2468ACE1u) >= density) continue;

            if (world) {
                float flatH = 0.0f;
                if (world->GetFlattenedHeight(worldX + 0.5f, worldZ + 0.5f, flatH)) continue;
                bool nearRoad = false;
                for (int dz = -1; dz <= 1 && !nearRoad; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (world->IsRoadTile(worldX + dx, worldZ + dz)) {
                            nearRoad = true;
                            break;
                        }
                    }
                }
                if (nearRoad) continue;
            }

            const float jitterX = (hashFloat(worldX, worldZ, 0x11111111u) - 0.5f) * 0.36f;
            const float jitterZ = (hashFloat(worldX, worldZ, 0x22222222u) - 0.5f) * 0.36f;
            const float yawDegrees = hashFloat(worldX, worldZ, 0x33333333u) * 360.0f;
            const float scale = 0.85f + hashFloat(worldX, worldZ, 0x44444444u) * 0.35f;
            const bool isPine = hashFloat(worldX, worldZ, 0x55555555u) < pineRatio;

            const bool isCold = (tile.temperature < 0.35f);
            Color leafBase = {78, 160, 60, 255};
            switch (tile.biomeType) {
                case 2: // Plains
                    leafBase = isCold ? Color{120, 160, 135, 255} : Color{86, 172, 62, 255};
                    break;
                case 3: // Forest
                    leafBase = isCold ? Color{42, 98, 78, 255} : Color{44, 122, 42, 255};
                    break;
                case 4: // Hills
                    leafBase = isCold ? Color{115, 135, 128, 255} : Color{115, 138, 68, 255};
                    break;
                case 7: // Swamp
                    leafBase = Color{62, 96, 48, 255};
                    break;
                default:
                    break;
            }
            const int vDelta = static_cast<int>((hashFloat(worldX, worldZ, 0x66666666u) - 0.5f) * 18.0f);
            const auto clampCh = [](int v) -> unsigned char {
                return static_cast<unsigned char>(std::max(0, std::min(255, v)));
            };

            ForestTreeInstance tree;
            tree.position = {
                (static_cast<float>(worldX) + 0.5f + jitterX) * m_tileSize,
                tile.height * m_tileSize,
                (static_cast<float>(worldZ) + 0.5f + jitterZ) * m_tileSize
            };
            tree.yawDegrees = yawDegrees;
            tree.scale = scale;
            tree.isPine = isPine;
            tree.leafColor = {
                clampCh(static_cast<int>(leafBase.r) + vDelta),
                clampCh(static_cast<int>(leafBase.g) + vDelta),
                clampCh(static_cast<int>(leafBase.b) + vDelta),
                255
            };
            GetTile(lx, lz).hasVegetation = true;
            m_trees.push_back(tree);
        }
    }
}
void Chunk::GenerateColors() { for (int z=0;z<m_size;z++) for(int x=0;x<m_size;x++) GenerateTileColors(GetTile(x,z)); }
bool Chunk::ShouldHaveVegetation(int biomeType, float randomValue) const {
    switch (biomeType) { case 0: return false; case 1: return randomValue<0.1f; case 2: return randomValue<0.6f; case 3: return randomValue<0.9f; case 4: return randomValue<0.4f; case 5: return randomValue<0.2f; case 6: return randomValue<0.05f; case 7: return randomValue<0.8f; default: return randomValue<0.3f; } }
void Chunk::GenerateTileColors(TerrainTile& tile) const {
    switch (tile.biomeType) { case 0: tile.baseColor=DARKBLUE; tile.detailColor=BLUE; break; case 1: tile.baseColor=BEIGE; tile.detailColor=BROWN; break; case 2: tile.baseColor=GREEN; tile.detailColor=LIME; break; case 3: tile.baseColor=DARKGREEN; tile.detailColor=GREEN; break; case 4: tile.baseColor=BROWN; tile.detailColor=DARKBROWN; break; case 5: tile.baseColor=GRAY; tile.detailColor=LIGHTGRAY; break; case 6: tile.baseColor=GOLD; tile.detailColor=YELLOW; break; case 7: tile.baseColor=DARKGREEN; tile.detailColor=BROWN; break; default: tile.baseColor=GREEN; tile.detailColor=GREEN; break; } }
void Chunk::CreateTerrainMesh() {
    std::vector<Vector3> verts; std::vector<Vector2> texs; std::vector<Vector3> norms; std::vector<Color> cols;
    verts.reserve(m_size*m_size*32); texs.reserve(m_size*m_size*32); norms.reserve(m_size*m_size*32); cols.reserve(m_size*m_size*32);

    const float s = m_tileSize;
    const Color earthColor = {140, 100,  50, 255};
    const Color sandColor  = {210, 180, 120, 255};
    const Color waterSide  = { 30, 100, 170, 255}; // blu opaco, per lati terra sotto il pelo
    const int maxDepth = TerrainGenerator::SEA_LEVEL - 1;

    auto getTopColor = [&](const TerrainTile& t, int wx, int wz) -> Color {
        unsigned int h = static_cast<unsigned int>(wx * 374761393U ^ wz * 668265263U);
        h = h * 1664525U + 1013904223U;
        const float nv = (static_cast<float>(h & 0xFFFFU) / 65535.0f) * 2.0f - 1.0f;
        const int nd = static_cast<int>(nv * 10.0f);
        const float heightShade = 0.85f + 0.15f * Clamp(t.height / 20.0f, 0.0f, 1.0f);

        Color base;
        if (t.isBridge) {
            base = {135, 96, 58, 255}; // ponte in legno su acqua
        } else if (t.isRoad) {
            base = {160, 130, 90, 255}; // sentiero in terra battuta
        } else {
            const bool isCold = (t.temperature < 0.35f);
            switch (t.biomeType) {
                case 1:  base = {210, 190, 140, 255}; break; // Beach
                case 2:  base = isCold ? Color{135, 165, 145, 255} : Color{ 78, 160,  60, 255}; break; // Plains (cool/temperate)
                case 3:  base = isCold ? Color{ 38,  88,  72, 255} : Color{ 34, 100,  34, 255}; break; // Forest (taiga/temperate)
                case 4:  base = isCold ? Color{130, 142, 138, 255} : Color{110, 130,  70, 255}; break; // Hills
                case 5:
                    base = (t.height >= 14.0f || isCold) ? Color{225, 232, 240, 255}
                                                         : Color{155, 150, 140, 255};
                    break; // Mountains
                case 6:  base = {210, 175, 100, 255}; break; // Desert
                case 7:  base = { 55,  88,  45, 255}; break; // Swamp
                default: base = { 78, 160,  60, 255}; break;
            }
        }

        const auto clampCh = [](int v) -> unsigned char {
            return static_cast<unsigned char>(std::max(0, std::min(255, v)));
        };
        return {
            clampCh(static_cast<int>(base.r * heightShade) + nd),
            clampCh(static_cast<int>(base.g * heightShade) + nd),
            clampCh(static_cast<int>(base.b * heightShade)),
            255
        };
    };

    for (int z = 0; z < m_size; ++z) {
        for (int x = 0; x < m_size; ++x) {
            const TerrainTile& t = GetTile(x, z);
            int level = (int)t.height; if (level < 1) level = 1;
            const bool hasWater = t.hasWater;
            const int waterH = hasWater ? (int)t.waterHeight : 0;

            const float minX = x * s, maxX = (x + 1) * s;
            const float minZ = z * s, maxZ = (z + 1) * s;
            const int worldX = m_x * m_size + x;
            const int worldZ = m_z * m_size + z;

            if (hasWater) {
    const Color floorDeep = { 35, 70, 115, 255 };
    auto fc = [&](int vx, int vz) {
        float d = Clamp(VertexWaterDepth(vx, vz) / (float)maxDepth, 0.0f, 1.0f);
        return LerpCol(sandColor, floorDeep, d);
    };
    float yFloor = (float)(waterH - maxDepth) * s;
    AddQuadColors(verts, texs, norms, cols,
        {minX, yFloor, minZ}, {minX, yFloor, maxZ}, {maxX, yFloor, maxZ}, {maxX, yFloor, minZ},
        fc(x, z), fc(x, z + 1), fc(x + 1, z + 1), fc(x + 1, z), {0, 1, 0});
} else {
                // Top prato / bioma / sentiero
                float yT = (float)level * s;
                Color topColor = getTopColor(t, worldX, worldZ);
                AddQuadTilted(verts, texs, norms, cols,
                    {minX, yT, minZ}, {minX, yT, maxZ}, {maxX, yT, maxZ}, {maxX, yT, minZ},
                    topColor, {0, 1, 0});

                // Base del lato: se vicino è acqua -> waterH (così il pelo copre);
                // se vicino è terra -> altezza vicino; se fuori chunk -> level (nessun lato).
                auto baseFor = [&](int xx, int zz) -> int {
    if (xx < 0 || xx >= m_size || zz < 0 || zz >= m_size) {
        if (!m_world) return level;
        int nh; bool nw;
        m_world->GetTileSurface(m_x * m_size + xx, m_z * m_size + zz, nh, nw);
        if (nw) return 0;
        nh = std::max(nh, 1);
        return (nh > level) ? level : nh;
    }
    const TerrainTile& n = GetTile(xx, zz);
    if (n.hasWater) return 0;
    return ((int)n.height > level) ? level : (int)n.height;
};
                int bXm = baseFor(x-1, z);
                int bXp = baseFor(x+1, z);
                int bZm = baseFor(x, z-1);
                int bZp = baseFor(x, z+1);

                for (int y = 0; y < level; ++y) {
                    float yB = y * s, yT2 = yB + s;
                    // Sotto il pelo dell'acqua -> blu (sommerso). Sopra -> terra marrone.
                    Color sideColor = (y >= TerrainGenerator::SEA_LEVEL) ? earthColor : waterSide;
                    if (bXm < y + 1) AddQuad(verts, texs, norms, cols,
                        {minX, yB, minZ}, {minX, yB, maxZ}, {minX, yT2, maxZ}, {minX, yT2, minZ},
                        sideColor, {-1, 0, 0});
                    if (bXp < y + 1) AddQuad(verts, texs, norms, cols,
                        {maxX, yB, minZ}, {maxX, yT2, minZ}, {maxX, yT2, maxZ}, {maxX, yB, maxZ},
                        sideColor, { 1, 0, 0});
                   if (bZm < y + 1) AddQuad(verts, texs, norms, cols,
    {minX, yB, minZ}, {minX, yT2, minZ}, {maxX, yT2, minZ}, {maxX, yB, minZ},
    sideColor, {0, 0, -1});
if (bZp < y + 1) AddQuad(verts, texs, norms, cols,
    {minX, yB, maxZ}, {maxX, yB, maxZ}, {maxX, yT2, maxZ}, {minX, yT2, maxZ},
    sideColor, {0, 0, 1});
                }
            }
        }
    }

    m_mesh = {0};
    int vc = (int)verts.size();
    m_mesh.vertexCount   = vc;
    m_mesh.triangleCount = vc / 3;
    m_mesh.vertices  = (float*)MemAlloc(vc * 3 * sizeof(float));
    m_mesh.texcoords = (float*)MemAlloc(vc * 2 * sizeof(float));
    m_mesh.normals   = (float*)MemAlloc(vc * 3 * sizeof(float));
    m_mesh.colors    = (unsigned char*)MemAlloc(vc * 4 * sizeof(unsigned char));
    for (int i = 0; i < vc; i++) {
        m_mesh.vertices[i*3+0]  = verts[i].x;  m_mesh.vertices[i*3+1]  = verts[i].y;  m_mesh.vertices[i*3+2]  = verts[i].z;
        m_mesh.texcoords[i*2+0] = texs[i].x;   m_mesh.texcoords[i*2+1] = texs[i].y;
        m_mesh.normals[i*3+0]   = norms[i].x;  m_mesh.normals[i*3+1]   = norms[i].y;  m_mesh.normals[i*3+2]   = norms[i].z;
        m_mesh.colors[i*4+0]    = cols[i].r;   m_mesh.colors[i*4+1]    = cols[i].g;
        m_mesh.colors[i*4+2]    = cols[i].b;   m_mesh.colors[i*4+3]    = cols[i].a;
    }
    UploadMesh(&m_mesh, false);
    m_model = LoadModelFromMesh(m_mesh);
    if (m_hasShader) m_model.materials[0].shader = m_shader;
}

void Chunk::CreateWaterMesh() {
    std::vector<Vector3> verts; std::vector<Vector2> texs; std::vector<Vector3> norms; std::vector<Color> cols;
    verts.reserve(m_size*m_size*6); texs.reserve(m_size*m_size*6); norms.reserve(m_size*m_size*6); cols.reserve(m_size*m_size*6);

    const float s = m_tileSize;
    const int maxDepth = TerrainGenerator::SEA_LEVEL - 1;

    const Color shallow = {  40, 190, 215, 110 };   // turchese, abbastanza coprente da non far virare la sabbia al grigio
    const Color deep    = {  20,  60, 130, 235 };

    // Colore dell'acqua in un vertice (vx,vz) della griglia del chunk, in base alla profondità media attorno
    auto wc = [&](int vx, int vz) {
        float d = Clamp(VertexWaterDepth(vx, vz) / (float)maxDepth, 0.0f, 1.0f);
        return LerpCol(shallow, deep, d);
    };

    for (int z = 0; z < m_size; ++z) {
        for (int x = 0; x < m_size; ++x) {
            const TerrainTile& t = GetTile(x, z);
            if (!t.hasWater) continue;
            int waterH = (int)t.waterHeight;

            const float minX = x * s, maxX = (x + 1) * s;
            const float minZ = z * s, maxZ = (z + 1) * s;
            float yW = (float)waterH * s;

            AddQuadColors(verts, texs, norms, cols,
                {minX, yW, minZ}, {minX, yW, maxZ}, {maxX, yW, maxZ}, {maxX, yW, minZ},
                wc(x, z), wc(x, z + 1), wc(x + 1, z + 1), wc(x + 1, z), {0, 1, 0});
        }
    }

    m_waterMesh = {0};
    int vc = (int)verts.size();
    m_waterMesh.vertexCount   = vc;
    m_waterMesh.triangleCount = vc / 3;
    if (vc > 0) {
        m_waterMesh.vertices  = (float*)MemAlloc(vc * 3 * sizeof(float));
        m_waterMesh.texcoords = (float*)MemAlloc(vc * 2 * sizeof(float));
        m_waterMesh.normals   = (float*)MemAlloc(vc * 3 * sizeof(float));
        m_waterMesh.colors    = (unsigned char*)MemAlloc(vc * 4 * sizeof(unsigned char));
        for (int i = 0; i < vc; i++) {
            m_waterMesh.vertices[i*3+0]  = verts[i].x;  m_waterMesh.vertices[i*3+1]  = verts[i].y;  m_waterMesh.vertices[i*3+2]  = verts[i].z;
            m_waterMesh.texcoords[i*2+0] = texs[i].x;   m_waterMesh.texcoords[i*2+1] = texs[i].y;
            m_waterMesh.normals[i*3+0]   = norms[i].x;  m_waterMesh.normals[i*3+1]   = norms[i].y;  m_waterMesh.normals[i*3+2]   = norms[i].z;
            m_waterMesh.colors[i*4+0]    = cols[i].r;   m_waterMesh.colors[i*4+1]    = cols[i].g;
            m_waterMesh.colors[i*4+2]    = cols[i].b;   m_waterMesh.colors[i*4+3]    = cols[i].a;
        }
        UploadMesh(&m_waterMesh, false);
        m_waterModel = LoadModelFromMesh(m_waterMesh);
        if (m_hasShader) m_waterModel.materials[0].shader = m_shader;
        m_hasWaterMesh = true;
    }
}


// Profondità media nel vertice (vx,vz) di 0..m_size: i tile di terra contano 0, quindi alla riva sfuma.
float Chunk::VertexWaterDepth(int vx, int vz) const {
    float sum = 0.0f;
    for (int dz = -1; dz <= 0; ++dz)
        for (int dx = -1; dx <= 0; ++dx) {
            int tx = std::clamp(vx + dx, 0, m_size - 1);
            int tz = std::clamp(vz + dz, 0, m_size - 1);
            const TerrainTile& t = GetTile(tx, tz);
            if (!t.hasWater) continue;
            int level = std::max((int)t.height, 1);
            sum += (float)((int)t.waterHeight - level);
        }
    return sum * 0.25f;
}

void Chunk::AddQuadColors(std::vector<Vector3>& v, std::vector<Vector2>& t, std::vector<Vector3>& n,
                          std::vector<Color>& c, Vector3 v1, Vector3 v2, Vector3 v3, Vector3 v4,
                          Color c1, Color c2, Color c3, Color c4, Vector3 nr) {
    v.push_back(v1); t.push_back({0,0}); n.push_back(nr); c.push_back(c1);
    v.push_back(v2); t.push_back({1,0}); n.push_back(nr); c.push_back(c2);
    v.push_back(v3); t.push_back({1,1}); n.push_back(nr); c.push_back(c3);
    v.push_back(v1); t.push_back({0,0}); n.push_back(nr); c.push_back(c1);
    v.push_back(v3); t.push_back({1,1}); n.push_back(nr); c.push_back(c3);
    v.push_back(v4); t.push_back({0,1}); n.push_back(nr); c.push_back(c4);
}

void Chunk::AddQuadTilted(std::vector<Vector3>& vertices, std::vector<Vector2>& texCoords, std::vector<Vector3>& normals, std::vector<Color>& colors, Vector3 v1, Vector3 v2, Vector3 v3, Vector3 v4, Color color, Vector3 customNormal) {
    vertices.push_back(v1); texCoords.push_back({0,0}); normals.push_back(customNormal); colors.push_back(color);
    vertices.push_back(v2); texCoords.push_back({1,0}); normals.push_back(customNormal); colors.push_back(color);
    vertices.push_back(v3); texCoords.push_back({1,1}); normals.push_back(customNormal); colors.push_back(color);
    vertices.push_back(v1); texCoords.push_back({0,0}); normals.push_back(customNormal); colors.push_back(color);
    vertices.push_back(v3); texCoords.push_back({1,1}); normals.push_back(customNormal); colors.push_back(color);
    vertices.push_back(v4); texCoords.push_back({0,1}); normals.push_back(customNormal); colors.push_back(color);
}
Color Chunk::BlendColors(Color c1, Color c2, float f) const { f=Clamp(f,0.0f,1.0f); return {(unsigned char)(c1.r+(c2.r-c1.r)*f),(unsigned char)(c1.g+(c2.g-c1.g)*f),(unsigned char)(c1.b+(c2.b-c1.b)*f),255}; }
void Chunk::AddQuad(std::vector<Vector3>& vertices, std::vector<Vector2>& texCoords, std::vector<Vector3>& normals, std::vector<Color>& colors, Vector3 v1, Vector3 v2, Vector3 v3, Vector3 v4, Color color, Vector3 normal) { AddQuadTilted(vertices, texCoords, normals, colors, v1, v2, v3, v4, color, normal); }