#include "states/DungeonState.h"

#include "assets/AssetManager.h"
#include "core/CombatSystem.h"
#include "core/DungeonProgress.h"
#include "core/Game.h"
#include "core/KeyBindings.h"
#include "states/DiceRollState.h"
#include "states/InventoryState.h"
#include "core/Localization.h"
#include "world/DungeonTowers.h"
#include "entities/Mob.h"
#include "entities/Player.h"
#include "rendering/Camera3DController.h"
#include "rendering/LightingSystem.h"
#include "ui/GothicTheme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <utility>
#include <raymath.h>

namespace {

// Torre a quattro piani, come i gradoni esterni. Ogni piano e' una stanza
// quadrata: l'interno e' un po' piu' largo del gradone fuori (8.6..6.2)
// per restare giocabile, ma si restringe salendo allo stesso modo.
// Coordinate locali: nord = -Z, sud = +Z (portone al piano terra).
constexpr int kFloors = 4;
constexpr std::array<float, kFloors> kHalf = { 7.0f, 6.5f, 6.0f, 5.5f }; // meta' lato stanza
constexpr std::array<int, kFloors> kMaxCell = { 6, 5, 5, 4 }; // celle calpestabili |x|,|z| <= questo
// Scala che sale: lato ovest, est, ovest, in cima non si sale piu'.
// La scala che scende sta sullo stesso lato da cui sei arrivato.
constexpr std::array<int, kFloors> kUpSide = { -1, 1, -1, 0 };
constexpr std::array<int, kFloors> kDownSide = { 0, -1, 1, -1 };
constexpr int kGrid = 15; // celle da 1m, centri interi -7..7
constexpr int kMovesPerTurn = 5;
constexpr float kGateX = 1.0f; // saracinesca piano 4: parete divisoria a x=1

int CellIndex(int cx, int cz) { return cz * kGrid + cx; }
std::pair<int, int> CellFor(float x, float z) {
    return { std::clamp(static_cast<int>(std::round(x)) + 7, 0, kGrid - 1),
             std::clamp(static_cast<int>(std::round(z)) + 7, 0, kGrid - 1) };
}

// La striscia della scala lungo una parete laterale: colonna di celle
// occupata dai gradini, dal pianerottolo sud (z=3) fino in fondo a nord.
bool OnStairStrip(int floor, int side, float x, float z) {
    if (side == 0) return false;
    const int col = side * kMaxCell[static_cast<std::size_t>(floor)];
    return static_cast<int>(std::round(x)) == col &&
           z <= 3.5f && z >= -static_cast<float>(kMaxCell[static_cast<std::size_t>(floor)]) - 0.5f;
}

// Ingresso di una scala: la casella DAVANTI alla base, in asse con la
// rampa, non accanto. Scala che sale: primo gradino a z=3,45 sulla
// colonna della rampa (x = side*maxCell), quindi pedana a z=4 sulla
// stessa colonna, ai piedi. Scala che scende: ingresso dal
// pianerottolo nord, pedana sulla fila nord davanti all'ultimo
// gradino, colonna interna (la colonna della rampa li' e' la fossa).
// lordcambion 2026-12-27: la pedana era accanto alla scala.
Vector2 StairFrontCell(int floor, int side, bool up) {
    const int maxCell = kMaxCell[static_cast<std::size_t>(floor)];
    if (up) return { static_cast<float>(side * maxCell), 4.0f };
    return { static_cast<float>(side * (maxCell - 1)),
             static_cast<float>(-maxCell) };
}

// Zona per usare la scala: SOLO la casella direttamente davanti al
// pezzo di scala, una fila sola e non piu' larga della rampa (1,2 m).
// lordcambion: le piattaforme per terra erano troppo grandi. Da lontano
// resta il clic sui gradini, che ti porta su questa casella da solo.
bool NearStair(int floor, int side, bool up, float x, float z) {
    if (side == 0) return false;
    const Vector2 front = StairFrontCell(floor, side, up);
    return static_cast<int>(std::round(x)) == static_cast<int>(front.x) &&
           static_cast<int>(std::round(z)) == static_cast<int>(front.y);
}

// Il clic cade sulla scala? Tutta la striscia dei gradini piu' un margine,
// cosi' cliccare i gradini (anche in alto) conta come clic sulla scala.
bool ClickOnStair(int floor, int side, float x, float z) {
    if (side == 0) return false;
    const int maxCell = kMaxCell[static_cast<std::size_t>(floor)];
    const float colX = static_cast<float>(side * maxCell);
    return std::fabs(x - colX) <= 1.3f &&
           z <= 4.0f && z >= -static_cast<float>(maxCell) - 0.6f;
}

// Prop del Dungeon Pack per piano: modello, posizione, yaw, scala, raggio
// di collisione. Gli stessi dati guidano rendering e collisione.
enum class PropKind { Pillar, PillarBroken, PillarMossy, Torch, Altar,
                      CoffinClosed, CoffinOpen, Cauldron, Potion, Sword };
struct Prop { int floor; PropKind kind; float x, z, yaw, scale, radius; };

constexpr std::array<Prop, 30> kProps = {{
    // Piano terra: ingresso, bare, scheletri
    { 0, PropKind::Torch,        -2.0f,  6.0f,   0.0f, 1.1f, 0.35f },
    { 0, PropKind::Torch,         2.0f,  6.0f,   0.0f, 1.1f, 0.35f },
    { 0, PropKind::PillarBroken, -3.0f,  3.0f,  20.0f, 1.3f, 0.55f },
    { 0, PropKind::PillarBroken,  3.0f,  3.0f, -15.0f, 1.3f, 0.55f },
    { 0, PropKind::CoffinOpen,   -4.0f,  5.0f,  90.0f, 1.2f, 0.80f }, // loot
    { 0, PropKind::CoffinClosed,  5.0f, -4.0f,   0.0f, 1.2f, 0.80f },
    { 0, PropKind::PillarMossy,  -3.0f, -5.0f,   0.0f, 1.3f, 0.55f },
    { 0, PropKind::PillarMossy,   3.0f, -5.0f,   0.0f, 1.3f, 0.55f },
    // Piano 2: sala rituale dei cultisti
    { 1, PropKind::Cauldron,     -2.0f, -4.0f,   0.0f, 1.2f, 0.70f }, // loot: cura
    { 1, PropKind::Potion,       -1.0f, -5.0f,   0.0f, 0.7f, 0.40f },
    { 1, PropKind::Pillar,       -4.0f,  4.0f,   0.0f, 1.3f, 0.55f },
    { 1, PropKind::Pillar,        0.0f, -5.0f,   0.0f, 1.3f, 0.55f },
    { 1, PropKind::CoffinClosed, -4.0f,  0.0f,  90.0f, 1.2f, 0.80f },
    { 1, PropKind::Torch,        -2.0f,  5.0f,   0.0f, 1.1f, 0.35f },
    { 1, PropKind::Torch,         2.0f,  5.0f,   0.0f, 1.1f, 0.35f },
    // Piano 3: guardie e bara dell'oro
    { 2, PropKind::CoffinOpen,    4.0f,  4.0f,  90.0f, 1.2f, 0.80f }, // loot
    { 2, PropKind::Pillar,        2.0f, -4.0f,   0.0f, 1.3f, 0.55f },
    { 2, PropKind::Pillar,       -2.0f, -5.0f,   0.0f, 1.3f, 0.55f },
    { 2, PropKind::Torch,         0.0f,  5.0f,   0.0f, 1.1f, 0.35f },
    { 2, PropKind::CoffinClosed,  4.0f,  0.0f,   0.0f, 1.2f, 0.80f },
    // Cima: sala del Custode dietro la saracinesca (x > 1)
    { 3, PropKind::Altar,         4.0f, -3.0f, 180.0f, 1.4f, 0.90f }, // loot dopo boss
    { 3, PropKind::Sword,         4.0f,  3.0f,   0.0f, 1.2f, 0.50f }, // loot dopo boss
    { 3, PropKind::Pillar,        2.0f, -4.0f,   0.0f, 1.3f, 0.55f },
    { 3, PropKind::Pillar,        2.0f,  4.0f,   0.0f, 1.3f, 0.55f },
    { 3, PropKind::Torch,        -3.0f,  4.0f,   0.0f, 1.1f, 0.35f },
    { 3, PropKind::Torch,        -2.0f, -4.0f,   0.0f, 1.1f, 0.35f }, // non sulla pedana scala (-3,-4)
    { 3, PropKind::Torch,         0.0f,  2.0f,   0.0f, 1.1f, 0.35f },
    { 3, PropKind::Torch,         0.0f, -2.0f,   0.0f, 1.1f, 0.35f },
    { 3, PropKind::CoffinClosed, -3.0f,  0.0f,  90.0f, 1.2f, 0.80f },
    { 3, PropKind::PillarMossy,   4.0f,  0.0f,   0.0f, 1.3f, 0.55f },
}};

const char* PropModelPath(PropKind kind) {
    switch (kind) {
        case PropKind::Pillar:       return "models/dungeon/pillar.glb";
        case PropKind::PillarBroken: return "models/dungeon/pillar_broken.glb";
        case PropKind::PillarMossy:  return "models/dungeon/pillar_mossy.glb";
        case PropKind::Torch:        return "models/dungeon/torch.glb";
        case PropKind::Altar:        return "models/dungeon/altar.glb";
        case PropKind::CoffinClosed: return "models/dungeon/coffin_closed.glb";
        case PropKind::CoffinOpen:   return "models/dungeon/coffin_open.glb";
        case PropKind::Cauldron:     return "models/dungeon/cauldron.glb";
        case PropKind::Potion:       return "models/dungeon/potion.glb";
        case PropKind::Sword:        return "models/dungeon/sword_in_stone.glb";
    }
    return "";
}

// Modelli caricati una volta (proprieta' AssetManager), usati da RenderDungeon.
std::array<Model*, 10> g_propModels{};
AssetManager* g_propOwner = nullptr;

void LoadPropModels(Game* game) {
    if (!game || !game->GetAssetManager()) return;
    if (g_propOwner != game->GetAssetManager()) {
        g_propModels = {};
        g_propOwner = game->GetAssetManager();
    }
    for (std::size_t i = 0; i < g_propModels.size(); ++i) {
        if (g_propModels[i]) continue;
        Model* model = game->GetAssetManager()->LoadModel(
            PropModelPath(static_cast<PropKind>(i)));
        if (model && game->GetLightingSystem()) {
            for (int m = 0; m < model->materialCount; ++m)
                model->materials[m].shader = game->GetLightingSystem()->GetShader();
        }
        g_propModels[i] = model;
    }
}

// Decorazioni del kit modulare contro i muri (barili, casse, scudi, spade).
// I muri veri sono procedurali qui sotto: i segmenti kit appoggiati facevano
// schifo, come ha detto lordcambion.
enum class KitKind { Barrel, Crate, Shield, Sword };
const char* KitModelPath(KitKind kind) {
    switch (kind) {
        case KitKind::Barrel: return "models/dungeon_kit/barrel.glb";
        case KitKind::Crate:  return "models/dungeon_kit/crate.glb";
        case KitKind::Shield: return "models/dungeon_kit/shield.glb";
        case KitKind::Sword:  return "models/dungeon_kit/sword.glb";
    }
    return "";
}
std::array<Model*, 4> g_kitModels{};
void LoadKitModels(Game* game) {
    if (!game || !game->GetAssetManager()) return;
    for (std::size_t i = 0; i < g_kitModels.size(); ++i) {
        if (g_kitModels[i]) continue;
        Model* model = game->GetAssetManager()->LoadModel(
            KitModelPath(static_cast<KitKind>(i)));
        if (model && game->GetLightingSystem()) {
            for (int m = 0; m < model->materialCount; ++m)
                model->materials[m].shader = game->GetLightingSystem()->GetShader();
        }
        g_kitModels[i] = model;
    }
}
void DrawKit(KitKind kind, Vector3 pos, float yaw) {
    Model* model = g_kitModels[static_cast<std::size_t>(kind)];
    if (model && model->meshCount > 0)
        DrawModelEx(*model, pos, { 0.0f, 1.0f, 0.0f }, yaw, { 1.0f, 1.0f, 1.0f }, WHITE);
}

// Blocco con normali vere per lo shader di illuminazione (DrawCube non le
// manda e i colori escono bluastri a chiazze, come successe alla torre).
Model& LitCube(Game* game) {
    static Model cube{};
    static bool ready = false;
    if (!ready) {
        cube = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f));
        ready = true;
    }
    if (game && game->GetLightingSystem())
        cube.materials[0].shader = game->GetLightingSystem()->GetShader();
    return cube;
}
void Box(Game* game, float x, float y, float z, float w, float h, float d, Color c) {
    DrawModelEx(LitCube(game), { x, y, z }, { 0.0f, 1.0f, 0.0f }, 0.0f, { w, h, d }, c);
}
// Blocco inclinato attorno a X: corrimano e finiali delle scale.
void RotBoxX(Game* game, float x, float y, float z, float w, float h, float d,
             float degrees, Color c) {
    DrawModelEx(LitCube(game), { x, y, z }, { 1.0f, 0.0f, 0.0f }, degrees,
                { w, h, d }, c);
}

bool HitsProp(int floor, float x, float z) {
    for (const Prop& p : kProps) {
        if (p.floor != floor) continue;
        const float dx = x - p.x, dz = z - p.z;
        if (dx * dx + dz * dz < p.radius * p.radius) return true;
    }
    return false;
}

bool IsWalkable(int floor, float x, float z, bool gateOpen) {
    const int maxCell = kMaxCell[static_cast<std::size_t>(floor)];
    if (std::fabs(x) > maxCell + 0.01f || std::fabs(z) > maxCell + 0.01f) return false;
    if (OnStairStrip(floor, kUpSide[static_cast<std::size_t>(floor)], x, z)) return false;
    if (OnStairStrip(floor, kDownSide[static_cast<std::size_t>(floor)], x, z)) return false;
    // Parete divisoria della sala del Custode: si passa solo dalla
    // saracinesca aperta, al centro.
    if (floor == 3 && static_cast<int>(std::round(x)) == 1 &&
        !(gateOpen && std::fabs(z) <= 1.01f)) return false;
    return !HitsProp(floor, x, z);
}

