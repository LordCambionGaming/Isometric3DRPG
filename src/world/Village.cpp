#include "world/Village.h"

#include "navigation/NavigationSystem.h"

#include "world/World.h"

#include <nlohmann/json.hpp>

#include <raymath.h>

#include <rlgl.h>

#include <algorithm>

#include <array>

#include <cmath>

#include <cstdint>

#include <fstream>

#include <limits>

#include <map>

#include <optional>

#include <random>

#include <tuple>

#include <unordered_set>



namespace {



const nlohmann::json& VillageLayout() {

    static const nlohmann::json layout = [] {

        std::ifstream layoutFile("assets/models/village/layout.json");

        if (!layoutFile) {

            TraceLog(LOG_ERROR, "Village layout not found: assets/models/village/layout.json");

            return nlohmann::json::object();

        }

        try {

            nlohmann::json data;

            layoutFile >> data;

            return data;

        } catch (const nlohmann::json::exception& error) {

            TraceLog(LOG_ERROR, "Invalid village layout: %s", error.what());

            return nlohmann::json::object();

        }

    }();

    return layout;

}



bool SampleDry(const World& world, float x, float z, float& minHeight, float& maxHeight) {

    if (world.IsWaterAt(x, z)) return false;

    const float height = world.GetHeightAt(x, z);

    minHeight = std::min(minHeight, height);

    maxHeight = std::max(maxHeight, height);

    return true;

}



bool IsVillageSite(const World& world, float centerX, float centerZ, float villageYawDegrees = 0.0f) {

    float minHeight = 100000.0f;

    float maxHeight = -100000.0f;

    auto sample = [&](float x, float z) {

        if (world.IsWaterAt(x, z)) return false;

        float height = world.GetHeightAt(x, z);

        if (height == 0.0f) height = 2.0f;

        minHeight = std::min(minHeight, height);

        maxHeight = std::max(maxHeight, height);

        return true;

    };



    for (int z = -2; z <= 2; ++z) {

        for (int x = -2; x <= 2; ++x) {

            if (!sample(centerX + x, centerZ + z)) return false;

        }

    }

    for (int z = -4; z <= 4; ++z) {

        for (int x = -4; x <= 4; ++x) {

            if (!sample(centerX + x, centerZ + z)) return false;

        }

    }



    const auto& instances = VillageLayout().value("instances", nlohmann::json::array());

    for (const auto& instance : instances) {

        if (!instance.contains("kind") ||!instance.contains("pos") ||!instance["pos"].is_array()) continue;

        const float villageYaw = villageYawDegrees * DEG2RAD;

        const float localX = instance["pos"][0].get<float>();

        const float localZ = instance["pos"][2].get<float>();

        const float houseX = centerX + localX * std::cos(villageYaw) + localZ * std::sin(villageYaw);

        const float houseZ = centerZ - localX * std::sin(villageYaw) + localZ * std::cos(villageYaw);

        const float halfWidth = instance.value("half_width", 2.5f);

        const float halfDepth = instance.value("half_depth", 2.0f);

        const float yaw = (instance.value("yaw_deg", 0.0f) + villageYawDegrees) * DEG2RAD;

        for (int lz = -static_cast<int>(std::ceil(halfDepth)); lz <= static_cast<int>(std::ceil(halfDepth)); ++lz) {

            for (int lx = -static_cast<int>(std::ceil(halfWidth)); lx <= static_cast<int>(std::ceil(halfWidth)); ++lx) {

                const float x = houseX + lx * std::cos(yaw) + lz * std::sin(yaw);

                const float z = houseZ - lx * std::sin(yaw) + lz * std::cos(yaw);

                if (!sample(x, z)) return false;

            }

        }

    }

     if (maxHeight - minHeight > 1.2f) return false;



    // Entroterra: gli anelli a 45 e 70 blocchi devono essere asciutti,

    // così il villaggio non nasce su un'isola o una penisola sottile.

    for (float radius : { 45.0f, 70.0f }) {

        for (int i = 0; i < 16; ++i) {

            const float a = i * (2.0f * PI / 16.0f);

            if (world.IsWaterAt(centerX + std::cos(a) * radius, centerZ + std::sin(a) * radius)) return false;

        }

    }

    return true;

    return maxHeight - minHeight <= 1.2f;

} 

std::optional<Vector3> FindVillageSiteForRegion(const World& world, int regionX, int regionZ) {

    constexpr float regionSize = 192.0f;

    using RegionKey = std::tuple<unsigned int, int, int>;

    static std::map<RegionKey, std::optional<Vector3>> siteCache;

    const RegionKey key{ world.GetSeed(), regionX, regionZ };

    if (const auto cached = siteCache.find(key); cached!= siteCache.end()) return cached->second;



    const std::uint32_t seed = worldseed::SubSeed(world.GetSeed(), worldseed::System::Villages) ^ (static_cast<std::uint32_t>(regionX) * 73856093u) ^ (static_cast<std::uint32_t>(regionZ) * 19349663u);

    const float villageYaw = static_cast<float>((seed >> 2) % 4u) * 90.0f;

    std::mt19937 rng(seed);

    std::uniform_real_distribution<float> offset(20.0f, 172.0f); // FIX: cerca in tutta la regione, non solo centro

    for (int attempt = 0; attempt < 32; ++attempt) { // FIX: 32 tentativi non 8

        const float x = std::floor(regionX * regionSize + offset(rng)) + 0.5f;

        const float z = std::floor(regionZ * regionSize + offset(rng)) + 0.5f;

        if (IsVillageSite(world, x, z, villageYaw)) {

            const std::optional<Vector3> site = Vector3{ x, world.GetHeightAt(x, z), z };

            if (siteCache.size() > 4096) siteCache.clear();

            siteCache.emplace(key, site);

            return site;

        }

    }

    siteCache.emplace(key, std::nullopt);

    if (siteCache.size() > 4096) siteCache.clear();

    return std::nullopt;

}



void DrawResident(const VillageNpc& npc, Vector3 position) {

    // Abitante vero sul modello del player, con i suoi capelli.
    if (npc.visual.Ready()) { npc.visual.Render(position, npc.facing, 1.0f); return; }
    if (!npc.model || npc.model->meshCount == 0) return;

    DrawModelEx(*npc.model, position, { 0.0f, 1.0f, 0.0f }, npc.facing, { 1.0f, 1.0f, 1.0f }, WHITE);

}


// Nomi veri medievali: ogni abitante ne ha uno suo, dal seed del
// villaggio, cosi' la stessa persona resta la stessa a ogni visita.
const char* VillagerName(bool female, std::uint32_t seed) {
    static const char* kMale[] = {
        "Bruno", "Aldo", "Ruggero", "Tommaso", "Guido", "Ugo",
        "Ranieri", "Corrado", "Leone", "Orlando", "Tancredi", "Gherardo",
        "Baldovino", "Folco", "Iacopo", "Simone", "Matteo", "Lorenzo",
        "Niccolo", "Pietro", "Giovanni", "Marco", "Luca", "Andrea"
    };
    static const char* kFemale[] = {
        "Elena", "Marta", "Lucia", "Agnese", "Beatrice", "Caterina",
        "Giovanna", "Margherita", "Isabella", "Chiara", "Francesca",
        "Antonia", "Bianca", "Costanza", "Fiammetta", "Ginevra",
        "Laura", "Maddalena", "Orsola", "Sibilla", "Teresa", "Viola",
        "Alessandra", "Rosa"
    };
    return female ? kFemale[seed % 24u] : kMale[seed % 24u];
}

// Colore pelle legato a dove vive il villaggio: piu' a sud (sole
// forte) piu' scura, piu' a nord piu' chiara, con una base comune
// per villaggio e piccola variazione per persona.
Color VillagerSkin(Vector3 villageCenter, std::uint32_t seed) {
    static const Color kTones[6] = {
        { 242, 210, 178, 255 }, { 230, 192, 152, 255 },
        { 214, 168, 124, 255 }, { 194, 142, 100, 255 },
        { 168, 116, 80, 255 },  { 140, 92, 62, 255 },
    };
    // Latitudine: z cresce verso sud. Range utile circa -300..300.
    float south = (villageCenter.z + 300.0f) / 600.0f;
    south = south < 0.0f ? 0.0f : (south > 1.0f ? 1.0f : south);
    const float villageBase = south * 3.4f +
        static_cast<float>((seed >> 13) % 3u) * 0.35f;
    const float personal = static_cast<float>((seed >> 17) % 3u) * 0.3f;
    int index = static_cast<int>(villageBase + personal + 0.5f);
    index = index < 0 ? 0 : (index > 5 ? 5 : index);
    return kTones[index];
}

std::uint32_t VillageHashSeed(Vector3 center, unsigned int variantSeed,
                              std::uint32_t salt) {
    std::uint32_t hash = variantSeed * 2654435761u ^ salt;
    hash ^= static_cast<std::uint32_t>(static_cast<int>(center.x) * 73856093);
    hash ^= static_cast<std::uint32_t>(static_cast<int>(center.z) * 19349663);
    hash ^= hash >> 13; hash *= 0x5bd1e995u; hash ^= hash >> 15;
    return hash;
}

VillageNpc MakeNpc(const char* id, VillageNpcRole role, Vector3 villageCenter, Vector3 position, Color clothing, int homeBuilding, float wanderRadius, float waitTime) {

    VillageNpc npc; npc.id=id; npc.role=role; npc.villageCenter=villageCenter; npc.position=position; npc.spawnPos=position; npc.clothing=clothing; npc.homeBuilding=homeBuilding; npc.wanderRadius=wanderRadius; npc.target=position; npc.waitTime=waitTime; return npc;

}

Vector2 RotateLocal(float x, float z, float yawDegrees) {

    const float yaw = yawDegrees * DEG2RAD;

    return { x * std::cos(yaw) + z * std::sin(yaw), -x * std::sin(yaw) + z * std::cos(yaw) };

}

template <typename BuildingType> Vector3 DoorPosition(const BuildingType& building) {

    const Vector2 offset = RotateLocal(building.doorStep.x, building.doorStep.z, building.yawDegrees);

    return { building.center.x + building.position.x + offset.x, building.center.y + building.doorStep.y, building.center.z + building.position.z + offset.y };

}

bool IsChunkVisible(const World& world, Vector3 position, Vector3 playerPosition) {

    int chunkX=0, chunkZ=0, playerChunkX=0, playerChunkZ=0;

    world.WorldToChunk(position.x, position.z, chunkX, chunkZ);

    world.WorldToChunk(playerPosition.x, playerPosition.z, playerChunkX, playerChunkZ);

    return world.IsChunkLoaded(chunkX, chunkZ) && std::abs(chunkX-playerChunkX)<=world.GetRenderRadius() && std::abs(chunkZ-playerChunkZ)<=world.GetRenderRadius();

}

std::string BuildingKindForRole(VillageNpcRole role) {

    switch(role){case VillageNpcRole::Blacksmith:return "forge";case VillageNpcRole::Mayor:return "hall";case VillageNpcRole::Cleric:return "chapel";case VillageNpcRole::Farmer:return "farmhouse";case VillageNpcRole::Innkeeper:return "inn";} return {};

}

void DrawCandle(Vector3 position, float radius, float height, int slices, Color flameColor) {

    DrawCylinder(position, radius, radius, height, slices, Color{218,203,164,255});

    // Fiamma bassa e attaccata allo stoppino: base sulla cima della
    // candela, non una sfera volante sopra.
    DrawSphere({position.x, position.y+height+radius*0.55f, position.z}, radius*0.95f, flameColor);

}

// Braciere medievale su palo di legno, procedurale (niente modello
// lampione moderno): istanza sentinella disegnata in Village::Render.
// La base della fiamma sta dentro la coppa, a questa quota dal suolo:
// Render e BrazierPositions devono usare lo stesso numero.
constexpr const char* kBrazierAsset = "village/brazier";
constexpr float kBrazierFlameBaseY = 1.70f;
// Piano villaggio: mura sul quadrato di semi-lato 27, unico varco la
// porta sud locale (+Z) larga fino ai pilastri a |x| 3.7..5.3.
constexpr float kWallHalf = 27.0f;



Shader g_cubeShader{};

bool   g_hasCubeShader = false;



// Cubo con normali vere, al posto di DrawCube (che non le manda allo shader)

Model  g_litCubeModel{};
bool   g_hasLitCubeModel = false;

void DrawLitBoxYaw(Vector3 position, float width, float height, float depth,
                   float yawDegrees, Color color) {
    if (!g_hasLitCubeModel) {
        g_litCubeModel = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f));
        g_hasLitCubeModel = true;
    }
    if (g_hasCubeShader) g_litCubeModel.materials[0].shader = g_cubeShader;
    DrawModelEx(g_litCubeModel, position, Vector3{ 0.0f, 1.0f, 0.0f },
                yawDegrees, Vector3{ width, height, depth }, color);
}

void DrawLitCube(Vector3 position, float width, float height, float depth, Color color) {
    if (!g_hasLitCubeModel) {
        g_litCubeModel = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f));
        g_hasLitCubeModel = true;
    }
    if (g_hasCubeShader) g_litCubeModel.materials[0].shader = g_cubeShader;
    DrawModelEx(g_litCubeModel, position, Vector3{ 0.0f, 1.0f, 0.0f }, 0.0f, Vector3{ width, height, depth }, color);
}

 



std::mt19937& NpcRng(){ static thread_local std::mt19937 rng(std::random_device{}()); return rng; }

} // namespace

void Village::SetCubeShader(Shader shader) { g_cubeShader = shader; g_hasCubeShader = true; }
void Village::UnloadResources() {
    if (g_hasLitCubeModel) {
        UnloadModel(g_litCubeModel);
        g_litCubeModel = Model{};
        g_hasLitCubeModel = false;
    }
}

Village::Village(Vector3 center) : m_center(center) { AddVillageLayout(center, 0.0f, 0u); RebuildRoadRuns(); }



