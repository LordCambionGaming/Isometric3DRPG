#pragma once

#include <raylib.h>
#include <vector>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>
#include "world/BiomeManager.h"
#include "world/WorldSeed.h"
#include <cmath>
class Chunk;
class TerrainGenerator;
class BiomeManager;

struct WorldConfig {
    unsigned int seed = worldseed::kLegacySeed;
    int chunkSize = 16;
    float tileSize = 1.0f;
    int renderDistance = 5;
};

class World {
public:
    World();
    ~World();

    bool Initialize(const WorldConfig& config);
    bool IsInitialized() const { return m_initialized; }
    void Update(float deltaTime);
    void Render(bool withWater = true);

    void SetGlobalShader(Shader shader);
    void SetForestTreeModels(Model* roundTree, Model* pineTree);
    void SetRockModels(const std::vector<Model*>& rockModels);
    void GenerateProceduralRockModels();
    void UnloadProceduralRockModels();
    Model* GetForestRoundTreeModel() const { return m_treeRoundModel; }
    Model* GetForestPineTreeModel() const { return m_treePineModel; }

    void SetSeed(unsigned int seed);
    unsigned int GetSeed() const { return m_config.seed; }

    Chunk* GetChunk(int x, int z);
    void LoadChunkAt(int x, int z);
    void UnloadChunk(int x, int z);

    // Enhanced coordinate system
    void WorldToChunk(float worldX, float worldZ, int& chunkX, int& chunkZ) const;
    void WorldToChunk(float worldX, float worldZ, int& chunkX, int& chunkZ, int& localX, int& localZ) const;
    Vector3 ChunkToWorld(int chunkX, int chunkZ) const;
    Vector3 ChunkToWorldCenter(int chunkX, int chunkZ) const;

    void ForceDryArea(float centerX, float centerZ, float radius);
    struct FlattenArea { float x, z, radius, height; };
    std::vector<FlattenArea> m_flattenAreas;

    // Stesso appiattimento dei villaggi (raggio, bordo irregolare, quota 6.0)
    // ma senza registrare un centro villaggio: niente strade ne' NPC.
    // Usato attorno alle boss tower.
    void FlattenAreaLikeVillage(float centerX, float centerZ, float radius);
    void FlattenAreaImpl(float centerX, float centerZ, float radius, bool registerVillageCenter);

    bool GetFlattenedHeight(float wx, float wz, float& outHeight) const;

    // Chunk management
    void UpdateChunkStreaming(Vector3 centerPosition);
    void SetPlayerPosition(Vector3 pos);
    void UpdateChunkLoading(Vector3 playerPosition);
    int GetGenerationRadius() const { return GENERATION_RADIUS; }
    int GetRenderRadius() const { return RENDER_RADIUS; }
    int GetUnloadRadius() const { return UNLOAD_RADIUS; }
    void UnloadDistantChunks(Vector3 centerPosition);
    bool IsChunkLoaded(int chunkX, int chunkZ) const;
    bool IsWaterAt(float worldX, float worldZ) const;
    // Acqua secondo il SOLO terreno generato dal seed: ignora chunk
    // caricati, aree appiattite e strade. Serve a decidere dove stanno
    // le strutture (torri, Stronghold) in modo identico sempre, anche
    // se ci arrivi da un'altra direzione o in un'altra sessione.
    bool IsTerrainWaterAt(float worldX, float worldZ) const;
    bool IsTreeAt(float worldX, float worldZ) const;
    bool IsRockAt(float worldX, float worldZ) const;
    int GetLoadedChunkCount() const { return static_cast<int>(m_chunks.size()); }

    // World queries
    float GetHeightAt(float worldX, float worldZ) const;
    int GetBiomeAt(float worldX, float worldZ) const;
    void GetTileSurface(int tileX, int tileZ, int& height, bool& water) const;
    bool IsRoadTile(int worldX, int worldZ) const;
    bool GetRoadHeight(int worldX, int worldZ, int& outHeight) const;
    void SetRoadObstacles(const std::vector<Rectangle>& obstacles);
    // Porte dei villaggi (centro -> punto fuori dal varco nelle mura):
    // la rete stradale usa la porta come capo strada, non il centro.
    void SetVillageGates(const std::vector<std::pair<Vector2, Vector2>>& gates);
    // Ostacolo stradale permanente (basamento di una boss tower): le strade
    // future lo aggirano, non ci passano sopra.
    void AddRoadObstacle(Rectangle obstacle);
    // Punto di arrivo di un sentiero: come un centro villaggio per la rete
    // stradale, ma senza villaggio. Usato ai piedi delle boss tower, cosi'
    // un percorso sterrato porta dal villaggio/strada piu' vicino alla torre.
    void AddRoadEndpoint(float x, float z);
    void UpdateRoadNetwork(Vector3 centerPosition);
    const BiomeManager& GetBiomeManager() const { return m_biomeManager; }

