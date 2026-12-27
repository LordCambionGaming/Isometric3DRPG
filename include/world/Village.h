#pragma once

#include <raylib.h>
#include <array>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "core/Items.h"
#include "rendering/HumanoidVisual.h"
#include <cstdint>

class World;
class NavigationSystem;
class AssetManager;

enum class VillageNpcRole {
    Blacksmith,
    Mayor,
    Cleric,
    Farmer,
    Innkeeper
};

struct VillageNpc {
    std::string id;           // chiave ruolo (npc.mayor...)
    std::string name;         // nome vero, dalla lista nomi dal seed
    bool female = false;
    Color skin{ 222, 176, 138, 255 }; // legata a dove vive il villaggio
    std::uint32_t appearanceSeed = 0;
    HumanoidVisual visual;    // modello player, capelli intercambiabili
    VillageNpcRole role;
    Vector3 villageCenter{};
    Vector3 position;
    Vector3 spawnPos{};       // origin for random wandering
    Vector3 target{};
    Color clothing;
    int homeBuilding = 0;
    std::array<Vector2, 3> route{};
    std::vector<Vector3> waypoints;
    int routeCount = 0;
    int routeIndex = 0;
    std::size_t waypointIndex = 0;
    float waitTime = 0.0f;
    float animationTime = 0.0f;
    float oneShotTime = 0.0f;
    float facing = 0.0f;
    float wanderRadius = 6.0f; // max wander distance from spawnPos
    bool walking = false;
    bool insideHome = false;
    bool returningHome = false;
    Model* model = nullptr;
    ModelAnimation* animations = nullptr;
    int animationCount = 0;
    int appliedAnimation = -1;

    int appliedFrame = -1;
};

struct InteriorChest {
    int buildingIndex;
    Vector3 position;
    int gold;
    std::vector<core::ItemStack> items;
    bool looted;
};

class Village {
public:
    explicit Village(Vector3 center);

    static Vector3 FindSpawnPosition(const World& world);
    static Vector3 FindNearestVillage(const World& world, Vector3 position);
    static Vector3 FindNearestVillage(const World& world, Vector3 position, Vector3 excludedVillage);
    // Sito del villaggio di una regione (se esiste), funzione pura del seed.
    // Serve alle torri per non nascere dentro un villaggio.
    static bool SiteForRegion(const World& world, int regionX, int regionZ, Vector3& outSite);
    bool EnsureVillagesNear(const World& world, Vector3 position);
    bool PruneDistantVillages(Vector3 position, float maxDistance);
    Vector3 NearestVillageCenter(Vector3 position) const;
    Vector3 CenterPosition() const { return m_center; }
    const std::vector<Vector3>& GetVillageCenters() const { return m_villageCenters; }
    int BuildingCount() const { return static_cast<int>(m_buildings.size()); }
    void Render(const World& world, Vector3 playerPosition) const;
    void RenderInterior(int buildingIndex, Vector3 cameraPosition, Vector3 playerPosition,
                        Ray hoverRay) const;
    static void SetCubeShader(Shader shader);
    static void UnloadResources();
    // Chests
    std::vector<InteriorChest>& GetChests() { return m_chests; }
    InteriorChest* ChestAtInteriorRay(Ray ray, int buildingIndex);
    void Update(const World& world, NavigationSystem& navigation, Vector3 playerPosition,
                float deltaTime, float timeOfDay);
    const std::vector<std::string>& RequiredModelAssets() const { return m_modelAssets; }
    void SetModel(const std::string& asset, Model* model);
    bool HasModel(const std::string& asset) const { return m_models.count(asset) != 0; }
    void SetNpcAssets(int index, Model* model, ModelAnimation* animations, int animationCount);
    // Abitanti veri: Game passa asset e shader una volta, ogni
    // abitante si costruisce sul modello del player.
    void SetHumanoidAssets(AssetManager* assets, const Shader* lightingShader);
    void HighlightBuilding(int index);
    // Fazione vera del villaggio (la decide Game dal seed): colori
    // tetti e bandiere sulle mura.
    void SetVillageFaction(Vector3 center, int faction);
    std::vector<Rectangle> CollisionBounds() const;
    std::vector<Rectangle> RoadExclusionBounds() const;
    const VillageNpc* NpcAtTile(int tileX, int tileZ) const;
    const VillageNpc* NpcAtRay(const World& world, Ray ray) const;
    bool NpcAtInteriorRay(Ray ray, int buildingIndex, VillageNpc& outNpc) const;
    int BuildingDoorAtTile(int tileX, int tileZ) const;
    int BuildingDoorAtRay(const World& world, Ray ray) const;
    Vector3 BuildingDoorPosition(int buildingIndex) const;
    std::vector<Vector3> NpcPositions() const;
    // Posizioni vere dei bracieri medievali su palo (procedurali, niente
    // modello lampione) vicino a un punto: base della fiamma nella coppa,
    // la usa il sistema luci dinamico.
    std::vector<Vector3> BrazierPositions(const World& world, Vector3 near,
                                          float maxDistance) const;
    // Compat: vecchio nome, stesse posizioni dei bracieri.
    std::vector<Vector3> LanternPositions(const World& world, Vector3 near,
                                          float maxDistance) const {
        return BrazierPositions(world, near, maxDistance);
    }
    // Porta di ogni villaggio: (centro, punto subito fuori dal varco).
    // Le strade esterne arrivano li', mai al centro attraverso le mura.
    std::vector<std::pair<Vector3, Vector3>> VillageGates() const;
    // Luci degli interni (forgia, candele cappella) in coordinate stanza.
    std::vector<Vector3> InteriorLightPositions(int buildingIndex) const;
    std::vector<Vector3> NpcPositions(Vector3 center, float maxDistance) const;
    int NpcCount() const { return static_cast<int>(m_npcs.size()); }
    std::string BuildingNameKey(int buildingIndex) const;
    std::string BuildingKind(int buildingIndex) const;

private:
    struct Building {
        std::string kind;
        Vector3 center{};
        Vector3 position{};
        float yawDegrees = 0.0f;
        float halfWidth = 0.0f;
        float halfDepth = 0.0f;
        Vector3 doorStep{};
        std::vector<Vector2> roadPath;
        int instanceIndex = -1;
    };