// Trappole nascoste: una per piano, posto scelto dal seed tra candidati in
// zone larghe (mai sulle scale ne' sui passaggi obbligati stretti).
constexpr int kTrapCount = kFloors;
std::array<Vector2, kTrapCount> TrapSpots(Game* game, dungeon::TowerId tower) {
    constexpr std::array<std::array<Vector2, 4>, kFloors> candidates = {{
        {{ { -2.0f, 1.0f }, { 2.0f, -2.0f }, { 0.0f, 3.0f }, { 4.0f, 0.0f } }},
        {{ { 0.0f, 1.0f }, { -2.0f, -2.0f }, { 2.0f, 3.0f }, { -4.0f, 2.0f } }},
        {{ { 1.0f, 0.0f }, { -2.0f, 2.0f }, { 2.0f, -3.0f }, { 0.0f, -2.0f } }},
        {{ { -2.0f, 0.0f }, { 0.0f, 3.0f }, { -1.0f, -3.0f }, { 3.0f, 1.0f } }},
    }};
    std::array<Vector2, kTrapCount> spots{};
    for (int f = 0; f < kFloors; ++f) {
        const std::uint32_t h = dungeon::DungeonHash(
            game->GetWorldSeedValue(), tower, 0x54524150u + static_cast<std::uint32_t>(f));
        spots[static_cast<std::size_t>(f)] =
            candidates[static_cast<std::size_t>(f)][h % 4u];
    }
    return spots;
}

// Stato condiviso con RenderDungeon (statica): piano corrente e apertura
// animata della saracinesca. Lo aggiorna DungeonState.
int g_currentFloor = 0;
float g_gateAnimT = -1.0f;
dungeon::TowerId g_gateAnimTower = -1;

Rectangle EndTurnButtonRect() {
    return { GetScreenWidth() - 190.0f, GetScreenHeight() - 128.0f, 166.0f, 44.0f };
}

} // namespace

DungeonState::DungeonState(Game* game, dungeon::TowerId towerId) : GameState(game), m_towerIndex(towerId) {
    m_type = GameStateType::Dungeon;
}
DungeonState::~DungeonState() = default;

void DungeonState::SetStatus(std::string text, float seconds) {
    m_statusText = std::move(text);
    m_statusTimer = seconds;
}

void DungeonState::AddLog(std::string text) {
    SetStatus(text, 3.5f);
    m_log.push_back(std::move(text));
    if (m_log.size() > 5) m_log.erase(m_log.begin());
}

void DungeonState::Enter() {
    LoadPropModels(m_game);
    LoadKitModels(m_game);
    if (m_entered) {
        // Ripresa da board dadi / inventario: stesso piano, stessi nemici,
        // stesso turno e mosse. Niente respawn, niente reset.
        ProcessAttackOutcome();
        ProcessCheckOutcome();
        return;
    }
    m_entered = true;
    m_floor = 0;
    g_currentFloor = 0;
    SpawnEnemies();
    m_path.clear();
    m_pathIndex = 0;
    m_moving = false;
    m_pendingTarget = nullptr;
    m_pendingStair = 0;
    m_turnPhase = TurnPhase::PlayerTurn;
    m_movesLeft = kMovesPerTurn;
    m_hasAction = true;
    m_stealth = false;
    m_stealthCooldown = 0.0f;
    m_playerMenuOpen = false;
    m_enemyMenuMob = nullptr;
    SnapshotTurnStart();
    m_gateAnim = -1.0f;
    g_gateAnimT = -1.0f;
    for (bool& checked : m_trapChecked) checked = false;
    core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    progress.visited = true;
    if (progress.bossDefeated)
        SetStatus(lang::Get("dungeon.enter_done"), 3.5f);
    else
        SetStatus(lang::Get("dungeon.enter_start"), 4.0f);
}

void DungeonState::Exit() {}

void DungeonState::SpawnEnemies() {
    m_enemies.clear();
    const core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    struct Spawn { const char* name; int floor; int kind; Vector3 pos; int hp, ac, bonus, dmgSides, xp, gold; bool boss; };
    // Taratura provvisoria (2026-12-25, dopo prova: troppo forti), ora
    // distribuita sui piani: sotto scheletri, poi cultisti, guardie, Custode.
    // Colonne: HP, CA, bonus attacco, facce dado danno, XP, oro.
    const std::array<Spawn, 12> spawns = {{
        { "dungeon.enemy_skeleton",     0, 0, { -3.0f, 0.0f, -3.0f },  7, 11, 2, 6,  50,  8, false },
        { "dungeon.enemy_skeleton",     0, 0, {  3.0f, 0.0f, -2.0f },  7, 11, 2, 6,  50,  8, false },
        { "dungeon.enemy_skeleton_old", 0, 0, {  0.0f, 0.0f, -5.0f },  9, 12, 3, 6, 100, 15, false },
        { "dungeon.enemy_cultist",      1, 1, { -3.0f, 0.0f,  0.0f },  8, 11, 2, 6,  50, 12, false },
        { "dungeon.enemy_cultist",      1, 1, {  2.0f, 0.0f, -4.0f },  8, 11, 2, 6,  50, 12, false },
        { "dungeon.enemy_skeleton_old", 1, 0, { -2.0f, 0.0f,  4.0f },  9, 12, 3, 6, 100, 15, false },
        { "dungeon.enemy_guard",        2, 2, { -3.0f, 0.0f, -2.0f }, 12, 13, 3, 6, 100, 20, false },
        { "dungeon.enemy_cultist",      2, 1, {  3.0f, 0.0f,  1.0f },  8, 11, 2, 6,  50, 12, false },
        { "dungeon.enemy_guard",        2, 2, {  0.0f, 0.0f, -4.0f }, 12, 13, 3, 6, 100, 20, false },
        { "dungeon.enemy_black_knight", 3, 4, {  2.0f, 0.0f, -3.0f }, 12, 13, 3, 6, 100, 20, false },
        { "dungeon.enemy_guard",        3, 2, {  2.0f, 0.0f,  3.0f }, 12, 13, 3, 6, 100, 20, false },
        { "dungeon.enemy_boss",         3, 3, {  3.0f, 0.0f,  0.0f }, 28, 13, 3, 8, 700,120, true  },
    }};
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        if (progress.IsDefeated(static_cast<int>(i))) continue;
        const Spawn& s = spawns[i];
        const int tier = m_game->DungeonTowerTier(m_towerIndex); // lontano = piu' duro
        // Spawn SEMPRE centrato sulla casella (coordinate intere):
        // niente jitter, un nemico non sta mai in mezzo a due caselle.
        const std::uint32_t hash = dungeon::DungeonHash(
            m_game->GetWorldSeedValue(), m_towerIndex, 0x53504157u + static_cast<std::uint32_t>(i));
        Vector3 spawnPos = s.pos;
        DungeonEnemy enemy;
        enemy.mob = std::make_unique<Enemy>(lang::Get(s.name), spawnPos,
            s.hp + tier * (s.boss ? 6 : 2), s.ac + (tier >= 3 ? 1 : 0));
        // Custode boss alto circa 3,2 m (1.8 * 1.78), fluttuante.
        if (s.boss) enemy.mob->SetScale(1.78f);
        // Stesso human base del player, con animazioni vere: il tipo
        // decide pelle, capelli e vesti, il seed le variazioni.
        if (m_game->GetAssetManager()) {
            Shader lighting{};
            const Shader* lightingPtr = nullptr;
            if (m_game->GetLightingSystem()) {
                lighting = m_game->GetLightingSystem()->GetShader();
                lightingPtr = &lighting;
            }
            const MonsterKind kind = s.kind == 0 ? MonsterKind::Skeleton
                : s.kind == 1 ? MonsterKind::Cultist
                : s.kind == 2 ? MonsterKind::Guard
                : s.kind == 4 ? MonsterKind::BlackKnight : MonsterKind::Boss;
            enemy.mob->SetupHumanVisual(*m_game->GetAssetManager(), lightingPtr,
                                        kind, hash ^ static_cast<std::uint32_t>(m_towerIndex * 7919));
        }
        enemy.index = static_cast<int>(i);
        enemy.floor = s.floor;
        enemy.kind = s.kind;
        enemy.attackBonus = s.bonus + (tier >= 2 ? 1 : 0);
        enemy.damageSides = s.dmgSides;
        enemy.xpReward = s.xp + s.xp * tier / 2; // torri lontane: XP da GS piu' alto
        enemy.goldReward = s.gold + tier * 10;
        enemy.isBoss = s.boss;
        m_enemies.push_back(std::move(enemy));
    }
}

bool DungeonState::FloorHasLivingEnemies(int floor) const {
    for (const DungeonEnemy& e : m_enemies)
        if (e.floor == floor && e.mob && e.mob->IsAlive()) return true;
    return false;
}

bool DungeonState::CombatActive() const {
    Player* player = m_game->GetPlayer();
    if (!player || !FloorHasLivingEnemies(m_floor)) return false;
    // Furtivita' riuscita: i nemici non ti hanno visto, niente aggro
    // finche' resti lontano (UpdateTrapsAndStealth rompe la furtivita'
    // se ti avvicini troppo, AttackMob se attacchi).
    if (m_stealth) {
        for (const DungeonEnemy& e : m_enemies) {
            if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
            if (Vector3Distance(player->GetPosition(), e.mob->GetPosition()) <= 2.2f)
                return true;
        }
        return false;
    }
    return true;
}

Mob* DungeonState::NearestLivingEnemy() const {
    Player* player = m_game->GetPlayer();
    if (!player) return nullptr;
    Mob* nearest = nullptr;
    float best = 1e30f;
    for (const DungeonEnemy& e : m_enemies) {
        if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
        const float d = Vector3Distance(player->GetPosition(), e.mob->GetPosition());
        if (d < best) { best = d; nearest = e.mob.get(); }
    }
    return nearest;
}

void DungeonState::SnapshotTurnStart() {
    if (Player* player = m_game->GetPlayer())
        m_turnStartPos = player->GetPosition();
    m_turnStartFloor = m_floor;
    m_turnStartMoves = m_movesLeft;
}

// Annulla passi: solo se hai mosso in questo turno, sullo stesso piano,
// e non hai ancora attaccato (azione ancora disponibile).
void DungeonState::UndoMoves() {
    Player* player = m_game->GetPlayer();
    if (!player || m_turnPhase != TurnPhase::PlayerTurn || !m_hasAction) return;
    if (m_floor != m_turnStartFloor) return;
    if (m_movesLeft >= m_turnStartMoves &&
        Vector3Distance(player->GetPosition(), m_turnStartPos) < 0.01f) return;
    m_path.clear(); m_pathIndex = 0; m_moving = false;
    m_pendingTarget = nullptr; m_pendingStair = 0;
    player->StopMovement(m_turnStartPos);
    m_movesLeft = m_turnStartMoves;
    AddLog(lang::Get("dungeon.undo_done"));
}

void DungeonState::BeginPlayerTurn() {
    m_turnPhase = TurnPhase::PlayerTurn;
    m_movesLeft = kMovesPerTurn;
    m_hasAction = true;
    m_playerMenuOpen = false;
    m_enemyMenuMob = nullptr;
    SnapshotTurnStart();
    m_pendingTarget = nullptr;
    if (m_pendingStair != 0) { // stavi andando alle scale: continua
        StartStairTravel(m_pendingStair > 0);
        return;
    }
    SetStatus(lang::Get(CombatActive() ? "dungeon.player_turn" : "dungeon.no_enemy"), 2.0f);
}

void DungeonState::BeginEnemyTurn() {
    if (!CombatActive()) { BeginPlayerTurn(); return; }
    m_path.clear();
    m_pathIndex = 0;
    m_moving = false;
    m_pendingTarget = nullptr;
    m_turnPhase = TurnPhase::EnemyTurn;
    m_activeEnemyIndex = 0;
    m_enemyStepTimer = 0.45f;
    m_enemyPath.clear();
    m_enemyPathIndex = 0;
    m_enemyPhase = 0;
    SetStatus(lang::Get("dungeon.enemies_turn"), 1.6f);
}

bool DungeonState::SetMoveTarget(float x, float z) {
    if (m_turnPhase != TurnPhase::PlayerTurn) return false;
    Player* player = m_game->GetPlayer();
    if (!player) return false;
    const bool gateOpen = m_game->GetDungeonProgress(m_towerIndex).gateOpen;
    if (CombatActive() && m_movesLeft <= 0) {
        SetStatus(lang::Get("dungeon.no_moves"), 2.0f);
        return false;
    }
    const auto [startX, startZ] = CellFor(player->GetPosition().x, player->GetPosition().z);
    const auto [targetX, targetZ] = CellFor(x, z);
    const float targetCX = static_cast<float>(targetX - 7);
    const float targetCZ = static_cast<float>(targetZ - 7);
    if (!IsWalkable(m_floor, targetCX, targetCZ, gateOpen)) return false;

    // BFS sulla griglia del piano: muri, scale, prop, saracinesca chiusa e
    // nemici vivi bloccano.
    std::array<int, kGrid * kGrid> parents;
    parents.fill(-1);
    std::queue<int> open;
    const int startIdx = CellIndex(startX, startZ);
    const int targetIdx = CellIndex(targetX, targetZ);
    parents[static_cast<std::size_t>(startIdx)] = startIdx;
    open.push(startIdx);
    constexpr int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
    auto blockedByEnemy = [&](float cx, float cz) {
        for (const DungeonEnemy& e : m_enemies) {
            if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
            const Vector3 ep = e.mob->GetPosition();
            if (std::fabs(ep.x - cx) < 0.6f && std::fabs(ep.z - cz) < 0.6f) return true;
        }
        return false;
    };
    const core::DungeonProgress& prog = m_game->GetDungeonProgress(m_towerIndex);
    const auto trapSpots = TrapSpots(m_game, m_towerIndex);
    while (!open.empty() && parents[static_cast<std::size_t>(targetIdx)] < 0) {
        const int cur = open.front(); open.pop();
        const int cx = cur % kGrid, cz = cur / kGrid;
        for (const auto& d : dirs) {
            const int nx = cx + d[0], nz = cz + d[1];
            if (nx < 0 || nx >= kGrid || nz < 0 || nz >= kGrid) continue;
            const int nIdx = CellIndex(nx, nz);
            if (parents[static_cast<std::size_t>(nIdx)] >= 0) continue;
            const float centerX = static_cast<float>(nx - 7);
            const float centerZ = static_cast<float>(nz - 7);
            if (!IsWalkable(m_floor, centerX, centerZ, gateOpen)) continue;
            // Trappola del piano rivelata e non scattata: si aggira.
            const unsigned int trapBit = 1u << m_floor;
            if ((prog.trapsRevealedMask & trapBit) &&
                !(prog.trapsSprungMask & trapBit) &&
                std::fabs(trapSpots[static_cast<std::size_t>(m_floor)].x - centerX) < 0.6f &&
                std::fabs(trapSpots[static_cast<std::size_t>(m_floor)].y - centerZ) < 0.6f &&
                nIdx != targetIdx)
                continue;
            if (nIdx != targetIdx && blockedByEnemy(centerX, centerZ)) continue;
            parents[static_cast<std::size_t>(nIdx)] = cur;
            open.push(nIdx);
        }
    }
    if (parents[static_cast<std::size_t>(targetIdx)] < 0) return false;

    std::vector<int> reversed;
    for (int cur = targetIdx; cur != startIdx; cur = parents[static_cast<std::size_t>(cur)])
        reversed.push_back(cur);
    std::reverse(reversed.begin(), reversed.end());
    if (CombatActive() && static_cast<int>(reversed.size()) > m_movesLeft)
        reversed.resize(static_cast<std::size_t>(m_movesLeft));

    m_path.clear();
    for (const int cell : reversed)
        m_path.push_back({ static_cast<float>(cell % kGrid - 7), 0.0f,
                           static_cast<float>(cell / kGrid - 7) });
    m_pathIndex = 0;
    m_moving = !m_path.empty();
    if (!m_moving) player->MoveBy({}, GetFrameTime());
    return true;
}

