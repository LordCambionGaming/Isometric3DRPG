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
    UnloadProceduralRockModels();
}
void World::SetGlobalShader(Shader shader) {
    m_globalShader = shader;
    m_hasGlobalShader = true;
    for (auto& pair : m_chunks) {
        if (pair.second) pair.second->SetShader(shader);
    }
    for (Model& model : m_ownedRockModels) {
        for (int i = 0; i < model.materialCount; ++i) {
            model.materials[i].shader = shader;
        }
    }
}

void World::SetForestTreeModels(Model* roundTree, Model* pineTree) {
    m_treeRoundModel = roundTree;
    m_treePineModel = pineTree;
}

void World::SetRockModels(const std::vector<Model*>& rockModels) {
    m_rockModels = rockModels;
    m_rockOffsets.clear();
    m_rockOffsets.reserve(rockModels.size());
    for (Model* model : rockModels) {
        if (!model || model->meshCount <= 0) {
            m_rockOffsets.push_back({ 0.0f, 0.0f, 0.0f });
            continue;
        }
        bool hasVerts = false;
        Vector3 minV{ 0.0f, 0.0f, 0.0f };
        Vector3 maxV{ 0.0f, 0.0f, 0.0f };
        for (int i = 0; i < model->meshCount; ++i) {
            const Mesh& mesh = model->meshes[i];
            if (!mesh.vertices || mesh.vertexCount <= 0) continue;
            for (int v = 0; v < mesh.vertexCount; ++v) {
                const float x = mesh.vertices[v * 3 + 0];
                const float y = mesh.vertices[v * 3 + 1];
                const float z = mesh.vertices[v * 3 + 2];
                if (!hasVerts) {
                    minV = maxV = { x, y, z };
                    hasVerts = true;
                } else {
                    if (x < minV.x) minV.x = x;
                    if (y < minV.y) minV.y = y;
                    if (z < minV.z) minV.z = z;
                    if (x > maxV.x) maxV.x = x;
                    if (y > maxV.y) maxV.y = y;
                    if (z > maxV.z) maxV.z = z;
                }
            }
        }
        if (hasVerts) {
            m_rockOffsets.push_back({
                -(minV.x + maxV.x) * 0.5f,
                -minV.y,
                -(minV.z + maxV.z) * 0.5f
            });
        } else {
            m_rockOffsets.push_back({ 0.0f, 0.0f, 0.0f });
        }
    }
}

void World::UnloadProceduralRockModels() {
    for (Model& model : m_ownedRockModels) {
        UnloadModel(model);
    }
    m_ownedRockModels.clear();
    m_rockModels.clear();
    m_rockOffsets.clear();
}