    struct Instance {
        std::string asset;
        Vector3 center{};
        Vector3 position{};
        float yawDegrees = 0.0f;
        float scale = 1.0f;
        float collisionRadius = 0.0f;
        int buildingIndex = -1;
        Color tint{ 255, 255, 255, 255 }; // variazione tetti/colori dal seed
    };

    struct RoadRun {
        Vector2 start{};
        int tileCount = 0;
        bool alongX = true;
    };

    // Piano del villaggio, deciso prima di piazzare qualsiasi cosa:
    // piazza centrale, strade larghe verso le porte delle case e
    // verso il cancello, lotti case, mura perimetrali. La maschera
    // di occupazione (strade/piazza/porte) vieta prop e alberi li'.
    struct VillagePlan {
        Vector3 center{};
        float yawDegrees = 0.0f;
        std::uint32_t seed = 0;
        int faction = 0;
    };
    struct RoadTile { int x = 0, z = 0; bool plaza = false; };

    bool AddVillageLayout(Vector3 center, float yawDegrees, unsigned int variantSeed = 0);
    void RebuildRoadRuns();
    void ApplyNpcAssets(VillageNpc& npc);

    Vector3 m_center;
    std::vector<Vector3> m_villageCenters;
    std::vector<Building> m_buildings;
    std::vector<Instance> m_instances;
    std::vector<RoadRun> m_roadRuns;
    std::vector<VillagePlan> m_plans;
    std::vector<RoadTile> m_roadTiles;
    std::vector<std::string> m_modelAssets;
    std::unordered_map<std::string, Model*> m_models;
    AssetManager* m_humanoidAssets = nullptr;
    const Shader* m_humanoidShader = nullptr;
    Shader m_humanoidShaderValue{};
    std::array<Model*, 5> m_npcModels{};
    std::array<ModelAnimation*, 5> m_npcAnimations{};
    std::array<int, 5> m_npcAnimationCounts{};
    std::vector<VillageNpc> m_npcs;
    std::vector<InteriorChest> m_chests;
    int m_highlightedBuilding = -1;
    float m_highlightTimer = 0.0f;
};
