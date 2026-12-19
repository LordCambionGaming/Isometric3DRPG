#include "world/World.h"
#include "world/Chunk.h"
#include "world/TerrainGenerator.h"
#include <iostream>
#include <cmath>
#include <chrono>
#include <algorithm>
#include <array>
#include <queue>
#include <set>
#include <rlgl.h>

World::World()
    : m_terrainGenerator(nullptr)
    , m_lastPlayerPosition({0.0f, 0.0f, 0.0f})
    , m_lastChunkX(0)
    , m_lastChunkZ(0)
    , m_lastUpdateTime(0.0f)
    , m_initialized(false)
{
}

World::~World() {
}
void World::SetGlobalShader(Shader shader) {
    m_globalShader = shader;
    m_hasGlobalShader = true;
    for (auto& pair : m_chunks) {
        if (pair.second) pair.second->SetShader(shader);
    }

}

void World::SetForestTreeModels(Model* roundTree, Model* pineTree) {
    m_treeRoundModel = roundTree;
    m_treePineModel = pineTree;
}

void World::SetRockModels(const std::vector<Model*>& rockModels) {
    m_rockModels = rockModels;
}

bool World::Initialize(const WorldConfig& config) { /* tuo codice identico */
    try {
        m_config = config;
        m_terrainGenerator = std::make_unique<TerrainGenerator>();
        m_terrainGenerator->Initialize(m_config.seed);
        m_lastUpdateTime = 0.0f;
        m_chunkLoadTimer = 0.0f;
        m_biomeManager.Initialize(m_config.seed);
        m_initialized = true;
        TraceLog(LOG_INFO, "World initialized with seed: %u", m_config.seed);
        return true;
    } catch (const std::exception& e) {
        TraceLog(LOG_ERROR, "Exception in World::Initialize: %s", e.what());
        return false;
    }
}

void World::SetPlayerPosition(Vector3 pos) { m_lastPlayerPosition = pos; }
void World::Update(float deltaTime) { /* tuo codice identico */
    if (!m_initialized) return;
    Vector3 currentPosition = m_lastPlayerPosition;
    int cx, cz; WorldToChunk(currentPosition.x, currentPosition.z, cx, cz);
    bool chunkChanged = (cx!= m_lastChunkX || cz!= m_lastChunkZ);
    if (chunkChanged || m_lastUpdateTime >= CHUNK_UPDATE_INTERVAL) {
        if (chunkChanged) {
            m_lastChunkX = cx;
            m_lastChunkZ = cz;
            UpdateRoadNetwork(currentPosition);
        }
        UpdateChunkStreaming(currentPosition);
        m_lastUpdateTime = 0.0f;
    } else { m_lastUpdateTime += deltaTime; }
    if (pendingChunks.empty()) { m_chunkLoadTimer = 0.0f; } else {
        m_chunkLoadTimer += deltaTime;
        if (m_chunkLoadTimer >= CHUNK_LOAD_INTERVAL) { ProcessPendingChunks(); m_chunkLoadTimer = 0.0f; }
    }
}
void World::Render(bool withWater) {
    if (!m_initialized) return;

    int playerCX = 0, playerCZ = 0;
    WorldToChunk(m_lastPlayerPosition.x, m_lastPlayerPosition.z, playerCX, playerCZ);
    const int renderR = static_cast<int>(RENDER_RADIUS);

    // Pass 1: tutti gli opachi (terra + fondale sabbia + alberi 3D delle foreste)
    for (const auto& pair : m_chunks) {
        const auto& chunk = pair.second;
        if (!chunk || !chunk->IsGenerated() || !chunk->HasMesh()) continue;
        if (std::abs(chunk->GetX() - playerCX) > renderR ||
            std::abs(chunk->GetZ() - playerCZ) > renderR) continue;
        chunk->Render();
        if (m_treeRoundModel || m_treePineModel) {
            chunk->RenderTrees(m_treeRoundModel, m_treePineModel);
        }
        if (!m_rockModels.empty()) {
            chunk->RenderRocks(m_rockModels);
        }
    }

    // Pass 2: acqua trasparente. Depth write off, così l'acqua non copre
    // la terra disegnata dopo (in caso di chunk lontani) e non nasconde le
    // altre acque dietro di sé. Depth test resta on, così l'acqua è occlusa
    // correttamente da qualunque geometria opaca più vicina alla camera.
    if (withWater) {
        rlDisableDepthMask();
        for (const auto& pair : m_chunks) {
            const auto& chunk = pair.second;
            if (!chunk || !chunk->IsGenerated() || !chunk->HasWaterMesh()) continue;
            if (std::abs(chunk->GetX() - playerCX) > renderR ||
                std::abs(chunk->GetZ() - playerCZ) > renderR) continue;
            chunk->RenderWater();
        }
        rlEnableDepthMask();
    }
}
void World::SetSeed(unsigned int seed) { if(m_config.seed==seed) return; m_config.seed=seed; if(m_terrainGenerator) m_terrainGenerator->SetSeed(seed); m_biomeManager.Initialize(seed); m_chunks.clear(); m_roadHeights.clear(); m_builtRoadEdges.clear(); m_roadObstacles.clear(); m_villageCenters.clear(); GenerateInitialChunks(); }
Chunk* World::GetChunk(int x,int z){ ChunkKey key={x,z}; auto it=m_chunks.find(key); return (it!=m_chunks.end())?it->second.get():nullptr; }