// Clic sulla scala: se sei gia' nella zona sali subito, altrimenti
// cammini fino davanti ai gradini e sali da solo all'arrivo. In
// combattimento i passi per turno possono non bastare: l'intenzione
// resta e riparti al turno dopo, senza dover ricliccare.
void DungeonState::StartStairTravel(bool up) {
    Player* player = m_game->GetPlayer();
    if (!player) return;
    const int side = up ? kUpSide[static_cast<std::size_t>(m_floor)]
                        : kDownSide[static_cast<std::size_t>(m_floor)];
    if (side == 0) return;
    const Vector3 p = player->GetPosition();
    if (NearStair(m_floor, side, up, p.x, p.z)) {
        m_pendingStair = 0;
        GoToFloor(m_floor + (up ? 1 : -1), up);
        return;
    }
    // Destinazione: solo la casella davanti alla scala. Verificato che
    // nessun prop/decorazione la occupa, su nessun piano, e che e' la
    // stessa casella di arrivo quando cambi piano.
    const Vector2 front = StairFrontCell(m_floor, side, up);
    {
        if (SetMoveTarget(front.x, front.y)) {
            m_pendingStair = up ? 1 : -1;
            m_pendingTarget = nullptr;
            SetStatus(lang::Get(up ? "dungeon.stairs_going_up"
                                   : "dungeon.stairs_going_down"), 2.0f);
            return;
        }
    }
    m_pendingStair = 0;
    SetStatus(lang::Get("dungeon.stairs_blocked"), 2.5f);
}

void DungeonState::AttackMob(Mob* mob) {
    if (m_turnPhase != TurnPhase::PlayerTurn || !m_hasAction) return;
    Player* player = m_game->GetPlayer();
    core::CombatSystem* combat = m_game->GetCombatSystem();
    if (!player || !mob || !mob->IsAttackable() || !combat) return;

    const core::Character& ch = player->GetCharacter();
    const core::WeaponDef weapon = ch.ActiveWeapon();
    const float dist = Vector3Distance(player->GetPosition(), mob->GetPosition());
    if (dist > weapon.range + 0.6f) {
        if (m_movesLeft > 0) {
            m_pendingTarget = mob;
            // Avvicinati alla cella libera piu' vicina al nemico.
            const Vector3 mp = mob->GetPosition();
            float bestDist = 1e30f;
            Vector2 bestCell{ player->GetPosition().x, player->GetPosition().z };
            constexpr int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
            for (const auto& d : dirs) {
                const float cx = std::round(mp.x) + d[0];
                const float cz = std::round(mp.z) + d[1];
                if (!IsWalkable(m_floor, cx, cz,
                                m_game->GetDungeonProgress(m_towerIndex).gateOpen)) continue;
                const float dd = Vector3Distance(player->GetPosition(), { cx, 0.0f, cz });
                if (dd < bestDist) { bestDist = dd; bestCell = { cx, cz }; }
            }
            SetMoveTarget(bestCell.x, bestCell.y);
            SetStatus(lang::Get("dungeon.approach") + mob->GetName() + "...", 1.6f);
        } else {
            SetStatus(lang::Get("dungeon.too_far"), 2.0f);
        }
        return;
    }
    m_pendingTarget = nullptr;
    m_stealth = false; // attaccare rompe la furtivita'
    // Combattimento vero coi dadi: si apre la board gotica (d20 + danno),
    // il dungeon resta sospeso sotto e riprende identico alla chiusura.
    m_attackMob = mob;
    m_attackHpBefore = mob->GetCurrentHP();
    m_attackRolled = false;
    m_attackHit = false;
    DiceRollOptions options;
    options.resumeSuspendedOnFinish = true;
    options.onCombatFinish = [this](bool rolled, bool hit) {
        m_attackRolled = rolled;
        m_attackHit = hit;
    };
    m_game->OpenOverlayState(std::make_unique<DiceRollState>(m_game, mob, std::move(options)));
}

void DungeonState::ProcessAttackOutcome() {
    if (!m_attackMob) return; // ripresa da inventario, nessun attacco pendente
    Mob* mob = m_attackMob;
    m_attackMob = nullptr;
    if (!m_attackRolled) return; // board chiusa senza lanciare: azione non consumata
    Player* player = m_game->GetPlayer();
    m_hasAction = false; // azione consumata dal tiro
    const int damage = std::max(0, m_attackHpBefore - mob->GetCurrentHP());
    if (m_attackHit && damage > 0) {
        SetStatus(lang::Get("dungeon.hit") + mob->GetName() + lang::Get("dungeon.damage") +
                  std::to_string(damage) + lang::Get("dungeon.damage_suffix"));
        if (!mob->IsAlive() && player) {
            for (DungeonEnemy& e : m_enemies) {
                if (e.mob.get() != mob) continue;
                core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
                progress.MarkDefeated(e.index);
                if (e.isBoss) progress.bossDefeated = true;
                core::Character& sheet = player->GetCharacterMutable();
                m_game->AwardXp(e.xpReward);
                sheet.gold += e.goldReward;
                AddLog(mob->GetName() + lang::Get("dungeon.defeated") +
                          std::to_string(e.xpReward) + lang::Get("dungeon.xp_gold") +
                          std::to_string(e.goldReward) + lang::Get("dungeon.gold_suffix"));
                if (!FloorHasLivingEnemies(m_floor)) {
                    // Piano ripulito: XP che vale il tempo passato dentro.
                    const int floorXp = 50 * (m_floor + 1);
                    m_game->AwardXp(floorXp);
                    if (m_floor < 3) AddLog(lang::Get("dungeon.floor_cleared"));
                }
                break;
            }
        }
    } else {
        SetStatus(lang::Get("dungeon.missed") + mob->GetName());
    }
    if (!CombatActive()) {
        m_movesLeft = kMovesPerTurn;
        m_hasAction = true;
    } else if (m_movesLeft <= 0 && !m_moving) {
        BeginEnemyTurn();
    }
}

// Cambia piano con le scale interne: arrivi sul pianerottolo in fondo alla
// scala (nord) se sali, o ai piedi della scala (sud) se scendi.
void DungeonState::GoToFloor(int floor, bool arrivingFromBelow) {
    Player* player = m_game->GetPlayer();
    if (!player || floor < 0 || floor >= kFloors) return;
    m_floor = floor;
    g_currentFloor = floor;
    const int maxCell = kMaxCell[static_cast<std::size_t>(floor)];
    Vector3 spawn{ 0.0f, 0.0f, static_cast<float>(maxCell - 1) };
    if (arrivingFromBelow) {
        // Arrivi sulla stessa pedana dorata della scala che scende.
        const int side = kDownSide[static_cast<std::size_t>(floor)];
        const Vector2 front = StairFrontCell(floor, side, false);
        spawn = { front.x, 0.0f, front.y };
    } else if (floor < 3) {
        // Scendendo arrivi ai piedi della scala che sale, sulla pedana.
        const int side = kUpSide[static_cast<std::size_t>(floor)];
        const Vector2 front = StairFrontCell(floor, side, true);
        spawn = { front.x, 0.0f, front.y };
    }
    player->StopMovement(spawn);
    m_pendingStair = 0;
    m_path.clear();
    m_pathIndex = 0;
    m_moving = false;
    m_pendingTarget = nullptr;
    // Niente reset turno cambiando piano: passi e azione restano quelli
    // di prima delle scale (chiude l'exploit attacca-scendi-risali).
    m_playerMenuOpen = false;
    m_enemyMenuMob = nullptr;
    SnapshotTurnStart();
    m_trapChecked[static_cast<std::size_t>(floor)] = false;
    if (Camera3DController* camera = m_game->GetCamera())
        camera->CenterOn({ spawn.x, 0.8f, spawn.z });
    AddLog(lang::Get("dungeon.floor_label") + std::to_string(floor + 1) +
           " / " + std::to_string(kFloors));
    if (m_turnPhase == TurnPhase::PlayerTurn && CombatActive() &&
        m_movesLeft <= 0 && !m_hasAction)
        BeginEnemyTurn();
}

void DungeonState::InteractNearby() {
    Player* player = m_game->GetPlayer();
    if (!player) return;
    const Vector3 p = player->GetPosition();
    core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    core::Character& sheet = player->GetCharacterMutable();
    const int maxCell = kMaxCell[static_cast<std::size_t>(m_floor)];
    auto near = [&](float x, float z, float radius = 2.3f) {
        const float dx = p.x - x, dz = p.z - z;
        return dx * dx + dz * dz <= radius * radius;
    };

    // Uscita: solo dal portone al piano terra, a sud.
    if (m_floor == 0 && near(0.0f, static_cast<float>(maxCell), 2.4f)) {
        m_game->ExitDungeon();
        return;
    }
    // Scala che sale: ai piedi, lato sud della striscia.
    if (m_floor < 3) {
        const int side = kUpSide[static_cast<std::size_t>(m_floor)];
        if (NearStair(m_floor, side, true, p.x, p.z)) {
            GoToFloor(m_floor + 1, true);
            return;
        }
    }
    // Scala che scende: sul pianerottolo nord da cui sei arrivato.
    if (m_floor > 0) {
        const int side = kDownSide[static_cast<std::size_t>(m_floor)];
        if (NearStair(m_floor, side, false, p.x, p.z)) {
            GoToFloor(m_floor - 1, false);
            return;
        }
    }
    // Saracinesca della sala del Custode, in cima.
    if (m_floor == 3 && near(kGateX, 0.0f, 2.6f) && !progress.gateOpen) {
        if (m_gateAnim >= 0.0f) return; // si sta gia' sollevando
        if (progress.LowerFloorsCleared()) {
            m_gateAnim = 0.0f;
            g_gateAnimT = 0.0f;
            g_gateAnimTower = m_towerIndex;
            AddLog(lang::Get("dungeon.gate_opening"));
        } else {
            AddLog(lang::Get("dungeon.gate_sealed"));
        }
        return;
    }
    if (m_floor == 0 && near(-4.0f, 5.0f) && !progress.cryptLooted) {
        progress.cryptLooted = true;
        const int gold = 35 + static_cast<int>(
            dungeon::DungeonHash(m_game->GetWorldSeedValue(), m_towerIndex, 0x4C4F4F54u) % 31u);
        sheet.gold += gold;
        bool hasDagger = false;
        for (const core::ItemStack& item : sheet.inventory)
            if (item.id == core::items::Dagger) hasDagger = true;
        if (!hasDagger) sheet.AddItem(core::items::Dagger);
        SetStatus(lang::Get("dungeon.crypt_loot") + std::to_string(gold) +
                  lang::Get(hasDagger ? "dungeon.gold_only" : "dungeon.crypt_loot_dagger"), 3.5f);
        return;
    }
    if (m_floor == 1 && (near(-2.0f, -4.0f) || near(-1.0f, -5.0f)) &&
        !progress.ritualLooted) {
        progress.ritualLooted = true;
        const int before = sheet.vitals.currentHP;
        player->Heal(12);
        SetStatus(lang::Get("dungeon.cauldron") +
                  std::to_string(sheet.vitals.currentHP - before) +
                  lang::Get("dungeon.hp_suffix"), 3.5f);
        return;
    }
    if (m_floor == 2 && near(4.0f, 4.0f) && !progress.floor3Looted) {
        progress.floor3Looted = true;
        const int gold = 50 + static_cast<int>(
            dungeon::DungeonHash(m_game->GetWorldSeedValue(), m_towerIndex, 0x464C5233u) % 41u);
        sheet.gold += gold;
        SetStatus(lang::Get("dungeon.crypt_loot") + std::to_string(gold) +
                  lang::Get("dungeon.gold_only"), 3.5f);

        // Loot con rarita' D&D 5e: comune, non comune, raro, molto raro,
        // leggendario. Il leggendario e' rarissimo ma possibile, e le
        // torri lontane lo rendono un po' meno impossibile.
        {
            const int tier = m_game->DungeonTowerTier(m_towerIndex);
            const std::uint32_t roll = worldseed::RandomValue() % 10000u;
            const std::uint32_t mythicChance = 80u + static_cast<std::uint32_t>(tier) * 70u; // leggendario
            const std::uint32_t epicChance = mythicChance + 500u + static_cast<std::uint32_t>(tier) * 150u;
            const std::uint32_t rareChance = epicChance + 2200u;
            core::ItemId lootItem = core::kNoItem;
            const char* rarityKey = nullptr;
            if (roll < mythicChance) {
                static constexpr core::ItemId kMythic[] = {
                    core::items::Dawnblade, core::items::AegisOfDusk, core::items::StarfallBow };
                lootItem = kMythic[worldseed::RandomValue() %
                                   (sizeof(kMythic) / sizeof(kMythic[0]))];
                rarityKey = "dungeon.loot_legendary";
            } else if (roll < epicChance) {
                static constexpr core::ItemId kEpic[] = {
                    core::items::Greatsword, core::items::PlateArmor, core::items::Greataxe,
                    core::items::PlateArmorPlus1, core::items::ShieldPlus2,
                    core::items::HalfPlate, core::items::SplintArmor };
                lootItem = kEpic[worldseed::RandomValue() %
                                 (sizeof(kEpic) / sizeof(kEpic[0]))];
                rarityKey = "dungeon.loot_very_rare";
            } else if (roll < rareChance) {
                static constexpr core::ItemId kRare[] = {
                    core::items::Chainmail, core::items::Longbow, core::items::Greataxe,
                    core::items::Breastplate, core::items::ChainmailPlus1,
                    core::items::ShieldPlus1, core::items::RingOfProtection,
                    core::items::AmuletOfProtection, core::items::PlateGreaves };
                lootItem = kRare[worldseed::RandomValue() %
                                 (sizeof(kRare) / sizeof(kRare[0]))];
                rarityKey = "dungeon.loot_rare";
            } else if (roll < rareChance + 3500u) {
                static constexpr core::ItemId kUncommon[] = {
                    core::items::Longsword, core::items::LeatherArmor, core::items::Bow,
                    core::items::StuddedLeather, core::items::Shield,
                    core::items::IronHelmet, core::items::LeatherArmorPlus1,
                    core::items::CloakOfProtection,
                    core::items::ScaleMail, core::items::ChainLeggings };
                lootItem = kUncommon[worldseed::RandomValue() %
                                     (sizeof(kUncommon) / sizeof(kUncommon[0]))];
                rarityKey = "dungeon.loot_uncommon";
            }
            if (lootItem != core::kNoItem) {
                sheet.AddItem(lootItem);
                const core::ItemDef* def = core::GetItem(lootItem);
                AddLog(lang::Get(rarityKey) + (def ? lang::ItemName(def->key) : std::string()));
            }
        }
        return;
    }
    if (m_floor == 3 && near(4.0f, -3.0f, 2.6f) && progress.bossDefeated &&
        !progress.altarLooted) {
        progress.altarLooted = true;
        const int gold = 60 + static_cast<int>(
            dungeon::DungeonHash(m_game->GetWorldSeedValue(), m_towerIndex, 0x414C5441u) % 51u);
        sheet.gold += gold;
        SetStatus(lang::Get("dungeon.altar_loot") + std::to_string(gold) +
                  lang::Get("dungeon.altar_gold"), 3.5f);

        // Loot con rarita' D&D 5e: comune, non comune, raro, molto raro,
        // leggendario. Il leggendario e' rarissimo ma possibile, e le
        // torri lontane lo rendono un po' meno impossibile.
        {
            const int tier = m_game->DungeonTowerTier(m_towerIndex);
            const std::uint32_t roll = worldseed::RandomValue() % 10000u;
            const std::uint32_t mythicChance = 80u + static_cast<std::uint32_t>(tier) * 70u; // leggendario
            const std::uint32_t epicChance = mythicChance + 500u + static_cast<std::uint32_t>(tier) * 150u;
            const std::uint32_t rareChance = epicChance + 2200u;
            core::ItemId lootItem = core::kNoItem;
            const char* rarityKey = nullptr;
            if (roll < mythicChance) {
                static constexpr core::ItemId kMythic[] = {
                    core::items::Dawnblade, core::items::AegisOfDusk, core::items::StarfallBow };
                lootItem = kMythic[worldseed::RandomValue() %
                                   (sizeof(kMythic) / sizeof(kMythic[0]))];
                rarityKey = "dungeon.loot_legendary";
            } else if (roll < epicChance) {
                static constexpr core::ItemId kEpic[] = {
                    core::items::Greatsword, core::items::PlateArmor, core::items::Greataxe,
                    core::items::PlateArmorPlus1, core::items::ShieldPlus2,
                    core::items::HalfPlate, core::items::SplintArmor };
                lootItem = kEpic[worldseed::RandomValue() %
                                 (sizeof(kEpic) / sizeof(kEpic[0]))];
                rarityKey = "dungeon.loot_very_rare";
            } else if (roll < rareChance) {
                static constexpr core::ItemId kRare[] = {
                    core::items::Chainmail, core::items::Longbow, core::items::Greataxe,
                    core::items::Breastplate, core::items::ChainmailPlus1,
                    core::items::ShieldPlus1, core::items::RingOfProtection,
                    core::items::AmuletOfProtection, core::items::PlateGreaves };
                lootItem = kRare[worldseed::RandomValue() %
                                 (sizeof(kRare) / sizeof(kRare[0]))];
                rarityKey = "dungeon.loot_rare";
            } else if (roll < rareChance + 3500u) {
                static constexpr core::ItemId kUncommon[] = {
                    core::items::Longsword, core::items::LeatherArmor, core::items::Bow,
                    core::items::StuddedLeather, core::items::Shield,
                    core::items::IronHelmet, core::items::LeatherArmorPlus1,
                    core::items::CloakOfProtection,
                    core::items::ScaleMail, core::items::ChainLeggings };
                lootItem = kUncommon[worldseed::RandomValue() %
                                     (sizeof(kUncommon) / sizeof(kUncommon[0]))];
                rarityKey = "dungeon.loot_uncommon";
            }
            if (lootItem != core::kNoItem) {
                sheet.AddItem(lootItem);
                const core::ItemDef* def = core::GetItem(lootItem);
                AddLog(lang::Get(rarityKey) + (def ? lang::ItemName(def->key) : std::string()));
            }
        }
        return;
    }
    if (m_floor == 3 && near(4.0f, 3.0f)) {
        if (!progress.bossDefeated) {
            SetStatus(lang::Get("dungeon.sword_stuck"), 3.0f);
        } else if (!progress.swordTaken) {
            progress.swordTaken = true;
            sheet.AddItem(core::items::Longsword);
            const int swordXp = 250 + static_cast<int>(
                dungeon::DungeonHash(m_game->GetWorldSeedValue(), m_towerIndex, 0x53574F52u) % 101u);
            m_game->AwardXp(swordXp);
            SetStatus(lang::Get("dungeon.sword_taken") + std::to_string(swordXp) +
                      lang::Get("dungeon.sword_xp"), 4.5f);
        }
        return;
    }
    SetStatus(lang::Get("dungeon.nothing"), 2.0f);
}