void World::GenerateProceduralRockModels() {
    UnloadProceduralRockModels();

    struct RockPartSpec {
        Vector3 scale;
        Vector3 offset;
        float shearX;
        float shearZ;
        float flattenTop;
        int planes;
        unsigned int seed;
        Vector3 baseColor; // 0..1
        Vector3 topColor;  // 0..1
        bool subdivide;
    };

    auto norm3 = [](Vector3 v) -> Vector3 {
        const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (l < 1e-6f) return { 0.0f, 1.0f, 0.0f };
        return { v.x / l, v.y / l, v.z / l };
    };

    auto hashF = [](unsigned int& state) -> float {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state & 0xFFFFu) / 65535.0f;
    };

    auto buildIcosphere = [&](bool doSubdivide, std::vector<Vector3>& outVerts, std::vector<std::array<int, 3>>& outFaces) {
        const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
        const Vector3 raw[12] = {
            {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0},
            {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t},
            {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}
        };
        outVerts.clear();
        outVerts.reserve(12);
        for (const Vector3& v : raw) outVerts.push_back(norm3(v));

        outFaces = {
            {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
            {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
            {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
            {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}
        };

        if (!doSubdivide) return;

        std::unordered_map<std::uint64_t, int> midCache;
        auto getMid = [&](int a, int b) -> int {
            const int lo = std::min(a, b);
            const int hi = std::max(a, b);
            const std::uint64_t key = (static_cast<std::uint64_t>(lo) << 32) | static_cast<std::uint32_t>(hi);
            auto it = midCache.find(key);
            if (it != midCache.end()) return it->second;
            const Vector3& va = outVerts[a];
            const Vector3& vb = outVerts[b];
            const Vector3 mid = norm3({ (va.x + vb.x) * 0.5f, (va.y + vb.y) * 0.5f, (va.z + vb.z) * 0.5f });
            const int idx = static_cast<int>(outVerts.size());
            outVerts.push_back(mid);
            midCache[key] = idx;
            return idx;
        };

        std::vector<std::array<int, 3>> nextFaces;
        nextFaces.reserve(outFaces.size() * 4);
        for (const auto& f : outFaces) {
            const int ab = getMid(f[0], f[1]);
            const int bc = getMid(f[1], f[2]);
            const int ca = getMid(f[2], f[0]);
            nextFaces.push_back({ f[0], ab, ca });
            nextFaces.push_back({ f[1], bc, ab });
            nextFaces.push_back({ f[2], ca, bc });
            nextFaces.push_back({ ab, bc, ca });
        }
        outFaces.swap(nextFaces);
    };

    auto buildRockModel = [&](const std::vector<RockPartSpec>& parts) -> Model {
        std::vector<Vector3> pos;
        std::vector<Vector3> nrm;
        std::vector<Color> col;

        for (const RockPartSpec& spec : parts) {
            std::vector<Vector3> verts;
            std::vector<std::array<int, 3>> faces;
            buildIcosphere(spec.subdivide, verts, faces);

            unsigned int rng = spec.seed;
            struct Plane { Vector3 n; float d; };
            std::vector<Plane> planes;
            planes.reserve(spec.planes);
            for (int p = 0; p < spec.planes; ++p) {
                const Vector3 n = norm3({
                    hashF(rng) * 2.0f - 1.0f,
                    hashF(rng) * 1.2f - 0.15f,
                    hashF(rng) * 2.0f - 1.0f
                });
                const float d = 0.62f + hashF(rng) * 0.24f;
                planes.push_back({ n, d });
            }

            const float p1 = hashF(rng) * 6.28f;
            const float p2 = hashF(rng) * 6.28f;

            float minY = 1e9f, maxY = -1e9f;
            for (Vector3& v : verts) {
                const float wob = 1.0f + 0.14f * std::sin(v.x * 3.1f + p1) + 0.11f * std::cos(v.z * 2.9f + v.y * 1.7f + p2);
                float x = v.x * wob;
                float y = v.y * wob;
                float z = v.z * wob;

                for (const Plane& pl : planes) {
                    const float dist = x * pl.n.x + y * pl.n.y + z * pl.n.z;
                    if (dist > pl.d) {
                        const float push = (dist - pl.d) * 0.72f;
                        x -= pl.n.x * push;
                        y -= pl.n.y * push;
                        z -= pl.n.z * push;
                    }
                }

                x = x * spec.scale.x + y * spec.shearX;
                z = z * spec.scale.z + y * spec.shearZ;
                y = y * spec.scale.y;

                if (spec.flattenTop > 0.0f && y > spec.flattenTop) {
                    y = spec.flattenTop + (y - spec.flattenTop) * 0.25f;
                }

                v = { x, y, z };
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }

            const float flatCut = minY + (maxY - minY) * 0.18f;
            float finalMaxY = 0.0f;
            for (Vector3& v : verts) {
                if (v.y < flatCut) v.y = flatCut;
                v.y -= flatCut;
                v.x += spec.offset.x;
                v.z += spec.offset.z;
                v.y += spec.offset.y;
                if (v.y > finalMaxY) finalMaxY = v.y;
            }
            if (finalMaxY < 0.01f) finalMaxY = 1.0f;

            for (const auto& f : faces) {
                Vector3 va = verts[f[0]];
                Vector3 vb = verts[f[1]];
                Vector3 vc = verts[f[2]];
                const Vector3 e1 = { vb.x - va.x, vb.y - va.y, vb.z - va.z };
                const Vector3 e2 = { vc.x - va.x, vc.y - va.y, vc.z - va.z };
                Vector3 n = norm3({
                    e1.y * e2.z - e1.z * e2.y,
                    e1.z * e2.x - e1.x * e2.z,
                    e1.x * e2.y - e1.y * e2.x
                });
                const Vector3 fc = {
                    (va.x + vb.x + vc.x) / 3.0f - spec.offset.x,
                    (va.y + vb.y + vc.y) / 3.0f - finalMaxY * 0.35f,
                    (va.z + vb.z + vc.z) / 3.0f - spec.offset.z
                };
                if (n.x * fc.x + n.y * fc.y + n.z * fc.z < 0.0f) {
                    std::swap(vb, vc);
                    n = { -n.x, -n.y, -n.z };
                }

                const float up = std::max(0.0f, std::min(1.0f, (n.y - 0.15f) / 0.75f));
                const float hf = std::max(0.0f, std::min(1.0f, ((va.y + vb.y + vc.y) / 3.0f) / finalMaxY));
                const float ao = 0.74f + 0.26f * hf;
                const float jit = (hashF(rng) - 0.5f) * 0.045f;

                auto toByte = [](float c) -> unsigned char {
                    return static_cast<unsigned char>(std::max(0.0f, std::min(1.0f, c)) * 255.0f);
                };
                const Color faceCol{
                    toByte((spec.baseColor.x * (1.0f - up) + spec.topColor.x * up) * ao + jit),
                    toByte((spec.baseColor.y * (1.0f - up) + spec.topColor.y * up) * ao + jit),
                    toByte((spec.baseColor.z * (1.0f - up) + spec.topColor.z * up) * ao + jit),
                    255
                };

                pos.push_back(va); pos.push_back(vb); pos.push_back(vc);
                nrm.push_back(n);  nrm.push_back(n);  nrm.push_back(n);
                col.push_back(faceCol); col.push_back(faceCol); col.push_back(faceCol);
            }
        }

        const int vertCount = static_cast<int>(pos.size());
        Mesh mesh{};
        mesh.vertexCount = vertCount;
        mesh.triangleCount = vertCount / 3;
        mesh.vertices = static_cast<float*>(MemAlloc(vertCount * 3 * sizeof(float)));
        mesh.normals = static_cast<float*>(MemAlloc(vertCount * 3 * sizeof(float)));
        mesh.colors = static_cast<unsigned char*>(MemAlloc(vertCount * 4 * sizeof(unsigned char)));
        mesh.texcoords = static_cast<float*>(MemAlloc(vertCount * 2 * sizeof(float)));

        for (int i = 0; i < vertCount; ++i) {
            mesh.vertices[i * 3 + 0] = pos[i].x;
            mesh.vertices[i * 3 + 1] = pos[i].y;
            mesh.vertices[i * 3 + 2] = pos[i].z;
            mesh.normals[i * 3 + 0] = nrm[i].x;
            mesh.normals[i * 3 + 1] = nrm[i].y;
            mesh.normals[i * 3 + 2] = nrm[i].z;
            mesh.colors[i * 4 + 0] = col[i].r;
            mesh.colors[i * 4 + 1] = col[i].g;
            mesh.colors[i * 4 + 2] = col[i].b;
            mesh.colors[i * 4 + 3] = col[i].a;
            mesh.texcoords[i * 2 + 0] = 0.0f;
            mesh.texcoords[i * 2 + 1] = 0.0f;
        }

        UploadMesh(&mesh, false);
        Model model = LoadModelFromMesh(mesh);
        if (m_hasGlobalShader && model.materialCount > 0) {
            model.materials[0].shader = m_globalShader;
        }
        return model;
    };

    // Variants 0..2: 1x1 tile small/medium rocks
    // Variants 3..5: 2x2 tile LARGE boulders / monoliths / formations
    const std::vector<std::vector<RockPartSpec>> variants = {
        // 0: Medium limestone boulder (1x1)
        { { {0.38f, 0.32f, 0.35f}, {0.0f, 0.0f, 0.0f}, 0.04f, -0.02f, 0.22f, 7, 101u, {0.42f, 0.40f, 0.38f}, {0.64f, 0.62f, 0.57f}, true } },
        // 1: Tall angled slate rock (1x1)
        { { {0.29f, 0.46f, 0.27f}, {0.0f, 0.0f, 0.0f}, 0.07f, 0.04f, 0.0f, 8, 202u, {0.36f, 0.39f, 0.42f}, {0.58f, 0.61f, 0.63f}, true } },
        // 2: Mossy flat layered slab (1x1)
        { { {0.42f, 0.20f, 0.34f}, {0.0f, 0.0f, 0.0f}, -0.03f, 0.02f, 0.14f, 6, 303u, {0.41f, 0.39f, 0.35f}, {0.55f, 0.60f, 0.48f}, true } },
        // 3: Massive wide granite boulder (2x2)
        {
            { {0.82f, 0.68f, 0.76f}, {-0.05f, 0.0f, 0.02f}, 0.08f, -0.05f, 0.48f, 9, 404u, {0.38f, 0.37f, 0.36f}, {0.60f, 0.59f, 0.55f}, true },
            { {0.42f, 0.34f, 0.40f}, {0.44f, 0.0f, 0.32f}, -0.05f, 0.04f, 0.24f, 6, 409u, {0.35f, 0.35f, 0.34f}, {0.52f, 0.55f, 0.46f}, true }
        },
        // 4: Towering jagged monolith crag (2x2)
        {
            { {0.64f, 1.12f, 0.58f}, {-0.08f, 0.0f, -0.04f}, 0.14f, 0.08f, 0.0f, 10, 505u, {0.34f, 0.36f, 0.39f}, {0.58f, 0.60f, 0.62f}, true },
            { {0.48f, 0.56f, 0.44f}, {0.36f, 0.0f, 0.28f}, -0.08f, 0.05f, 0.35f, 7, 509u, {0.37f, 0.38f, 0.40f}, {0.55f, 0.57f, 0.54f}, true }
        },
        // 5: Broad twin-peak boulder outcrop (2x2)
        {
            { {0.72f, 0.78f, 0.64f}, {-0.22f, 0.0f, -0.14f}, 0.06f, 0.04f, 0.56f, 8, 606u, {0.40f, 0.38f, 0.34f}, {0.56f, 0.59f, 0.47f}, true },
            { {0.58f, 0.52f, 0.54f}, {0.26f, 0.0f, 0.20f}, -0.06f, -0.04f, 0.36f, 7, 611u, {0.37f, 0.36f, 0.33f}, {0.59f, 0.57f, 0.51f}, true }
        }
    };

    m_ownedRockModels.reserve(variants.size());
    for (const auto& specList : variants) {
        m_ownedRockModels.push_back(buildRockModel(specList));
    }

    std::vector<Model*> ptrs;
    ptrs.reserve(m_ownedRockModels.size());
    for (Model& m : m_ownedRockModels) {
        ptrs.push_back(&m);
    }
    SetRockModels(ptrs);
}

bool World::Initialize(const WorldConfig& config) { /* tuo codice identico */
    try {
        m_config = config;
        m_terrainGenerator = std::make_unique<TerrainGenerator>();
        m_terrainGenerator->Initialize(worldseed::SubSeed(m_config.seed, worldseed::System::Terrain));
        m_lastUpdateTime = 0.0f;
        m_chunkLoadTimer = 0.0f;
        m_biomeManager.Initialize(worldseed::SubSeed(m_config.seed, worldseed::System::Biomes));
        GenerateProceduralRockModels();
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
            chunk->RenderRocks(m_rockModels, m_rockOffsets);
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
void World::SetSeed(unsigned int seed) {
    if (m_config.seed == seed) return;
    m_config.seed = seed;
    if (m_terrainGenerator) m_terrainGenerator->SetSeed(worldseed::SubSeed(seed, worldseed::System::Terrain));
    m_biomeManager.Initialize(worldseed::SubSeed(seed, worldseed::System::Biomes));
    // Via tutto quello che era stato generato col vecchio seed, comprese le
    // aree appiattite/asciugate dei villaggi: appartengono al vecchio mondo.
    m_chunks.clear();
    pendingChunks.clear();
    m_roadHeights.clear();
    m_builtRoadEdges.clear();
    m_roadObstacles.clear();
    m_extraRoadObstacles.clear();
    m_villageCenters.clear();
    m_villageGates.clear();
    m_flattenAreas.clear();
    m_lastChunkX = 0;
    m_lastChunkZ = 0;
    m_lastUpdateTime = CHUNK_UPDATE_INTERVAL;
    m_chunkLoadTimer = 0.0f;
    GenerateInitialChunks();
}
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
                    tile.height       = h;
                    tile.hasWater     = false;
                    tile.waterHeight  = 0.0f;
                    tile.waterFeature = 0;
                }
            }
        }
        chunk->FilterTrees(this);
        chunk->FilterRocks(this);
    }

    chunk->BuildMesh();
    m_chunks[key] = std::move(chunk);
}
void World::ProcessPendingChunks() {
    int loaded = 0;
    while (!pendingChunks.empty() && loaded < MAX_CHUNKS_PER_FRAME) {
        ChunkKey k = pendingChunks.front();
        pendingChunks.erase(pendingChunks.begin());
        if (IsChunkLoaded(k.x, k.z)) continue;
        LoadChunkAt(k.x, k.z);
        ++loaded;
    }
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
        float n = VillageHashAngle(a.x, a.z, angle, worldseed::SeedSalt(m_config.seed, worldseed::System::Roads));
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
    FlattenAreaImpl(centerX, centerZ, radius, true);
}