void World::LoadChunkAt(int x, int z) {
    ChunkKey key = {x, z};
    if (m_chunks.find(key) != m_chunks.end()) return;

    auto chunk = std::make_unique<Chunk>(x, z, m_config.chunkSize, m_config.tileSize);
    if (m_hasGlobalShader) chunk->SetShader(m_globalShader);
    chunk->Generate(*m_terrainGenerator, this);

    // Applica flatten/asciugatura subito dopo la generazione: cosi' ogni chunk (anche quelli
    // caricati in streaming mentre il player si muove) nasce gia' piatto e asciutto dentro le
    // flatten area registrate da ForceDryArea, senza dover ri-chiamare ForceDryArea ogni volta.
    if (!m_flattenAreas.empty()) {
        Vector3 wp = chunk->GetWorldPosition();
        for (int zz = 0; zz < m_config.chunkSize; ++zz) {
            for (int xx = 0; xx < m_config.chunkSize; ++xx) {
                float wx = wp.x + xx * m_config.tileSize + 0.5f;
                float wz = wp.z + zz * m_config.tileSize + 0.5f;
                float h;
                if (GetFlattenedHeight(wx, wz, h)) {
                    TerrainTile& tile = chunk->GetTile(xx, zz);
                    tile.height      = h;
                    tile.hasWater    = false;
                    tile.waterHeight = 0.0f;
                }
            }
        }
    }

    chunk->BuildMesh();
    m_chunks[key] = std::move(chunk);
}
void World::ProcessPendingChunks() {
    if (pendingChunks.empty()) return;
    ChunkKey k = pendingChunks.front();
    pendingChunks.erase(pendingChunks.begin());
    if (IsChunkLoaded(k.x, k.z)) return;

    auto chunk = std::make_unique<Chunk>(k.x, k.z, m_config.chunkSize, m_config.tileSize);
    if (m_hasGlobalShader) chunk->SetShader(m_globalShader);
    chunk->Generate(*m_terrainGenerator, this);

    if (!m_flattenAreas.empty()) {
        Vector3 wp = chunk->GetWorldPosition();
        for (int zz = 0; zz < m_config.chunkSize; ++zz) {
            for (int xx = 0; xx < m_config.chunkSize; ++xx) {
                float wx = wp.x + xx * m_config.tileSize + 0.5f;
                float wz = wp.z + zz * m_config.tileSize + 0.5f;
                float h;
                if (GetFlattenedHeight(wx, wz, h)) {
                    TerrainTile& tile = chunk->GetTile(xx, zz);
                    tile.height      = h;
                    tile.hasWater    = false;
                    tile.waterHeight = 0.0f;
                }
            }
        }
    }

    chunk->BuildMesh();
    m_chunks[{k.x, k.z}] = std::move(chunk);
}
void World::UnloadChunk(int x,int z){ ChunkKey key={x,z}; auto it=m_chunks.find(key); if(it!=m_chunks.end()){ it->second->Unload(); m_chunks.erase(it);} }
void World::WorldToChunk(float worldX,float worldZ,int& chunkX,int& chunkZ) const { float chunkWorldSize=m_config.chunkSize*m_config.tileSize; chunkX=static_cast<int>(std::floor(worldX/chunkWorldSize)); chunkZ=static_cast<int>(std::floor(worldZ/chunkWorldSize)); }
void World::WorldToChunk(float worldX,float worldZ,int& chunkX,int& chunkZ,int& localX,int& localZ) const { float chunkWorldSize=m_config.chunkSize*m_config.tileSize; chunkX=static_cast<int>(std::floor(worldX/chunkWorldSize)); chunkZ=static_cast<int>(std::floor(worldZ/chunkWorldSize)); float localWorldX=worldX-(chunkX*chunkWorldSize); float localWorldZ=worldZ-(chunkZ*chunkWorldSize); localX=static_cast<int>(std::floor(localWorldX/m_config.tileSize)); localZ=static_cast<int>(std::floor(localWorldZ/m_config.tileSize)); localX=std::max(0,std::min(localX,m_config.chunkSize-1)); localZ=std::max(0,std::min(localZ,m_config.chunkSize-1)); }
Vector3 World::ChunkToWorld(int chunkX,int chunkZ) const { float chunkWorldSize=m_config.chunkSize*m_config.tileSize; return {chunkX*chunkWorldSize,0.0f,chunkZ*chunkWorldSize}; }
Vector3 World::ChunkToWorldCenter(int chunkX,int chunkZ) const { float chunkWorldSize=m_config.chunkSize*m_config.tileSize; return {chunkX*chunkWorldSize+chunkWorldSize*0.5f,0.0f,chunkZ*chunkWorldSize+chunkWorldSize*0.5f}; }

bool World::GetFlattenedHeight(float wx, float wz, float& outHeight) const {
    for (auto& a : m_flattenAreas) {
        float dx = wx - a.x; float dz = wz - a.z;
        float dist = sqrtf(dx*dx + dz*dz);
        
        float angle = atan2f(dz, dx);
        float n = VillageHashAngle(a.x, a.z, angle);
        float irregularRadius = a.radius + (n * 14.0f - 7.0f); // + -7 variazione
        
        float innerRadius = a.radius - 8.0f; // 0..(radius-8) sempre piatto, garantito

        if (dist <= innerRadius) {
            outHeight = a.height;
            return true;
        }
        if (dist <= irregularRadius) {
            // sei nella fascia di bordo rumorosa, ma ancora piatto
            outHeight = a.height;
            return true;
        }
    }
    return false;
}