bool Village::AddVillageLayout(Vector3 center, float villageYawDegrees, unsigned int variantSeed) {

    for (const Vector3 existing : m_villageCenters) if (std::fabs(existing.x-center.x)<0.5f && std::fabs(existing.z-center.z)<0.5f) return false;

    const nlohmann::json& layout=VillageLayout(); const std::size_t buildingStart=m_buildings.size(); const std::size_t npcStart=m_npcs.size();

    const auto rotatePosition=[villageYawDegrees](Vector3 position){const Vector2 rotated=RotateLocal(position.x,position.z,villageYawDegrees); return Vector3{rotated.x,position.y,rotated.y};};
    // Variazione dal seed: ogni villaggio puo' nascere specchiato,
    // con colori di tetto diversi e oggetti suoi. Niente villaggi
    // fotocopia in attesa del rifacimento serio.
    const std::uint32_t villageSeed=VillageHashSeed(center,variantSeed,0x56494C4Cu);
    m_plans.push_back({ center, villageYawDegrees, villageSeed,
                        static_cast<int>(villageSeed % 3u) });
    const bool mirrored=((villageSeed>>4)&1u)!=0u;
    const float mirrorSign=mirrored?-1.0f:1.0f;
    int buildingVariantIndex=0;

    if (layout.contains("instances") && layout["instances"].is_array()) {

        for (const auto& data : layout["instances"]) {

            if (!data.contains("asset")||!data["asset"].is_string()||!data.contains("pos")||!data["pos"].is_array()||data["pos"].size()<3) continue;

            Instance instance; instance.asset=data["asset"].get<std::string>();

            // Natural elements (trees, bushes, rocks, pond, etc.) are temporarily omitted from villages so they don't block roads.
            if (instance.asset.rfind("village/props/", 0) == 0) continue;

            if (data.contains("kind")&&data["kind"].is_string()){
                const std::string kind=data["kind"].get<std::string>();
                // Colori tetto spenti e seri, scelti dal seed per casa:
                // mattone, crema, pesca, oppure la casa base.
                static const char* kRoofVariants[]={"brick","cream","peach",nullptr};
                const std::uint32_t houseHash=VillageHashSeed(center,variantSeed,
                    0x484F5553u+static_cast<std::uint32_t>(buildingVariantIndex)*7919u);
                ++buildingVariantIndex;
                const char* variant=kRoofVariants[houseHash%4u];
                instance.asset=variant
                    ? "village/variants/"+kind+"_"+variant+".glb"
                    : "village/"+kind+".glb";
                // Tinta calda e desaturata: niente colori da giocattolo.
                static const Color kHouseTints[]={
                    {255,255,255,255},{238,226,210,255},{226,214,196,255},
                    {214,202,188,255},{232,218,200,255}};
                instance.tint=kHouseTints[(houseHash>>3)%5u];
            }

            instance.center=center; instance.position=rotatePosition({mirrorSign*data["pos"][0].get<float>(),data["pos"][1].get<float>(),data["pos"][2].get<float>()}); instance.yawDegrees=mirrorSign*data.value("yaw_deg",0.0f)+villageYawDegrees; instance.scale=data.value("scale",1.0f); instance.collisionRadius=data.value("collision_radius",0.0f);

            if(std::find(m_modelAssets.begin(),m_modelAssets.end(),instance.asset)==m_modelAssets.end()) m_modelAssets.push_back(instance.asset);

            if (data.contains("kind")&&data["kind"].is_string()){Building building; building.kind=data["kind"].get<std::string>(); building.center=center; building.position=instance.position; building.yawDegrees=instance.yawDegrees; building.halfWidth=data.value("half_width",2.5f); building.halfDepth=data.value("half_depth",2.0f); if(data.contains("door_step_pos")&&data["door_step_pos"].is_array()&&data["door_step_pos"].size()>=3) building.doorStep={mirrorSign*data["door_step_pos"][0].get<float>(),data["door_step_pos"][1].get<float>(),data["door_step_pos"][2].get<float>()}; if(data.contains("road_path")&&data["road_path"].is_array()){for(const auto& point:data["road_path"]){if(point.is_array()&&point.size()>=2){const Vector2 roadPoint=RotateLocal(mirrorSign*point[0].get<float>(),point[1].get<float>(),villageYawDegrees); building.roadPath.push_back(roadPoint);}}} building.instanceIndex=static_cast<int>(m_instances.size()); instance.buildingIndex=static_cast<int>(m_buildings.size()); m_buildings.push_back(std::move(building));}

            m_instances.push_back(std::move(instance));

        }

    }

    {
        // Oggetti veri sparsi dal seed: barili, casse, panca, fieno,
        // cartello, pozzo. Niente lampioni moderni: la luce la fanno
        // i bracieri su palo qui sotto. Fuori dai sentieri sempre.
        static const char* kVillageProps[]={
            "village/props/barrel.glb","village/props/crate_stack.glb",
            "village/props/bench.glb","village/props/haystack.glb",
            "village/props/signpost.glb",
            "village/props/well.glb","village/props/fence_2m.glb"};
        const int propCount=6+static_cast<int>(villageSeed%5u);
        for(int i=0;i<propCount;++i){
            const std::uint32_t h=VillageHashSeed(center,variantSeed,
                0x50524F50u+static_cast<std::uint32_t>(i)*104729u);
            const float angle=static_cast<float>(h%3600u)/3600.0f*6.2831853f;
            const float radius=6.0f+static_cast<float>((h>>9)%13u);
            Instance prop;
            prop.asset=kVillageProps[(h>>5)%7u];
            prop.center=center;
            prop.position=rotatePosition({std::cos(angle)*radius,0.0f,
                                          std::sin(angle)*radius});
            // Maschera di occupazione del piano: niente oggetti su
            // strade (distanza dal SEGMENTO, non dai punti), piazza,
            // davanti alle porte o dentro i lotti delle case.
            bool blocked=false;
            const float plazaDist=std::sqrt(prop.position.x*prop.position.x+
                                            prop.position.z*prop.position.z);
            if(plazaDist<7.0f) blocked=true;
            auto segDist=[&](Vector2 a,Vector2 b,Vector2 p){
                const float abx=b.x-a.x, abz=b.y-a.y;
                const float len2=abx*abx+abz*abz;
                float t=len2>0.001f?((p.x-a.x)*abx+(p.y-a.y)*abz)/len2:0.0f;
                t=t<0.0f?0.0f:(t>1.0f?1.0f:t);
                const float dx=p.x-(a.x+abx*t), dz=p.y-(a.y+abz*t);
                return std::sqrt(dx*dx+dz*dz);
            };
            const Vector2 pp{prop.position.x,prop.position.z};
            // Strada maestra piazza -> cancello sud (+Z locale).
            const Vector2 gateLocal=RotateLocal(0.0f,30.0f,villageYawDegrees);
            if(segDist({0.0f,0.0f},gateLocal,pp)<2.6f) blocked=true;
            for(std::size_t bi=buildingStart;bi<m_buildings.size()&&!blocked;++bi){
                const Building& b=m_buildings[bi];
                const float dx=prop.position.x-b.position.x;
                const float dz=prop.position.z-b.position.z;
                if(dx*dx+dz*dz<42.0f) blocked=true;   // lotto casa + margine
                for(std::size_t si=1;si<b.roadPath.size()&&!blocked;++si)
                    if(segDist(b.roadPath[si-1],b.roadPath[si],pp)<2.6f) blocked=true;
                // Davanti alla porta: sgombro sempre.
                const Vector2 doorOff=RotateLocal(b.doorStep.x,b.doorStep.z+1.2f,b.yawDegrees);
                const float ddx=prop.position.x-(b.position.x+doorOff.x);
                const float ddz=prop.position.z-(b.position.z+doorOff.y);
                if(ddx*ddx+ddz*ddz<7.0f) blocked=true;
            }
            if(blocked) continue;
            prop.yawDegrees=static_cast<float>((h>>13)%360u)+villageYawDegrees;
            prop.scale=0.9f+static_cast<float>((h>>17)%3u)*0.1f;
            prop.tint=Color{232,224,212,255};
            if(std::find(m_modelAssets.begin(),m_modelAssets.end(),prop.asset)==m_modelAssets.end())
                m_modelAssets.push_back(prop.asset);
            m_instances.push_back(std::move(prop));
        }
    }

    // Bracieri garantiti: angoli della piazza e ai lati della porta.
    // Fuori dalle strade per costruzione, alimentano le luci vere.
    // Nessun modello da caricare: li disegna Render (palo + coppa).
    for(const Vector2& lp : { Vector2{5.2f,5.2f}, Vector2{-5.2f,5.2f},
                              Vector2{5.2f,-5.2f}, Vector2{-5.2f,-5.2f},
                              Vector2{3.4f,25.5f}, Vector2{-3.4f,25.5f} }){
        Instance brazier;
        brazier.asset=kBrazierAsset;
        brazier.center=center;
        brazier.position=rotatePosition({lp.x,0.0f,lp.y});
        brazier.yawDegrees=villageYawDegrees;
        brazier.scale=1.0f;
        brazier.tint=Color{232,224,212,255};
        m_instances.push_back(std::move(brazier));
    }

    const auto homeFor=[&](VillageNpcRole role,int fallback){const std::string kind=BuildingKindForRole(role); for(int index=static_cast<int>(buildingStart);index<static_cast<int>(m_buildings.size());++index){if(m_buildings[static_cast<std::size_t>(index)].kind==kind) return index;} const int buildingCount=static_cast<int>(m_buildings.size())-static_cast<int>(buildingStart); return buildingCount==0?-1:static_cast<int>(buildingStart)+fallback%buildingCount;};

    const auto homePosition=[&](int index,float lateralOffset=0.0f){if(index<0||index>=static_cast<int>(m_buildings.size())) return center; const Building& building=m_buildings[static_cast<std::size_t>(index)]; const Vector2 offset=RotateLocal(lateralOffset,building.doorStep.z,building.yawDegrees); return Vector3{building.center.x+building.position.x+offset.x,building.center.y+building.doorStep.y,building.center.z+building.position.z+offset.y};};

    const int blacksmithHome=homeFor(VillageNpcRole::Blacksmith,0); const int mayorHome=homeFor(VillageNpcRole::Mayor,1); const int clericHome=homeFor(VillageNpcRole::Cleric,2); const int farmerHome=homeFor(VillageNpcRole::Farmer,3); const int innkeeperHome=homeFor(VillageNpcRole::Innkeeper,4);

    const std::array<VillageNpc,5> residents={{MakeNpc("npc.blacksmith",VillageNpcRole::Blacksmith,center,homePosition(blacksmithHome,1.5f),Color{88,79,72,255},blacksmithHome,0.0f,5.0f),MakeNpc("npc.mayor",VillageNpcRole::Mayor,center,homePosition(mayorHome),Color{47,65,98,255},mayorHome,5.0f,2.1f),MakeNpc("npc.cleric",VillageNpcRole::Cleric,center,homePosition(clericHome),Color{211,198,166,255},clericHome,4.5f,1.8f),MakeNpc("npc.farmer",VillageNpcRole::Farmer,center,homePosition(farmerHome,-1.5f),Color{82,105,54,255},farmerHome,7.0f,3.0f),MakeNpc("npc.innkeeper",VillageNpcRole::Innkeeper,center,homePosition(innkeeperHome,1.5f),Color{113,66,45,255},innkeeperHome,4.0f,1.7f)}};

    m_npcs.insert(m_npcs.end(),residents.begin(),residents.end()); m_npcs[npcStart+1].insideHome=true; m_npcs[npcStart+2].insideHome=true;
    for(std::size_t index=npcStart;index<m_npcs.size();++index){
        VillageNpc& npc=m_npcs[index];
        const std::uint32_t seed=VillageHashSeed(center,variantSeed,
            static_cast<std::uint32_t>(index-npcStart+1)*0x9E3779B9u);
        npc.appearanceSeed=seed;
        npc.female=((seed>>3)&1u)!=0u; // stesso bit che usa HumanoidVisual
        npc.name=VillagerName(npc.female,seed>>5);
        npc.skin=VillagerSkin(center,seed);
        ApplyNpcAssets(npc);
    }

    const std::array<InteriorChest,5> chests={{ {blacksmithHome,{-2.5f,0.0f,-2.5f},50,{{core::items::Shortsword,1}},false},{mayorHome,{3.0f,0.0f,-2.0f},150,{{core::items::Longsword,1}},false},{clericHome,{-1.5f,0.0f,-2.0f},0,{{core::items::Bow,1}},false},{innkeeperHome,{2.0f,0.0f,0.0f},10,{{core::items::Dagger,1}},false},{farmerHome,{-2.0f,0.0f,1.0f},5,{{core::items::Arrow,20}},false} }};

    m_chests.insert(m_chests.end(),chests.begin(),chests.end()); m_villageCenters.push_back(center); return m_buildings.size()>buildingStart;

}

void Village::RebuildRoadRuns(){m_roadRuns.clear(); std::unordered_set<std::int64_t> remainingRoadTiles; for(const Building& building:m_buildings){for(std::size_t segment=1;segment<building.roadPath.size();++segment){const Vector2 from=building.roadPath[segment-1]; const Vector2 to=building.roadPath[segment]; const float distance=std::fabs(to.x-from.x)+std::fabs(to.y-from.y); const int steps=std::max(1,static_cast<int>(std::ceil(distance))); for(int step=0;step<=steps;++step){const float amount=static_cast<float>(step)/static_cast<float>(steps); const int tileX=static_cast<int>(std::floor(building.center.x+from.x+(to.x-from.x)*amount)); const int tileZ=static_cast<int>(std::floor(building.center.z+from.y+(to.y-from.y)*amount)); remainingRoadTiles.insert((static_cast<std::int64_t>(static_cast<std::uint32_t>(tileX))<<32)|static_cast<std::uint32_t>(tileZ));}}} std::vector<std::pair<int,int>> orderedRoadTiles; orderedRoadTiles.reserve(remainingRoadTiles.size()); for(const std::int64_t key:remainingRoadTiles) orderedRoadTiles.emplace_back(static_cast<std::int32_t>(static_cast<std::uint64_t>(key)>>32),static_cast<std::int32_t>(static_cast<std::uint32_t>(key))); std::sort(orderedRoadTiles.begin(),orderedRoadTiles.end(),[](const auto& left,const auto& right){return left.second==right.second?left.first<right.first:left.second<right.second;}); const auto roadKey=[](int tileX,int tileZ){return (static_cast<std::int64_t>(static_cast<std::uint32_t>(tileX))<<32)|static_cast<std::uint32_t>(tileZ);}; for(const auto& tile:orderedRoadTiles){if(remainingRoadTiles.erase(roadKey(tile.first,tile.second))==0) continue; int tileCount=1; while(remainingRoadTiles.erase(roadKey(tile.first+tileCount,tile.second))>0) ++tileCount; m_roadRuns.push_back({{tile.first+0.5f,tile.second+0.5f},tileCount,true});} while(!remainingRoadTiles.empty()){const std::uint64_t key=static_cast<std::uint64_t>(*remainingRoadTiles.begin()); const int tileX=static_cast<std::int32_t>(key>>32); const int tileZ=static_cast<std::int32_t>(static_cast<std::uint32_t>(key)); remainingRoadTiles.erase(static_cast<std::int64_t>(key)); int tileCount=1; while(remainingRoadTiles.erase(roadKey(tileX,tileZ+tileCount))>0) ++tileCount; m_roadRuns.push_back({{tileX+0.5f,tileZ+0.5f},tileCount,false});}

    // Caselle strada VERE del piano: larghe 3, piazza a disco e
    // strada maestra fino al cancello. Render le disegna cobble con
    // bordi; la maschera prop usa le stesse linee.
    m_roadTiles.clear();
    std::unordered_set<std::int64_t> seenTiles;
    auto addTile=[&](int tx,int tz,bool plaza){
        if(seenTiles.insert(roadKey(tx,tz)).second)
            m_roadTiles.push_back({tx,tz,plaza});
    };
    auto addSegment=[&](Vector2 a,Vector2 b){
        const float dist=std::fabs(b.x-a.x)+std::fabs(b.y-a.y);
        const int steps=std::max(1,static_cast<int>(std::ceil(dist*2.0f)));
        for(int i=0;i<=steps;++i){
            const float t=static_cast<float>(i)/static_cast<float>(steps);
            const float x=a.x+(b.x-a.x)*t, z=a.y+(b.y-a.y)*t;
            for(int dz=-1;dz<=1;++dz) for(int dx=-1;dx<=1;++dx)
                if(std::abs(dx)+std::abs(dz)<=1)
                    addTile(static_cast<int>(std::floor(x))+dx,
                            static_cast<int>(std::floor(z))+dz,false);
        }
    };
    for(const Building& building:m_buildings)
        for(std::size_t seg=1;seg<building.roadPath.size();++seg)
            addSegment({building.center.x+building.roadPath[seg-1].x,
                        building.center.z+building.roadPath[seg-1].y},
                       {building.center.x+building.roadPath[seg].x,
                        building.center.z+building.roadPath[seg].y});
    for(const VillagePlan& plan:m_plans){
        // La strada interna finisce alla porta: soglia sulle mura.
        // Fuori continua solo la strada esterna (World), che arriva
        // allo stesso varco dall'altro lato.
        const Vector2 gate=RotateLocal(0.0f,kWallHalf,plan.yawDegrees);
        addSegment({plan.center.x,plan.center.z},
                   {plan.center.x+gate.x,plan.center.z+gate.y});
        for(int dz=-6;dz<=6;++dz) for(int dx=-6;dx<=6;++dx)
            if(dx*dx+dz*dz<=30)
                addTile(static_cast<int>(std::floor(plan.center.x))+dx,
                        static_cast<int>(std::floor(plan.center.z))+dz,true);
    }
    // Niente cobble attraverso case/mura ne' fuori dalle mura: la
    // larghezza 3 dei segmenti sborderebbe di una casella oltre la
    // porta delle case e oltre il varco. Casella il cui centro cade
    // in un bound di collisione, o fuori dal quadrato delle mura di
    // ogni piano, via. La soglia della porta (centro nel varco)
    // resta: e' li' che la strada interna finisce.
    const std::vector<Rectangle> solid=CollisionBounds();
    m_roadTiles.erase(std::remove_if(m_roadTiles.begin(),m_roadTiles.end(),
        [&](const RoadTile& tile){
            const float cx=tile.x+0.5f, cz=tile.z+0.5f;
            for(const Rectangle& r:solid)
                if(cx>r.x&&cx<r.x+r.width&&cz>r.y&&cz<r.y+r.height)
                    return true;
            for(const VillagePlan& plan:m_plans){
                const Vector2 local=RotateLocal(cx-plan.center.x,
                                                cz-plan.center.z,
                                                -plan.yawDegrees);
                if(std::fabs(local.x)<=kWallHalf+0.5f&&
                   std::fabs(local.y)<=kWallHalf+0.5f)
                    return false;
            }
            return true;
        }),m_roadTiles.end());
}

void Village::ApplyNpcAssets(VillageNpc& npc){
    const std::size_t index=static_cast<std::size_t>(npc.role);
    if(index<m_npcModels.size()){ npc.model=m_npcModels[index]; npc.animations=m_npcAnimations[index]; npc.animationCount=m_npcAnimationCounts[index]; }
    // Abitante vero: base human del player, capelli intercambiabili,
    // pelle del suo villaggio, colore del suo lavoro.
    if(m_humanoidAssets && !npc.visual.Ready()){
        npc.visual.SetupVillager(*m_humanoidAssets,
            m_humanoidShader ? &m_humanoidShaderValue : nullptr,
            npc.appearanceSeed, npc.skin, npc.clothing);
        npc.female=npc.visual.IsFemale();
    }
}

void Village::SetHumanoidAssets(AssetManager* assets, const Shader* lightingShader){
    m_humanoidAssets=assets;
    m_humanoidShader=lightingShader;
    if(lightingShader) m_humanoidShaderValue=*lightingShader;
    for(VillageNpc& npc:m_npcs) ApplyNpcAssets(npc);
}

void Village::SetModel(const std::string& asset, Model* model){m_models[asset]=model;}

void Village::SetNpcAssets(int index, Model* model, ModelAnimation* animations, int animationCount){if(index<0||index>=static_cast<int>(m_npcModels.size())) return; m_npcModels[static_cast<std::size_t>(index)]=model; m_npcAnimations[static_cast<std::size_t>(index)]=animations; m_npcAnimationCounts[static_cast<std::size_t>(index)]=animationCount; for(VillageNpc& npc:m_npcs) ApplyNpcAssets(npc);}