// Apre la board gotica per una prova: il d20 (o il d6 del danno trappola)
// lo lancia il giocatore trascinando il dado, come in combattimento.
void DungeonState::OpenCheck(CheckKind kind, int trapIndex, int dc, int modifier,
                             const std::string& title) {
    m_checkKind = kind;
    m_checkTrap = trapIndex;
    m_checkDc = dc;
    m_checkMod = modifier;
    m_checkRolled = false;
    m_checkValue = 0;
    DiceRollOptions options;
    options.resumeSuspendedOnFinish = true;
    options.checkTitle = title;
    const bool damage = kind == CheckKind::TrapDamage;
    options.summary = [damage, dc, modifier](const std::vector<int>& dice) {
        const int roll = dice.empty() ? 0 : dice[0];
        if (damage)
            return lang::Get("dungeon.trap_damage_roll") + std::to_string(roll) +
                   lang::Get("dungeon.hp_suffix");
        const int total = roll + modifier;
        return std::to_string(roll) + (modifier >= 0 ? "+" : "") +
               std::to_string(modifier) + "=" + std::to_string(total) +
               lang::Get("dungeon.vs_dc") + std::to_string(dc) + ": " +
               lang::Get(total >= dc ? "dungeon.check_ok" : "dungeon.check_fail");
    };
    options.onCheckFinish = [this](bool rolled, int value) {
        m_checkRolled = rolled;
        m_checkValue = value;
    };
    m_game->OpenOverlayState(std::make_unique<DiceRollState>(
        m_game, core::DiceExpr{ 1, damage ? 6 : 20 }, std::move(options)));
}

void DungeonState::ProcessCheckOutcome() {
    if (m_checkKind == CheckKind::None) return;
    const CheckKind kind = m_checkKind;
    const int trap = m_checkTrap, dc = m_checkDc, mod = m_checkMod;
    const bool rolled = m_checkRolled;
    const int roll = m_checkValue;
    m_checkKind = CheckKind::None;
    Player* player = m_game->GetPlayer();
    if (!player) return;
    core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    const int tier = m_game->DungeonTowerTier(m_towerIndex);
    const int total = roll + mod;
    auto detail = [&](const char* key) {
        return lang::Get(key) + std::to_string(roll) + (mod >= 0 ? "+" : "") +
               std::to_string(mod) + "=" + std::to_string(total) +
               lang::Get("dungeon.vs_dc") + std::to_string(dc) + ": ";
    };
    switch (kind) {
        case CheckKind::Perception: {
            if (trap < 0 || trap >= kTrapCount) return;
            if (!rolled) {
                AddLog(lang::Get("dungeon.check_skipped"));
                return;
            }
            if (total >= dc) {
                progress.trapsRevealedMask |= (1u << trap);
                AddLog(detail("dungeon.perception_roll") +
                       lang::Get("dungeon.trap_spotted"));
            } else {
                AddLog(detail("dungeon.perception_roll") +
                       lang::Get("dungeon.trap_missed"));
            }
            return;
        }
        case CheckKind::TrapSave: {
            if (!rolled) { // la salvezza si lancia: riapri la board
                OpenCheck(kind, trap, dc, mod, lang::Get("dungeon.check_trap_save"));
                return;
            }
            if (total >= dc) {
                AddLog(detail("dungeon.trap_save") +
                       lang::Get("dungeon.trap_dodged"));
            } else {
                AddLog(detail("dungeon.trap_save") +
                       lang::Get("dungeon.trap_hit_roll"));
                OpenCheck(CheckKind::TrapDamage, trap, dc, tier + trap,
                          lang::Get("dungeon.check_trap_damage"));
            }
            return;
        }
        case CheckKind::TrapDamage: {
            const int dmg = (rolled ? roll : core::RollDie(6)) + mod;
            player->TakeDamage(dmg);
            AddLog(lang::Get("dungeon.trap_damage_roll") +
                   std::to_string(rolled ? roll : dmg - mod) + "+" +
                   std::to_string(mod) + "=" + std::to_string(dmg) +
                   lang::Get("dungeon.hp_suffix"));
            return;
        }
        case CheckKind::Stealth: {
            if (!rolled) {
                m_stealthCooldown = 2.0f;
                AddLog(lang::Get("dungeon.check_skipped"));
                return;
            }
            if (total >= dc) {
                m_stealth = true;
                AddLog(detail("dungeon.stealth_roll") +
                       lang::Get("dungeon.stealth_ok"));
            } else {
                m_stealthCooldown = 6.0f;
                AddLog(detail("dungeon.stealth_roll") +
                       lang::Get("dungeon.stealth_fail"));
            }
            return;
        }
        case CheckKind::None: return;
    }
}

// Prova di Furtivita' (tasto C): apre la board, d20 + Destrezza contro la
// percezione dei nemici del piano.
void DungeonState::TryStealth() {
    Player* player = m_game->GetPlayer();
    if (!player) return;
    if (m_stealth) {
        m_stealth = false;
        AddLog(lang::Get("dungeon.stealth_off"));
        return;
    }
    if (m_stealthCooldown > 0.0f) {
        SetStatus(lang::Get("dungeon.stealth_wait"), 1.6f);
        return;
    }
    // In faccia a un nemico non ci si nasconde: entro 2.2 m ti vede.
    // Allontanati (o gira largo) e riprova.
    for (const DungeonEnemy& e : m_enemies) {
        if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
        if (Vector3Distance(player->GetPosition(), e.mob->GetPosition()) <= 2.2f) {
            AddLog(lang::Get("dungeon.stealth_too_close"));
            return;
        }
    }
    const int tier = m_game->DungeonTowerTier(m_towerIndex);
    int dc = 10 + tier + m_floor;
    // Armatura con svantaggio a Furtivita' (D&D): la CD sale di 5.
    if (player->GetCharacter().StealthDisadvantage()) {
        dc += 5;
        AddLog(lang::Get("dungeon.stealth_armor"));
    }
    for (const DungeonEnemy& e : m_enemies) {
        if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
        if (e.isBoss) dc = std::max(dc, 14 + tier);
    }
    OpenCheck(CheckKind::Stealth, -1, dc,
              player->GetCharacter().Modifier(core::Ability::Dex),
              lang::Get("dungeon.check_stealth"));
}

// Trappola del piano e furtivita' a ogni frame: avvicinandoti alla trappola
// nascosta parte la prova di Percezione sulla board (la lanci tu),
// calpestandola la salvezza Destrezza.
void DungeonState::UpdateTrapsAndStealth() {
    Player* player = m_game->GetPlayer();
    if (!player || !player->IsAlive()) return;
    const Vector3 p = player->GetPosition();
    core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    const int tier = m_game->DungeonTowerTier(m_towerIndex);
    const int dc = 12 + tier + m_floor;
    const unsigned int bit = 1u << m_floor;
    if (!(progress.trapsSprungMask & bit)) {
        const Vector2 spot = TrapSpots(m_game, m_towerIndex)[static_cast<std::size_t>(m_floor)];
        const float dx = p.x - spot.x, dz = p.z - spot.y;
        const float dist = std::sqrt(dx * dx + dz * dz);
        const bool revealed = (progress.trapsRevealedMask & bit) != 0;
        if (dist > 5.5f) m_trapChecked[static_cast<std::size_t>(m_floor)] = false;
        if (dist <= 0.55f) {
            progress.trapsSprungMask |= bit;
            progress.trapsRevealedMask |= bit;
            OpenCheck(CheckKind::TrapSave, m_floor, dc,
                      player->GetCharacter().Modifier(core::Ability::Dex),
                      lang::Get("dungeon.check_trap_save"));
            return;
        }
        if (!revealed && !m_trapChecked[static_cast<std::size_t>(m_floor)] && dist <= 3.5f) {
            m_trapChecked[static_cast<std::size_t>(m_floor)] = true;
            OpenCheck(CheckKind::Perception, m_floor, dc,
                      player->GetCharacter().Modifier(core::Ability::Wis),
                      lang::Get("dungeon.check_perception"));
            return;
        }
    }
    if (m_stealth) {
        for (const DungeonEnemy& e : m_enemies) {
            if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
            if (Vector3Distance(p, e.mob->GetPosition()) <= 2.2f) {
                m_stealth = false;
                AddLog(lang::Get("dungeon.stealth_spotted"));
                break;
            }
        }
    }
}

// Prompt contestuale mostrato in basso al centro dell'HUD.
std::string DungeonState::CurrentPrompt() const {
    Player* player = m_game->GetPlayer();
    if (!player) return "";
    const Vector3 p = player->GetPosition();
    const core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    const int maxCell = kMaxCell[static_cast<std::size_t>(m_floor)];
    auto near = [&](float x, float z, float radius) {
        const float dx = p.x - x, dz = p.z - z;
        return dx * dx + dz * dz <= radius * radius;
    };
    if (m_floor == 0 && near(0.0f, static_cast<float>(maxCell), 2.4f))
        return lang::Get("dungeon.prompt_exit");
    if (m_floor < 3) {
        const int side = kUpSide[static_cast<std::size_t>(m_floor)];
        if (NearStair(m_floor, side, true, p.x, p.z))
            return lang::Get("dungeon.prompt_stairs_up");
    }
    if (m_floor > 0) {
        const int side = kDownSide[static_cast<std::size_t>(m_floor)];
        if (NearStair(m_floor, side, false, p.x, p.z))
            return lang::Get("dungeon.prompt_stairs_down");
    }
    if (m_floor == 3 && near(kGateX, 0.0f, 2.6f) && !progress.gateOpen) {
        if (m_gateAnim >= 0.0f) return lang::Get("dungeon.prompt_gate_opening");
        return lang::Get(progress.LowerFloorsCleared()
                             ? "dungeon.prompt_gate" : "dungeon.prompt_gate_sealed");
    }
    if (m_floor == 0 && near(-4.0f, 5.0f, 2.3f) && !progress.cryptLooted)
        return lang::Get("dungeon.prompt_loot");
    if (m_floor == 1 && (near(-2.0f, -4.0f, 2.3f) || near(-1.0f, -5.0f, 2.3f)) &&
        !progress.ritualLooted)
        return lang::Get("dungeon.prompt_drink");
    if (m_floor == 2 && near(4.0f, 4.0f, 2.3f) && !progress.floor3Looted)
        return lang::Get("dungeon.prompt_loot");
    if (m_floor == 3 && near(4.0f, 3.0f, 2.3f) && progress.bossDefeated &&
        !progress.swordTaken)
        return lang::Get("dungeon.prompt_sword");
    if (m_floor == 3 && near(4.0f, -3.0f, 2.6f) && progress.bossDefeated &&
        !progress.altarLooted)
        return lang::Get("dungeon.prompt_loot");
    return "";
}