void World::ForceDryArea(float centerX, float centerZ, float radius) {
    float villageHeight = 6.0f;
    bool exists = false;
    for (auto& fa : m_flattenAreas) {
        float dx = fa.x - centerX; float dz = fa.z - centerZ;
        if (dx*dx + dz*dz < 100.0f) { exists = true; break; }
    }
    if (!exists) {
        m_flattenAreas.push_back({centerX, centerZ, radius, villageHeight});
        m_villageCenters.push_back({centerX, centerZ});
    }

    for (auto& pair : m_chunks) {
        Chunk* chunk = pair.second.get();
        if (!chunk || !chunk->IsGenerated()) continue;
        Vector3 wp = chunk->GetWorldPosition();
        bool dirty = false;
        for (int z = 0; z < m_config.chunkSize; ++z) {
            for (int x = 0; x < m_config.chunkSize; ++x) {
                float wx = wp.x + x * m_config.tileSize + 0.5f;
                float wz = wp.z + z * m_config.tileSize + 0.5f;
                float dx = wx - centerX; float dz = wz - centerZ;
                float dist = sqrtf(dx*dx + dz*dz);
                float angle = atan2f(dz, dx);
                float n = VillageHashAngle(centerX, centerZ, angle);
                float irregularRadius = radius + (n * 14.0f - 7.0f);

                if (dist <= irregularRadius) {
                    TerrainTile& tile = chunk->GetTile(x,z);
                    tile.height = villageHeight;
                    tile.hasWater = false;
                    tile.waterHeight = 0.0f;
                    dirty = true;
                }

                const int worldX = static_cast<int>(std::floor(wp.x / m_config.tileSize)) + x;
                const int worldZ = static_cast<int>(std::floor(wp.z / m_config.tileSize)) + z;
                int roadH = 0;
                if (GetRoadHeight(worldX, worldZ, roadH)) {
                    TerrainTile& tile = chunk->GetTile(x, z);
                    float flatH = 0.0f;
                    const bool inVillage = GetFlattenedHeight(wx, wz, flatH);
                    const int rawLevel = m_terrainGenerator
                        ? m_terrainGenerator->GenerateHeightLevel(worldX, worldZ)
                        : TerrainGenerator::SEA_LEVEL;
                    const bool shouldBeBridge = !inVillage && (rawLevel < TerrainGenerator::SEA_LEVEL);
                    const float targetH = inVillage ? flatH : static_cast<float>(roadH);
                    if (!tile.isRoad || tile.isBridge != shouldBeBridge ||
                        std::fabs(tile.height - targetH) > 0.01f || tile.hasWater) {
                        tile.isRoad = true;
                        tile.isBridge = shouldBeBridge;
                        tile.height = targetH;
                        tile.hasWater = false;
                        tile.waterHeight = 0.0f;
                        tile.waterFeature = 0;
                        dirty = true;
                    }
                } else {
                    TerrainTile& tile = chunk->GetTile(x, z);
                    if (tile.isRoad || tile.isBridge) {
                        tile.isRoad = false;
                        tile.isBridge = false;
                        dirty = true;
                    }
                }
            }
        }
        if (dirty) {
            chunk->FilterTrees(this);
            chunk->FilterRocks(this);
            chunk->BuildMesh();
        }
    }
}

void World::SetRoadObstacles(const std::vector<Rectangle>& obstacles) {
    m_roadObstacles = obstacles;
}

bool World::IsTileBlockedForRoad(int worldX, int worldZ) const {
    const float minX = worldX * m_config.tileSize;
    const float maxX = minX + m_config.tileSize;
    const float minZ = worldZ * m_config.tileSize;
    const float maxZ = minZ + m_config.tileSize;
    for (const Rectangle& r : m_roadObstacles) {
        if (maxX > r.x && minX < r.x + r.width &&
            maxZ > r.y && minZ < r.y + r.height) {
            return true;
        }
    }
    return false;
}

bool World::IsRoadTile(int worldX, int worldZ) const {
    return m_roadHeights.count(RoadTileKey(worldX, worldZ)) > 0;
}

bool World::GetRoadHeight(int worldX, int worldZ, int& outHeight) const {
    auto it = m_roadHeights.find(RoadTileKey(worldX, worldZ));
    if (it == m_roadHeights.end()) return false;
    outHeight = it->second;
    return true;
}