void Village::HighlightBuilding(int index){if(index<0||index>=static_cast<int>(m_buildings.size())) return; m_highlightedBuilding=index; m_highlightTimer=0.55f;}

void Village::Update(const World& world, NavigationSystem& navigation, Vector3 playerPosition, float deltaTime, float timeOfDay){int pathsThisFrame=0;m_highlightTimer=std::max(0.0f,m_highlightTimer-deltaTime); if(m_highlightTimer==0.0f) m_highlightedBuilding=-1; const bool night=timeOfDay<0.18f||timeOfDay>0.82f; const float simulationDistance=(world.GetRenderRadius()+2.0f)*world.GetConfig().chunkSize*world.GetConfig().tileSize; const float simulationDistanceSquared=simulationDistance*simulationDistance; for(VillageNpc& npc:m_npcs){const float playerDx=npc.position.x-playerPosition.x; const float playerDz=npc.position.z-playerPosition.z; if(playerDx*playerDx+playerDz*playerDz>simulationDistanceSquared) continue; const Vector3 homeDoor=npc.homeBuilding>=0&&npc.homeBuilding<static_cast<int>(m_buildings.size())?DoorPosition(m_buildings[static_cast<std::size_t>(npc.homeBuilding)]):m_center; npc.position.y=world.GetHeightAt(npc.position.x,npc.position.z); const bool daytimeIndoor=npc.role==VillageNpcRole::Mayor||npc.role==VillageNpcRole::Cleric||(npc.role==VillageNpcRole::Innkeeper&&timeOfDay>=0.48f&&timeOfDay<0.66f); const bool wantsHome=night||daytimeIndoor; const auto setDestination=[&](Vector3 destination){if(pathsThisFrame>=4) return false; ++pathsThisFrame;std::vector<Vector3> othersPos; othersPos.reserve(m_npcs.size()); for(const VillageNpc& other:m_npcs){if(&other!=&npc) othersPos.push_back(other.position);} navigation.SetOccupiedTiles(othersPos); const std::vector<TileCoord> path=navigation.FindPath(static_cast<int>(std::floor(npc.position.x)),static_cast<int>(std::floor(npc.position.z)),static_cast<int>(std::floor(destination.x)),static_cast<int>(std::floor(destination.z))); if(path.empty()) return false; npc.target=destination; npc.waypoints.clear(); npc.waypoints.reserve(path.size()); for(const TileCoord& tile:path){const float x=static_cast<float>(tile.x)+0.5f; const float z=static_cast<float>(tile.z)+0.5f; npc.waypoints.push_back({x,world.GetHeightAt(x,z),z});} npc.waypointIndex=path.size()>1?1:0; return true;}; if(wantsHome&&!npc.insideHome&&!npc.returningHome){npc.returningHome=setDestination(homeDoor); if(!npc.returningHome) npc.waitTime=0.8f;} else if(!wantsHome&&npc.insideHome){npc.insideHome=false; npc.position=homeDoor; npc.target=homeDoor; npc.waypoints.clear(); npc.waypointIndex=0; npc.returningHome=false; npc.waitTime=0.4f;} if(npc.role==VillageNpcRole::Blacksmith){npc.walking=false;} else if(npc.insideHome){npc.walking=false;} else{if(npc.waypointIndex<npc.waypoints.size()){const Vector3 waypoint=npc.waypoints[npc.waypointIndex]; const float dx=waypoint.x-npc.position.x; const float dz=waypoint.z-npc.position.z; const float distance=std::sqrt(dx*dx+dz*dz); const float step=1.25f*deltaTime; if(distance<=std::max(step,0.04f)){npc.position=waypoint; ++npc.waypointIndex; npc.walking=false; if(npc.waypointIndex>=npc.waypoints.size()){npc.waypoints.clear(); npc.waypointIndex=0; if(npc.returningHome){npc.insideHome=true; npc.returningHome=false;} else{std::uniform_real_distribution<float> waitDist(1.5f,4.0f); npc.waitTime=waitDist(NpcRng());}}} else{npc.position.x+=dx/distance*step; npc.position.z+=dz/distance*step; npc.position.y=world.GetHeightAt(npc.position.x,npc.position.z); npc.facing=std::atan2(dx,dz)*RAD2DEG; npc.walking=true;}} else{npc.walking=false; npc.waitTime=std::max(0.0f,npc.waitTime-deltaTime); if(!wantsHome&&npc.waitTime<=0.0f&&npc.wanderRadius>0.5f){std::uniform_real_distribution<float> angleDist(0.0f,2.0f*3.14159265f); std::uniform_real_distribution<float> radiusDist(1.0f,npc.wanderRadius); bool found=false; for(int attempt=0;attempt<8;++attempt){const float angle=angleDist(NpcRng()); const float r=radiusDist(NpcRng()); const Vector3 dest{npc.spawnPos.x+std::cos(angle)*r,0.0f,npc.spawnPos.z+std::sin(angle)*r}; if(setDestination(dest)){found=true; break;}} if(!found) npc.waitTime=1.5f;} else if(wantsHome&&!npc.returningHome){npc.returningHome=setDestination(homeDoor);}}} if(npc.visual.Ready()){ npc.visual.Update(deltaTime,npc.walking,npc.walking?1.25f*deltaTime:0.0f); } else if(npc.model&&npc.animations&&npc.animationCount>=1){const bool isWorking=!night&&(npc.role==VillageNpcRole::Blacksmith||npc.role==VillageNpcRole::Farmer); int clip=0; if(npc.walking&&npc.animationCount>=2){clip=1;} clip=std::clamp(clip,0,npc.animationCount-1); if(npc.appliedAnimation!=clip) npc.animationTime=0.0f; npc.animationTime+=deltaTime; const float duration=isWorking?1.0f:(clip==1?1.0f:2.4f); const ModelAnimation& animation=npc.animations[clip]; int frame=static_cast<int>(std::fmod(npc.animationTime,duration)/duration*animation.frameCount); frame=std::clamp(frame,0,animation.frameCount-1); if(npc.appliedAnimation!=clip||npc.appliedFrame!=frame){UpdateModelAnimation(*npc.model,animation,frame); npc.appliedAnimation=clip; npc.appliedFrame=frame;}} if(npc.walking) npc.waitTime=0.0f;}}



bool Village::SiteForRegion(const World& world, int regionX, int regionZ, Vector3& outSite) {
    const auto site = FindVillageSiteForRegion(world, regionX, regionZ);
    if (!site) return false;
    outSite = *site;
    return true;
}

Vector3 Village::FindNearestVillage(const World& world, Vector3 position) {

    return FindNearestVillage(world, position, {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN()});

}

Vector3 Village::FindNearestVillage(const World& world, Vector3 position, Vector3 excludedVillage) {

    constexpr float regionSize = 192.0f;

    int centerRx = static_cast<int>(std::floor(position.x / regionSize));

    int centerRz = static_cast<int>(std::floor(position.z / regionSize));

    struct Cache { unsigned int seed=0; int rx=0, rz=0; std::vector<Vector3> candidates; bool valid=false; };

    static Cache cache;

    if (!cache.valid || cache.seed!= world.GetSeed() || cache.rx!= centerRx || cache.rz!= centerRz) {

        cache = { world.GetSeed(), centerRx, centerRz, {}, true };

        for (int rx = centerRx - 3; rx <= centerRx + 3; ++rx) {

            for (int rz = centerRz - 3; rz <= centerRz + 3; ++rz) {

                if (auto cand = FindVillageSiteForRegion(world, rx, rz)) cache.candidates.push_back(*cand);

            }

        }

    }

    Vector3 nearest{}; float minDist = std::numeric_limits<float>::max(); bool found=false;

    bool hasExcluded = std::isfinite(excludedVillage.x) && std::isfinite(excludedVillage.z);

    for (auto cand : cache.candidates) {

        if (hasExcluded) { float ex=cand.x-excludedVillage.x; float ez=cand.z-excludedVillage.z; if(ex*ex+ez*ez < 25.0f*25.0f) continue; }

        float dx=cand.x-position.x; float dz=cand.z-position.z; float d=dx*dx+dz*dz;

        if (d < minDist) { minDist=d; nearest=cand; found=true; }

    }

    if (found) return nearest;

    for (int radius=4; radius<=8 &&!found; ++radius) {

        for (int rx=centerRx-radius; rx<=centerRx+radius; ++rx) for (int rz=centerRz-radius; rz<=centerRz+radius; ++rz) {

            if (std::abs(rx-centerRx)<radius && std::abs(rz-centerRz)<radius) continue;

            if (auto cand = FindVillageSiteForRegion(world, rx, rz)) {

                if (hasExcluded){ float ex=cand->x-excludedVillage.x; float ez=cand->z-excludedVillage.z; if(ex*ex+ez*ez < 25.0f*25.0f) continue; }

                return *cand;

            }

        }

    }

    return FindSpawnPosition(world);

}

bool Village::EnsureVillagesNear(const World& world, Vector3 position) {

    constexpr float regionSize = 192.0f;

    const int centerRegionX = static_cast<int>(std::floor(position.x / regionSize));

    const int centerRegionZ = static_cast<int>(std::floor(position.z / regionSize));

    bool addedVillage = false;

    // Come Minecraft: le posizioni esistono dal seed, ma i villaggi
    // si materializzano uno alla volta avvicinandosi (regioni 3x3,
    // massimo uno per chiamata), mai 25 in un frame solo.
    for (int regionX = centerRegionX - 1; regionX <= centerRegionX + 1 && !addedVillage; ++regionX) {

        for (int regionZ = centerRegionZ - 1; regionZ <= centerRegionZ + 1 && !addedVillage; ++regionZ) {

            const auto site = FindVillageSiteForRegion(world, regionX, regionZ);

            if (!site) continue;

            bool overlapsExisting = false;

            for (const Vector3 existing : m_villageCenters) {

                float cdx = site->x - existing.x; float cdz = site->z - existing.z;

                if (cdx*cdx + cdz*cdz < 70.0f*70.0f) { overlapsExisting = true; break; }

            }

            if (overlapsExisting) continue;

            const uint32_t yawSeed = worldseed::SubSeed(world.GetSeed(), worldseed::System::Villages) ^ (uint32_t)regionX*73856093u ^ (uint32_t)regionZ*19349663u;

            float yaw = (float)((yawSeed>>2)%4u)*90.0f;

            if (AddVillageLayout(*site, yaw, yawSeed>>2)) {

                TraceLog(LOG_INFO, "[VILLAGE] Generated at %.1f %.1f", site->x, site->z);

                addedVillage = true;

            }

        }

    }

    if (addedVillage) RebuildRoadRuns();

    return addedVillage;

}

bool Village::PruneDistantVillages(Vector3 position, float maxDistance) {

    const float maxDistanceSquared = maxDistance * maxDistance;

    const auto keepCenter = [&](Vector3 center) {

        if (std::fabs(center.x - m_center.x) < 0.5f && std::fabs(center.z - m_center.z) < 0.5f) return true;

        const float dx = center.x - position.x; const float dz = center.z - position.z;

        return dx*dx+dz*dz <= maxDistanceSquared;

    };

    std::vector<Vector3> keptCenters; for(const Vector3 center:m_villageCenters){if(keepCenter(center)) keptCenters.push_back(center);} if(keptCenters.size()==m_villageCenters.size()) return false;

    std::vector<int> buildingRemap(m_buildings.size(),-1); std::vector<Building> keptBuildings; keptBuildings.reserve(m_buildings.size());

    for(std::size_t oldIndex=0;oldIndex<m_buildings.size();++oldIndex){if(!keepCenter(m_buildings[oldIndex].center)) continue; buildingRemap[oldIndex]=static_cast<int>(keptBuildings.size()); keptBuildings.push_back(std::move(m_buildings[oldIndex]));}

    std::vector<Instance> keptInstances; keptInstances.reserve(m_instances.size()); for(Instance& instance:m_instances){if(!keepCenter(instance.center)) continue; if(instance.buildingIndex>=0){instance.buildingIndex=buildingRemap[static_cast<std::size_t>(instance.buildingIndex)]; if(instance.buildingIndex<0) continue;} keptInstances.push_back(std::move(instance));}

    std::vector<VillageNpc> keptNpcs; keptNpcs.reserve(m_npcs.size()); for(VillageNpc& npc:m_npcs){if(!keepCenter(npc.villageCenter)||npc.homeBuilding<0||buildingRemap[static_cast<std::size_t>(npc.homeBuilding)]<0) continue; npc.homeBuilding=buildingRemap[static_cast<std::size_t>(npc.homeBuilding)]; keptNpcs.push_back(std::move(npc));}

    std::vector<InteriorChest> keptChests; keptChests.reserve(m_chests.size()); for(InteriorChest& chest:m_chests){if(chest.buildingIndex<0||buildingRemap[static_cast<std::size_t>(chest.buildingIndex)]<0) continue; chest.buildingIndex=buildingRemap[static_cast<std::size_t>(chest.buildingIndex)]; keptChests.push_back(std::move(chest));}

    if(m_highlightedBuilding>=0&&m_highlightedBuilding<static_cast<int>(buildingRemap.size())){m_highlightedBuilding=buildingRemap[static_cast<std::size_t>(m_highlightedBuilding)];}

    std::vector<VillagePlan> keptPlans; for(VillagePlan& plan:m_plans){if(keepCenter(plan.center)) keptPlans.push_back(plan);} m_plans=std::move(keptPlans);
    m_buildings=std::move(keptBuildings); m_instances=std::move(keptInstances); m_npcs=std::move(keptNpcs); m_chests=std::move(keptChests); m_villageCenters=std::move(keptCenters); RebuildRoadRuns(); return true;

}

Vector3 Village::FindSpawnPosition(const World& world) {

    for (int radius=0; radius<=160; ++radius) {

        for (int x=-radius; x<=radius; ++x) for (int side : {-1,1}) { const int z=side*radius; if((x&3)||(z&3)) continue; const float centerX=x+0.5f; const float centerZ=z+0.5f; if(IsVillageSite(world,centerX,centerZ)) return {centerX, world.GetHeightAt(centerX,centerZ), centerZ};}

        for (int z=-radius+1; z<radius; ++z) for (int side : {-1,1}) { const int x=side*radius; if((x&3)||(z&3)) continue; const float centerX=x+0.5f; const float centerZ=z+0.5f; if(IsVillageSite(world,centerX,centerZ)) return {centerX, world.GetHeightAt(centerX,centerZ), centerZ};}

    }

    for (int radius=0; radius<=64; ++radius) for (int x=-radius; x<=radius; ++x) for (int z : {-radius, radius}) { const float centerX=x+0.5f; const float centerZ=z+0.5f; if(!world.IsWaterAt(centerX,centerZ)) return {centerX, world.GetHeightAt(centerX,centerZ), centerZ};}

    return {0.5f, world.GetHeightAt(0.5f,0.5f), 0.5f};

}

std::vector<Rectangle> Village::CollisionBounds() const {

    std::vector<Rectangle> bounds; bounds.reserve(m_buildings.size()+m_plans.size()*10+m_instances.size());

    const auto addLocalObstacle=[&](const Building& building,float localX,float localZ,float width,float depth){const Vector2 offset=RotateLocal(localX,localZ,building.yawDegrees); const float yaw=building.yawDegrees*DEG2RAD; const float halfX=std::fabs(std::cos(yaw))*width*0.5f+std::fabs(std::sin(yaw))*depth*0.5f; const float halfZ=std::fabs(std::sin(yaw))*width*0.5f+std::fabs(std::cos(yaw))*depth*0.5f; const float worldX=building.center.x+building.position.x+offset.x; const float worldZ=building.center.z+building.position.z+offset.y; bounds.push_back({worldX-halfX,worldZ-halfZ,halfX*2.0f,halfZ*2.0f});};

    // Case: footprint PIENO, non solo le pareti sottili. Prima le
    // caselle interne erano calpestabili (irraggiungibili solo per
    // il controllo di attraversamento) e un click dentro casa era
    // una destinazione valida. Ora dentro casa non si cammina: si
    // arriva solo alla soglia della porta (doorStep, fuori dal
    // footprint) e da li' si entra con l'interazione. Vale per
    // player e NPC: entrambi si muovono col pathfinding su questi
    // bound (Game::RefreshNavigationBounds -> NavigationSystem).
    for(const Building& building:m_buildings){
        addLocalObstacle(building,0.0f,0.0f,
                         (building.halfWidth+0.1f)*2.0f,
                         (building.halfDepth+0.1f)*2.0f);
        // Campanile della cappella sul retro, fuori dal footprint.
        if(building.kind=="chapel")
            addLocalObstacle(building,0.0f,-building.halfDepth-0.5f,1.5f,1.5f);
    }

    // Mura perimetrali ESATTE come disegnate in Render: corse piene
    // nord/ovest/est, sud in due corse fino ai pilastri della porta,
    // pilastri e torri d'angolo. Unico passaggio il varco tra i
    // pilastri (|x| locale < 3.7). Prima erano segmenti da 3 m con
    // un varco di collisione largo 12: si passava attraverso i
    // pilastri e i tratti di muro ai lati della porta.
    for(const VillagePlan& plan:m_plans){
        const float half=kWallHalf;
        auto wallRun=[&](float lx,float lz,float w,float d){
            const Vector2 off=RotateLocal(lx,lz,plan.yawDegrees);
            const float yaw=plan.yawDegrees*DEG2RAD;
            const float hx=std::fabs(std::cos(yaw))*w*0.5f+std::fabs(std::sin(yaw))*d*0.5f;
            const float hz=std::fabs(std::sin(yaw))*w*0.5f+std::fabs(std::cos(yaw))*d*0.5f;
            const float wx=plan.center.x+off.x, wz=plan.center.z+off.y;
            bounds.push_back({wx-hx,wz-hz,hx*2.0f,hz*2.0f});
        };
        wallRun(0.0f,-half,half*2.0f,1.0f);              // nord
        wallRun(-half,0.0f,1.0f,half*2.0f);              // ovest
        wallRun(half,0.0f,1.0f,half*2.0f);               // est
        wallRun(-(half+4.5f)*0.5f,half,half-4.5f,1.0f);  // sud, fino alla porta
        wallRun((half+4.5f)*0.5f,half,half-4.5f,1.0f);
        for(int sx=-1;sx<=1;sx+=2){
            wallRun(sx*4.5f,half,1.6f,1.8f);             // pilastri porta
            for(int sz=-1;sz<=1;sz+=2)
                wallRun(sx*half,sz*half,3.4f,3.4f);      // torri d'angolo
        }
    }

    for(const Instance& instance:m_instances){if(instance.buildingIndex>=0||instance.collisionRadius<0.75f||instance.asset.rfind("village/props/",0)!=0) continue; const Vector2 offset=RotateLocal(instance.position.x,instance.position.z,0.0f); const float radius=instance.collisionRadius*instance.scale; bounds.push_back({instance.center.x+instance.position.x+offset.x-radius,instance.center.z+instance.position.z+offset.y-radius,radius*2.0f,radius*2.0f});}

    return bounds;

}