void DungeonState::Update(float deltaTime) {
    Player* player = m_game->GetPlayer();
    if (!player) return;
    if (m_statusTimer > 0.0f) m_statusTimer = std::max(0.0f, m_statusTimer - deltaTime);
    if (m_stealthCooldown > 0.0f)
        m_stealthCooldown = std::max(0.0f, m_stealthCooldown - deltaTime);
    if (m_gateAnim >= 0.0f) {
        // La saracinesca si solleva piano nelle guide: passaggio libero
        // solo a fine corsa.
        m_gateAnim = std::min(1.0f, m_gateAnim + deltaTime / 1.5f);
        g_gateAnimT = m_gateAnim;
        g_gateAnimTower = m_towerIndex;
        if (m_gateAnim >= 1.0f) {
            m_gateAnim = -1.0f;
            g_gateAnimT = -1.0f;
            m_game->GetDungeonProgress(m_towerIndex).gateOpen = true;
            AddLog(lang::Get("dungeon.gate_opened"));
        }
    }
    UpdateTrapsAndStealth();
    for (DungeonEnemy& e : m_enemies) {
        if (e.floor != m_floor || !e.mob || e.mob->IsDeathFinished()) continue;
        if (e.mob->IsAlive() && !e.mob->IsMoving()) e.mob->FaceToward(player->GetPosition());
        e.mob->Update(deltaTime);
    }

    // Camera sempre centrata sul player, al centro dello schermo.
    if (Camera3DController* camera = m_game->GetCamera()) {
        const Vector3 p = player->GetPosition();
        camera->CenterOn({ p.x, p.y + 0.8f, p.z });
    }

    if (!player->IsAlive()) {
        // Sconfitta: ti risvegli fuori dalla torre, a meta' vita.
        player->Heal(std::max(1, player->GetCharacter().MaxHP() / 2));
        m_game->ExitDungeon();
        return;
    }

    if (m_turnPhase == TurnPhase::PlayerTurn) {
        if (m_moving && m_pathIndex < m_path.size()) {
            const Vector3 before = player->GetPosition();
            const Vector3 waypoint = m_path[m_pathIndex];
            const float dx = waypoint.x - before.x, dz = waypoint.z - before.z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const float step = 3.6f * std::min(deltaTime, 0.05f);
            const float ratio = distance > 0.001f ? std::min(1.0f, step / distance) : 1.0f;
            player->MoveBy({ dx * ratio, 0.0f, dz * ratio }, deltaTime);
            if (Camera3DController* camera = m_game->GetCamera()) {
                const Vector3 p = player->GetPosition();
                camera->CenterOn({ p.x, p.y + 0.8f, p.z });
            }
            if (distance <= step + 0.001f) {
                ++m_pathIndex;
                if (CombatActive() && m_movesLeft > 0) --m_movesLeft;
            }
            if (m_pathIndex >= m_path.size()) {
                m_path.clear();
                m_pathIndex = 0;
                m_moving = false;
                player->MoveBy({}, deltaTime);
                if (m_pendingStair != 0) {
                    const bool up = m_pendingStair > 0;
                    const int side = up ? kUpSide[static_cast<std::size_t>(m_floor)]
                                        : kDownSide[static_cast<std::size_t>(m_floor)];
                    const Vector3 pp = player->GetPosition();
                    if (NearStair(m_floor, side, up, pp.x, pp.z)) {
                        m_pendingStair = 0;
                        GoToFloor(m_floor + (up ? 1 : -1), up);
                        return;
                    }
                    // Passi finiti in combattimento: si riparte al
                    // prossimo turno (BeginPlayerTurn), intenzione salva.
                }
                if (m_pendingTarget && m_pendingTarget->IsAlive() && m_hasAction) {
                    Mob* target = m_pendingTarget;
                    m_pendingTarget = nullptr;
                    if (Vector3Distance(player->GetPosition(), target->GetPosition()) <=
                        player->GetCharacter().ActiveWeapon().range + 0.6f) {
                        AttackMob(target);
                        return;
                    }
                }
                if (CombatActive() && m_movesLeft <= 0 && !m_hasAction) BeginEnemyTurn();
            }
        } else {
            player->MoveBy({}, deltaTime);
        }
        return;
    }

    // Turno nemici: solo quelli del piano del giocatore, uno alla volta.
    player->MoveBy({}, deltaTime);
    m_enemyStepTimer -= deltaTime;
    if (m_enemyStepTimer > 0.0f) return;
    while (m_activeEnemyIndex < m_enemies.size()) {
        const DungeonEnemy& e = m_enemies[m_activeEnemyIndex];
        if (e.floor == m_floor && e.mob && e.mob->IsAlive()) break;
        ++m_activeEnemyIndex;
    }
    if (m_activeEnemyIndex >= m_enemies.size()) { BeginPlayerTurn(); return; }

    DungeonEnemy& enemy = m_enemies[m_activeEnemyIndex];
    Mob* mob = enemy.mob.get();
    const Vector3 pPos = player->GetPosition();
    const bool gateOpen = m_game->GetDungeonProgress(m_towerIndex).gateOpen;

    if (m_enemyPhase == 0) {
        // Prepara: aggancia alla casella e cerca il percorso BFS (4
        // direzioni, niente diagonali) fino a una casella adiacente al
        // player, max 3 passi. Prop, scale, saracinesca, altri nemici
        // e la casella del player bloccano.
        Vector3 snap = mob->GetPosition();
        snap.x = std::round(snap.x); snap.z = std::round(snap.z); snap.y = 0.0f;
        mob->SetPosition(snap);
        m_enemyPath.clear();
        m_enemyPathIndex = 0;
        const float dist0 = Vector3Distance(pPos, snap);
        if (dist0 > 1.5f) {
            const auto [sx, sz] = CellFor(snap.x, snap.z);
            const auto [px, pz] = CellFor(pPos.x, pPos.z);
            std::array<int, kGrid * kGrid> parents;
            parents.fill(-1);
            std::queue<int> open;
            const int startIdx = CellIndex(sx, sz);
            parents[static_cast<std::size_t>(startIdx)] = startIdx;
            open.push(startIdx);
            int goalIdx = -1;
            constexpr int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
            auto occupied = [&](float cx, float cz) {
                if (std::fabs(pPos.x - cx) < 0.6f && std::fabs(pPos.z - cz) < 0.6f)
                    return true;
                for (const DungeonEnemy& other : m_enemies) {
                    if (&other == &enemy || other.floor != m_floor ||
                        !other.mob || !other.mob->IsAlive()) continue;
                    const Vector3 op = other.mob->GetPosition();
                    if (std::fabs(op.x - cx) < 0.6f && std::fabs(op.z - cz) < 0.6f)
                        return true;
                }
                return false;
            };
            while (!open.empty() && goalIdx < 0) {
                const int cur = open.front(); open.pop();
                const int cx = cur % kGrid, cz = cur / kGrid;
                if (std::abs(cx - px) + std::abs(cz - pz) == 1) { goalIdx = cur; break; }
                for (const auto& d : dirs) {
                    const int nx = cx + d[0], nz = cz + d[1];
                    if (nx < 0 || nx >= kGrid || nz < 0 || nz >= kGrid) continue;
                    const int nIdx = CellIndex(nx, nz);
                    if (parents[static_cast<std::size_t>(nIdx)] >= 0) continue;
                    const float centerX = static_cast<float>(nx - 7);
                    const float centerZ = static_cast<float>(nz - 7);
                    if (!IsWalkable(m_floor, centerX, centerZ, gateOpen)) continue;
                    if (occupied(centerX, centerZ)) continue;
                    parents[static_cast<std::size_t>(nIdx)] = cur;
                    open.push(nIdx);
                }
            }
            if (goalIdx >= 0) {
                std::vector<int> reversed;
                for (int cur = goalIdx; cur != startIdx;
                     cur = parents[static_cast<std::size_t>(cur)])
                    reversed.push_back(cur);
                std::reverse(reversed.begin(), reversed.end());
                if (reversed.size() > 3) reversed.resize(3);
                for (const int cell : reversed)
                    m_enemyPath.push_back({ static_cast<float>(cell % kGrid - 7),
                                            0.0f,
                                            static_cast<float>(cell / kGrid - 7) });
            }
        }
        m_enemyPhase = m_enemyPath.empty() ? 2 : 1;
        m_enemyStepTimer = 0.05f;
        return;
    }
    if (m_enemyPhase == 1) {
        // Cammina casella per casella, orientato verso il passo.
        if (m_enemyPathIndex < m_enemyPath.size()) {
            mob->MoveToAnimated(m_enemyPath[m_enemyPathIndex], 0.28f);
            ++m_enemyPathIndex;
            m_enemyStepTimer = 0.32f;
            return;
        }
        // Arrivo esatto sul centro casella, poi guarda il player.
        Vector3 snap = mob->GetPosition();
        snap.x = std::round(snap.x); snap.z = std::round(snap.z); snap.y = 0.0f;
        mob->SetPosition(snap);
        mob->FaceToward(pPos);
        m_enemyPhase = 2;
        m_enemyStepTimer = 0.30f;
        return;
    }
    // Fase attacco, da fermo sulla sua casella.
    const Vector3 mPos = mob->GetPosition();
    if (Vector3Distance(pPos, mPos) <= 1.65f) {
        mob->FaceToward(pPos);
        mob->PlayAttackVisual();
        if (core::CombatSystem* combat = m_game->GetCombatSystem()) {
            const int ac = player->GetCharacter().ArmorClass();
            const core::AttackRollResult atk = combat->RollAttack(enemy.attackBonus, ac);
            if (atk.isHit) {
                const int dmg = std::max(1, core::RollDie(enemy.damageSides));
                player->TakeDamage(dmg);
                AddLog(mob->GetName() + lang::Get("dungeon.enemy_hit") + std::to_string(dmg) +
                          lang::Get("dungeon.hp_suffix"));
            } else {
                AddLog(mob->GetName() + lang::Get("dungeon.enemy_miss"));
            }
        }
    } else {
        SetStatus(mob->GetName() + lang::Get("dungeon.enemy_advance"), 1.6f);
    }
    ++m_activeEnemyIndex;
    m_enemyPhase = 0;
    m_enemyPath.clear();
    m_enemyPathIndex = 0;
    m_enemyStepTimer = 0.45f;
}


// Box-menu ancorata al player: opzioni testuali cliccabili, niente
// barra in basso ne' icone. La box si ribalta a sinistra se a destra
// non ci sta, e resta sempre dentro lo schermo.
std::vector<DungeonState::ActionButton> DungeonState::PlayerMenuOptions() const {
    if (!m_playerMenuOpen) return {};
    Player* player = m_game->GetPlayer();
    Camera3DController* camera = m_game->GetCamera();
    if (!player || !camera) return {};
    const bool playerTurn = m_turnPhase == TurnPhase::PlayerTurn;
    const Vector3 p = player->GetPosition();
    const int maxCell = kMaxCell[static_cast<std::size_t>(m_floor)];
    const bool atDoor = m_floor == 0 &&
        std::hypot(p.x, p.z - static_cast<float>(maxCell)) <= 2.4f;
    std::string useLabel = lang::Get("dungeon.btn_use");
    if (m_floor < 3 && NearStair(m_floor, kUpSide[static_cast<std::size_t>(m_floor)], true, p.x, p.z))
        useLabel = lang::Get("dungeon.btn_up");
    else if (m_floor > 0 && NearStair(m_floor, kDownSide[static_cast<std::size_t>(m_floor)], false, p.x, p.z))
        useLabel = lang::Get("dungeon.btn_down");
    const bool canUse = !CurrentPrompt().empty() && !atDoor;
    const bool canUndo = playerTurn && m_hasAction &&
        m_floor == m_turnStartFloor &&
        (m_movesLeft < m_turnStartMoves ||
         Vector3Distance(p, m_turnStartPos) > 0.01f);

    struct Row { int id; bool enabled; std::string label; };
    std::vector<Row> rows;
    if (canUse) rows.push_back({ 1, playerTurn, useLabel });
    rows.push_back({ 2, playerTurn && m_stealthCooldown <= 0.0f,
                     lang::Get("dungeon.btn_stealth") });
    rows.push_back({ 6, canUndo, lang::Get("dungeon.btn_undo") });
    rows.push_back({ 3, true, lang::Get("dungeon.btn_inventory") });
    rows.push_back({ 4, playerTurn && CombatActive(),
                     lang::Get("dungeon.end_turn") });
    if (atDoor) rows.push_back({ 5, playerTurn, lang::Get("dungeon.btn_exit") });

    const float bw = 210.0f, bh = 36.0f;
    const Vector2 anchor = GetWorldToScreen(
        { p.x, p.y + 1.9f, p.z }, camera->GetCamera());
    float x = anchor.x + 46.0f;
    if (x + bw > GetScreenWidth() - 12.0f) x = anchor.x - 46.0f - bw;
    float y = anchor.y - bh * static_cast<float>(rows.size()) * 0.5f;
    y = std::clamp(y, 92.0f,
                   GetScreenHeight() - 16.0f - bh * static_cast<float>(rows.size()));
    std::vector<ActionButton> out;
    for (std::size_t i = 0; i < rows.size(); ++i)
        out.push_back({ { x, y + bh * static_cast<float>(i), bw, bh },
                        rows[i].id, rows[i].enabled, rows[i].label });
    return out;
}

// Box-menu ancorata al nemico cliccato: intestazione nome/HP e tastino
// Attacca. Attacca spento se azione gia' usata o turno nemici.
std::vector<DungeonState::ActionButton> DungeonState::EnemyMenuOptions() const {
    if (!m_enemyMenuMob || !m_enemyMenuMob->IsAlive()) return {};
    Camera3DController* camera = m_game->GetCamera();
    if (!camera) return {};
    const Vector3 p = m_enemyMenuMob->GetPosition();
    const float bw = 210.0f, bh = 36.0f;
    const Vector2 anchor = GetWorldToScreen(
        { p.x, p.y + 1.9f, p.z }, camera->GetCamera());
    float x = anchor.x + 46.0f;
    if (x + bw > GetScreenWidth() - 12.0f) x = anchor.x - 46.0f - bw;
    float y = anchor.y - bh;
    y = std::clamp(y, 92.0f, GetScreenHeight() - 16.0f - bh * 2.0f);
    const bool canAttack = m_turnPhase == TurnPhase::PlayerTurn && m_hasAction;
    return {
        { { x, y, bw, bh }, 0, false,
          m_enemyMenuMob->GetName() + "  " +
              std::to_string(std::max(0, m_enemyMenuMob->GetCurrentHP())) +
              "/" + std::to_string(m_enemyMenuMob->GetMaxHP()) + " HP" },
        { { x, y + bh, bw, bh }, 7, canAttack,
          lang::Get("dungeon.btn_attack") },
    };
}