void World::UpdateRoadNetwork(Vector3 centerPosition) {
    const int n = static_cast<int>(m_villageCenters.size());
    if (n < 2) return;

    constexpr float ROAD_BUILD_RADIUS_SQ = 260.0f * 260.0f;
    std::vector<std::pair<int, int>> edgesToBuild;

    for (int i = 0; i < n; ++i) {
        const float pdx = m_villageCenters[i].x - centerPosition.x;
        const float pdz = m_villageCenters[i].y - centerPosition.z;
        if (pdx * pdx + pdz * pdz > ROAD_BUILD_RADIUS_SQ) continue;

        // Connect each village to up to 3 nearest neighbors so roads form real intersections.
        std::array<std::pair<float, int>, 3> best = {
            std::make_pair(1e30f, -1),
            std::make_pair(1e30f, -1),
            std::make_pair(1e30f, -1)
        };
        for (int j = 0; j < n; ++j) {
            if (j == i) continue;
            const float dx = m_villageCenters[j].x - m_villageCenters[i].x;
            const float dz = m_villageCenters[j].y - m_villageCenters[i].y;
            const float d = dx * dx + dz * dz;
            if (d < best[0].first) {
                best[2] = best[1];
                best[1] = best[0];
                best[0] = {d, j};
            } else if (d < best[1].first) {
                best[2] = best[1];
                best[1] = {d, j};
            } else if (d < best[2].first) {
                best[2] = {d, j};
            }
        }

        for (const auto& entry : best) {
            const int j = entry.second;
            if (j < 0) continue;
            const int a = std::min(i, j);
            const int b = std::max(i, j);
            const std::uint64_t edgeKey =
                (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a)) << 32) |
                static_cast<std::uint32_t>(b);
            if (m_builtRoadEdges.insert(edgeKey).second) {
                edgesToBuild.emplace_back(a, b);
            }
        }
    }

    if (edgesToBuild.empty()) return;

    for (const auto& [a, b] : edgesToBuild) {
        BuildRoadEdge(a, b);
    }
}