std::vector<Rectangle> Village::RoadExclusionBounds() const {
    std::vector<Rectangle> bounds = CollisionBounds();
    bounds.reserve(bounds.size() + m_buildings.size() + m_instances.size());

    // Add full building footprints (not just walls) so roads never run through interiors.
    for (const Building& building : m_buildings) {
        const float yaw = building.yawDegrees * DEG2RAD;
        const float w = (building.halfWidth + 0.8f) * 2.0f;
        const float d = (building.halfDepth + 0.8f) * 2.0f;
        const float halfX = std::fabs(std::cos(yaw)) * w * 0.5f + std::fabs(std::sin(yaw)) * d * 0.5f;
        const float halfZ = std::fabs(std::sin(yaw)) * w * 0.5f + std::fabs(std::cos(yaw)) * d * 0.5f;
        const float worldX = building.center.x + building.position.x;
        const float worldZ = building.center.z + building.position.z;
        bounds.push_back({worldX - halfX, worldZ - halfZ, halfX * 2.0f, halfZ * 2.0f});
    }

    // Add all props with collision radius (e.g. ponds, wells, carts).
    for (const Instance& instance : m_instances) {
        if (instance.buildingIndex >= 0 || instance.collisionRadius <= 0.1f) continue;
        const float radius = instance.collisionRadius * instance.scale + 0.5f;
        const float worldX = instance.center.x + instance.position.x;
        const float worldZ = instance.center.z + instance.position.z;
        bounds.push_back({worldX - radius, worldZ - radius, radius * 2.0f, radius * 2.0f});
    }

    return bounds;
}

Vector3 Village::BuildingDoorPosition(int buildingIndex) const {if(buildingIndex<0||buildingIndex>=static_cast<int>(m_buildings.size())) return {}; return DoorPosition(m_buildings[static_cast<std::size_t>(buildingIndex)]);}

const VillageNpc* Village::NpcAtTile(int tileX, int tileZ) const {for(const VillageNpc& npc:m_npcs){if(static_cast<int>(std::floor(npc.position.x))==tileX&&static_cast<int>(std::floor(npc.position.z))==tileZ) return &npc;} return nullptr;}

const VillageNpc* Village::NpcAtRay(const World& world, Ray ray) const {const VillageNpc* closestNpc=nullptr; float closestDistance=100000.0f; for(const VillageNpc& npc:m_npcs){if(npc.insideHome||!IsChunkVisible(world,npc.position,ray.position)) continue; const BoundingBox bounds={{npc.position.x-0.38f,npc.position.y,npc.position.z-0.38f},{npc.position.x+0.38f,npc.position.y+1.9f,npc.position.z+0.38f}}; const RayCollision hit=GetRayCollisionBox(ray,bounds); if(hit.hit&&hit.distance<closestDistance){closestNpc=&npc; closestDistance=hit.distance;}} return closestNpc;}

bool Village::NpcAtInteriorRay(Ray ray, int buildingIndex, VillageNpc& outNpc) const {int interiorNpcIndex=0; float closestDistance=100000.0f; bool found=false; for(const VillageNpc& npc:m_npcs){if(!npc.insideHome||npc.homeBuilding!=buildingIndex) continue; const Vector3 position{-2.6f+(interiorNpcIndex%2)*1.1f,0.0f,-0.5f+(interiorNpcIndex/2)*1.2f}; ++interiorNpcIndex; const BoundingBox bounds={{position.x-0.38f,position.y,position.z-0.38f},{position.x+0.38f,position.y+1.9f,position.z+0.38f}}; const RayCollision hit=GetRayCollisionBox(ray,bounds); if(hit.hit&&hit.distance<closestDistance){closestDistance=hit.distance; outNpc=npc; outNpc.position=position; found=true;}} return found;}

InteriorChest* Village::ChestAtInteriorRay(Ray ray, int buildingIndex){float closestDistance=100000.0f; InteriorChest* foundChest=nullptr; for(auto& chest:m_chests){if(chest.buildingIndex!=buildingIndex) continue; const BoundingBox bounds={{chest.position.x-0.4f,chest.position.y,chest.position.z-0.4f},{chest.position.x+0.4f,chest.position.y+0.6f,chest.position.z+0.4f}}; const RayCollision hit=GetRayCollisionBox(ray,bounds); if(hit.hit&&hit.distance<closestDistance){closestDistance=hit.distance; foundChest=&chest;}} return foundChest;}

int Village::BuildingDoorAtTile(int tileX, int tileZ) const {for(int index=0;index<static_cast<int>(m_buildings.size());++index){const Building& building=m_buildings[static_cast<std::size_t>(index)]; const Vector3 door=DoorPosition(building); const float doorX=door.x; const float doorZ=door.z; if(static_cast<int>(std::floor(doorX))==tileX&&static_cast<int>(std::floor(doorZ))==tileZ) return index;} return -1;}

int Village::BuildingDoorAtRay(const World& world, Ray ray) const {int closestBuilding=-1; float closestDistance=100000.0f; for(int index=0;index<static_cast<int>(m_buildings.size());++index){const Building& building=m_buildings[static_cast<std::size_t>(index)]; const float yaw=building.yawDegrees*DEG2RAD; const float x=building.center.x+building.position.x; const float z=building.center.z+building.position.z; if(!IsChunkVisible(world,{x,0.0f,z},ray.position)) continue; const float ground=world.GetHeightAt(x,z); const Vector2 faceOffset=RotateLocal(building.doorStep.x,building.doorStep.z-0.65f,building.yawDegrees); const Vector3 doorFace{building.center.x+building.position.x+faceOffset.x,ground+1.47f,building.center.z+building.position.z+faceOffset.y}; const float doorHalfX=std::fabs(std::cos(yaw))*0.60f+std::fabs(std::sin(yaw))*0.16f; const float doorHalfZ=std::fabs(std::sin(yaw))*0.60f+std::fabs(std::cos(yaw))*0.16f; const BoundingBox doorBounds={{doorFace.x-doorHalfX,ground+0.42f,doorFace.z-doorHalfZ},{doorFace.x+doorHalfX,ground+2.52f,doorFace.z+doorHalfZ}}; const RayCollision collision=GetRayCollisionBox(ray,doorBounds); if(collision.hit&&collision.distance<closestDistance){closestBuilding=index; closestDistance=collision.distance;}} return closestBuilding;}

std::vector<Vector3> Village::NpcPositions() const {std::vector<Vector3> positions; positions.reserve(m_npcs.size()); for(const VillageNpc& npc:m_npcs){if(!npc.insideHome) positions.push_back(npc.position);} return positions;}

std::vector<Vector3> Village::NpcPositions(Vector3 center, float maxDistance) const {const float maxDistanceSquared=maxDistance*maxDistance; std::vector<Vector3> positions; for(const VillageNpc& npc:m_npcs){if(npc.insideHome) continue; const float dx=npc.position.x-center.x; const float dz=npc.position.z-center.z; if(dx*dx+dz*dz<=maxDistanceSquared) positions.push_back(npc.position);} return positions;}

Vector3 Village::NearestVillageCenter(Vector3 position) const {Vector3 nearest=m_center; float nearestDistance=std::numeric_limits<float>::max(); for(const Vector3 center:m_villageCenters){const float dx=center.x-position.x; const float dz=center.z-position.z; const float distance=dx*dx+dz*dz; if(distance<nearestDistance){nearestDistance=distance; nearest=center;}} return nearest;}

std::string Village::BuildingNameKey(int buildingIndex) const {if(buildingIndex<0||buildingIndex>=static_cast<int>(m_buildings.size())) return "village.building.home"; const std::string& kind=m_buildings[static_cast<std::size_t>(buildingIndex)].kind; if(kind=="forge") return "village.building.forge"; if(kind=="hall") return "village.building.hall"; if(kind=="chapel") return "village.building.chapel"; if(kind=="inn") return "village.building.inn"; if(kind=="farmhouse") return "village.building.farmhouse"; return "village.building.home";}

std::string Village::BuildingKind(int buildingIndex) const {if(buildingIndex<0||buildingIndex>=static_cast<int>(m_buildings.size())) return {}; return m_buildings[static_cast<std::size_t>(buildingIndex)].kind;}

#define DrawCube DrawLitCube