void DungeonState::Render() {
    const Font& font = ui::theme::UIFont();
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const core::DungeonProgress& progress = m_game->GetDungeonProgress(m_towerIndex);
    Player* player = m_game->GetPlayer();

    auto panel = [](Rectangle r) {
        DrawRectangleRounded(r, 0.06f, 6, Color{ 16, 13, 16, 228 });
        DrawRectangleRoundedLines(r, 0.06f, 6, ui::theme::kGoldDim);
    };

    // Barra superiore: torre, piano e obiettivo corrente, sempre visibili.
    panel({ 0.0f, 0.0f, sw, 78.0f });
    const std::string title = m_game->DungeonTowerName(m_towerIndex) +
        " - " + lang::Get("dungeon.floor_label") + std::to_string(m_floor + 1) +
        " / " + std::to_string(kFloors);
    std::string objective;
    if (progress.bossDefeated)
        objective = lang::Get("dungeon.objective_done");
    else if (m_floor == 3 && progress.gateOpen)
        objective = lang::Get("dungeon.objective_boss");
    else if (m_floor == 3)
        objective = lang::Get(progress.LowerFloorsCleared()
                                  ? "dungeon.objective_gate"
                                  : "dungeon.objective_gate_sealed");
    else if (FloorHasLivingEnemies(m_floor))
        objective = lang::Get("dungeon.objective_floor");
    else
        objective = lang::Get("dungeon.objective_up");
    ui::theme::DrawTextCentered(font, title.c_str(), sw * 0.5f, 10.0f, 26.0f,
                                ui::theme::kGoldBright);
    ui::theme::DrawTextCentered(font, objective.c_str(), sw * 0.5f, 44.0f, 19.0f,
                                ui::theme::kBone);

    // Pannello sinistro: vita con barra, turno, passi, azione, furtivita'.
    panel({ 16.0f, 92.0f, 300.0f, 128.0f });
    if (player) {
        const core::Character& sheet = player->GetCharacter();
        const int hp = std::max(0, sheet.vitals.currentHP);
        const int maxHp = std::max(1, sheet.MaxHP());
        const std::string hpText = lang::Get("dungeon.hud_hp") +
            std::to_string(hp) + " / " + std::to_string(maxHp);
        ui::theme::DrawTextCentered(font, hpText.c_str(), 166.0f, 102.0f, 19.0f,
                                    ui::theme::kBone);
        const Rectangle bar = { 36.0f, 130.0f, 260.0f, 18.0f };
        DrawRectangleRounded(bar, 0.25f, 6, Color{ 40, 26, 26, 255 });
        const float frac = std::clamp(static_cast<float>(hp) / maxHp, 0.0f, 1.0f);
        if (frac > 0.0f)
            DrawRectangleRounded({ bar.x, bar.y, bar.width * frac, bar.height },
                                 0.25f, 6,
                                 frac > 0.35f ? Color{ 150, 40, 44, 255 }
                                              : Color{ 230, 90, 60, 255 });
        DrawRectangleRoundedLines(bar, 0.25f, 6, ui::theme::kGoldDim);
    }
    const bool playerTurn = m_turnPhase == TurnPhase::PlayerTurn;
    const std::string turnLabel = !playerTurn
        ? lang::Get("dungeon.turn_enemies")
        : CombatActive()
            ? (lang::Get("dungeon.turn_player") + std::to_string(m_movesLeft) +
               lang::Get("dungeon.turn_action") +
               lang::Get(m_hasAction ? "dungeon.action_ready"
                                     : "dungeon.action_used"))
            : lang::Get("dungeon.explore");
    ui::theme::DrawTextCentered(font, turnLabel.c_str(), 166.0f, 158.0f, 17.0f,
        playerTurn ? Color{ 140, 235, 140, 255 } : Color{ 240, 120, 110, 255 });
    if (m_stealth)
        ui::theme::DrawTextCentered(font, lang::Get("dungeon.hud_stealth").c_str(),
                                    166.0f, 184.0f, 17.0f,
                                    Color{ 150, 200, 255, 255 });

    // Log ultimi eventi in basso a sinistra: dadi, danni, prove.
    if (!m_log.empty()) {
        const float logH = 26.0f + static_cast<float>(m_log.size()) * 22.0f;
        panel({ 16.0f, sh - 140.0f - logH, 560.0f, logH });
        float y = sh - 140.0f - logH + 12.0f;
        for (const std::string& line : m_log) {
            ui::theme::DrawTextCentered(font, line.c_str(), 296.0f, y, 16.0f,
                                        Color{ 255, 215, 130, 255 });
            y += 22.0f;
        }
    }

    // Prompt contestuale: piastra con doppio outline dorato, come i
    // pannelli personaggio/inventario di lordcambion (niente barra nera
    // piatta): ombra, fondo ferro, outline esterno spesso, outline
    // interno sottile e rombi d'angolo.
    auto plaque = [](Rectangle r, Color outer, Color inner, Color fill) {
        DrawRectangleRec({ r.x + 5.0f, r.y + 6.0f, r.width, r.height },
                         Fade(BLACK, 0.55f));
        DrawRectangleGradientV(static_cast<int>(r.x), static_cast<int>(r.y),
                               static_cast<int>(r.width),
                               static_cast<int>(r.height), fill,
                               Color{ 18, 13, 14, 242 });
        DrawRectangleLinesEx(r, 3.0f, outer);
        DrawRectangleLinesEx({ r.x + 5.0f, r.y + 5.0f, r.width - 10.0f,
                               r.height - 10.0f }, 1.0f, inner);
        for (const float cx : { r.x, r.x + r.width })
            for (const float cy : { r.y, r.y + r.height })
                DrawPoly({ cx, cy }, 4, 5.0f, 45.0f, outer);
    };
    const std::string prompt = CurrentPrompt();
    if (!prompt.empty()) {
        const Rectangle box = { sw * 0.5f - 230.0f, sh - 130.0f, 460.0f, 40.0f };
        plaque(box, ui::theme::kGoldDim, Fade(ui::theme::kGold, 0.45f),
               Color{ 42, 30, 24, 242 });
        ui::theme::DrawTextCentered(font, prompt.c_str(), sw * 0.5f, sh - 120.0f,
                                    20.0f, ui::theme::kGoldBright);
    }

    // Box-menu sul player: cornice gialla come la box dei nemici,
    // fondo scuro trasparente, opzioni testuali. Niente menu in basso.
    {
        const auto options = PlayerMenuOptions();
        if (!options.empty()) {
            const Vector2 mouse = GetMousePosition();
            const Rectangle box = { options.front().rect.x - 6.0f,
                                    options.front().rect.y - 6.0f,
                                    options.front().rect.width + 12.0f,
                                    options.back().rect.y + options.back().rect.height -
                                        options.front().rect.y + 12.0f };
            DrawRectangleRec(box, Color{ 14, 12, 14, 225 });
            DrawRectangleLinesEx(box, 2.0f, YELLOW);
            for (const ActionButton& b : options) {
                const bool hover = b.enabled &&
                    CheckCollisionPointRec(mouse, b.rect);
                const bool active = b.id == 2 && m_stealth;
                if (hover || active)
                    DrawRectangleLinesEx(b.rect, 1.5f, YELLOW);
                ui::theme::DrawTextCentered(
                    font, b.label.c_str(),
                    b.rect.x + b.rect.width * 0.5f, b.rect.y + 8.0f, 18.0f,
                    !b.enabled ? Color{ 122, 114, 104, 255 }
                    : hover || active ? ui::theme::kGoldBright
                                      : ui::theme::kBone);
            }
        }
    }

    // Box-menu sul nemico: stessa cornice gialla della box player.
    {
        const auto options = EnemyMenuOptions();
        if (!options.empty()) {
            const Vector2 mouse = GetMousePosition();
            const Rectangle box = { options.front().rect.x - 6.0f,
                                    options.front().rect.y - 6.0f,
                                    options.front().rect.width + 12.0f,
                                    options.back().rect.y + options.back().rect.height -
                                        options.front().rect.y + 12.0f };
            DrawRectangleRec(box, Color{ 14, 12, 14, 225 });
            DrawRectangleLinesEx(box, 2.0f, YELLOW);
            for (const ActionButton& b : options) {
                const bool hover = b.enabled &&
                    CheckCollisionPointRec(mouse, b.rect);
                if (hover) DrawRectangleLinesEx(b.rect, 1.5f, YELLOW);
                ui::theme::DrawTextCentered(
                    font, b.label.c_str(),
                    b.rect.x + b.rect.width * 0.5f, b.rect.y + 8.0f, 18.0f,
                    b.id == 0 ? ui::theme::kGoldBright
                    : !b.enabled ? Color{ 122, 114, 104, 255 }
                    : hover ? ui::theme::kGoldBright : ui::theme::kBone);
            }
        }
    }

    if (Camera3DController* camera = m_game->GetCamera()) {
        const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());
        for (DungeonEnemy& e : m_enemies) {
            if (e.floor != m_floor || !e.mob || !e.mob->IsAlive()) continue;
            e.mob->SetHovered(GetRayCollisionBox(ray, e.mob->GetBounds()).hit);
            e.mob->RenderOverlay(camera->GetCamera());
        }
    }
}

void DungeonState::HandleInput() {
    // Inventario anche nella torre: si chiude tornando qui, stato sospeso.
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Inventory)) {
        m_game->OpenOverlayState(std::make_unique<InventoryState>(m_game));
        return;
    }
    // ESC apre la pausa (Game::HandleInput) e non fa uscire:
    // da qui si esce solo dal portone al piano terra (InteractNearby).
    if (IsKeyPressed(KEY_C)) { TryStealth(); return; }
    if (m_turnPhase != TurnPhase::PlayerTurn) {
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
            for (const ActionButton& b : PlayerMenuOptions())
                if (b.id == 3 && b.enabled &&
                    CheckCollisionPointRec(GetMousePosition(), b.rect)) {
                    m_playerMenuOpen = false;
                    m_game->OpenOverlayState(std::make_unique<InventoryState>(m_game));
                    return;
                }
            if (m_enemyMenuMob) { // menu nemico: Attacca spento, fuori chiude
                for (const ActionButton& b : EnemyMenuOptions())
                    if (CheckCollisionPointRec(GetMousePosition(), b.rect))
                        return;
                m_enemyMenuMob = nullptr;
                return;
            }
            if (Camera3DController* cam = m_game->GetCamera()) {
                Player* pl = m_game->GetPlayer();
                const Ray r = GetMouseRay(GetMousePosition(), cam->GetCamera());
                for (DungeonEnemy& e : m_enemies) {
                    if (e.floor != m_floor || !e.mob || !e.mob->IsAttackable())
                        continue;
                    if (GetRayCollisionBox(r, e.mob->GetBounds()).hit) {
                        m_enemyMenuMob = e.mob.get();
                        m_playerMenuOpen = false;
                        return;
                    }
                }
                if (pl) {
                    const Vector3 pp = pl->GetPosition();
                    const BoundingBox box = { { pp.x - 0.4f, 0.0f, pp.z - 0.4f },
                                              { pp.x + 0.4f, 1.8f, pp.z + 0.4f } };
                    if (GetRayCollisionBox(r, box).hit)
                        m_playerMenuOpen = !m_playerMenuOpen;
                    else
                        m_playerMenuOpen = false;
                }
            }
        }
        return;
    }
    if (IsKeyPressed(KEY_SPACE) && CombatActive()) { BeginEnemyTurn(); return; }
    if (IsKeyPressed(KEY_E)) { InteractNearby(); return; }
    if (!IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;
    if (m_enemyMenuMob) {
        for (const ActionButton& b : EnemyMenuOptions()) {
            if (!CheckCollisionPointRec(GetMousePosition(), b.rect)) continue;
            if (b.id != 7) return; // intestazione: menu resta aperto
            if (!b.enabled) return; // Attacca spento: menu resta aperto
            Mob* target = m_enemyMenuMob;
            m_enemyMenuMob = nullptr;
            AttackMob(target); // avvicinamento esistente se lontano
            return;
        }
        m_enemyMenuMob = nullptr; // clic fuori: chiudi senza attaccare
        return;
    }
    if (m_playerMenuOpen) {
        for (const ActionButton& b : PlayerMenuOptions()) {
            if (!CheckCollisionPointRec(GetMousePosition(), b.rect)) continue;
            if (!b.enabled) return; // voce spenta: menu resta aperto
            m_playerMenuOpen = false;
            switch (b.id) {
                case 1: InteractNearby(); break;
                case 2: TryStealth(); break;
                case 3: m_game->OpenOverlayState(std::make_unique<InventoryState>(m_game)); break;
                case 4: BeginEnemyTurn(); break;
                case 5: InteractNearby(); break; // esci dal portone
                case 6: UndoMoves(); break;
            }
            return;
        }
        m_playerMenuOpen = false; // clic fuori: chiudi senza muoverti
        return;
    }
    Camera3DController* camera = m_game->GetCamera();
    if (!camera) return;
    const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());
    if (Player* pl = m_game->GetPlayer()) {
        const Vector3 pp = pl->GetPosition();
        const BoundingBox box = { { pp.x - 0.4f, 0.0f, pp.z - 0.4f },
                                  { pp.x + 0.4f, 1.8f, pp.z + 0.4f } };
        if (GetRayCollisionBox(ray, box).hit) {
            m_playerMenuOpen = true;
            m_enemyMenuMob = nullptr;
            return;
        }
    }
    for (DungeonEnemy& e : m_enemies) {
        if (e.floor != m_floor || !e.mob || !e.mob->IsAttackable()) continue;
        if (GetRayCollisionBox(ray, e.mob->GetBounds()).hit) {
            m_enemyMenuMob = e.mob.get(); // menu con tastino Attacca
            m_playerMenuOpen = false;
            return;
        }
    }
    if (std::fabs(ray.direction.y) <= 0.0001f) return;
    const float floorDist = -ray.position.y / ray.direction.y;
    if (floorDist <= 0.0f) return;
    const float hitX = ray.position.x + ray.direction.x * floorDist;
    const float hitZ = ray.position.z + ray.direction.z * floorDist;
    // Clic sulle scale (tutta la striscia dei gradini): cammina li' e
    // sali/scendi da solo. Prima il clic sui gradini non faceva niente.
    if (m_floor < 3 && ClickOnStair(m_floor, kUpSide[static_cast<std::size_t>(m_floor)], hitX, hitZ)) {
        StartStairTravel(true);
        return;
    }
    if (m_floor > 0 && ClickOnStair(m_floor, kDownSide[static_cast<std::size_t>(m_floor)], hitX, hitZ)) {
        StartStairTravel(false);
        return;
    }
    // Clic su saracinesca/loot/uscita vicino: interagisci.
    Player* player = m_game->GetPlayer();
    if (player) {
        const int maxCell = kMaxCell[static_cast<std::size_t>(m_floor)];
        std::array<Vector2, 8> spots = {{
            { 0.0f, static_cast<float>(maxCell) },
            { kGateX, 0.0f }, { -4.0f, 5.0f }, { -4.0f, -4.0f },
            { 4.0f, 4.0f }, { 4.0f, -3.0f }, { 4.0f, 3.0f }, { 0.0f, 0.0f }
        }};
        for (const Vector2 spot : spots) {
            const float clickDx = hitX - spot.x, clickDz = hitZ - spot.y;
            const Vector3 p = player->GetPosition();
            const float playerDx = p.x - spot.x, playerDz = p.z - spot.y;
            if (clickDx * clickDx + clickDz * clickDz < 2.25f &&
                playerDx * playerDx + playerDz * playerDz < 6.25f) {
                InteractNearby();
                return;
            }
        }
    }
    m_pendingTarget = nullptr;
    m_pendingStair = 0; // clic altrove: niente piu' scale
    SetMoveTarget(hitX, hitZ);
}