void World::BuildRoadEdge(int idxA, int idxB) {
    Vector2 p0 = m_villageCenters[idxA];
    Vector2 p1 = m_villageCenters[idxB];
    if (p1.x < p0.x || (p1.x == p0.x && p1.y < p0.y)) std::swap(p0, p1);

    const int startTX = static_cast<int>(std::floor(p0.x / m_config.tileSize));
    const int startTZ = static_cast<int>(std::floor(p0.y / m_config.tileSize));
    const int goalTX = static_cast<int>(std::floor(p1.x / m_config.tileSize));
    const int goalTZ = static_cast<int>(std::floor(p1.y / m_config.tileSize));
    if (startTX == goalTX && startTZ == goalTZ) return;

    // Coarse 3-tile grid keeps A* under ~1ms per road edge.
    constexpr int STEP = 3;
    constexpr int MARGIN = 28;
    const int minX = std::min(startTX, goalTX) - MARGIN;
    const int maxX = std::max(startTX, goalTX) + MARGIN;
    const int minZ = std::min(startTZ, goalTZ) - MARGIN;
    const int maxZ = std::max(startTZ, goalTZ) + MARGIN;
    const int gridW = (maxX - minX) / STEP + 1;
    const int gridH = (maxZ - minZ) / STEP + 1;
    if (gridW <= 2 || gridH <= 2) return;

    const auto toGX = [&](int tx) { return std::clamp((tx - minX) / STEP, 0, gridW - 1); };
    const auto toGZ = [&](int tz) { return std::clamp((tz - minZ) / STEP, 0, gridH - 1); };
    const auto toTX = [&](int gx) { return minX + gx * STEP; };
    const auto toTZ = [&](int gz) { return minZ + gz * STEP; };

    const int startGX = toGX(startTX);
    const int startGZ = toGZ(startTZ);
    const int goalGX = toGX(goalTX);
    const int goalGZ = toGZ(goalTZ);
    const int totalCells = gridW * gridH;
    const int startIdx = startGZ * gridW + startGX;
    const int goalIdx = goalGZ * gridW + goalGX;

    // Pre-filter and rasterize only local obstacles into an O(1) lookup grid.
    std::vector<Rectangle> localObstacles;
    const float boundMinX = minX * m_config.tileSize;
    const float boundMaxX = maxX * m_config.tileSize;
    const float boundMinZ = minZ * m_config.tileSize;
    const float boundMaxZ = maxZ * m_config.tileSize;
    for (const Rectangle& r : m_roadObstacles) {
        if (r.x + r.width >= boundMinX && r.x <= boundMaxX &&
            r.y + r.height >= boundMinZ && r.y <= boundMaxZ) {
            localObstacles.push_back(r);
        }
    }

    std::vector<std::uint8_t> blockedGrid(totalCells, 0);
    for (const Rectangle& r : localObstacles) {
        const int gx0 = std::max(0, toGX(static_cast<int>(std::floor(r.x / m_config.tileSize)) - 1));
        const int gx1 = std::min(gridW - 1, toGX(static_cast<int>(std::ceil((r.x + r.width) / m_config.tileSize)) + 1));
        const int gz0 = std::max(0, toGZ(static_cast<int>(std::floor(r.y / m_config.tileSize)) - 1));
        const int gz1 = std::min(gridH - 1, toGZ(static_cast<int>(std::ceil((r.y + r.height) / m_config.tileSize)) + 1));
        for (int gz = gz0; gz <= gz1; ++gz) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                blockedGrid[gz * gridW + gx] = 1;
            }
        }
    }
    blockedGrid[startIdx] = 0;
    blockedGrid[goalIdx] = 0;

    auto sampleRawHeight = [&](int tx, int tz, bool& outWater) -> int {
        float flatH = 0.0f;
        if (GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH)) {
            outWater = false;
            return static_cast<int>(flatH);
        }
        const int raw = m_terrainGenerator
            ? m_terrainGenerator->GenerateHeightLevel(tx, tz)
            : TerrainGenerator::SEA_LEVEL;
        outWater = (raw < TerrainGenerator::SEA_LEVEL);
        return std::max(TerrainGenerator::SEA_LEVEL, raw);
    };

    std::vector<float> gScore(totalCells, 1e30f);
    std::vector<int> parent(totalCells, -1);
    std::vector<std::int8_t> parentDir(totalCells, -1);
    std::vector<std::uint8_t> closed(totalCells, 0);

    struct Node {
        float f;
        int idx;
        bool operator>(const Node& o) const { return f > o.f; }
    };
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;

    // Octile heuristic for 8-directional smooth routing.
    const auto heuristic = [&](int gx, int gz) -> float {
        const float dx = static_cast<float>(std::abs(goalGX - gx));
        const float dz = static_cast<float>(std::abs(goalGZ - gz));
        return std::max(dx, dz) + 0.414f * std::min(dx, dz);
    };

    gScore[startIdx] = 0.0f;
    open.push({heuristic(startGX, startGZ), startIdx});

    // 8 directions: cardinal + diagonal for smooth, natural roads (no blocky staircases).
    constexpr int dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {1, 1}, {1, -1}, {-1, 1}, {-1, -1}
    };
    constexpr float dirLen[8] = {
        1.0f, 1.0f, 1.0f, 1.0f,
        1.4142f, 1.4142f, 1.4142f, 1.4142f
    };

    // Gentle low-frequency contour bias so roads have graceful sweeping curves instead of ruler-straight lines.
    const float seedPhase = static_cast<float>(m_config.seed & 0xFFFFu) * 0.017f;
    auto gentleCurveCost = [&](int tx, int tz) -> float {
        const float fx = static_cast<float>(tx) * 0.022f + seedPhase;
        const float fz = static_cast<float>(tz) * 0.022f - seedPhase;
        return (std::sin(fx) * std::cos(fz) + 1.0f) * 0.45f;
    };

    bool foundPath = false;
    while (!open.empty()) {
        const Node cur = open.top();
        open.pop();
        if (cur.idx == goalIdx) {
            foundPath = true;
            break;
        }
        if (closed[cur.idx]) continue;
        closed[cur.idx] = 1;

        const int cx = cur.idx % gridW;
        const int cz = cur.idx / gridW;
        const int curTX = toTX(cx);
        const int curTZ = toTZ(cz);
        bool curWater = false;
        const int curH = sampleRawHeight(curTX, curTZ, curWater);
        const int prevD = parentDir[cur.idx];

        for (int dIdx = 0; dIdx < 8; ++dIdx) {
            const int nx = cx + dirs[dIdx][0];
            const int nz = cz + dirs[dIdx][1];
            if (nx < 0 || nx >= gridW || nz < 0 || nz >= gridH) continue;
            const int nIdx = nz * gridW + nx;
            if (closed[nIdx] || blockedGrid[nIdx]) continue;

            const int nextTX = toTX(nx);
            const int nextTZ = toTZ(nz);
            bool nextWater = false;
            const int nextH = sampleRawHeight(nextTX, nextTZ, nextWater);
            const int dh = std::abs(nextH - curH);

            // Reuse existing roads heavily so new roads branch cleanly at intersections.
            const bool onExistingRoad = IsRoadTile(nextTX, nextTZ);
            float stepCost = dirLen[dIdx] * (onExistingRoad ? 0.25f : (1.0f + gentleCurveCost(nextTX, nextTZ)));
            if (prevD >= 0 && prevD != dIdx) stepCost += 0.25f;
            if (dh == 1) stepCost += 1.2f;
            else if (dh >= 2) stepCost += 10.0f * static_cast<float>(dh);
            if (nextWater && !onExistingRoad) stepCost += 7.0f;

            const float tentativeG = gScore[cur.idx] + stepCost;
            if (tentativeG < gScore[nIdx]) {
                gScore[nIdx] = tentativeG;
                parent[nIdx] = cur.idx;
                parentDir[nIdx] = static_cast<std::int8_t>(dIdx);
                open.push({tentativeG + heuristic(nx, nz), nIdx});
            }
        }
    }

    std::vector<Vector2> smoothPts;
    if (foundPath) {
        std::vector<Vector2> rawPts;
        for (int cur = goalIdx; cur != -1; cur = parent[cur]) {
            rawPts.push_back({static_cast<float>(toTX(cur % gridW)) + 0.5f,
                              static_cast<float>(toTZ(cur / gridW)) + 0.5f});
        }
        std::reverse(rawPts.begin(), rawPts.end());
        rawPts.front() = {static_cast<float>(startTX) + 0.5f, static_cast<float>(startTZ) + 0.5f};
        rawPts.back() = {static_cast<float>(goalTX) + 0.5f, static_cast<float>(goalTZ) + 0.5f};

        // 2 passes of Chaikin corner-cutting for organic, smooth road bends.
        smoothPts = std::move(rawPts);
        for (int pass = 0; pass < 2 && smoothPts.size() >= 3; ++pass) {
            std::vector<Vector2> nextPts;
            nextPts.reserve(smoothPts.size() * 2);
            nextPts.push_back(smoothPts.front());
            for (std::size_t i = 0; i + 1 < smoothPts.size(); ++i) {
                const Vector2& a = smoothPts[i];
                const Vector2& b = smoothPts[i + 1];
                const Vector2 q{0.75f * a.x + 0.25f * b.x, 0.75f * a.y + 0.25f * b.y};
                const Vector2 r{0.25f * a.x + 0.75f * b.x, 0.25f * a.y + 0.75f * b.y};
                const auto isSmoothBlocked = [&](Vector2 pt) {
                    const int gx = toGX(static_cast<int>(std::floor(pt.x)));
                    const int gz = toGZ(static_cast<int>(std::floor(pt.y)));
                    return blockedGrid[gz * gridW + gx] != 0;
                };
                if (!isSmoothBlocked(q)) nextPts.push_back(q);
                if (!isSmoothBlocked(r)) nextPts.push_back(r);
            }
            nextPts.push_back(smoothPts.back());
            smoothPts = std::move(nextPts);
        }
    } else {
        smoothPts.push_back({static_cast<float>(startTX) + 0.5f, static_cast<float>(startTZ) + 0.5f});
        smoothPts.push_back({static_cast<float>(goalTX) + 0.5f, static_cast<float>(goalTZ) + 0.5f});
    }

    auto isTileLocallyBlocked = [&](int tx, int tz) -> bool {
        const float tMinX = tx * m_config.tileSize;
        const float tMaxX = tMinX + m_config.tileSize;
        const float tMinZ = tz * m_config.tileSize;
        const float tMaxZ = tMinZ + m_config.tileSize;
        for (const Rectangle& r : localObstacles) {
            if (tMaxX > r.x && tMinX < r.x + r.width &&
                tMaxZ > r.y && tMinZ < r.y + r.height) {
                return true;
            }
        }
        return false;
    };

    // Collect dense samples along the smooth spline, then flatten out small bumps/dips.
    std::vector<Vector2> samples;
    for (std::size_t i = 1; i < smoothPts.size(); ++i) {
        const Vector2& a = smoothPts[i - 1];
        const Vector2& b = smoothPts[i];
        const float segDx = b.x - a.x;
        const float segDz = b.y - a.y;
        const float segLen = std::sqrt(segDx * segDx + segDz * segDz);
        const int steps = std::max(1, static_cast<int>(std::ceil(segLen / 0.45f)));
        for (int s = (i == 1 ? 0 : 1); s <= steps; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            samples.push_back({a.x + segDx * t, a.y + segDz * t});
        }
    }

    std::vector<int> sampleHeights(samples.size(), TerrainGenerator::SEA_LEVEL);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const int tx = static_cast<int>(std::floor(samples[i].x));
        const int tz = static_cast<int>(std::floor(samples[i].y));
        bool dummyWater = false;
        sampleHeights[i] = sampleRawHeight(tx, tz, dummyWater);
    }

    // Moving-average smoothing along the road (~6-tile radius) flattens small bumps and dips.
    std::vector<int> flattenedHeights = sampleHeights;
    constexpr int SMOOTH_WIN = 14;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const int tx = static_cast<int>(std::floor(samples[i].x));
        const int tz = static_cast<int>(std::floor(samples[i].y));
        float flatH = 0.0f;
        if (GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH)) {
            flattenedHeights[i] = static_cast<int>(flatH);
            continue;
        }
        int sum = 0;
        int count = 0;
        const int lo = std::max(0, static_cast<int>(i) - SMOOTH_WIN);
        const int hi = std::min(static_cast<int>(samples.size()) - 1, static_cast<int>(i) + SMOOTH_WIN);
        for (int k = lo; k <= hi; ++k) {
            sum += sampleHeights[k];
            ++count;
        }
        flattenedHeights[i] = std::max(
            TerrainGenerator::SEA_LEVEL,
            static_cast<int>(std::round(static_cast<float>(sum) / static_cast<float>(count))));
    }

    // Stamp a circular 2.5-3 tile wide brush with the flattened elevation profile.
    std::queue<std::pair<int, int>> relaxQueue;
    auto stampRoadDisk = [&](float wx, float wz, int targetH) {
        const int cx = static_cast<int>(std::floor(wx));
        const int cz = static_cast<int>(std::floor(wz));
        for (int rz = -1; rz <= 1; ++rz) {
            for (int rx = -1; rx <= 1; ++rx) {
                const int tx = cx + rx;
                const int tz = cz + rz;
                const float dx = (tx + 0.5f) - wx;
                const float dz = (tz + 0.5f) - wz;
                if (dx * dx + dz * dz > 1.85f) continue; // rounded edges instead of blocky squares
                if (isTileLocallyBlocked(tx, tz)) continue;
                float flatH = 0.0f;
                const int h = GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH)
                    ? static_cast<int>(flatH)
                    : targetH;
                m_roadHeights[RoadTileKey(tx, tz)] = h;
                relaxQueue.emplace(tx, tz);
            }
        }
    };

    for (std::size_t i = 0; i < samples.size(); ++i) {
        stampRoadDisk(samples[i].x, samples[i].y, flattenedHeights[i]);
    }

    // Local 8-neighbor slope relaxation seeded from the newly added road tiles.
    constexpr int relaxDirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {1, 1}, {1, -1}, {-1, 1}, {-1, -1}
    };
    while (!relaxQueue.empty()) {
        const auto [tx, tz] = relaxQueue.front();
        relaxQueue.pop();
        const auto curIt = m_roadHeights.find(RoadTileKey(tx, tz));
        if (curIt == m_roadHeights.end()) continue;
        const int curH = curIt->second;

        for (const auto& d : relaxDirs) {
            const int nx = tx + d[0];
            const int nz = tz + d[1];
            const auto nIt = m_roadHeights.find(RoadTileKey(nx, nz));
            if (nIt == m_roadHeights.end()) continue;

            float flatH = 0.0f;
            if (GetFlattenedHeight(nx + 0.5f, nz + 0.5f, flatH)) continue;

            if (nIt->second > curH + 1) {
                nIt->second = std::max(TerrainGenerator::SEA_LEVEL, curH + 1);
                relaxQueue.emplace(nx, nz);
            }
        }
    }

    // Update only already-loaded chunks that overlap this road edge.
    for (auto& pair : m_chunks) {
        Chunk* chunk = pair.second.get();
        if (!chunk || !chunk->IsGenerated()) continue;
        const Vector3 wp = chunk->GetWorldPosition();
        const float cMinX = wp.x;
        const float cMaxX = wp.x + m_config.chunkSize * m_config.tileSize;
        const float cMinZ = wp.z;
        const float cMaxZ = wp.z + m_config.chunkSize * m_config.tileSize;
        if (cMaxX < boundMinX || cMinX > boundMaxX || cMaxZ < boundMinZ || cMinZ > boundMaxZ) continue;

        bool dirty = false;
        const int baseX = static_cast<int>(std::floor(wp.x / m_config.tileSize));
        const int baseZ = static_cast<int>(std::floor(wp.z / m_config.tileSize));
        for (int z = 0; z < m_config.chunkSize; ++z) {
            for (int x = 0; x < m_config.chunkSize; ++x) {
                const int worldX = baseX + x;
                const int worldZ = baseZ + z;
                int roadH = 0;
                if (!GetRoadHeight(worldX, worldZ, roadH)) continue;

                TerrainTile& tile = chunk->GetTile(x, z);
                float flatH = 0.0f;
                const bool inVillage = GetFlattenedHeight(worldX + 0.5f, worldZ + 0.5f, flatH);
                const int rawLevel = m_terrainGenerator
                    ? m_terrainGenerator->GenerateHeightLevel(worldX, worldZ)
                    : TerrainGenerator::SEA_LEVEL;
                const bool shouldBeBridge = !inVillage && (rawLevel < TerrainGenerator::SEA_LEVEL);
                const float targetH = inVillage ? flatH : static_cast<float>(roadH);
                if (!tile.isRoad || tile.isBridge != shouldBeBridge ||
                    std::fabs(tile.height - targetH) > 0.01f || tile.hasWater) {
                    tile.isRoad = true;
                    tile.isBridge = shouldBeBridge;
                    tile.height = targetH;
                    tile.hasWater = false;
                    tile.waterHeight = 0.0f;
                    tile.waterFeature = 0;
                    dirty = true;
                }
            }
        }
        if (dirty) {
            chunk->FilterTrees(this);
            chunk->FilterRocks(this);
            chunk->BuildMesh();
        }
    }

    TraceLog(LOG_INFO, "Built road edge (%d <-> %d): total %zu road tiles", idxA, idxB, m_roadHeights.size());
}