void Village::Render(const World& world, Vector3 playerPosition) const {
    const float time = static_cast<float>(GetTime());
    // Colori fazione: Alba Cremisi, Marea Lunare, Eclisse Dorata.
    static const Color kFaction[3] = {
        { 165, 44, 38, 255 }, { 44, 74, 130, 255 }, { 196, 148, 42, 255 } };
    static const Color kRoof[3] = {
        { 138, 72, 48, 255 }, { 74, 82, 96, 255 }, { 150, 118, 66, 255 } };
    const Color stone{ 124, 114, 100, 255 };
    const Color stoneDark{ 92, 84, 72, 255 };
    const Color timber{ 84, 58, 36, 255 };
    const Color timberDark{ 62, 42, 26, 255 };
    const Color plaster{ 196, 178, 148, 255 };
    const Color windowWarm{ 255, 190, 96, 255 };

    auto planFor = [&](Vector3 center) -> const VillagePlan* {
        for (const VillagePlan& plan : m_plans)
            if (std::fabs(plan.center.x - center.x) < 0.5f &&
                std::fabs(plan.center.z - center.z) < 0.5f) return &plan;
        return nullptr;
    };
    // Box in coordinate locali a un'origine ruotata (casa o piano).
    auto localBox = [&](Vector3 origin, float yawDeg, float lx, float ly, float lz,
                        float w, float h, float d, Color c) {
        const Vector2 off = RotateLocal(lx, lz, yawDeg);
        DrawLitBoxYaw({ origin.x + off.x, origin.y + ly, origin.z + off.y },
                      w, h, d, yawDeg, c);
    };
    // Box inclinata (falda tetto): matrice locale + pitch su X.
    auto pitchBox = [&](Vector3 origin, float yawDeg, float lx, float ly, float lz,
                        float w, float h, float d, float pitchDeg, Color c) {
        const Vector2 off = RotateLocal(lx, lz, yawDeg);
        if (!g_hasLitCubeModel) {
            g_litCubeModel = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f));
            g_hasLitCubeModel = true;
        }
        if (g_hasCubeShader) g_litCubeModel.materials[0].shader = g_cubeShader;
        rlPushMatrix();
        rlTranslatef(origin.x + off.x, origin.y + ly, origin.z + off.y);
        rlRotatef(yawDeg, 0.0f, 1.0f, 0.0f);
        rlRotatef(pitchDeg, 1.0f, 0.0f, 0.0f);
        DrawModelEx(g_litCubeModel, { 0, 0, 0 }, { 0, 1, 0 }, 0.0f,
                    { w, h, d }, c);
        rlPopMatrix();
    };
    // Bandiera fazione animata: asta + telo a segmenti che ondeggia.
    auto banner = [&](Vector3 origin, float yawDeg, float lx, float ly, float lz,
                      int faction, float scale) {
        localBox(origin, yawDeg, lx, ly, lz, 0.09f * scale, 2.6f * scale,
                 0.09f * scale, timberDark);
        for (int i = 0; i < 4; ++i) {
            const float wave = std::sin(time * 3.2f + i * 0.9f +
                                        origin.x * 0.37f + origin.z * 0.53f);
            localBox(origin, yawDeg,
                     lx + (0.28f + i * 0.34f) * scale,
                     ly + (0.95f - i * 0.07f) * scale + wave * 0.05f * scale,
                     lz + wave * 0.10f * scale,
                     0.36f * scale, (1.05f - i * 0.13f) * scale, 0.05f,
                     kFaction[faction % 3]);
        }
    };

    // Strade e piazza del piano: cobble a caselle larghe 3 con bordi
    // scuri dove la strada finisce. Niente macchie a caso sui path.
    {
        std::unordered_set<std::int64_t> roadSet;
        for (const RoadTile& t : m_roadTiles)
            roadSet.insert((static_cast<std::int64_t>(static_cast<std::uint32_t>(t.x)) << 32) |
                           static_cast<std::uint32_t>(t.z));
        auto isRoad = [&](int x, int z) {
            return roadSet.count((static_cast<std::int64_t>(static_cast<std::uint32_t>(x)) << 32) |
                                 static_cast<std::uint32_t>(z)) != 0;
        };
        static const Color kCobble[] = {
            { 128, 116, 98, 255 }, { 118, 106, 90, 255 },
            { 138, 124, 104, 255 }, { 108, 98, 84, 255 } };
        static const Color kPlaza[] = {
            { 142, 128, 106, 255 }, { 132, 118, 98, 255 },
            { 150, 136, 114, 255 }, { 124, 112, 94, 255 } };
        for (const RoadTile& tile : m_roadTiles) {
            const float x = tile.x + 0.5f, z = tile.z + 0.5f;
            if (!IsChunkVisible(world, { x, 0, z }, playerPosition) ||
                world.IsWaterAt(x, z)) continue;
            const float ground = world.GetHeightAt(x, z);
            const std::uint32_t h = VillageHashSeed({ x, 0, z }, 0u, 0xC0BB1Eu);
            const Color c = tile.plaza ? kPlaza[h % 4] : kCobble[h % 4];
            DrawLitBoxYaw({ x, ground + 0.035f, z }, 1.02f, 0.07f, 1.02f, 0.0f, c);
            // Bordo: pietre scure sul lato senza strada.
            if (!isRoad(tile.x + 1, tile.z))
                DrawLitBoxYaw({ x + 0.48f, ground + 0.06f, z }, 0.14f, 0.12f, 1.0f, 0.0f, stoneDark);
            if (!isRoad(tile.x - 1, tile.z))
                DrawLitBoxYaw({ x - 0.48f, ground + 0.06f, z }, 0.14f, 0.12f, 1.0f, 0.0f, stoneDark);
            if (!isRoad(tile.x, tile.z + 1))
                DrawLitBoxYaw({ x, ground + 0.06f, z + 0.48f }, 1.0f, 0.12f, 0.14f, 0.0f, stoneDark);
            if (!isRoad(tile.x, tile.z - 1))
                DrawLitBoxYaw({ x, ground + 0.06f, z - 0.48f }, 1.0f, 0.12f, 0.14f, 0.0f, stoneDark);
        }
    }

    // Case medievali vere, procedurali: base pietra, intonaco con
    // timber frame, tetto spiovente tegole/paglia per fazione,
    // finestre calde, porta sul fronte, camino. Posizioni, porte e
    // interni restano quelli di sempre.
    for (std::size_t bi = 0; bi < m_buildings.size(); ++bi) {
        const Building& b = m_buildings[bi];
        const float x = b.center.x + b.position.x;
        const float z = b.center.z + b.position.z;
        if (!IsChunkVisible(world, { x, 0, z }, playerPosition)) continue;
        const VillagePlan* plan = planFor(b.center);
        const int faction = plan ? plan->faction : 0;
        const std::uint32_t h = VillageHashSeed(b.center,
            plan ? plan->seed : 0u, 0xCA5Au + static_cast<std::uint32_t>(bi) * 7919u);
        const float ground = world.GetHeightAt(x, z);
        const Vector3 origin{ x, ground, z };
        const float yaw = b.yawDegrees;
        const float hw = b.halfWidth, hd = b.halfDepth;
        const bool tall = b.kind == "hall" || b.kind == "inn" || b.kind == "townhouse";
        const float wallH = tall ? 4.6f : 3.3f;
        const Color wallTint = (h % 3 == 0) ? Color{ 206, 188, 158, 255 }
                             : (h % 3 == 1) ? plaster : Color{ 186, 166, 136, 255 };
        const Color roof = (h >> 3) % 4 == 3 ? Color{ 158, 126, 74, 255 }
                                              : kRoof[faction % 3];
        const bool highlighted = static_cast<int>(bi) == m_highlightedBuilding &&
                                 m_highlightTimer > 0.0f;
        // Base in pietra e corpo intonacato.
        localBox(origin, yaw, 0, 0.45f, 0, hw * 2 + 0.25f, 0.9f, hd * 2 + 0.25f, stoneDark);
        localBox(origin, yaw, 0, 0.9f + wallH * 0.5f, 0, hw * 2, wallH, hd * 2,
                 highlighted ? Color{ 255, 218, 102, 255 } : wallTint);
        // Timber frame: montanti agli angoli, travi orizzontali, diagonali.
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                localBox(origin, yaw, sx * (hw - 0.08f), 0.9f + wallH * 0.5f,
                         sz * (hd - 0.08f), 0.24f, wallH, 0.24f, timber);
        for (float ly : { 1.05f, 0.9f + wallH * 0.55f, 0.85f + wallH }) {
            localBox(origin, yaw, 0, ly, hd + 0.03f, hw * 2, 0.22f, 0.1f, timber);
            localBox(origin, yaw, 0, ly, -hd - 0.03f, hw * 2, 0.22f, 0.1f, timber);
            localBox(origin, yaw, hw + 0.03f, ly, 0, 0.1f, 0.22f, hd * 2, timber);
            localBox(origin, yaw, -hw - 0.03f, ly, 0, 0.1f, 0.22f, hd * 2, timber);
        }
        for (int sx = -1; sx <= 1; sx += 2) {
            localBox(origin, yaw, sx * hw * 0.55f, 0.9f + wallH * 0.5f, hd + 0.03f,
                     0.2f, wallH, 0.1f, timber);
            localBox(origin, yaw, sx * hw * 0.55f, 0.9f + wallH * 0.5f, -hd - 0.03f,
                     0.2f, wallH, 0.1f, timber);
        }
        // Tetto spiovente: due falde con gronda, colmo, timpani a gradoni.
        const float roofBase = 0.9f + wallH;
        const float roofH = tall ? 2.3f : 1.9f;
        const float slopeLen = std::sqrt((hd + 0.55f) * (hd + 0.55f) + roofH * roofH);
        const float pitch = std::atan2(roofH, hd + 0.55f) * RAD2DEG;
        pitchBox(origin, yaw, 0, roofBase + roofH * 0.5f, (hd + 0.55f) * 0.5f,
                 hw * 2 + 0.9f, 0.18f, slopeLen, pitch, roof);
        pitchBox(origin, yaw, 0, roofBase + roofH * 0.5f, -(hd + 0.55f) * 0.5f,
                 hw * 2 + 0.9f, 0.18f, slopeLen, -pitch, roof);
        localBox(origin, yaw, 0, roofBase + roofH + 0.08f, 0,
                 hw * 2 + 0.95f, 0.22f, 0.4f, timberDark);
        for (int sx = -1; sx <= 1; sx += 2)
            for (int step = 0; step < 4; ++step) {
                const float f = static_cast<float>(step) / 4.0f;
                localBox(origin, yaw, sx * (hw - 0.06f),
                         roofBase + roofH * (f + 0.125f), 0,
                         0.18f, roofH * 0.25f, hd * 2 * (1.0f - f) * 0.92f, wallTint);
            }
        // Porta sul fronte (+Z locale, dov'e' il doorStep) con cornice.
        localBox(origin, yaw, b.doorStep.x, 1.25f, hd + 0.06f, 1.15f, 2.5f, 0.14f, timberDark);
        localBox(origin, yaw, b.doorStep.x, 1.2f, hd + 0.12f, 0.92f, 2.3f, 0.1f,
                 Color{ 96, 62, 34, 255 });
        localBox(origin, yaw, b.doorStep.x + 0.32f, 1.2f, hd + 0.2f,
                 0.12f, 0.12f, 0.08f, Color{ 40, 40, 44, 255 });
        localBox(origin, yaw, b.doorStep.x, 0.12f, hd + 0.55f, 1.5f, 0.24f, 0.9f, stone);
        // Finestre calde con crociera, fronte e fianchi.
        auto window_ = [&](float lx, float ly, float lz, bool side) {
            if (side) {
                localBox(origin, yaw, lx, ly, lz, 0.1f, 0.95f, 0.75f, timberDark);
                localBox(origin, yaw, lx * 1.01f, ly, lz, 0.12f, 0.78f, 0.58f, windowWarm);
                localBox(origin, yaw, lx * 1.02f, ly, lz, 0.13f, 0.78f, 0.09f, timberDark);
                localBox(origin, yaw, lx * 1.02f, ly, lz, 0.13f, 0.09f, 0.58f, timberDark);
            } else {
                localBox(origin, yaw, lx, ly, lz, 0.75f, 0.95f, 0.1f, timberDark);
                localBox(origin, yaw, lx, ly, lz * 1.01f, 0.58f, 0.78f, 0.12f, windowWarm);
                localBox(origin, yaw, lx, ly, lz * 1.02f, 0.09f, 0.78f, 0.13f, timberDark);
                localBox(origin, yaw, lx, ly, lz * 1.02f, 0.58f, 0.09f, 0.13f, timberDark);
            }
        };
        window_(-hw * 0.58f, 2.1f, hd + 0.04f, false);
        window_(hw * 0.58f, 2.1f, hd + 0.04f, false);
        if (tall) {
            window_(-hw * 0.58f, 3.9f, hd + 0.04f, false);
            window_(hw * 0.58f, 3.9f, hd + 0.04f, false);
        }
        window_(hw + 0.04f, 2.1f, 0.0f, true);
        window_(-hw - 0.04f, 2.1f, 0.0f, true);
        // Camino in pietra (grosso per la forgia).
        const float chimX = (h & 1) ? hw * 0.55f : -hw * 0.55f;
        const float chimS = b.kind == "forge" ? 0.95f : 0.62f;
        localBox(origin, yaw, chimX, roofBase + roofH * 0.55f, -hd * 0.3f,
                 chimS, roofH + 1.3f, chimS, stoneDark);
        localBox(origin, yaw, chimX, roofBase + roofH + 0.75f, -hd * 0.3f,
                 chimS + 0.25f, 0.22f, chimS + 0.25f, stone);
        if (b.kind == "chapel") {
            // Campanile con guglia sul retro.
            localBox(origin, yaw, 0, roofBase + 1.6f, -hd - 0.5f,
                     1.5f, 5.2f, 1.5f, stone);
            pitchBox(origin, yaw, 0, roofBase + 4.9f, -hd - 0.5f,
                     1.9f, 0.16f, 2.4f, 52.0f, roof);
            pitchBox(origin, yaw, 0, roofBase + 4.9f, -hd - 0.5f,
                     1.9f, 0.16f, 2.4f, -52.0f, roof);
            window_(0.0f, roofBase + 2.6f, -hd + 0.28f, false);
        }
        if (b.kind == "inn" || b.kind == "hall")
            banner(origin, yaw, hw + 0.5f, 2.6f, hd + 0.4f, faction, 0.9f);
    }

    // Mura perimetrali con porta a sud, torri d'angolo merlate e
    // bandiere di fazione animate.
    for (const VillagePlan& plan : m_plans) {
        const float cx = plan.center.x, cz = plan.center.z;
        const float dx = cx - playerPosition.x, dz = cz - playerPosition.z;
        if (dx * dx + dz * dz > 110.0f * 110.0f) continue;
        const float ground = world.GetHeightAt(cx, cz);
        const Vector3 origin{ cx, ground, cz };
        const float yaw = plan.yawDegrees;
        const float half = 27.0f;
        auto wallRun = [&](float lx, float lz, float w, float d) {
            localBox(origin, yaw, lx, 1.6f, lz, w, 3.2f, d, stone);
            localBox(origin, yaw, lx, 3.35f, lz,
                     w == 1.0f ? 1.35f : w, 0.3f, d == 1.0f ? 1.35f : d, stoneDark);
            // Merli ogni 2 m lungo la corsa.
            const float len = w > d ? w : d;
            for (float t = -len * 0.5f + 1.0f; t < len * 0.5f; t += 2.0f)
                localBox(origin, yaw, w > d ? lx + t : lx, 3.85f,
                         w > d ? lz : lz + t,
                         w > d ? 0.9f : 1.35f, 0.7f, w > d ? 1.35f : 0.9f, stone);
        };
        wallRun(0, -half, half * 2, 1.0f);                    // nord
        wallRun(-half, 0, 1.0f, half * 2);                    // ovest
        wallRun(half, 0, 1.0f, half * 2);                     // est
        wallRun(-(half + 4.5f) * 0.5f - 2.25f + 2.25f, half, half - 4.5f, 1.0f);
        wallRun((half + 4.5f) * 0.5f + 2.25f - 2.25f, half, half - 4.5f, 1.0f);
        // Torri d'angolo con merli e bandiera.
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2) {
                localBox(origin, yaw, sx * half, 2.6f, sz * half,
                         3.4f, 5.2f, 3.4f, stone);
                localBox(origin, yaw, sx * half, 5.35f, sz * half,
                         4.0f, 0.35f, 4.0f, stoneDark);
                for (int mx = -1; mx <= 1; ++mx)
                    for (int mz = -1; mz <= 1; ++mz) {
                        if (mx == 0 && mz == 0) continue;
                        localBox(origin, yaw, sx * half + mx * 1.55f, 5.9f,
                                 sz * half + mz * 1.55f,
                                 0.8f, 0.75f, 0.8f, stone);
                    }
                localBox(origin, yaw, sx * half, 3.6f, sz * (half + 1.72f),
                         0.45f, 1.1f, 0.1f, Color{ 38, 30, 24, 255 });
                banner(origin, yaw, sx * half, 7.0f, sz * half, plan.faction, 1.15f);
            }
        // Porta sud: due pilastri, arco e bandiere.
        for (int sx = -1; sx <= 1; sx += 2) {
            localBox(origin, yaw, sx * 4.5f, 2.5f, half, 1.6f, 5.0f, 1.8f, stone);
            localBox(origin, yaw, sx * 4.5f, 5.15f, half, 2.0f, 0.35f, 2.2f, stoneDark);
            banner(origin, yaw, sx * 4.5f, 6.4f, half, plan.faction, 1.0f);
        }
        localBox(origin, yaw, 0, 5.0f, half, 10.6f, 0.9f, 1.6f, stoneDark);
        localBox(origin, yaw, 0, 4.35f, half, 7.6f, 0.5f, 1.2f, timber);
    }

    // Prop veri (barili, pozzo...): mai case/parti vecchie, quelle
    // le disegna il generatore medievale qui sopra. I bracieri sono
    // procedurali: palo di legno, coppa di ferro, fiamma piccola
    // vera con base dentro la coppa (niente lampione, niente carbone
    // nero). La luce dinamica la registra Game da BrazierPositions.
    for (const Instance& instance : m_instances) {
        if (instance.buildingIndex >= 0) continue;
        if (instance.asset.rfind("village/parts/", 0) == 0) continue;
        if (instance.asset.rfind("village/variants/", 0) == 0) continue;
        const float x = instance.center.x + instance.position.x;
        const float z = instance.center.z + instance.position.z;
        if (!IsChunkVisible(world, { x, 0, z }, playerPosition) ||
            world.IsWaterAt(x, z)) continue;
        if (instance.asset == kBrazierAsset) {
            const float ground = world.GetHeightAt(x, z);
            const Vector3 origin{ x, ground, z };
            const float yaw = instance.yawDegrees;
            const Color iron{ 74, 66, 58, 255 };
            localBox(origin, yaw, 0, 0.09f, 0, 0.55f, 0.18f, 0.55f, stoneDark);
            localBox(origin, yaw, 0, 0.82f, 0, 0.16f, 1.30f, 0.16f, timber);
            pitchBox(origin, yaw, 0, 0.42f, 0.20f, 0.08f, 0.72f, 0.08f,
                     38.0f, timberDark);
            pitchBox(origin, yaw, 0, 0.42f, -0.20f, 0.08f, 0.72f, 0.08f,
                     -38.0f, timberDark);
            localBox(origin, yaw, 0, 1.42f, 0, 0.27f, 0.12f, 0.27f, iron);
            localBox(origin, yaw, 0, 1.54f, 0, 0.37f, 0.16f, 0.37f, iron);
            localBox(origin, yaw, 0, 1.66f, 0, 0.57f, 0.12f, 0.57f, iron);
            // Brace accesa nella coppa, solo fiamma sopra: base della
            // fiamma a kBrazierFlameBaseY, dentro il bordo (1.72).
            localBox(origin, yaw, 0, 1.71f, 0, 0.42f, 0.04f, 0.42f,
                     Color{ 214, 96, 32, 255 });
            const float seed = x * 12.9898f + z * 78.233f;
            const float flick = 0.92f + 0.08f * std::sin(time * 11.0f + seed)
                                      + 0.04f * std::sin(time * 23.7f + seed * 1.7f);
            const float sway = std::sin(time * 6.3f + seed) * 0.015f;
            DrawCylinder({ x + sway, ground + kBrazierFlameBaseY, z },
                         0.02f, 0.16f, 0.34f * flick, 7,
                         Color{ 255, 122, 34, 255 });
            DrawCylinder({ x + sway * 1.6f, ground + kBrazierFlameBaseY, z },
                         0.01f, 0.09f, 0.24f * flick, 7,
                         Color{ 255, 196, 84, 255 });
            continue;
        }
        const auto modelEntry = m_models.find(instance.asset);
        if (modelEntry == m_models.end() || !modelEntry->second ||
            modelEntry->second->meshCount == 0) continue;
        const float ground = world.GetHeightAt(x, z);
        DrawModelEx(*modelEntry->second,
                    { x, ground + instance.position.y, z },
                    { 0.0f, 1.0f, 0.0f }, instance.yawDegrees,
                    { instance.scale, instance.scale, instance.scale },
                    instance.tint);
    }

    for (const VillageNpc& npc : m_npcs) {
        if (!npc.insideHome && IsChunkVisible(world, npc.position, playerPosition)) {
            Vector3 position = npc.position;
            position.y = world.GetHeightAt(position.x, position.z) + 0.04f;
            DrawResident(npc, position);
        }
    }
}