void DungeonState::RenderDungeon(Game* game, Ray hoverRay) {
    if (!game) return;
    LoadPropModels(game);
    LoadKitModels(game);
    const dungeon::TowerId tower = game->GetActiveDungeonTower();
    const int floor = std::clamp(g_currentFloor, 0, kFloors - 1);
    const core::DungeonProgress& progress = game->GetDungeonProgress(tower);
    const Color accent = game->DungeonTowerColor(tower);
    const float half = kHalf[static_cast<std::size_t>(floor)];
    const int maxCell = kMaxCell[static_cast<std::size_t>(floor)];

    // Palette calda per piano, mai blu: pietra, pietra scura, pavimento.
    struct Palette { Color wall, wallDark, floorA, floorB, carpet; };
    constexpr std::array<Palette, kFloors> kPalettes = {{
        { { 128, 116, 100, 255 }, { 92, 82, 68, 255 }, { 84, 76, 66, 255 }, { 96, 87, 74, 255 }, { 110, 36, 40, 255 } },
        { { 118, 112, 92, 255 },  { 84, 80, 62, 255 }, { 74, 78, 62, 255 }, { 86, 90, 72, 255 }, { 92, 44, 96, 255 } },
        { { 124, 108, 104, 255 }, { 90, 76, 74, 255 }, { 80, 68, 70, 255 }, { 92, 79, 80, 255 }, { 70, 60, 110, 255 } },
        { { 116, 100, 92, 255 },  { 82, 68, 62, 255 }, { 72, 60, 58, 255 }, { 84, 70, 66, 255 }, { 128, 28, 36, 255 } },
    }};
    const Palette& pal = kPalettes[static_cast<std::size_t>(floor)];
    const Color mortar{ 62, 55, 47, 255 };
    const Color wood{ 105, 68, 38, 255 };
    const Color woodDark{ 82, 52, 28, 255 };
    const Color iron{ 42, 42, 48, 255 };

    // Pavimento a scacchiera con bordo e tappeto centrale nord-sud.
    for (int cz = -maxCell; cz <= maxCell; ++cz) {
        for (int cx = -maxCell; cx <= maxCell; ++cx) {
            // Apertura vera sopra la scala che scende: niente piastrelle
            // a coprire i gradini sotto quota pavimento.
            if (floor > 0 &&
                cx == kDownSide[static_cast<std::size_t>(floor)] * maxCell &&
                cz <= 3)
                continue;
            const bool border = std::abs(cx) == maxCell || std::abs(cz) == maxCell;
            Color c = border ? pal.wallDark
                             : (((cx + cz) & 1) ? pal.floorA : pal.floorB);
            if (cx == 0 && floor < 3) c = pal.carpet;
            if (floor == 3 && cz == 0 && cx > 1) c = pal.carpet;
            Box(game, static_cast<float>(cx), -0.25f, static_cast<float>(cz),
                1.0f, 0.5f, 1.0f, c);
        }
    }

    // Muri: UNA struttura continua per lato, niente segmenti affiancati.
    // Corpo unico con spessore vero, zoccolo, cornice superiore e corsi di
    // mattoni allineati su tutta la lunghezza (giunti verticali sfalsati
    // corso per corso, senza salti). Pilastri agli angoli coprono le
    // giunzioni tra un lato e l'altro.
    auto brickCourses = [&](int side) {
        // side: 0 nord (-Z), 1 est (+X), 2 ovest (-X). Faccia interna.
        const float len = 2.0f * half;
        for (int course = 0; course < 7; ++course) {
            const float y = 0.72f + course * 0.42f;
            // Riga di malta orizzontale continua.
            if (side == 0) Box(game, 0.0f, y, -half + 0.42f, len, 0.05f, 0.04f, mortar);
            if (side == 1) Box(game, half - 0.42f, y, 0.0f, 0.04f, 0.05f, len, mortar);
            if (side == 2) Box(game, -half + 0.42f, y, 0.0f, 0.04f, 0.05f, len, mortar);
            // Giunti verticali del corso, sfalsati di mezzo mattone.
            const float offset = (course % 2) ? 0.5f : 0.0f;
            for (float t = -half + 0.5f + offset; t < half - 0.2f; t += 1.0f) {
                if (side == 0) Box(game, t, y + 0.21f, -half + 0.42f, 0.05f, 0.42f, 0.04f, mortar);
                if (side == 1) Box(game, half - 0.42f, y + 0.21f, t, 0.04f, 0.42f, 0.05f, mortar);
                if (side == 2) Box(game, -half + 0.42f, y + 0.21f, t, 0.04f, 0.42f, 0.05f, mortar);
            }
        }
    };
    auto fullWall = [&](int side) {
        const float len = 2.0f * half + 0.8f;
        const float cx = side == 1 ? half : (side == 2 ? -half : 0.0f);
        const float cz = side == 0 ? -half : 0.0f;
        const bool alongX = side == 0;
        // Corpo continuo, zoccolo e cornice.
        Box(game, cx, 1.7f, cz, alongX ? len : 0.8f, 3.4f, alongX ? 0.8f : len, pal.wall);
        Box(game, cx, 0.25f, cz, alongX ? len : 1.0f, 0.5f, alongX ? 1.0f : len, pal.wallDark);
        Box(game, cx, 3.55f, cz, alongX ? len + 0.2f : 1.05f, 0.35f,
            alongX ? 1.05f : len + 0.2f, pal.wallDark);
        brickCourses(side);
        // Pilastri che sporgono dalla faccia interna: angoli e terzi.
        for (const float t : { -half + 0.4f, -half / 3.0f, half / 3.0f, half - 0.4f }) {
            if (side == 0) Box(game, t, 1.7f, -half + 0.45f, 0.7f, 3.4f, 0.35f, pal.wallDark);
            if (side == 1) Box(game, half - 0.45f, 1.7f, t, 0.35f, 3.4f, 0.7f, pal.wallDark);
            if (side == 2) Box(game, -half + 0.45f, 1.7f, t, 0.35f, 3.4f, 0.7f, pal.wallDark);
        }
        // Feritoie scure con cornice, coerenti con l'esterno della torre.
        for (const float t : { -half * 0.55f, half * 0.55f }) {
            const Color slit{ 38, 30, 24, 255 };
            if (side == 0) {
                Box(game, t, 2.45f, -half + 0.44f, 0.62f, 1.35f, 0.1f, pal.wallDark);
                Box(game, t, 2.45f, -half + 0.48f, 0.4f, 1.15f, 0.1f, slit);
            }
            if (side == 1) {
                Box(game, half - 0.44f, 2.45f, t, 0.1f, 1.35f, 0.62f, pal.wallDark);
                Box(game, half - 0.48f, 2.45f, t, 0.1f, 1.15f, 0.4f, slit);
            }
            if (side == 2) {
                Box(game, -half + 0.44f, 2.45f, t, 0.1f, 1.35f, 0.62f, pal.wallDark);
                Box(game, -half + 0.48f, 2.45f, t, 0.1f, 1.15f, 0.4f, slit);
            }
        }
    };
    fullWall(0);
    fullWall(1);
    fullWall(2);
    // Pilastri d'angolo pieni: chiudono le giunzioni tra i lati.
    for (const int sx : { -1, 1 }) {
        Box(game, sx * half, 1.85f, -half, 1.1f, 3.7f, 1.1f, pal.wallDark);
        Box(game, sx * half, 3.85f, -half, 1.3f, 0.3f, 1.3f, pal.wall);
    }
    // Stendardo col colore della torre sulla parete nord.
    Box(game, 0.0f, 3.15f, -half + 0.5f, 1.7f, 0.12f, 0.1f, woodDark);
    Box(game, 0.0f, 2.35f, -half + 0.52f, 1.3f, 1.5f, 0.06f, accent);
    Box(game, 0.0f, 1.5f, -half + 0.52f, 0.9f, 0.25f, 0.06f, accent);

    // Parete sud bassa verso camera, ma rifinita: corpo continuo, zoccolo,
    // bordo superiore a cornice e pilastrini. Al piano terra il portone.
    {
        const float len = 2.0f * half + 0.8f;
        Box(game, 0.0f, 0.52f, half, len, 1.05f, 0.8f, pal.wall);
        Box(game, 0.0f, 0.18f, half, len, 0.36f, 1.0f, pal.wallDark);
        Box(game, 0.0f, 1.16f, half, len + 0.15f, 0.22f, 1.05f, pal.wallDark);
        for (const float t : { -half + 0.4f, -half / 2.0f, half / 2.0f, half - 0.4f })
            Box(game, t, 0.62f, half - 0.45f, 0.65f, 1.25f, 0.3f, pal.wallDark);
        if (floor == 0) {
            // Portone interno a due ante, cornice in pietra.
            Box(game, -1.35f, 1.5f, half - 0.1f, 0.5f, 3.0f, 0.7f, pal.wallDark);
            Box(game, 1.35f, 1.5f, half - 0.1f, 0.5f, 3.0f, 0.7f, pal.wallDark);
            Box(game, 0.0f, 3.1f, half - 0.1f, 3.2f, 0.45f, 0.7f, pal.wallDark);
            for (const int side : { -1, 1 }) {
                Box(game, side * 0.58f, 1.45f, half - 0.15f, 1.12f, 2.9f, 0.18f, wood);
                for (const float by : { 0.55f, 1.45f, 2.35f })
                    Box(game, side * 0.58f, by, half - 0.27f, 1.12f, 0.2f, 0.05f, iron);
            }
            Box(game, 0.0f, 0.06f, half - 1.0f, 2.4f, 0.1f, 1.0f, Fade(accent, 0.8f));
        }
    }

    // Scale interne in pietra lungo la parete, proporzionate all'uomo
    // (larghe 1,2 m, alzata 0,20, pedata 0,62): pedata chiara con
    // toro, alzata scura rientrata, giunti sulla pedata, fascia
    // laterale a gradoni bassa con corrimano inclinato su colonnine.
    // Niente piu' blocchi pieni larghi quanto la stanza ne' parapetto
    // muro che copre i gradini alla camera. Solo resa visiva: celle,
    // clic ed E restano quelli di sempre.
    const Color stoneTread{ 140, 130, 114, 255 };
    const Color stoneCore{ 94, 86, 74, 255 };
    const Color stoneCheek{ 124, 114, 98, 255 };
    const Color stoneRiser{ 88, 80, 70, 255 };
    const Color stoneTrim{ 160, 148, 128, 255 };
    auto staircase = [&](int side, bool up) {
        if (side == 0) return;
        const float x = side * (half - 0.88f);          // centro rampa
        const float innerX = x - side * 0.58f;          // lato stanza
        const int steps = 15;
        const float zFirst = 3.45f;                     // primo gradino (sud)
        const float dz = 0.62f;                         // pedata
        const float rise = 0.20f;                       // alzata
        for (int i = 0; i < steps; ++i) {
            const float z = zFirst - i * dz;
            // Quota pedata: sale verso nord, oppure scende sotto il
            // pavimento partendo dal pianerottolo nord.
            const float top = up ? 0.20f + i * rise
                                 : -0.20f - (steps - 1 - i) * rise;
            if (up) {
                // Nucleo portante rientrato, non un blocco pieno.
                Box(game, x, (top - 0.09f) * 0.5f, z, 1.02f, top - 0.09f,
                    0.60f, stoneCore);
                // Pannello incassato sul fianco verso la stanza.
                if (i % 3 == 1 && top > 1.0f) {
                    const float ph = std::min(top - 0.55f, 1.35f);
                    Box(game, innerX - side * 0.085f, ph * 0.5f + 0.12f, z,
                        0.04f, ph, 0.40f, stoneRiser);
                    Box(game, innerX - side * 0.09f, ph + 0.16f, z,
                        0.05f, 0.07f, 0.48f, stoneTrim);
                }
            } else {
                // Parete della fossa sotto i gradini che scendono.
                Box(game, x + side * 0.52f, -1.55f, z, 0.16f, 3.1f, 0.62f,
                    stoneRiser);
                Box(game, innerX + side * 0.04f, -1.55f, z, 0.14f, 3.1f,
                    0.62f, stoneCore);
            }
            // Pedata con toro sporgente e giunti tra lastre.
            Box(game, x, top - 0.045f, z, 1.24f, 0.09f, 0.68f, stoneTread);
            Box(game, x, top - 0.07f, z + 0.32f, 1.24f, 0.05f, 0.07f,
                stoneTrim);
            for (const float jx : { -0.31f, 0.31f })
                Box(game, x + jx, top + 0.004f, z, 0.025f, 0.01f, 0.56f,
                    mortar);
            // Alzata scura rientrata: contrasto tra un gradino e l'altro.
            Box(game, x, top - 0.14f, z + 0.29f, 1.10f, 0.18f, 0.04f,
                stoneRiser);
            // Fascia laterale a gradoni, bassa: segue i gradini senza
            // coprirli, con cappello chiaro.
            const float cheekTop = up ? top + 0.13f : 0.30f;
            const float cheekBase = up ? 0.0f : -0.05f;
            Box(game, innerX, (cheekTop + cheekBase) * 0.5f, z, 0.16f,
                cheekTop - cheekBase, 0.64f, stoneCheek);
            if (up)
                for (const float cy : { 0.6f, 1.2f, 1.8f, 2.4f })
                    if (cheekTop > cy + 0.25f)
                        Box(game, innerX - side * 0.085f, cy, z, 0.02f,
                            0.035f, 0.62f, mortar);
            Box(game, innerX, cheekTop + 0.03f, z, 0.21f, 0.06f, 0.68f,
                stoneTrim);
        }
        // Colonnine e corrimano inclinato sul lato stanza.
        const float railAngle = std::atan2(3.0f * rise, 3.0f * dz) * RAD2DEG;
        for (int i = 0; i < steps; i += 3) {
            const float z = zFirst - i * dz;
            const float top = up ? 0.20f + i * rise
                                 : -0.20f - (steps - 1 - i) * rise;
            const float base = up ? top + 0.16f : 0.36f;
            const float postTop = up ? top + 0.78f : 0.92f - i * 0.045f;
            Box(game, innerX, (base + postTop) * 0.5f, z, 0.10f,
                postTop - base, 0.10f, stoneCore);
            Box(game, innerX, postTop + 0.035f, z, 0.15f, 0.07f, 0.15f,
                stoneTrim);
            if (i + 3 < steps) {
                const float zMid = z - 1.5f * dz;
                const float yMid = up ? top + 1.5f * rise + 0.82f
                                      : 0.96f - (i + 1.5f) * 0.045f;
                const float len = std::sqrt(9.0f * dz * dz +
                                            9.0f * rise * rise) + 0.12f;
                RotBoxX(game, innerX, yMid, zMid, 0.11f, 0.08f, len,
                        up ? railAngle : -4.2f, woodDark);
            }
        }
        // Pilastrino di partenza con finiale, ai piedi della rampa.
        {
            const float baseY = up ? 0.0f : 0.0f;
            Box(game, innerX, baseY + 0.48f, zFirst + 0.42f, 0.24f, 0.96f,
                0.24f, stoneCore);
            Box(game, innerX, baseY + 1.0f, zFirst + 0.42f, 0.32f, 0.09f,
                0.32f, stoneTrim);
            RotBoxX(game, innerX, baseY + 1.16f, zFirst + 0.42f, 0.20f,
                    0.20f, 0.20f, 45.0f, stoneTrim);
            Box(game, innerX - side * 0.13f, baseY + 0.62f, zFirst + 0.42f,
                0.03f, 0.22f, 0.12f, accent);
        }
        if (up) {
            // Pianerottolo nord e arco d'ingresso sobrio.
            const float zLand = zFirst - steps * dz - 0.25f;
            Box(game, x, 1.48f, zLand, 1.24f, 2.96f, 0.75f, stoneCore);
            Box(game, x, 3.0f, zLand, 1.30f, 0.10f, 0.82f, stoneTread);
            for (const float px : { x - 0.62f, x + 0.62f })
                Box(game, px, 1.75f, zLand - 0.42f, 0.24f, 3.5f, 0.30f,
                    stoneCore);
            Box(game, x, 3.42f, zLand - 0.42f, 1.55f, 0.34f, 0.34f,
                stoneTrim);
            Box(game, x, 3.18f, zLand - 0.42f, 0.30f, 0.28f, 0.38f, accent);
        } else {
            // Fondo buio della fossa e soglia del pianerottolo nord.
            Box(game, x, -3.05f, zFirst - steps * dz * 0.5f, 1.24f, 0.15f,
                steps * dz + 0.6f, Color{ 16, 14, 18, 255 });
            const float zLand = zFirst - steps * dz - 0.25f;
            Box(game, x, -0.05f, zLand, 1.30f, 0.10f, 0.82f, stoneTread);
            Box(game, x, 0.03f, zLand + 0.38f, 1.30f, 0.05f, 0.07f,
                stoneTrim);
        }
    };
    staircase(kUpSide[static_cast<std::size_t>(floor)], true);
    staircase(kDownSide[static_cast<std::size_t>(floor)], false);

    // Cima: parete divisoria continua + vera saracinesca. Niente pannelli
    // laterali del vecchio modello: solo sbarre verticali, traversi e punte
    // in basso, che scorrono in guide incassate nei pilastri fermi.
    if (floor == 3) {
        for (const int sz : { -1, 1 }) {
            const float segLen = half - 1.7f;
            const float cz = sz * (1.7f + segLen * 0.5f);
            Box(game, kGateX, 1.7f, cz, 0.7f, 3.4f, segLen, pal.wall);
            Box(game, kGateX, 0.25f, cz, 0.9f, 0.5f, segLen, pal.wallDark);
            Box(game, kGateX, 3.55f, cz, 0.95f, 0.35f, segLen, pal.wallDark);
            // Pilastro con guida incassata: resta fermo, si muove la grata.
            Box(game, kGateX, 1.85f, sz * 1.7f, 0.95f, 3.7f, 0.75f, pal.wallDark);
            Box(game, kGateX, 1.85f, sz * 1.42f, 0.5f, 3.7f, 0.18f, mortar);
            Box(game, kGateX, 3.85f, sz * 1.7f, 1.1f, 0.3f, 0.9f, pal.wall);
        }
        Box(game, kGateX, 3.45f, 0.0f, 0.85f, 0.5f, 4.2f, pal.wallDark); // architrave
        float lift = progress.gateOpen ? 1.0f : 0.0f;
        if (g_gateAnimT >= 0.0f && g_gateAnimTower == tower) lift = g_gateAnimT;
        const float ease = lift * lift * (3.0f - 2.0f * lift);
        const float raise = ease * 2.55f;
        // Sbarre verticali con punte in basso.
        for (int i = 0; i < 9; ++i) {
            const float z = -1.4f + i * 0.35f;
            Box(game, kGateX, raise + 1.62f, z, 0.1f, 2.9f, 0.1f, iron);
            DrawModelEx(LitCube(game), { kGateX, raise + 0.12f, z },
                        { 1.0f, 0.0f, 0.0f }, 45.0f, { 0.11f, 0.3f, 0.11f }, iron);
        }
        // Traversi orizzontali con borchie.
        for (const float y : { 0.55f, 1.6f, 2.65f }) {
            Box(game, kGateX, raise + y, 0.0f, 0.14f, 0.18f, 3.1f, iron);
            for (int i = 0; i < 5; ++i)
                Box(game, kGateX - 0.1f, raise + y, -1.2f + i * 0.6f,
                    0.06f, 0.1f, 0.1f, Color{ 150, 145, 138, 255 });
        }
        if (!progress.gateOpen && g_gateAnimT < 0.0f)
            DrawSphere({ kGateX - 0.7f, 1.9f, 0.0f }, 0.2f,
                       progress.LowerFloorsCleared() ? Color{ 120, 235, 140, 255 }
                                                     : Color{ 235, 80, 80, 255 });
    }

    // Zona per usare le scale: contorno dorato sottile e pulsante sul
    // pavimento, con velo appena accennato. Niente lastre gialle piene.
    {
        const float pulse = 0.55f + 0.35f * std::sin(static_cast<float>(GetTime()) * 4.0f);
        const Color gold = Fade(Color{ 232, 190, 96, 255 }, pulse);
        const Color veil = Fade(Color{ 232, 190, 96, 255 }, 0.07f);
        auto drawZone = [&](int side, bool up) {
            if (side == 0) return;
            // Solo la casella davanti alla scala: 0,92 x 0,92, una fila,
            // piu' stretta della rampa (1,24). Niente piattaforma grande.
            const Vector2 front = StairFrontCell(floor, side, up);
            const float x0 = front.x - 0.46f;
            const float x1 = front.x + 0.46f;
            const float z0 = front.y - 0.46f;
            const float z1 = front.y + 0.46f;
            const float cx = (x0 + x1) * 0.5f, cz = (z0 + z1) * 0.5f;
            Box(game, cx, 0.025f, cz, x1 - x0, 0.03f, z1 - z0, veil);
            Box(game, cx, 0.045f, z0, x1 - x0, 0.035f, 0.07f, gold);
            Box(game, cx, 0.045f, z1, x1 - x0, 0.035f, 0.07f, gold);
            Box(game, x0, 0.045f, cz, 0.07f, 0.035f, z1 - z0, gold);
            Box(game, x1, 0.045f, cz, 0.07f, 0.035f, z1 - z0, gold);
            // Segni d'angolo a L, come una soglia incisa.
            for (const float px : { x0, x1 })
                for (const float pz : { z0, z1 }) {
                    Box(game, px + (px == x0 ? 0.10f : -0.10f), 0.05f, pz,
                        0.24f, 0.04f, 0.09f, gold);
                    Box(game, px, 0.05f, pz + (pz == z0 ? 0.10f : -0.10f),
                        0.09f, 0.04f, 0.24f, gold);
                }
        };
        if (floor < 3) drawZone(kUpSide[static_cast<std::size_t>(floor)], true);
        if (floor > 0) drawZone(kDownSide[static_cast<std::size_t>(floor)], false);
    }

    // Evidenzia cella sotto il mouse.
    if (std::fabs(hoverRay.direction.y) > 0.0001f) {
        const float d = -hoverRay.position.y / hoverRay.direction.y;
        if (d > 0.0f) {
            const float hx = std::round(hoverRay.position.x + hoverRay.direction.x * d);
            const float hz = std::round(hoverRay.position.z + hoverRay.direction.z * d);
            if (IsWalkable(floor, hx, hz, progress.gateOpen))
                Box(game, hx, 0.04f, hz, 0.92f, 0.05f, 0.92f, Fade(accent, 0.5f));
        }
    }

    // Prop del nostro Dungeon Pack del piano (fallback cubo se manca il GLB).
    for (const Prop& p : kProps) {
        if (p.floor != floor) continue;
        if (p.kind == PropKind::Sword && progress.swordTaken) continue;
        Model* model = g_propModels[static_cast<std::size_t>(p.kind)];
        if (model && model->meshCount > 0) {
            DrawModelEx(*model, { p.x, 0.0f, p.z }, { 0.0f, 1.0f, 0.0f }, p.yaw,
                        { p.scale, p.scale, p.scale }, WHITE);
        } else {
            Box(game, p.x, 0.6f, p.z, 0.8f, 1.2f, 0.8f, pal.wallDark);
        }
        // Fiamma e luce: le disegna il sistema luci (DrawFlames).
    }

    // Trappola del piano rivelata: piastra con spuntoni. Scattata: rotta.
    {
        const unsigned int bit = 1u << floor;
        const bool sprung = (progress.trapsSprungMask & bit) != 0;
        if (sprung || (progress.trapsRevealedMask & bit)) {
            const Vector2 spot = TrapSpots(game, tower)[static_cast<std::size_t>(floor)];
            Box(game, spot.x, 0.04f, spot.y, 0.9f, 0.07f, 0.9f,
                sprung ? Color{ 60, 55, 50, 255 } : Color{ 120, 40, 40, 255 });
            if (!sprung) {
                for (int sx = -1; sx <= 1; ++sx)
                    for (int sz = -1; sz <= 1; ++sz)
                        DrawCylinder({ spot.x + sx * 0.28f, 0.05f, spot.y + sz * 0.28f },
                                     0.02f, 0.07f, 0.30f, 5, Color{ 200, 195, 185, 255 });
            }
        }
    }

    // Decorazioni del kit contro i muri, ben piazzate per piano.
    struct Decor { int floor; KitKind kind; float x, y, z, yaw; };
    constexpr std::array<Decor, 14> kDecor = {{
        { 0, KitKind::Barrel,  5.6f, 0.0f,  5.6f,  0.0f },
        { 0, KitKind::Barrel,  4.7f, 0.0f,  5.7f, 40.0f },
        { 0, KitKind::Crate,   5.6f, 0.0f, -5.6f, 15.0f },
        { 0, KitKind::Shield, -3.0f, 1.3f, -6.35f, 0.0f },
        { 0, KitKind::Sword,   3.0f, 0.5f, -6.35f, 0.0f },
        { 1, KitKind::Barrel,  4.6f, 0.0f,  4.6f,  0.0f },
        { 1, KitKind::Crate,  -4.6f, 0.0f,  4.6f, 25.0f },
        { 1, KitKind::Shield,  3.0f, 1.3f, -5.85f, 0.0f },
        { 2, KitKind::Barrel, -4.6f, 0.0f,  4.6f,  0.0f },
        { 2, KitKind::Crate,  -4.6f, 0.0f, -4.6f, 10.0f },
        { 2, KitKind::Shield, -3.0f, 1.3f, -5.35f, 0.0f },
        { 2, KitKind::Sword,   3.0f, 0.5f, -5.35f, 0.0f },
        { 3, KitKind::Barrel, -4.1f, 0.0f,  4.1f,  0.0f },
        { 3, KitKind::Crate,  -4.1f, 0.0f, -4.1f, 20.0f },
    }};
    for (const Decor& d : kDecor)
        if (d.floor == floor) DrawKit(d.kind, { d.x, d.y, d.z }, d.yaw);
}