void World::FlattenAreaLikeVillage(float centerX, float centerZ, float radius) {
    FlattenAreaImpl(centerX, centerZ, radius, false);
}

void World::FlattenAreaImpl(float centerX, float centerZ, float radius, bool registerVillageCenter) {
    float villageHeight = static_cast<float>(TerrainGenerator::SEA_LEVEL);
    bool exists = false;
    for (auto& fa : m_flattenAreas) {
        float dx = fa.x - centerX; float dz = fa.z - centerZ;
        if (dx*dx + dz*dz < 100.0f) {
            exists = true;
            villageHeight = fa.height;
            break;
        }
    }
    if (!exists) {
        if (m_terrainGenerator) {
            const int cx = static_cast<int>(std::floor(centerX / m_config.tileSize));
            const int cz = static_cast<int>(std::floor(centerZ / m_config.tileSize));
            const int rawLevel = m_terrainGenerator->GenerateHeightLevel(cx, cz);
            villageHeight = static_cast<float>(std::max(TerrainGenerator::SEA_LEVEL, rawLevel));
        }
        m_flattenAreas.push_back({centerX, centerZ, radius, villageHeight});
        if (registerVillageCenter) m_villageCenters.push_back({centerX, centerZ});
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
                float n = VillageHashAngle(centerX, centerZ, angle, worldseed::SeedSalt(m_config.seed, worldseed::System::Roads));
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

void World::SetVillageGates(
    const std::vector<std::pair<Vector2, Vector2>>& gates) {
    m_villageGates = gates;
}

Vector2 World::RoadEndpointFor(Vector2 center) const {
    for (const auto& [villageCenter, gate] : m_villageGates) {
        const float dx = villageCenter.x - center.x;
        const float dz = villageCenter.y - center.y;
        if (dx * dx + dz * dz < 1.0f) return gate;
    }
    return center;
}

void World::AddRoadObstacle(Rectangle obstacle) {
    for (const Rectangle& r : m_extraRoadObstacles)
        if (r.x == obstacle.x && r.y == obstacle.y) return;
    m_extraRoadObstacles.push_back(obstacle);
}

void World::AddRoadEndpoint(float x, float z) {
    for (const Vector2& c : m_villageCenters) {
        const float dx = c.x - x, dz = c.y - z;
        if (dx * dx + dz * dz < 4.0f) return; // gia' registrato
    }
    m_villageCenters.push_back({ x, z });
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
    for (const Rectangle& r : m_extraRoadObstacles) {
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
        const Vector2 from = RoadEndpointFor(m_villageCenters[i]);
        for (int j = 0; j < n; ++j) {
            if (j == i) continue;
            const Vector2 to = RoadEndpointFor(m_villageCenters[j]);
            const float dx = to.x - from.x;
            const float dz = to.y - from.y;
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
    // Capi strada: la PORTA del villaggio (fuori dalle mura), mai il
    // centro. La strada esterna arriva al varco e si ferma li';
    // dentro continua la strada maestra del villaggio.
    Vector2 p0 = RoadEndpointFor(m_villageCenters[idxA]);
    Vector2 p1 = RoadEndpointFor(m_villageCenters[idxB]);
    if (p1.x < p0.x || (p1.x == p0.x && p1.y < p0.y)) std::swap(p0, p1);

    const int startTX = static_cast<int>(std::floor(p0.x / m_config.tileSize));
    const int startTZ = static_cast<int>(std::floor(p0.y / m_config.tileSize));
    const int goalTX = static_cast<int>(std::floor(p1.x / m_config.tileSize));
    const int goalTZ = static_cast<int>(std::floor(p1.y / m_config.tileSize));
    if (startTX == goalTX && startTZ == goalTZ) return;

    // Coarse 3-tile grid keeps A* under ~1ms per road edge.
    constexpr int STEP = 3;
    // Margine largo: deve poter aggirare un villaggio intero
    // (mura 54x54) che sta tra i due capi strada.
    constexpr int MARGIN = 42;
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
    for (const Rectangle& r : m_extraRoadObstacles) {
        if (r.x + r.width >= boundMinX && r.x <= boundMaxX &&
            r.y + r.height >= boundMinZ && r.y <= boundMaxZ) {
            localObstacles.push_back(r);
        }
    }

    // Ostacoli con un po' di franco (0.6 m): la mezzeria della
    // strada non deve radere muri e case. Il vecchio raster a celle
    // da 3 m allargava ogni ostacolo fino a sigillare anche il varco
    // della porta; ora una cella e' bloccata solo se il suo centro
    // cade nell'ostacolo, e ogni passo A* viene controllato come
    // segmento: niente attraversamenti di mura/case, il varco della
    // porta resta percorribile perche' li' l'ostacolo non c'e'.
    std::vector<Rectangle> clearanceObstacles;
    clearanceObstacles.reserve(localObstacles.size());
    for (const Rectangle& r : localObstacles)
        clearanceObstacles.push_back({ r.x - 0.6f, r.y - 0.6f,
                                       r.width + 1.2f, r.height + 1.2f });
    auto pointInObstacle = [&](float x, float z) {
        for (const Rectangle& r : clearanceObstacles)
            if (x > r.x && x < r.x + r.width &&
                z > r.y && z < r.y + r.height) return true;
        return false;
    };
    auto segmentCrossesObstacle = [&](Vector2 a, Vector2 b) {
        for (const Rectangle& r : clearanceObstacles) {
            if (std::max(a.x, b.x) <= r.x ||
                std::min(a.x, b.x) >= r.x + r.width ||
                std::max(a.y, b.y) <= r.y ||
                std::min(a.y, b.y) >= r.y + r.height) continue;
            const float dx = b.x - a.x, dz = b.y - a.y;
            float tMin = 0.0f, tMax = 1.0f;
            if (std::fabs(dx) < 1e-6f) {
                if (a.x <= r.x || a.x >= r.x + r.width) continue;
            } else {
                float ta = (r.x - a.x) / dx;
                float tb = (r.x + r.width - a.x) / dx;
                if (ta > tb) std::swap(ta, tb);
                tMin = std::max(tMin, ta);
                tMax = std::min(tMax, tb);
            }
            if (std::fabs(dz) < 1e-6f) {
                if (a.y <= r.y || a.y >= r.y + r.height) continue;
            } else {
                float ta = (r.y - a.y) / dz;
                float tb = (r.y + r.height - a.y) / dz;
                if (ta > tb) std::swap(ta, tb);
                tMin = std::max(tMin, ta);
                tMax = std::min(tMax, tb);
            }
            if (tMax > tMin + 1e-6f) return true;
        }
        return false;
    };

    std::vector<std::uint8_t> blockedGrid(totalCells, 0);
    for (int gz = 0; gz < gridH; ++gz)
        for (int gx = 0; gx < gridW; ++gx)
            if (pointInObstacle(toTX(gx) + 0.5f, toTZ(gz) + 0.5f))
                blockedGrid[gz * gridW + gx] = 1;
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
    const float seedPhase = static_cast<float>(worldseed::SubSeed(m_config.seed, worldseed::System::Roads) & 0xFFFFu) * 0.017f;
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
            // Il passo non attraversa mura/case: controllo sul
            // segmento vero tra i centri cella, diagonali comprese.
            if (segmentCrossesObstacle(
                    { curTX + 0.5f, curTZ + 0.5f },
                    { nextTX + 0.5f, nextTZ + 0.5f })) continue;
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
                // Lo smoothing non taglia gli angoli attraverso
                // mura/case: punto e segmenti devono stare fuori.
                const auto isSmoothBlocked = [&](Vector2 pt) {
                    return pointInObstacle(pt.x, pt.y) ||
                           segmentCrossesObstacle(a, pt) ||
                           segmentCrossesObstacle(pt, b);
                };
                if (!isSmoothBlocked(q)) nextPts.push_back(q);
                if (!isSmoothBlocked(r)) nextPts.push_back(r);
            }
            nextPts.push_back(smoothPts.back());
            smoothPts = std::move(nextPts);
        }
    } else {
        // Nessun percorso pulito: niente strada. Prima qui si
        // stampava una retta capo-capo che arrivava fino a muri e
        // case da entrambi i lati, come se li attraversasse.
        TraceLog(LOG_WARNING,
                 "[ROAD] nessun percorso tra (%.0f,%.0f) e (%.0f,%.0f): "
                 "strada non costruita", p0.x, p0.y, p1.x, p1.y);
        return;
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
    int centerChunkX, centerChunkZ;
    WorldToChunk(centerPosition.x, centerPosition.z, centerChunkX, centerChunkZ);
    const int genR = static_cast<int>(GENERATION_RADIUS);
    std::vector<ChunkKey> needed;
    for (int x = centerChunkX - genR; x <= centerChunkX + genR; ++x) {
        for (int z = centerChunkZ - genR; z <= centerChunkZ + genR; ++z) {
            needed.push_back({ x, z });
        }
    }
    std::vector<ChunkKey> cleaned;
    for (const ChunkKey& k : pendingChunks) {
        const bool inChunks = IsChunkLoaded(k.x, k.z);
        const bool stillNeeded = (std::abs(k.x - centerChunkX) <= genR && std::abs(k.z - centerChunkZ) <= genR);
        if (!inChunks && stillNeeded) cleaned.push_back(k);
    }
    pendingChunks = std::move(cleaned);
    for (const ChunkKey& k : needed) {
        if (IsChunkLoaded(k.x, k.z)) continue;
        bool alreadyPending = false;
        for (const ChunkKey& p : pendingChunks) {
            if (p.x == k.x && p.z == k.z) { alreadyPending = true; break; }
        }
        if (!alreadyPending) pendingChunks.push_back(k);
    }
    std::sort(pendingChunks.begin(), pendingChunks.end(), [centerChunkX, centerChunkZ](const ChunkKey& a, const ChunkKey& b) {
        const int da = (a.x - centerChunkX) * (a.x - centerChunkX) + (a.z - centerChunkZ) * (a.z - centerChunkZ);
        const int db = (b.x - centerChunkX) * (b.x - centerChunkX) + (b.z - centerChunkZ) * (b.z - centerChunkZ);
        if (da != db) return da < db;
        if (a.x != b.x) return a.x < b.x;
        return a.z < b.z;
    });
    UnloadDistantChunks(centerPosition);
    m_lastPlayerPosition = centerPosition;
}
void World::UnloadDistantChunks(Vector3 centerPosition){ int centerCX,centerCZ; WorldToChunk(centerPosition.x,centerPosition.z,centerCX,centerCZ); std::vector<ChunkKey> chunksToUnload; for(const auto& pair:m_chunks){ const ChunkKey& key=pair.first; int dx=key.x-centerCX; int dz=key.z-centerCZ; float dSq=(float)(dx*dx+dz*dz); if(dSq>UNLOAD_RADIUS*UNLOAD_RADIUS) chunksToUnload.push_back(key);} for(const ChunkKey& key:chunksToUnload) UnloadChunk(key.x,key.z); }
bool World::IsChunkLoaded(int chunkX,int chunkZ) const { ChunkKey key={chunkX,chunkZ}; return m_chunks.find(key)!=m_chunks.end(); }

float World::GetHeightAt(float worldX, float worldZ) const {
    float flatH = 0.0f;
    if (GetFlattenedHeight(worldX, worldZ, flatH)) return flatH;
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
void World::GenerateInitialChunks(){ constexpr int initialRadius=2; for(int x=-initialRadius;x<=initialRadius;x++) for(int z=-initialRadius;z<=initialRadius;z++) LoadChunkAt(x,z); TraceLog(LOG_INFO,"Generated %zu initial chunks",m_chunks.size()); }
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
bool World::IsTerrainWaterAt(float worldX, float worldZ) const {
    if (!m_terrainGenerator) return false;
    const int wx = static_cast<int>(std::floor(worldX / m_config.tileSize));
    const int wz = static_cast<int>(std::floor(worldZ / m_config.tileSize));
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
bool World::IsRockAt(float worldX, float worldZ) const {
    int chunkX, chunkZ, localX, localZ;
    WorldToChunk(worldX, worldZ, chunkX, chunkZ, localX, localZ);
    Chunk* chunk = const_cast<World*>(this)->GetChunk(chunkX, chunkZ);
    if (chunk && chunk->IsGenerated()) {
        return chunk->GetTile(localX, localZ).hasRock;
    }
    return false;
}
float World::GetChunkDistanceSquared(int chunkX,int chunkZ,Vector3 centerPos) const { int centerCX,centerCZ; WorldToChunk(centerPos.x,centerPos.z,centerCX,centerCZ); int dx=chunkX-centerCX; int dz=chunkZ-centerCZ; return (float)(dx*dx+dz*dz); }