// Interno medievale: stanza 10x9, porta a sud (z=+4.35, varco |x|<0.55).
// Le coordinate dei mobili qui sotto sono le stesse delle collisioni in
// VillageInteriorState.cpp (HitsInteriorFurniture): se si sposta un mobile
// vanno spostate entrambe.
void Village::RenderInterior(int buildingIndex, Vector3 cameraPosition, Vector3 playerPosition, Ray hoverRay) const {
    const std::string buildingKind = buildingIndex >= 0 && buildingIndex < static_cast<int>(m_buildings.size())
        ? m_buildings[static_cast<std::size_t>(buildingIndex)].kind : std::string{};
    const bool isForge = buildingKind == "forge";
    const bool isHall = buildingKind == "hall";
    const bool isChapel = buildingKind == "chapel";
    const float time = static_cast<float>(GetTime());

    const Color plaster{ 203, 176, 138, 255 };
    const Color plasterWarm{ 188, 158, 118, 255 };
    const Color timber{ 96, 64, 38, 255 };
    const Color timberDark{ 70, 45, 27, 255 };
    const Color woodMid{ 128, 88, 52, 255 };
    const Color woodLight{ 158, 112, 68, 255 };
    const Color stone{ 128, 118, 106, 255 };
    const Color stoneDark{ 94, 86, 78, 255 };
    const Color iron{ 62, 60, 64, 255 };
    const Color brass{ 178, 138, 62, 255 };
    const Color clothRed{ 128, 44, 40, 255 };
    const Color clothCream{ 226, 208, 176, 255 };

    const Vector3 viewVector = Vector3Subtract(playerPosition, cameraPosition);
    const float viewDistance = Vector3Length(viewVector);
    const Ray viewRay = { cameraPosition,
        viewDistance > 0.001f ? Vector3Scale(viewVector, 1.0f / viewDistance) : Vector3{ 0.0f, 0.0f, 0.0f } };

    // Box con normali vere (shader luci). Solo i pezzi "fadeable" (parete
    // sud e porta aperta) diventano trasparenti quando coprono il player:
    // niente fantasmi scuri sui mobili bassi.
    const auto box = [&](Vector3 position, float width, float height, float depth, Color color, bool fadeable = false) {
        if (fadeable && viewDistance > 0.001f) {
            const BoundingBox bounds = {
                { position.x - width * 0.5f, position.y - height * 0.5f, position.z - depth * 0.5f },
                { position.x + width * 0.5f, position.y + height * 0.5f, position.z + depth * 0.5f } };
            const RayCollision hit = GetRayCollisionBox(viewRay, bounds);
            if (hit.hit && hit.distance < viewDistance - 0.18f) {
                BeginBlendMode(BLEND_ALPHA);
                rlDisableDepthMask();
                DrawLitCube(position, width, height, depth, Fade(color, 0.16f));
                rlEnableDepthMask();
                EndBlendMode();
                return;
            }
        }
        DrawLitCube(position, width, height, depth, color);
    };
    const auto boxYaw = [&](Vector3 position, float width, float height, float depth, float yawDegrees, Color color) {
        DrawLitBoxYaw(position, width, height, depth, yawDegrees, color);
    };
    const auto boxTilt = [&](Vector3 position, float width, float height, float depth,
                             Vector3 axis, float angleDegrees, Color color) {
        rlPushMatrix();
        rlTranslatef(position.x, position.y, position.z);
        rlRotatef(angleDegrees, axis.x, axis.y, axis.z);
        DrawLitCube({ 0.0f, 0.0f, 0.0f }, width, height, depth, color);
        rlPopMatrix();
    };
    const auto cyl = [&](Vector3 from, Vector3 to, float radiusFrom, float radiusTo, Color color, int slices = 10) {
        DrawCylinderEx(from, to, radiusFrom, radiusTo, slices, color);
    };
    const auto ellipsoid = [&](Vector3 position, float radiusX, float radiusY, float radiusZ, Color color) {
        rlPushMatrix();
        rlTranslatef(position.x, position.y, position.z);
        rlScalef(radiusX, radiusY, radiusZ);
        DrawSphere({ 0.0f, 0.0f, 0.0f }, 1.0f, color);
        rlPopMatrix();
    };

    // Fiamma BASSA con base attaccata a legna/stoppino: coni solidi, niente
    // quad neri, niente sfere fluttuanti. Il tremolio cambia solo l'altezza
    // della punta, la base resta ferma sul combustibile.
    const auto flame = [&](Vector3 base, float scale, float phase) {
        const float flicker = 0.92f + 0.08f * std::sin(time * 11.0f + phase)
                            + 0.04f * std::sin(time * 23.0f + phase * 2.0f);
        const float height = 0.36f * scale * flicker;
        DrawCylinder(base, 0.0f, 0.13f * scale, height, 8, Color{ 232, 106, 32, 255 });
        DrawCylinder({ base.x - 0.09f * scale, base.y, base.z + 0.03f * scale },
                     0.0f, 0.08f * scale, height * 0.72f, 7, Color{ 240, 140, 40, 255 });
        DrawCylinder({ base.x + 0.09f * scale, base.y, base.z - 0.03f * scale },
                     0.0f, 0.07f * scale, height * 0.62f, 7, Color{ 240, 140, 40, 255 });
        DrawCylinder({ base.x, base.y + 0.012f * scale, base.z },
                     0.0f, 0.065f * scale, height * 0.58f, 8, Color{ 252, 204, 92, 255 });
    };
    const auto candle = [&](Vector3 base, float waxHeight, float phase) {
        cyl({ base.x, base.y, base.z }, { base.x, base.y + 0.025f, base.z }, 0.075f, 0.06f, brass, 10);
        cyl({ base.x, base.y + 0.02f, base.z }, { base.x, base.y + 0.02f + waxHeight, base.z },
            0.038f, 0.034f, Color{ 236, 220, 188, 255 }, 9);
        const float wickY = base.y + 0.02f + waxHeight;
        cyl({ base.x, wickY, base.z }, { base.x, wickY + 0.025f, base.z }, 0.006f, 0.006f, timberDark, 5);
        flame({ base.x, wickY + 0.018f, base.z }, 0.30f, phase);
    };

    // Cesta vera: doghe verticali intorno, fasce intrecciate a segmenti,
    // bordo spesso e manico ad arco a segmenti di cilindro.
    const auto basket = [&](Vector3 center, float radius, float height, int contents) {
        const Color wicker{ 166, 122, 72, 255 };
        const Color wickerDark{ 132, 94, 54, 255 };
        cyl({ center.x, center.y + 0.01f, center.z }, { center.x, center.y + 0.05f, center.z },
            radius * 0.78f, radius * 0.82f, wickerDark, 14);
        constexpr int kStaves = 14;
        for (int i = 0; i < kStaves; ++i) {
            const float angle = static_cast<float>(i) / kStaves * 2.0f * PI;
            const float rMid = radius * 0.92f;
            boxYaw({ center.x + std::cos(angle) * rMid, center.y + height * 0.52f,
                     center.z + std::sin(angle) * rMid },
                   2.0f * PI * rMid / kStaves * 0.82f, height * 0.96f, 0.035f,
                   -angle * RAD2DEG + 90.0f, i % 2 == 0 ? wicker : wickerDark);
        }
        for (int band = 0; band < 3; ++band) {
            const float t = 0.22f + band * 0.34f;
            const float rBand = radius * (0.84f + 0.16f * t) + 0.012f;
            for (int i = 0; i < kStaves; ++i) {
                const float angle = (static_cast<float>(i) + 0.5f) / kStaves * 2.0f * PI;
                boxYaw({ center.x + std::cos(angle) * rBand, center.y + height * t,
                         center.z + std::sin(angle) * rBand },
                       2.0f * PI * rBand / kStaves * 0.94f, 0.055f, 0.045f,
                       -angle * RAD2DEG + 90.0f, band == 1 ? wickerDark : wicker);
            }
        }
        for (int i = 0; i < kStaves; ++i) {
            const float angle = static_cast<float>(i) / kStaves * 2.0f * PI;
            boxYaw({ center.x + std::cos(angle) * radius, center.y + height,
                     center.z + std::sin(angle) * radius },
                   2.0f * PI * radius / kStaves * 0.96f, 0.06f, 0.07f,
                   -angle * RAD2DEG + 90.0f, wickerDark);
        }
        Vector3 previous{ center.x - radius, center.y + height, center.z };
        for (int i = 1; i <= 10; ++i) {
            const float angle = PI - static_cast<float>(i) / 10.0f * PI;
            const Vector3 point{ center.x + std::cos(angle) * radius,
                                 center.y + height + std::sin(angle) * radius * 0.95f, center.z };
            cyl(previous, point, 0.026f, 0.026f, wickerDark, 7);
            previous = point;
        }
        const float topY = center.y + height;
        if (contents == 0) { // legna da ardere
            cyl({ center.x - 0.16f, topY - 0.05f, center.z - 0.08f },
                { center.x + 0.20f, topY + 0.16f, center.z - 0.02f }, 0.055f, 0.05f, timber, 8);
            cyl({ center.x - 0.10f, topY - 0.04f, center.z + 0.14f },
                { center.x + 0.14f, topY + 0.20f, center.z + 0.06f }, 0.05f, 0.045f, woodMid, 8);
            cyl({ center.x + 0.16f, topY - 0.05f, center.z + 0.10f },
                { center.x - 0.18f, topY + 0.12f, center.z - 0.12f }, 0.048f, 0.044f, timberDark, 8);
        } else if (contents == 1) { // mele
            const Color apple{ 168, 48, 40, 255 };
            const Color appleGreen{ 128, 152, 58, 255 };
            ellipsoid({ center.x - 0.13f, topY + 0.02f, center.z - 0.06f }, 0.085f, 0.075f, 0.085f, apple);
            ellipsoid({ center.x + 0.10f, topY + 0.02f, center.z + 0.08f }, 0.085f, 0.075f, 0.085f, appleGreen);
            ellipsoid({ center.x + 0.02f, topY + 0.09f, center.z - 0.10f }, 0.08f, 0.07f, 0.08f, apple);
            ellipsoid({ center.x - 0.04f, topY + 0.03f, center.z + 0.14f }, 0.078f, 0.068f, 0.078f, apple);
        } else if (contents == 2) { // carbone (forgia)
            ellipsoid({ center.x - 0.12f, topY, center.z }, 0.13f, 0.08f, 0.11f, Color{ 38, 36, 40, 255 });
            ellipsoid({ center.x + 0.12f, topY + 0.01f, center.z + 0.06f }, 0.12f, 0.075f, 0.10f, Color{ 48, 46, 52, 255 });
            ellipsoid({ center.x, topY + 0.07f, center.z - 0.08f }, 0.11f, 0.07f, 0.10f, Color{ 42, 40, 46, 255 });
        }
    };

    const auto barrel = [&](Vector3 center) {
        constexpr int kStaves = 12;
        for (int i = 0; i < kStaves; ++i) {
            const float angle = static_cast<float>(i) / kStaves * 2.0f * PI;
            boxYaw({ center.x + std::cos(angle) * 0.36f, center.y + 0.45f,
                     center.z + std::sin(angle) * 0.36f },
                   0.20f, 0.9f, 0.05f, -angle * RAD2DEG + 90.0f,
                   i % 2 == 0 ? woodMid : timber);
        }
        for (const float bandY : { 0.14f, 0.45f, 0.78f }) {
            for (int i = 0; i < kStaves; ++i) {
                const float angle = (static_cast<float>(i) + 0.5f) / kStaves * 2.0f * PI;
                boxYaw({ center.x + std::cos(angle) * 0.385f, center.y + bandY,
                         center.z + std::sin(angle) * 0.385f },
                       0.21f, 0.06f, 0.035f, -angle * RAD2DEG + 90.0f, iron);
            }
        }
        cyl({ center.x, center.y + 0.88f, center.z }, { center.x, center.y + 0.92f, center.z },
            0.34f, 0.34f, woodLight, 14);
    };

    // Sedia: schienale sul lato locale +z, chi siede guarda -z.
    const auto chair = [&](Vector3 center, float yawDegrees, Color cushion) {
        const float yaw = yawDegrees * DEG2RAD;
        const auto local = [&](float lx, float ly, float lz) {
            return Vector3{ center.x + lx * std::cos(yaw) + lz * std::sin(yaw), center.y + ly,
                            center.z - lx * std::sin(yaw) + lz * std::cos(yaw) };
        };
        for (const float lx : { -0.19f, 0.19f })
            for (const float lz : { -0.19f, 0.19f })
                box(local(lx, 0.23f, lz), 0.055f, 0.46f, 0.055f, timber);
        boxYaw(local(0.0f, 0.48f, 0.0f), 0.48f, 0.06f, 0.48f, yawDegrees, woodMid);
        boxYaw(local(0.0f, 0.53f, -0.02f), 0.42f, 0.045f, 0.40f, yawDegrees, cushion);
        for (const float lx : { -0.19f, 0.19f })
            boxYaw(local(lx, 0.82f, 0.21f), 0.055f, 0.72f, 0.055f, yawDegrees, timber);
        boxYaw(local(0.0f, 1.14f, 0.21f), 0.46f, 0.10f, 0.05f, yawDegrees, timber);
        boxYaw(local(0.0f, 0.88f, 0.21f), 0.40f, 0.09f, 0.04f, yawDegrees, woodMid);
        boxYaw(local(0.0f, 0.66f, 0.21f), 0.40f, 0.07f, 0.04f, yawDegrees, woodMid);
    };

    // ---------- Pavimento: tavole di legno con giunti sfalsati ----------
    box({ 0.0f, -0.16f, 0.0f }, 10.0f, 0.32f, 9.0f, Color{ 58, 40, 26, 255 });
    const Color plankColors[4] = {
        { 140, 98, 60, 255 }, { 128, 88, 52, 255 }, { 150, 108, 66, 255 }, { 118, 80, 48, 255 } };
    for (int row = 0; row < 16; ++row) {
        const float z = -4.5f + (row + 0.5f) * 0.5625f;
        float x = -5.0f - (row % 3) * 0.8f;
        int segment = 0;
        while (x < 5.0f) {
            const float length = 2.4f;
            const float centerX = x + length * 0.5f;
            if (centerX > -5.0f && centerX < 5.0f) {
                box({ centerX, 0.015f, z }, length - 0.045f, 0.03f, 0.515f,
                    plankColors[(row * 7 + segment * 3) % 4]);
            }
            x += length;
            ++segment;
        }
    }

    // ---------- Pareti intonaco + timber ----------
    box({ 0.0f, 1.5f, -4.35f }, 10.0f, 3.0f, 0.3f, plaster);
    box({ -4.85f, 1.5f, 0.0f }, 0.3f, 3.0f, 9.0f, plasterWarm);
    box({ 4.85f, 1.5f, 0.0f }, 0.3f, 3.0f, 9.0f, plasterWarm);
    box({ -2.65f, 1.5f, 4.35f }, 4.7f, 3.0f, 0.3f, plaster, true);
    box({ 2.65f, 1.5f, 4.35f }, 4.7f, 3.0f, 0.3f, plaster, true);
    box({ 0.0f, 2.62f, 4.35f }, 1.1f, 0.76f, 0.3f, plaster, true); // sopra la porta
    // Montanti e traversi nord
    for (const float x : { -4.8f, -3.2f, -1.6f, 0.0f, 1.6f, 3.2f, 4.8f })
        box({ x, 1.5f, -4.16f }, 0.18f, 3.0f, 0.09f, timber);
    for (const float y : { 0.16f, 1.30f, 2.66f, 2.94f })
        box({ 0.0f, y, -4.16f }, 10.0f, 0.16f, 0.09f, timber);
    boxTilt({ -2.4f, 0.72f, -4.15f }, 0.13f, 1.55f, 0.07f, { 0.0f, 0.0f, 1.0f }, 42.0f, timber);
    boxTilt({ 2.4f, 0.72f, -4.15f }, 0.13f, 1.55f, 0.07f, { 0.0f, 0.0f, 1.0f }, -42.0f, timber);
    // Montanti e traversi ovest/est
    for (const float z : { -4.3f, -2.9f, -1.45f, 0.0f, 1.45f, 2.9f, 4.3f }) {
        box({ -4.66f, 1.5f, z }, 0.09f, 3.0f, 0.18f, timber);
        box({ 4.66f, 1.5f, z }, 0.09f, 3.0f, 0.18f, timber);
    }
    for (const float y : { 0.16f, 1.30f, 2.66f, 2.94f }) {
        box({ -4.66f, y, 0.0f }, 0.09f, 0.16f, 9.0f, timber);
        box({ 4.66f, y, 0.0f }, 0.09f, 0.16f, 9.0f, timber);
    }
    boxTilt({ -4.65f, 0.72f, 2.18f }, 0.07f, 1.55f, 0.13f, { 1.0f, 0.0f, 0.0f }, -42.0f, timber);
    boxTilt({ 4.65f, 0.72f, 2.18f }, 0.07f, 1.55f, 0.13f, { 1.0f, 0.0f, 0.0f }, 42.0f, timber);
    // Parete sud (fadeable): montanti, traversi, telaio porta
    for (const float x : { -4.8f, -3.2f, -1.6f, 1.6f, 3.2f, 4.8f })
        box({ x, 1.5f, 4.16f }, 0.18f, 3.0f, 0.09f, timber, true);
    for (const float y : { 0.16f, 2.66f, 2.94f }) {
        box({ -2.65f, y, 4.16f }, 4.7f, 0.16f, 0.09f, timber, true);
        box({ 2.65f, y, 4.16f }, 4.7f, 0.16f, 0.09f, timber, true);
    }
    box({ -0.60f, 1.12f, 4.22f }, 0.16f, 2.24f, 0.22f, timberDark, true);
    box({ 0.60f, 1.12f, 4.22f }, 0.16f, 2.24f, 0.22f, timberDark, true);
    box({ 0.0f, 2.30f, 4.22f }, 1.36f, 0.18f, 0.22f, timberDark, true);
    box({ 0.0f, 0.035f, 4.32f }, 1.25f, 0.07f, 0.42f, stone); // soglia
    // Porta aperta, appoggiata alla parete sud a est del varco
    for (int i = 0; i < 4; ++i)
        box({ 0.82f + i * 0.26f, 1.06f, 4.10f }, 0.24f, 2.12f, 0.06f,
            i % 2 == 0 ? woodMid : timber, true);
    box({ 1.21f, 1.72f, 4.05f }, 1.04f, 0.14f, 0.05f, timberDark, true);
    box({ 1.21f, 0.42f, 4.05f }, 1.04f, 0.14f, 0.05f, timberDark, true);
    cyl({ 0.72f, 1.05f, 4.02f }, { 0.72f, 1.05f, 3.94f }, 0.045f, 0.045f, iron, 8);

    // ---------- Finestre con luce ----------
    const Color paneDay{ 214, 226, 216, 255 };
    const auto windowNorth = [&](float centerX, bool stained) {
        const float y = 1.98f;
        box({ centerX, y, -4.19f }, 0.96f, 1.06f, 0.05f,
            stained ? Color{ 146, 74, 96, 255 } : paneDay);
        if (stained) {
            box({ centerX - 0.24f, y + 0.26f, -4.16f }, 0.42f, 0.46f, 0.03f, Color{ 74, 96, 160, 255 });
            box({ centerX + 0.24f, y - 0.26f, -4.16f }, 0.42f, 0.46f, 0.03f, Color{ 196, 150, 62, 255 });
            box({ centerX + 0.24f, y + 0.26f, -4.16f }, 0.42f, 0.46f, 0.03f, Color{ 92, 140, 96, 255 });
        }
        box({ centerX - 0.53f, y, -4.14f }, 0.10f, 1.18f, 0.10f, timberDark);
        box({ centerX + 0.53f, y, -4.14f }, 0.10f, 1.18f, 0.10f, timberDark);
        box({ centerX, y + 0.59f, -4.14f }, 1.16f, 0.10f, 0.10f, timberDark);
        box({ centerX, y - 0.59f, -4.10f }, 1.24f, 0.08f, 0.18f, woodMid); // davanzale
        box({ centerX, y, -4.15f }, 0.055f, 1.06f, 0.06f, timberDark);
        box({ centerX, y, -4.15f }, 0.96f, 0.055f, 0.06f, timberDark);
        // Pozza di luce calda sul pavimento (alpha chiaro, mai quad neri)
        BeginBlendMode(BLEND_ALPHA);
        rlDisableDepthMask();
        DrawLitBoxYaw({ centerX + 0.25f, 0.045f, -3.15f }, 1.05f, 0.012f, 1.7f, 8.0f,
                      Fade(Color{ 255, 226, 160, 255 }, 0.20f));
        rlEnableDepthMask();
        EndBlendMode();
    };
    const auto windowSide = [&](float sideX, float centerZ) {
        const float y = 1.98f;
        const float innerX = sideX > 0.0f ? 4.69f : -4.69f;
        const float frameX = sideX > 0.0f ? 4.64f : -4.64f;
        box({ innerX, y, centerZ }, 0.05f, 1.06f, 0.96f, paneDay);
        box({ frameX, y, centerZ - 0.53f }, 0.10f, 1.18f, 0.10f, timberDark);
        box({ frameX, y, centerZ + 0.53f }, 0.10f, 1.18f, 0.10f, timberDark);
        box({ frameX, y + 0.59f, centerZ }, 0.10f, 0.10f, 1.16f, timberDark);
        box({ frameX, y - 0.59f, centerZ }, 0.18f, 0.08f, 1.24f, woodMid);
        box({ frameX, y, centerZ }, 0.06f, 1.06f, 0.055f, timberDark);
        box({ frameX, y, centerZ }, 0.06f, 0.055f, 0.96f, timberDark);
    };
    windowNorth(0.9f, isChapel);
    windowNorth(3.9f, isChapel);
    windowSide(-1.0f, 0.72f);
    windowSide(1.0f, -0.55f);

    // Evidenziazione cella sotto il mouse (sottile, sopra tavole/tappeto)
    if (std::fabs(hoverRay.direction.y) > 0.0001f) {
        const float floorDistance = -hoverRay.position.y / hoverRay.direction.y;
        if (floorDistance > 0.0f) {
            const float hitX = hoverRay.position.x + hoverRay.direction.x * floorDistance;
            const float hitZ = hoverRay.position.z + hoverRay.direction.z * floorDistance;
            const int cellX = static_cast<int>(std::floor(hitX + 5.0f));
            const int cellZ = static_cast<int>(std::floor(hitZ + 4.5f));
            if (cellX >= 0 && cellX < 10 && cellZ >= 0 && cellZ < 9) {
                BeginBlendMode(BLEND_ALPHA);
                rlDisableDepthMask();
                DrawLitCube({ -4.5f + cellX, 0.055f, -4.0f + cellZ }, 0.92f, 0.015f, 0.92f,
                            Fade(Color{ 255, 214, 120, 255 }, 0.35f));
                rlEnableDepthMask();
                EndBlendMode();
            }
        }
    }

    // ---------- Camino sulla parete ovest (abitazioni e sala) ----------
    const auto fireplaceWest = [&](float centerZ) {
        // Corpo in pietra a blocchi, bocca rivolta a est (+x)
        box({ -4.42f, 1.20f, centerZ }, 0.72f, 2.40f, 1.95f, stoneDark);
        for (int row = 0; row < 5; ++row) {
            const float y = 0.24f + row * 0.48f;
            for (int col = 0; col < 3; ++col) {
                const float z = centerZ - 0.62f + col * 0.62f + (row % 2 == 0 ? 0.0f : 0.18f);
                if (row < 2 && col == 1) continue; // bocca del fuoco
                box({ -4.04f, y, z }, 0.10f, 0.42f, 0.56f,
                    (row + col) % 2 == 0 ? stone : Color{ 116, 106, 94, 255 });
            }
        }
        box({ -4.30f, 0.42f, centerZ }, 0.55f, 0.84f, 0.78f, Color{ 52, 42, 36, 255 }); // interno annerito
        box({ -4.02f, 0.045f, centerZ }, 0.80f, 0.09f, 2.05f, stone); // pedana focolare
        box({ -3.98f, 1.02f, centerZ }, 0.34f, 0.14f, 2.15f, timberDark); // mensola
        box({ -4.48f, 2.62f, centerZ }, 0.55f, 0.55f, 1.35f, stoneDark); // canna fumaria
        box({ -4.55f, 2.95f, centerZ }, 0.42f, 0.25f, 1.0f, stone);
        // Legna e braci, fiamma bassa attaccata ai ceppi
        cyl({ -4.28f, 0.14f, centerZ - 0.26f }, { -4.02f, 0.20f, centerZ + 0.24f }, 0.065f, 0.06f, timberDark, 8);
        cyl({ -4.30f, 0.15f, centerZ + 0.24f }, { -4.04f, 0.22f, centerZ - 0.22f }, 0.06f, 0.055f, timber, 8);
        cyl({ -4.34f, 0.26f, centerZ - 0.05f }, { -4.08f, 0.30f, centerZ + 0.10f }, 0.05f, 0.045f, woodMid, 8);
        ellipsoid({ -4.16f, 0.13f, centerZ - 0.14f }, 0.10f, 0.045f, 0.09f, Color{ 238, 96, 30, 255 });
        ellipsoid({ -4.14f, 0.13f, centerZ + 0.16f }, 0.09f, 0.04f, 0.08f, Color{ 250, 140, 44, 255 });
        flame({ -4.16f, 0.24f, centerZ }, 1.15f, 0.0f);
        // Pentola appesa di lato, attizzatoio, oggetti sulla mensola
        cyl({ -3.98f, 0.78f, centerZ + 0.52f }, { -3.98f, 0.52f, centerZ + 0.52f }, 0.012f, 0.012f, iron, 6);
        ellipsoid({ -3.98f, 0.40f, centerZ + 0.52f }, 0.15f, 0.13f, 0.15f, iron);
        cyl({ -3.92f, 0.02f, centerZ - 0.78f }, { -4.02f, 0.85f, centerZ - 0.70f }, 0.016f, 0.016f, iron, 6);
        candle({ -3.98f, 1.09f, centerZ - 0.82f }, 0.16f, 1.7f);
        cyl({ -3.98f, 1.09f, centerZ + 0.78f }, { -3.98f, 1.30f, centerZ + 0.78f }, 0.075f, 0.055f,
            Color{ 150, 96, 64, 255 }, 10); // brocca
        box({ -3.98f, 1.16f, centerZ + 0.05f }, 0.16f, 0.14f, 0.30f, clothRed); // scatola
        // Erbe appese accanto alla mensola
        for (const float dz : { -0.55f, 0.55f }) {
            cyl({ -4.02f, 1.62f, centerZ + dz }, { -4.02f, 1.42f, centerZ + dz }, 0.008f, 0.008f, timberDark, 5);
            DrawCylinder({ -4.02f, 1.16f, centerZ + dz }, 0.02f, 0.085f, 0.26f, 7,
                         Color{ 92, 118, 62, 255 });
        }
    };

    // ---------- Credenza sulla parete nord ----------
    const auto credenzaNorth = [&](float centerX, float width) {
        const float z = -3.98f;
        box({ centerX, 0.52f, z }, width, 0.88f, 0.58f, woodMid);
        box({ centerX, 1.00f, z }, width + 0.12f, 0.08f, 0.68f, timberDark);
        box({ centerX, 0.10f, z + 0.02f }, width - 0.1f, 0.12f, 0.52f, timber);
        for (const float dx : { -width * 0.25f, width * 0.25f }) {
            box({ centerX + dx, 0.50f, z + 0.30f }, width * 0.42f, 0.68f, 0.035f, timber);
            box({ centerX + dx, 0.50f, z + 0.325f }, width * 0.32f, 0.54f, 0.02f, woodLight);
        }
        ellipsoid({ centerX - 0.07f, 0.52f, z + 0.36f }, 0.035f, 0.035f, 0.035f, brass);
        ellipsoid({ centerX + 0.07f, 0.52f, z + 0.36f }, 0.035f, 0.035f, 0.035f, brass);
        // Mensola sopra con piatti e vasi
        box({ centerX, 1.62f, -4.05f }, width * 0.9f, 0.06f, 0.30f, timberDark);
        for (int i = 0; i < 3; ++i) {
            const float px = centerX - width * 0.32f + i * width * 0.20f;
            cyl({ px, 1.78f, -4.10f }, { px, 1.80f, -4.02f }, 0.13f, 0.13f, clothCream, 14);
        }
        cyl({ centerX + width * 0.34f, 1.65f, -4.05f }, { centerX + width * 0.34f, 1.88f, -4.05f },
            0.085f, 0.06f, Color{ 104, 128, 112, 255 }, 10);
        // Sul piano: candela, libri, ciotola
        candle({ centerX - width * 0.38f, 1.04f, z + 0.10f }, 0.20f, 3.1f);
        boxYaw({ centerX + width * 0.18f, 1.08f, z + 0.05f }, 0.34f, 0.07f, 0.25f, 12.0f, clothRed);
        boxYaw({ centerX + width * 0.18f, 1.15f, z + 0.05f }, 0.30f, 0.06f, 0.22f, -6.0f,
               Color{ 62, 84, 104, 255 });
        cyl({ centerX + width * 0.40f, 1.04f, z + 0.08f }, { centerX + width * 0.40f, 1.12f, z + 0.08f },
            0.07f, 0.13f, Color{ 150, 96, 64, 255 }, 12);
    };

    // ---------- Tavolo con sedie e apparecchiatura ----------
    const auto tableSet = [&](Vector3 center, float width, float depth, Color runner, int chairCount) {
        for (int i = 0; i < 3; ++i) {
            const float dz = -depth / 3.0f + i * depth / 3.0f;
            box({ center.x, 0.76f, center.z + dz }, width, 0.07f, depth / 3.0f - 0.025f,
                i == 1 ? woodLight : woodMid);
        }
        for (const float dx : { -width * 0.5f + 0.14f, width * 0.5f - 0.14f })
            for (const float dz : { -depth * 0.5f + 0.12f, depth * 0.5f - 0.12f })
                box({ center.x + dx, 0.37f, center.z + dz }, 0.11f, 0.74f, 0.11f, timber);
        box({ center.x, 0.18f, center.z - depth * 0.5f + 0.12f }, width - 0.3f, 0.07f, 0.06f, timber);
        box({ center.x, 0.18f, center.z + depth * 0.5f - 0.12f }, width - 0.3f, 0.07f, 0.06f, timber);
        box({ center.x, 0.805f, center.z }, width * 0.82f, 0.025f, depth * 0.42f, runner);
        // Piatti, boccali, pane, candela centrale
        for (const float dx : { -width * 0.30f, width * 0.30f }) {
            for (const float dz : { -depth * 0.30f, depth * 0.30f }) {
                cyl({ center.x + dx, 0.795f, center.z + dz }, { center.x + dx, 0.82f, center.z + dz },
                    0.13f, 0.105f, clothCream, 14);
            }
            cyl({ center.x + dx + 0.22f, 0.795f, center.z - depth * 0.30f },
                { center.x + dx + 0.22f, 0.905f, center.z - depth * 0.30f }, 0.05f, 0.045f, woodMid, 9);
        }
        ellipsoid({ center.x - width * 0.12f, 0.86f, center.z }, 0.19f, 0.085f, 0.11f,
                  Color{ 196, 144, 82, 255 }); // pagnotta
        candle({ center.x + width * 0.14f, 0.82f, center.z }, 0.17f, 5.3f);
        if (chairCount >= 2) {
            chair({ center.x - width * 0.28f, 0.0f, center.z - depth * 0.5f - 0.34f }, 180.0f, clothRed);
            chair({ center.x + width * 0.28f, 0.0f, center.z + depth * 0.5f + 0.34f }, 0.0f, clothRed);
        }
        if (chairCount >= 4) {
            chair({ center.x + width * 0.28f, 0.0f, center.z - depth * 0.5f - 0.34f }, 180.0f,
                  Color{ 74, 96, 84, 255 });
            chair({ center.x - width * 0.28f, 0.0f, center.z + depth * 0.5f + 0.34f }, 0.0f,
                  Color{ 74, 96, 84, 255 });
        }
        if (chairCount >= 6) {
            chair({ center.x - width * 0.5f - 0.36f, 0.0f, center.z }, 90.0f, clothRed);
            chair({ center.x + width * 0.5f + 0.36f, 0.0f, center.z }, -90.0f, clothRed);
        }
    };

    const auto rug = [&](Vector3 center, float width, float depth, Color main, Color border) {
        box({ center.x, 0.038f, center.z }, width, 0.022f, depth, border);
        box({ center.x, 0.048f, center.z }, width - 0.36f, 0.022f, depth - 0.36f, main);
        box({ center.x, 0.056f, center.z }, width - 0.72f, 0.018f, depth - 0.72f, border);
        for (int i = -1; i <= 1; ++i)
            boxYaw({ center.x + i * width * 0.28f, 0.066f, center.z }, 0.34f, 0.014f, 0.34f, 45.0f,
                   Color{ 216, 178, 106, 255 });
        for (const float dx : { -width * 0.5f + 0.18f, width * 0.5f - 0.18f })
            for (int i = 0; i < 5; ++i)
                box({ center.x + dx, 0.045f, center.z - depth * 0.5f + 0.3f + i * (depth - 0.6f) / 4.0f },
                    0.09f, 0.016f, 0.09f, Color{ 216, 178, 106, 255 });
    };

    if (isForge) {
        // Forgia in pietra nell'angolo nord-ovest, fiamma bassa sui carboni
        box({ -3.60f, 0.55f, -3.62f }, 2.15f, 1.10f, 1.35f, stoneDark);
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                box({ -4.28f + col * 0.68f, 0.22f + row * 0.36f, -2.92f }, 0.62f, 0.32f, 0.08f,
                    (row + col) % 2 == 0 ? stone : Color{ 116, 106, 94, 255 });
        box({ -3.60f, 1.16f, -3.62f }, 1.55f, 0.14f, 1.05f, Color{ 52, 42, 36, 255 });
        ellipsoid({ -3.85f, 1.24f, -3.70f }, 0.34f, 0.09f, 0.28f, Color{ 238, 96, 30, 255 });
        ellipsoid({ -3.35f, 1.24f, -3.50f }, 0.30f, 0.08f, 0.25f, Color{ 250, 140, 44, 255 });
        flame({ -3.62f, 1.28f, -3.60f }, 1.05f, 0.8f);
        boxTilt({ -3.60f, 1.95f, -3.80f }, 1.70f, 1.05f, 0.95f, { 1.0f, 0.0f, 0.0f }, 18.0f, stoneDark);
        box({ -3.60f, 2.72f, -4.02f }, 0.72f, 0.62f, 0.55f, stone);
        // Mantice di lato
        boxYaw({ -2.28f, 0.72f, -3.75f }, 0.55f, 0.42f, 0.30f, -18.0f, Color{ 146, 104, 70, 255 });
        cyl({ -2.45f, 0.72f, -3.70f }, { -2.85f, 0.85f, -3.62f }, 0.035f, 0.02f, iron, 7);
        // Banco da lavoro con attrezzi e lama
        box({ 1.0f, 0.82f, 0.0f }, 2.4f, 0.12f, 1.0f, woodMid);
        for (const float dx : { -1.05f, 1.05f })
            for (const float dz : { -0.38f, 0.38f })
                box({ 1.0f + dx, 0.40f, dz }, 0.13f, 0.80f, 0.13f, timber);
        box({ 1.0f, 0.25f, 0.0f }, 2.1f, 0.08f, 0.75f, timber);
        boxYaw({ 0.45f, 0.92f, -0.12f }, 0.85f, 0.035f, 0.09f, 14.0f, Color{ 186, 190, 196, 255 });
        boxYaw({ 0.02f, 0.92f, -0.22f }, 0.20f, 0.045f, 0.05f, 14.0f, timberDark);
        cyl({ 1.55f, 0.90f, 0.22f }, { 1.85f, 0.90f, 0.30f }, 0.028f, 0.028f, timber, 7);
        box({ 1.92f, 0.94f, 0.32f }, 0.20f, 0.11f, 0.11f, iron);
        candle({ 2.02f, 0.88f, -0.32f }, 0.15f, 2.2f);
        // Incudine su ceppo
        cyl({ 2.90f, 0.0f, -1.0f }, { 2.90f, 0.42f, -1.0f }, 0.30f, 0.27f, timber, 12);
        box({ 2.90f, 0.56f, -1.0f }, 0.62f, 0.20f, 0.26f, iron);
        box({ 3.28f, 0.58f, -1.0f }, 0.22f, 0.12f, 0.16f, Color{ 92, 92, 98, 255 });
        box({ 2.90f, 0.42f, -1.0f }, 0.30f, 0.12f, 0.22f, iron);
        // Rastrelliera armi a nord, cesta carbone, barile, sgabello
        box({ 1.90f, 1.05f, -4.02f }, 2.6f, 0.10f, 0.30f, timberDark);
        box({ 1.90f, 0.28f, -4.02f }, 2.6f, 0.10f, 0.30f, timberDark);
        for (int i = 0; i < 4; ++i) {
            const float x = 0.95f + i * 0.62f;
            boxTilt({ x, 0.78f, -3.94f }, 0.055f, 1.05f, 0.035f, { 1.0f, 0.0f, 0.0f }, -10.0f,
                    Color{ 186, 190, 196, 255 });
            box({ x, 0.42f, -3.88f }, 0.20f, 0.045f, 0.05f, brass);
        }
        basket({ -3.92f, 0.0f, -1.95f }, 0.36f, 0.46f, 2);
        barrel({ 4.22f, 0.0f, 1.88f });
        cyl({ -0.85f, 0.0f, 0.85f }, { -0.85f, 0.46f, 0.85f }, 0.26f, 0.24f, timber, 11);
        rug({ 0.4f, 0.0f, 1.15f }, 3.4f, 2.0f, Color{ 92, 78, 66, 255 }, Color{ 70, 58, 48, 255 });
    } else if (isHall) {
        fireplaceWest(-2.2f);
        rug({ 0.0f, 0.0f, -0.55f }, 5.6f, 4.4f, clothRed, Color{ 92, 52, 44, 255 });
        tableSet({ 0.0f, 0.0f, -1.6f }, 3.6f, 1.25f, Color{ 104, 52, 58, 255 }, 6);
        credenzaNorth(-3.30f, 2.1f);
        // Stendardi a nord e candelabri
        for (const float x : { -0.85f, 2.35f }) {
            cyl({ x - 0.42f, 2.62f, -4.08f }, { x + 0.42f, 2.62f, -4.08f }, 0.025f, 0.025f, timberDark, 7);
            box({ x, 1.95f, -4.10f }, 0.72f, 1.28f, 0.04f, x < 0.0f ? clothRed : Color{ 54, 74, 104, 255 });
            boxTilt({ x, 2.02f, -4.06f }, 0.34f, 0.34f, 0.03f, { 0.0f, 0.0f, 1.0f }, 45.0f, Color{ 216, 178, 106, 255 });
            boxTilt({ x, 1.22f, -4.10f }, 0.50f, 0.34f, 0.04f, { 0.0f, 0.0f, 1.0f }, 45.0f,
                    x < 0.0f ? clothRed : Color{ 54, 74, 104, 255 });
        }
        for (const float x : { -3.35f, 3.35f }) {
            cyl({ x, 0.0f, -0.10f }, { x, 1.35f, -0.10f }, 0.035f, 0.028f, iron, 8);
            cyl({ x, 0.0f, -0.10f }, { x, 0.06f, -0.10f }, 0.20f, 0.14f, iron, 10);
            candle({ x, 1.35f, -0.10f }, 0.18f, x);
            candle({ x - 0.20f, 1.22f, -0.10f }, 0.14f, x + 1.0f);
            candle({ x + 0.20f, 1.22f, -0.10f }, 0.14f, x + 2.0f);
            cyl({ x - 0.20f, 1.22f, -0.10f }, { x + 0.20f, 1.22f, -0.10f }, 0.018f, 0.018f, iron, 6);
        }
        basket({ -3.92f, 0.0f, -0.58f }, 0.36f, 0.46f, 0);
        barrel({ 4.22f, 0.0f, 1.88f });
        basket({ 3.95f, 0.0f, 2.95f }, 0.37f, 0.48f, 1);
    } else if (isChapel) {
        rug({ 0.0f, 0.0f, 0.35f }, 2.2f, 6.4f, Color{ 96, 44, 52, 255 }, Color{ 70, 40, 48, 255 });
        // Altare con tovaglia, croce e candele basse attaccate allo stoppino
        box({ 0.0f, 0.42f, -2.85f }, 2.6f, 0.84f, 1.0f, stone);
        box({ 0.0f, 0.88f, -2.85f }, 2.78f, 0.09f, 1.14f, clothCream);
        box({ 0.0f, 0.62f, -2.32f }, 1.7f, 0.52f, 0.04f, clothRed);
        boxTilt({ 0.0f, 0.62f, -2.29f }, 0.30f, 0.30f, 0.03f, { 0.0f, 0.0f, 1.0f }, 45.0f, Color{ 216, 178, 106, 255 });
        box({ 0.0f, 1.28f, -3.05f }, 0.09f, 0.72f, 0.09f, brass);
        box({ 0.0f, 1.42f, -3.05f }, 0.44f, 0.09f, 0.09f, brass);
        box({ 0.0f, 0.96f, -3.05f }, 0.34f, 0.08f, 0.24f, timberDark);
        candle({ -1.0f, 0.93f, -2.85f }, 0.30f, 0.4f);
        candle({ 1.0f, 0.93f, -2.85f }, 0.30f, 2.9f);
        boxYaw({ -0.45f, 0.97f, -2.62f }, 0.42f, 0.07f, 0.30f, 10.0f, Color{ 84, 52, 44, 255 });
        // Panche ai lati della navata
        for (const float sideX : { -2.7f, 2.7f }) {
            for (const float pewZ : { 0.55f, 1.75f }) {
                box({ sideX, 0.46f, pewZ }, 2.0f, 0.08f, 0.48f, woodMid);
                box({ sideX, 0.82f, pewZ + 0.28f }, 2.0f, 0.52f, 0.07f, timber);
                box({ sideX, 1.10f, pewZ + 0.28f }, 2.05f, 0.09f, 0.10f, timberDark);
                for (const float dx : { -0.9f, 0.9f }) {
                    box({ sideX + dx, 0.42f, pewZ }, 0.09f, 0.84f, 0.62f, timber);
                    ellipsoid({ sideX + dx, 1.20f, pewZ + 0.28f }, 0.07f, 0.07f, 0.07f, woodLight);
                }
                box({ sideX, 0.52f, pewZ - 0.02f }, 1.8f, 0.045f, 0.38f, Color{ 96, 44, 52, 255 });
            }
        }
        // Candelieri alti ai lati dell'altare, cesta offerte, arazzo
        for (const float x : { -1.85f, 1.85f }) {
            cyl({ x, 0.0f, -2.85f }, { x, 1.15f, -2.85f }, 0.032f, 0.026f, brass, 8);
            cyl({ x, 0.0f, -2.85f }, { x, 0.06f, -2.85f }, 0.19f, 0.13f, brass, 10);
            candle({ x, 1.15f, -2.85f }, 0.22f, x * 2.0f);
        }
        basket({ 3.95f, 0.0f, 2.95f }, 0.37f, 0.48f, 1);
        box({ -2.45f, 2.0f, -4.11f }, 1.05f, 1.35f, 0.04f, Color{ 84, 60, 96, 255 });
        boxTilt({ -2.45f, 2.05f, -4.07f }, 0.38f, 0.38f, 0.03f, { 0.0f, 0.0f, 1.0f }, 45.0f, Color{ 216, 178, 106, 255 });
    } else {
        // ---------- Abitazione: camino, credenza, letto, tavolo ----------
        fireplaceWest(-2.2f);
        rug({ 0.1f, 0.0f, 0.75f }, 4.5f, 3.1f, clothRed, Color{ 92, 52, 44, 255 });
        box({ 0.0f, 0.04f, 3.35f }, 1.5f, 0.025f, 1.15f, Color{ 104, 76, 52, 255 }); // passatoia porta
        credenzaNorth(-1.4f, 2.4f);
        // Arazzo a nord-ovest
        cyl({ -4.12f, 2.72f, -4.08f }, { -2.98f, 2.72f, -4.08f }, 0.024f, 0.024f, timberDark, 7);
        box({ -3.55f, 2.02f, -4.11f }, 1.02f, 1.34f, 0.04f, Color{ 74, 92, 78, 255 });
        box({ -3.55f, 2.02f, -4.08f }, 0.84f, 1.16f, 0.03f, Color{ 128, 74, 52, 255 });
        boxTilt({ -3.55f, 2.08f, -4.05f }, 0.36f, 0.36f, 0.03f, { 0.0f, 0.0f, 1.0f }, 45.0f, Color{ 216, 178, 106, 255 });

        // Letto nord-est: testiera, materasso, coperta con risvolto, cuscino
        const Color blanket = buildingKind == "inn" ? Color{ 62, 92, 104, 255 }
            : buildingKind == "townhouse" ? Color{ 96, 58, 104, 255 } : clothRed;
        box({ 3.55f, 0.30f, -3.12f }, 1.55f, 0.34f, 2.30f, timber);
        box({ 3.55f, 0.72f, -4.22f }, 1.60f, 1.15f, 0.10f, timberDark);
        box({ 3.55f, 0.55f, -2.02f }, 1.60f, 0.72f, 0.10f, timberDark);
        for (const float dx : { -0.76f, 0.76f }) {
            cyl({ 3.55f + dx, 0.0f, -4.22f }, { 3.55f + dx, 1.38f, -4.22f }, 0.055f, 0.05f, timberDark, 8);
            ellipsoid({ 3.55f + dx, 1.44f, -4.22f }, 0.075f, 0.075f, 0.075f, woodLight);
            cyl({ 3.55f + dx, 0.0f, -2.02f }, { 3.55f + dx, 0.98f, -2.02f }, 0.055f, 0.05f, timberDark, 8);
            ellipsoid({ 3.55f + dx, 1.03f, -2.02f }, 0.07f, 0.07f, 0.07f, woodLight);
        }
        box({ 3.55f, 0.55f, -3.12f }, 1.42f, 0.22f, 2.16f, clothCream); // materasso
        box({ 3.55f, 0.66f, -2.72f }, 1.50f, 0.13f, 1.42f, blanket); // coperta
        box({ 3.55f, 0.70f, -3.36f }, 1.50f, 0.10f, 0.30f, Color{ 216, 178, 106, 255 }); // risvolto
        box({ 2.82f, 0.48f, -2.72f }, 0.06f, 0.42f, 1.42f, blanket); // drappo laterale
        box({ 4.28f, 0.48f, -2.72f }, 0.06f, 0.42f, 1.42f, blanket);
        ellipsoid({ 3.55f, 0.72f, -3.92f }, 0.46f, 0.13f, 0.28f, Color{ 240, 230, 210, 255 }); // cuscino
        rug({ 2.15f, 0.0f, -3.0f }, 0.95f, 2.1f, Color{ 74, 92, 78, 255 }, Color{ 56, 70, 58, 255 });

        tableSet({ 0.35f, 0.0f, 0.95f }, 2.0f, 1.1f, Color{ 104, 52, 58, 255 }, 4);
        basket({ -3.92f, 0.0f, -0.58f }, 0.36f, 0.46f, 0); // legna
        basket({ 3.95f, 0.0f, 2.95f }, 0.37f, 0.48f, 1); // mele
        barrel({ 4.22f, 0.0f, 1.88f });
        candle({ 4.22f, 0.92f, 1.88f }, 0.14f, 4.4f);
        // Scudo decorativo a est, mensolina con pianta a ovest
        box({ 4.62f, 1.95f, 1.25f }, 0.07f, 0.92f, 0.70f, Color{ 74, 96, 120, 255 });
        box({ 4.57f, 1.95f, 1.25f }, 0.04f, 0.92f, 0.16f, Color{ 216, 178, 106, 255 });
        box({ 4.57f, 1.95f, 1.25f }, 0.04f, 0.16f, 0.70f, Color{ 216, 178, 106, 255 });
        ellipsoid({ 4.54f, 1.95f, 1.25f }, 0.06f, 0.11f, 0.11f, iron);
        box({ -4.52f, 1.28f, 0.72f }, 0.30f, 0.05f, 0.80f, timberDark);
        cyl({ -4.52f, 1.31f, 0.55f }, { -4.52f, 1.48f, 0.55f }, 0.09f, 0.07f,
            Color{ 150, 96, 64, 255 }, 10);
        ellipsoid({ -4.52f, 1.58f, 0.55f }, 0.13f, 0.11f, 0.13f, Color{ 92, 128, 70, 255 });
        candle({ -4.52f, 1.31f, 0.95f }, 0.13f, 6.1f);
    }

    // Abitanti (posizioni e interazioni invariate)
    int interiorNpcIndex = 0;
    for (const VillageNpc& npc : m_npcs) {
        if (!npc.insideHome || npc.homeBuilding != buildingIndex) continue;
        const Vector3 position{ -2.6f + (interiorNpcIndex % 2) * 1.1f, 0.0f,
                                -0.5f + (interiorNpcIndex / 2) * 1.2f };
        DrawResident(npc, position);
        ++interiorNpcIndex;
    }

    // Casse: assi, coperchio (aperto se saccheggiata), fasce e serratura
    for (const auto& chest : m_chests) {
        if (chest.buildingIndex != buildingIndex) continue;
        const Vector3 p = chest.position;
        const Color chestWood = chest.looted ? Color{ 112, 86, 60, 255 } : Color{ 138, 94, 54, 255 };
        box({ p.x, p.y + 0.27f, p.z }, 0.82f, 0.54f, 0.62f, chestWood);
        box({ p.x, p.y + 0.10f, p.z + 0.325f }, 0.84f, 0.07f, 0.03f, timberDark);
        box({ p.x, p.y + 0.44f, p.z + 0.325f }, 0.84f, 0.07f, 0.03f, timberDark);
        if (chest.looted) {
            boxTilt({ p.x, p.y + 0.78f, p.z - 0.38f }, 0.86f, 0.13f, 0.66f,
                    { 1.0f, 0.0f, 0.0f }, -52.0f, chestWood);
            box({ p.x, p.y + 0.52f, p.z }, 0.70f, 0.05f, 0.50f, Color{ 52, 40, 30, 255 });
        } else {
            box({ p.x, p.y + 0.60f, p.z }, 0.88f, 0.13f, 0.68f, chestWood);
            box({ p.x, p.y + 0.70f, p.z }, 0.72f, 0.08f, 0.52f, woodLight);
        }
        for (const float dx : { -0.28f, 0.28f }) {
            box({ p.x + dx, p.y + 0.34f, p.z + 0.325f }, 0.09f, 0.62f, 0.035f, iron);
            box({ p.x + dx, p.y + 0.34f, p.z - 0.325f }, 0.09f, 0.62f, 0.035f, iron);
        }
        box({ p.x, p.y + 0.42f, p.z + 0.35f }, 0.16f, 0.20f, 0.05f, brass);
        ellipsoid({ p.x, p.y + 0.40f, p.z + 0.39f }, 0.035f, 0.045f, 0.03f, timberDark);
    }
}