void World::UpdateChunkStreaming(Vector3 centerPosition){
    int centerChunkX, centerChunkZ; WorldToChunk(centerPosition.x, centerPosition.z, centerChunkX, centerChunkZ);
    std::vector<ChunkKey> needed;
    for(int x=centerChunkX-GENERATION_RADIUS;x<=centerChunkX+GENERATION_RADIUS;x++) for(int z=centerChunkZ-GENERATION_RADIUS;z<=centerChunkZ+GENERATION_RADIUS;z++) if(GetChunkDistanceSquared(x,z,centerPosition)<=GENERATION_RADIUS*GENERATION_RADIUS) needed.push_back({x,z});
    std::vector<ChunkKey> cleaned; for(const ChunkKey& k:pendingChunks){ bool inChunks=IsChunkLoaded(k.x,k.z); bool stillNeeded=false; for(const ChunkKey& need:needed) if(need.x==k.x&&need.z==k.z){stillNeeded=true;break;} if(!inChunks&&stillNeeded) cleaned.push_back(k); } pendingChunks=cleaned;
    for(const ChunkKey& k:needed){ bool alreadyInChunks=IsChunkLoaded(k.x,k.z); bool alreadyPending=false; for(const ChunkKey& p:pendingChunks) if(p.x==k.x&&p.z==k.z){alreadyPending=true;break;} if(!alreadyInChunks&&!alreadyPending) pendingChunks.push_back(k); }
    std::sort(pendingChunks.begin(),pendingChunks.end(),[centerChunkX,centerChunkZ](const ChunkKey& a,const ChunkKey& b){ int da=(a.x-centerChunkX)*(a.x-centerChunkX)+(a.z-centerChunkZ)*(a.z-centerChunkZ); int db=(b.x-centerChunkX)*(b.x-centerChunkX)+(b.z-centerChunkZ)*(b.z-centerChunkZ); if(da!=db) return da<db; if(a.x!=b.x) return a.x<b.x; return a.z<b.z; });
    UnloadDistantChunks(centerPosition); m_lastPlayerPosition=centerPosition;
}
void World::UnloadDistantChunks(Vector3 centerPosition){ int centerCX,centerCZ; WorldToChunk(centerPosition.x,centerPosition.z,centerCX,centerCZ); std::vector<ChunkKey> chunksToUnload; for(const auto& pair:m_chunks){ const ChunkKey& key=pair.first; int dx=key.x-centerCX; int dz=key.z-centerCZ; float dSq=(float)(dx*dx+dz*dz); if(dSq>UNLOAD_RADIUS*UNLOAD_RADIUS) chunksToUnload.push_back(key);} for(const ChunkKey& key:chunksToUnload) UnloadChunk(key.x,key.z); }
bool World::IsChunkLoaded(int chunkX,int chunkZ) const { ChunkKey key={chunkX,chunkZ}; return m_chunks.find(key)!=m_chunks.end(); }