std::vector<Vector3> DungeonState::CurrentTorchPositions() {
    std::vector<Vector3> out;
    const int floor = std::clamp(g_currentFloor, 0, kFloors - 1);
    for (const Prop& p : kProps) {
        if (p.floor != floor || p.kind != PropKind::Torch) continue;
        // Base della fiamma dentro la coppa del torch.glb: coppa
        // fino a 1.5 m, fiamma del modello da 1.48 m, scala 1.1.
        // Prima era 1.85 e la fiamma billboard volava sopra il
        // modello, doppia e staccata.
        out.push_back({ p.x, 1.62f, p.z });
    }
    return out;
}

void DungeonState::RenderEnemies(const Camera3D& camera) {
    // Mostri sullo stesso human base del player: posa e colori per
    // nemico, applicati e disegnati uno alla volta (modello condiviso).
    const Ray ray = GetMouseRay(GetMousePosition(), camera);
    for (const DungeonEnemy& e : m_enemies) {
        if (e.floor != m_floor || !e.mob || e.mob->IsDeathFinished()) continue;
        e.mob->Render(camera);
        e.mob->SetSelected(m_enemyMenuMob == e.mob.get());
        e.mob->SetHovered(e.mob->IsAlive() && GetRayCollisionBox(ray, e.mob->GetBounds()).hit);
        e.mob->RenderOutline();
    }
    // Stessa box gialla sul player in hover o a menu aperto.
    if (Player* player = m_game->GetPlayer()) {
        const Vector3 pp = player->GetPosition();
        const BoundingBox box = { { pp.x - 0.4f, 0.0f, pp.z - 0.4f },
                                  { pp.x + 0.4f, 1.8f, pp.z + 0.4f } };
        if (m_playerMenuOpen || GetRayCollisionBox(ray, box).hit)
            DrawBoundingBox(box, YELLOW);
    }
}