// Bracieri veri dei villaggi: base della fiamma dentro la coppa,
// stessa quota disegnata in Render (kBrazierFlameBaseY). La luce
// dinamica nasce li', attaccata alla coppa, non volante sopra.
std::vector<Vector3> Village::BrazierPositions(const World& world, Vector3 near,
                                               float maxDistance) const {
    std::vector<Vector3> out;
    for (const Instance& instance : m_instances) {
        if (instance.asset != kBrazierAsset) continue;
        const float x = instance.center.x + instance.position.x;
        const float z = instance.center.z + instance.position.z;
        const float dx = x - near.x, dz = z - near.z;
        if (dx * dx + dz * dz > maxDistance * maxDistance) continue;
        out.push_back({ x, world.GetHeightAt(x, z) + kBrazierFlameBaseY, z });
    }
    return out;
}

// Porte dei villaggi per la rete stradale esterna: centro e punto
// subito fuori dal varco (2 m oltre le mura, in asse con la porta).
// La strada esterna arriva li' e si ferma; dentro continua la
// strada maestra interna fino alla stessa soglia.
std::vector<std::pair<Vector3, Vector3>> Village::VillageGates() const {
    std::vector<std::pair<Vector3, Vector3>> out;
    out.reserve(m_plans.size());
    for (const VillagePlan& plan : m_plans) {
        const Vector2 gate = RotateLocal(0.0f, kWallHalf + 2.0f,
                                         plan.yawDegrees);
        out.emplace_back(plan.center,
                         Vector3{ plan.center.x + gate.x, plan.center.y,
                                  plan.center.z + gate.y });
    }
    return out;
}