float World::GetHeightAt(float worldX, float worldZ) const {
    if (!m_terrainGenerator) return 0.0f;
    int chunkX, chunkZ, localX, localZ;
    WorldToChunk(worldX, worldZ, chunkX, chunkZ, localX, localZ);
    Chunk* chunk = const_cast<World*>(this)->GetChunk(chunkX, chunkZ);
    if (chunk && chunk->IsGenerated()) {
        const TerrainTile& tile = chunk->GetTile(localX, localZ);
        return tile.hasWater ? tile.waterHeight : tile.height;  // niente più 2.0f
    }
     int worldXInt = (int)std::floor(worldX / m_config.tileSize);
    int worldZInt = (int)std::floor(worldZ / m_config.tileSize);
    int roadH = 0;
    if (GetRoadHeight(worldXInt, worldZInt, roadH)) return (float)roadH;
    int level = m_terrainGenerator->GenerateHeightLevel(worldXInt, worldZInt);
    if (level < TerrainGenerator::SEA_LEVEL) return (float)TerrainGenerator::SEA_LEVEL;
    return (float)level;
}
int World::GetBiomeAt(float worldX,float worldZ) const { if(!m_terrainGenerator) return 0; const int tx=static_cast<int>(std::floor(worldX/m_config.tileSize)); const int tz=static_cast<int>(std::floor(worldZ/m_config.tileSize)); const int level=m_terrainGenerator->GenerateHeightLevel(tx,tz); float temp=0.5f; return static_cast<int>(m_biomeManager.GetLayeredBiomeAt(tx,tz,level,level<TerrainGenerator::SEA_LEVEL,temp)); }
void World::GetTileSurface(int tileX, int tileZ, int& height, bool& water) const {
    int level = m_terrainGenerator->GenerateHeightLevel(tileX, tileZ);
    height = level;
    water  = level < TerrainGenerator::SEA_LEVEL;
    float flatH = 0.0f;
    int roadH = 0;
    if (GetFlattenedHeight(tileX + 0.5f, tileZ + 0.5f, flatH)) {
        height = (int)flatH;
        water  = false;
    } else if (GetRoadHeight(tileX, tileZ, roadH)) {
        height = roadH;
        water  = false;
    }
}
void World::UpdateChunkLoading(Vector3 playerPosition){ UpdateChunkStreaming(playerPosition); }
void World::GenerateInitialChunks(){ constexpr int initialRadius=1; for(int x=-initialRadius;x<=initialRadius;x++) for(int z=-initialRadius;z<=initialRadius;z++) LoadChunkAt(x,z); TraceLog(LOG_INFO,"Generated %zu initial chunks",m_chunks.size()); }
bool World::ShouldLoadChunk(int chunkX,int chunkZ,Vector3 centerPos) const { if(IsChunkLoaded(chunkX,chunkZ)) return false; float distSquared=GetChunkDistanceSquared(chunkX,chunkZ,centerPos); float maxDistSquared=GENERATION_RADIUS*GENERATION_RADIUS; return distSquared<=maxDistSquared; }
bool World::ShouldUnloadChunk(int chunkX,int chunkZ,Vector3 centerPos) const { float distSquared=GetChunkDistanceSquared(chunkX,chunkZ,centerPos); float unloadDistSquared=UNLOAD_RADIUS*UNLOAD_RADIUS; return distSquared>unloadDistSquared; }