    const WorldConfig& GetConfig() const { return m_config; }

    // salt: 0 per il mondo storico (identico a prima), altrimenti il
    // sotto-seed dei villaggi, cosi' anche questo rumore segue il seed.
    static float VillageHash(float x, float z, unsigned int salt = 0) {
    const float phase = static_cast<float>(salt & 0xFFFFu) * 0.37f;
    float n = sinf((x + phase) * 12.9898f + (z - phase) * 78.233f) * 43758.5453f;
    return n - floorf(n); // 0..1
    }
    static float VillageHashAngle(float cx, float cz, float angle, unsigned int salt = 0) {
    // rumore stabile solo per angolo, non per ogni tile; salt come sopra
    const float phase = static_cast<float>(salt & 0xFFFFu) * 0.013f;
    float a = sinf(angle * 3.7f + phase) * 0.5f + 0.5f;
    float b = sinf(angle * 7.3f + cx * 0.1f - phase) * 0.5f + 0.5f;
    return (a * 0.6f + b * 0.4f); // 0..1 stabile per angolo
}

private:
    struct ChunkKey {
        int x, z;

        bool operator==(const ChunkKey& other) const {
            return x == other.x && z == other.z;
        }
    };

    struct ChunkKeyHash {
        std::size_t operator()(const ChunkKey& key) const {
            return std::hash<int>()(key.x) ^ (std::hash<int>()(key.z) << 1);
        }
    };

    void GenerateInitialChunks();
    void ProcessPendingChunks();
    bool ShouldLoadChunk(int chunkX, int chunkZ, Vector3 centerPos) const;
    bool ShouldUnloadChunk(int chunkX, int chunkZ, Vector3 centerPos) const;
    float GetChunkDistanceSquared(int chunkX, int chunkZ, Vector3 centerPos) const;
    void BuildRoadEdge(int idxA, int idxB);
    bool IsTileBlockedForRoad(int worldX, int worldZ) const;
    // Capo strada vero di un centro registrato: la porta del villaggio
    // se c'e', altrimenti il punto stesso (torri/Stronghold).
    Vector2 RoadEndpointFor(Vector2 center) const;
    static std::uint64_t RoadTileKey(int worldX, int worldZ) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(worldX)) << 32) |
               static_cast<std::uint32_t>(worldZ);
    }

    WorldConfig m_config;
    std::unique_ptr<TerrainGenerator> m_terrainGenerator;
    BiomeManager m_biomeManager;
    std::unordered_map<ChunkKey, std::unique_ptr<Chunk>, ChunkKeyHash> m_chunks;
    std::unordered_map<std::uint64_t, int> m_roadHeights;
    std::unordered_set<std::uint64_t> m_builtRoadEdges;
    std::vector<Rectangle> m_roadObstacles;
    std::vector<Rectangle> m_extraRoadObstacles; // torri: mai sovrascritti
    std::vector<Vector2> m_villageCenters;
    std::vector<std::pair<Vector2, Vector2>> m_villageGates; // centro -> porta

    std::vector<ChunkKey> pendingChunks;
    static constexpr int MAX_CHUNKS_PER_FRAME = 2;

    Vector3 m_lastPlayerPosition;
    int m_lastChunkX = 0;
    int m_lastChunkZ = 0;
    float m_lastUpdateTime;
    float m_chunkLoadTimer = 0.0f;
    bool m_initialized;

    Shader m_globalShader;
    bool m_hasGlobalShader = false;
    Model* m_treeRoundModel = nullptr;
    Model* m_treePineModel = nullptr;
    std::vector<Model*> m_rockModels;
    std::vector<Vector3> m_rockOffsets;
    std::vector<Model> m_ownedRockModels;

    // Streaming parameters: generation / render / unload separated for player-centered design
    static constexpr float CHUNK_UPDATE_INTERVAL = 0.5f;
    static constexpr float CHUNK_LOAD_INTERVAL = 0.04f;
    static constexpr float GENERATION_RADIUS = 3; // chunks around player to generate
    static constexpr float RENDER_RADIUS = 3;     // chunks visible
    static constexpr float UNLOAD_RADIUS = 5;     // chunks to unload (beyond this)
    static constexpr float UNLOAD_DISTANCE_MULTIPLIER = 1.5f;
};