// Luci interne vere, stesse coordinate di RenderInterior: fuoco del
// camino/forgia (basso, attaccato a ceppi/carboni) e candele principali.
std::vector<Vector3> Village::InteriorLightPositions(int buildingIndex) const {
    const std::string kind = BuildingKind(buildingIndex);
    if (kind == "forge") return { { -3.62f, 1.55f, -3.60f }, { 2.02f, 1.25f, -0.32f } };
    if (kind == "chapel") return { { -1.0f, 1.45f, -2.85f }, { 1.0f, 1.45f, -2.85f },
                                   { -1.85f, 1.55f, -2.85f }, { 1.85f, 1.55f, -2.85f } };
    if (kind == "hall") return { { -3.95f, 0.75f, -2.2f }, { 0.0f, 1.25f, -1.6f },
                                 { -3.35f, 1.70f, -0.10f }, { 3.35f, 1.70f, -0.10f } };
    // Abitazioni: camino a ovest, candela sul tavolo, candela sulla credenza.
    return { { -3.95f, 0.75f, -2.2f }, { 0.49f, 1.20f, 0.95f }, { -2.31f, 1.45f, -3.88f } };
}

void Village::SetVillageFaction(Vector3 center, int faction) {
    for (VillagePlan& plan : m_plans) {
        if (std::fabs(plan.center.x - center.x) < 0.5f &&
            std::fabs(plan.center.z - center.z) < 0.5f)
            plan.faction = faction < 0 ? 0 : (faction > 2 ? 2 : faction);
    }
}