bool World::IsWaterAt(float worldX, float worldZ) const {
    int chunkX, chunkZ, localX, localZ;
    WorldToChunk(worldX, worldZ, chunkX, chunkZ, localX, localZ);
    Chunk* chunk = const_cast<World*>(this)->GetChunk(chunkX, chunkZ);
    if (chunk && chunk->IsGenerated()) {
        return chunk->GetTile(localX, localZ).hasWater;
    }
    if (!m_terrainGenerator) return false;

    // Stessa regola di Chunk::GenerateTerrain, senza passare da WorldFeatureGenerator.
    const int wx = (int)std::floor(worldX / m_config.tileSize);
    const int wz = (int)std::floor(worldZ / m_config.tileSize);
    float flatH;
    if (GetFlattenedHeight(wx + 0.5f, wz + 0.5f, flatH)) return false;
    if (IsRoadTile(wx, wz)) return false;
    return m_terrainGenerator->GenerateHeightLevel(wx, wz) < TerrainGenerator::SEA_LEVEL;
}
bool World::IsTreeAt(float worldX, float worldZ) const {
    int chunkX, chunkZ, localX, localZ;
    WorldToChunk(worldX, worldZ, chunkX, chunkZ, localX, localZ);
    Chunk* chunk = const_cast<World*>(this)->GetChunk(chunkX, chunkZ);
    if (chunk && chunk->IsGenerated()) {
        return chunk->GetTile(localX, localZ).hasVegetation;
    }
    return false;
}
float World::GetChunkDistanceSquared(int chunkX,int chunkZ,Vector3 centerPos) const { int centerCX,centerCZ; WorldToChunk(centerPos.x,centerPos.z,centerCX,centerCZ); int dx=chunkX-centerCX; int dz=chunkZ-centerCZ; return (float)(dx*dx+dz*dz); }