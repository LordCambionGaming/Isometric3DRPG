#include "states/ForestEncounterState.h"
#include "states/InventoryState.h"
#include "states/DiceRollState.h"
#include "core/CombatSystem.h"
#include "core/Game.h"
#include "core/KeyBindings.h"
#include "core/Localization.h"
#include "entities/Mob.h"
#include "entities/Player.h"
#include "rendering/Camera3DController.h"
#include "ui/GothicTheme.h"
#include "world/World.h"
#include "world/WorldSeed.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <queue>
#include <raylib.h>
#include <raymath.h>

namespace {

constexpr int kForestGridSizeX = 12;
constexpr int kForestGridSizeZ = 12;
constexpr float kForestGridStep = 1.0f;
constexpr float kForestGridMinX = -6.0f;
constexpr float kForestGridMinZ = -6.0f;
constexpr int kForestCellCount = kForestGridSizeX * kForestGridSizeZ;
constexpr int kPlayerMovesPerTurn = 4;

Vector2 ForestGridPosition(int cellX, int cellZ) {
    return {
        kForestGridMinX + (cellX + 0.5f) * kForestGridStep,
        kForestGridMinZ + (cellZ + 0.5f) * kForestGridStep
    };
}

int ForestCellIndex(int cellX, int cellZ) {
    return cellZ * kForestGridSizeX + cellX;
}

std::pair<int, int> ForestCellForPosition(float x, float z) {
    const int cx = std::clamp(static_cast<int>(std::floor((x - kForestGridMinX) / kForestGridStep)), 0, kForestGridSizeX - 1);
    const int cz = std::clamp(static_cast<int>(std::floor((z - kForestGridMinZ) / kForestGridStep)), 0, kForestGridSizeZ - 1);
    return { cx, cz };
}

// Centro esatto della casella che contiene il punto: nessuno sta
// mai in mezzo a due caselle.
Vector3 SnapToCellCenter(Vector3 pos) {
    const auto [cx, cz] = ForestCellForPosition(pos.x, pos.z);
    const Vector2 center = ForestGridPosition(cx, cz);
    return { center.x, 0.0f, center.y };
}

bool IsForestCellWalkable(int cellX, int cellZ) {
    if (cellX <= 0 || cellX >= kForestGridSizeX - 1) return false;
    if (cellZ <= 0 || cellZ >= kForestGridSizeZ - 1) {
        return cellX >= 5 && cellX <= 6;
    }
    return true;
}

} // namespace

ForestEncounterState::ForestEncounterState(Game* game)
    : GameState(game) {
    m_type = GameStateType::ForestEncounter;
}

void ForestEncounterState::Enter() {
    if (m_entered) {
        // Ripresa da board dadi / inventario / pausa: applica l'esito
        // dell'attacco lanciato, turno e mosse restano.
        ProcessAttackOutcome();
        return;
    }
    m_entered = true;
    m_playerMenuOpen = false;
    m_enemyMenuMob = nullptr;
    m_attackMob = nullptr;
    m_enemyPath.clear();
    m_enemyPathIndex = 0;
    m_enemyPhase = 0;
    // Player e mob agganciati al centro della loro casella.
    if (Player* player = m_game->GetPlayer())
        player->StopMovement(SnapToCellCenter(player->GetPosition()));
    for (auto& mob : m_game->GetForestEncounterMobs())
        if (mob) mob->SetPosition(SnapToCellCenter(mob->GetPosition()));
    m_path.clear();
    m_pathIndex = 0;
    m_moving = false;
    m_turnPhase = TurnPhase::PlayerTurn;
    m_movesLeft = kPlayerMovesPerTurn;
    m_hasAction = true;
    m_activeEnemyIndex = 0;
    m_enemyStepTimer = 0.0f;
    m_statusText = lang::Get("forest.start");
    m_statusTimer = 3.5f;
}

void ForestEncounterState::Exit() {}

bool ForestEncounterState::HasLivingEnemies() const {
    for (const auto& mob : m_game->GetForestEncounterMobs()) {
        if (mob && mob->IsAlive()) return true;
    }
    return false;
}

Mob* ForestEncounterState::NearestLivingEnemy() const {
    Player* player = m_game->GetPlayer();
    if (!player) return nullptr;
    const Vector3 pPos = player->GetPosition();
    Mob* nearest = nullptr;
    float bestDist = 1e30f;
    for (const auto& mob : m_game->GetForestEncounterMobs()) {
        if (!mob || !mob->IsAlive()) continue;
        const float d = Vector3Distance(pPos, mob->GetPosition());
        if (d < bestDist) {
            bestDist = d;
            nearest = mob.get();
        }
    }
    return nearest;
}

void ForestEncounterState::BeginPlayerTurn() {
    m_playerMenuOpen = false;
    m_enemyMenuMob = nullptr;
    m_turnPhase = TurnPhase::PlayerTurn;
    m_movesLeft = kPlayerMovesPerTurn;
    m_hasAction = true;
    m_pendingTarget = nullptr;
    m_statusText = lang::Get(HasLivingEnemies() ? "forest.player_turn" : "forest.clear");
    m_statusTimer = 2.5f;
}

void ForestEncounterState::BeginEnemyTurn() {
    if (!HasLivingEnemies()) {
        BeginPlayerTurn();
        return;
    }
    m_path.clear();
    m_pathIndex = 0;
    m_moving = false;
    m_pendingTarget = nullptr;
    m_playerMenuOpen = false;
    m_enemyMenuMob = nullptr;
    m_turnPhase = TurnPhase::EnemyTurn;
    m_activeEnemyIndex = 0;
    m_enemyStepTimer = 0.45f;
    m_enemyPath.clear();
    m_enemyPathIndex = 0;
    m_enemyPhase = 0;
    m_statusText = lang::Get("forest.enemy_turn");
    m_statusTimer = 2.0f;
}

void ForestEncounterState::SetMoveTarget(float x, float z) {
    if (m_turnPhase != TurnPhase::PlayerTurn) {
        // Turno nemici: click apre comunque le box (inventario, nome/HP),
        // Attacca e Fine turno restano spenti nelle opzioni.
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
            Camera3DController* cam = m_game->GetCamera();
            if (cam) {
                const Ray r = GetMouseRay(GetMousePosition(), cam->GetCamera());
                for (auto& mob : m_game->GetForestEncounterMobs()) {
                    if (!mob || !mob->IsAttackable()) continue;
                    if (GetRayCollisionBox(r, mob->GetBounds()).hit) {
                        m_enemyMenuMob = mob.get();
                        m_playerMenuOpen = false;
                        return;
                    }
                }
                if (Player* pl = m_game->GetPlayer()) {
                    const Vector3 pp = pl->GetPosition();
                    const BoundingBox box = { { pp.x - 0.4f, 0.0f, pp.z - 0.4f },
                                              { pp.x + 0.4f, 1.8f, pp.z + 0.4f } };
                    if (GetRayCollisionBox(r, box).hit) {
                        m_playerMenuOpen = !m_playerMenuOpen;
                        m_enemyMenuMob = nullptr;
                        return;
                    }
                }
            }
            // Click sulle voci inventario / fuori: gestiti sotto.
            if (m_playerMenuOpen || m_enemyMenuMob) {
                for (const ActionButton& b : PlayerMenuOptions())
                    if (b.id == 3 && b.enabled &&
                        CheckCollisionPointRec(GetMousePosition(), b.rect)) {
                        m_playerMenuOpen = false;
                        m_game->OpenOverlayState(
                            std::make_unique<InventoryState>(m_game));
                        return;
                    }
                for (const ActionButton& b : EnemyMenuOptions())
                    if (CheckCollisionPointRec(GetMousePosition(), b.rect))
                        return;
                m_playerMenuOpen = false;
                m_enemyMenuMob = nullptr;
            }
        }
        return;
    }
    if (HasLivingEnemies() && m_movesLeft <= 0) {
        m_statusText = lang::Get("forest.no_moves");
        m_statusTimer = 2.0f;
        return;
    }

    Player* player = m_game->GetPlayer();
    if (!player) return;

    const auto [startX, startZ] = ForestCellForPosition(player->GetPosition().x, player->GetPosition().z);
    const auto [targetX, targetZ] = ForestCellForPosition(x, z);
    if (!IsForestCellWalkable(targetX, targetZ)) return;
    if (HasLivingEnemies() && targetZ >= kForestGridSizeZ - 1) {
        // Uscita sud = fuggire indietro: chiusa finche' c'e' chi
        // combatte. Avanti (nord) o combatti, non si rifiuta.
        m_statusText = lang::Get("forest.no_flee");
        m_statusTimer = 2.5f;
        return;
    }

    std::array<int, kForestCellCount> parents;
    parents.fill(-1);
    std::queue<int> open;
    const int startIdx = ForestCellIndex(startX, startZ);
    const int targetIdx = ForestCellIndex(targetX, targetZ);
    parents[static_cast<std::size_t>(startIdx)] = startIdx;
    open.push(startIdx);

    constexpr int dirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    while (!open.empty() && parents[static_cast<std::size_t>(targetIdx)] < 0) {
        const int cur = open.front();
        open.pop();
        const int cx = cur % kForestGridSizeX;
        const int cz = cur / kForestGridSizeX;
        for (const auto& d : dirs) {
            const int nx = cx + d[0];
            const int nz = cz + d[1];
            if (nx < 0 || nx >= kForestGridSizeX || nz < 0 || nz >= kForestGridSizeZ) continue;
            if (!IsForestCellWalkable(nx, nz)) continue;
            // I mob vivi occupano la loro casella: non ci si passa sopra.
            bool occupied = false;
            for (const auto& mob : m_game->GetForestEncounterMobs()) {
                if (!mob || !mob->IsAlive()) continue;
                const auto [mx, mz] = ForestCellForPosition(
                    mob->GetPosition().x, mob->GetPosition().z);
                if (mx == nx && mz == nz) { occupied = true; break; }
            }
            if (occupied) continue;
            const int nIdx = ForestCellIndex(nx, nz);
            if (parents[static_cast<std::size_t>(nIdx)] >= 0) continue;
            parents[static_cast<std::size_t>(nIdx)] = cur;
            open.push(nIdx);
        }
    }
    if (parents[static_cast<std::size_t>(targetIdx)] < 0) return;

    std::vector<int> reversedPath;
    for (int cur = targetIdx; cur != startIdx; cur = parents[static_cast<std::size_t>(cur)]) {
        reversedPath.push_back(cur);
    }
    std::reverse(reversedPath.begin(), reversedPath.end());

    if (HasLivingEnemies() && static_cast<int>(reversedPath.size()) > m_movesLeft) {
        reversedPath.resize(static_cast<std::size_t>(m_movesLeft));
    }

    m_path.clear();
    m_path.reserve(reversedPath.size());
    for (const int cell : reversedPath) {
        const Vector2 pos = ForestGridPosition(cell % kForestGridSizeX, cell / kForestGridSizeX);
        m_path.push_back({ pos.x, 0.0f, pos.y });
    }
    m_pathIndex = 0;
    m_moving = !m_path.empty();
    if (!m_moving) player->MoveBy({}, GetFrameTime());
}

void ForestEncounterState::AttackMob(Mob* mob) {
    if (m_turnPhase != TurnPhase::PlayerTurn || !m_hasAction) return;
    Player* player = m_game->GetPlayer();
    if (!player || !mob || !mob->IsAttackable()) return;

    const core::Character& ch = player->GetCharacter();
    const core::WeaponDef weapon = ch.ActiveWeapon();
    const float dist = Vector3Distance(player->GetPosition(), mob->GetPosition());
    if (dist > weapon.range + 0.6f) {
        // Avvicinati alla casella libera piu' vicina al nemico, poi
        // attacca all'arrivo se sei in gittata (come nel dungeon).
        if (m_movesLeft > 0) {
            m_pendingTarget = mob;
            const auto [mx, mz] = ForestCellForPosition(
                mob->GetPosition().x, mob->GetPosition().z);
            float bestDist = 1e30f;
            Vector2 bestCell{ player->GetPosition().x, player->GetPosition().z };
            constexpr int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
            for (const auto& d : dirs) {
                const int cx = mx + d[0], cz = mz + d[1];
                if (!IsForestCellWalkable(cx, cz)) continue;
                const Vector2 center = ForestGridPosition(cx, cz);
                const float dd = Vector3Distance(
                    player->GetPosition(), { center.x, 0.0f, center.y });
                if (dd < bestDist) { bestDist = dd; bestCell = center; }
            }
            SetMoveTarget(bestCell.x, bestCell.y);
            m_statusText = lang::Get("forest.approach") + mob->GetName() + "...";
            m_statusTimer = 1.6f;
        } else {
            m_statusText = lang::Get("forest.too_far");
            m_statusTimer = 2.0f;
        }
        return;
    }
    m_pendingTarget = nullptr;
    // Il dado lo lancia il giocatore sulla board gotica (d20 + danno),
    // come nel dungeon: niente danno automatico. L'encounter resta
    // sospeso sotto e riprende identico alla chiusura.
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
    m_game->OpenOverlayState(
        std::make_unique<DiceRollState>(m_game, mob, std::move(options)));
}

void ForestEncounterState::ProcessAttackOutcome() {
    if (!m_attackMob) return; // ripresa da inventario/pausa
    Mob* mob = m_attackMob;
    m_attackMob = nullptr;
    if (!m_attackRolled) return; // board chiusa senza lanciare: azione salva
    m_hasAction = false; // azione consumata dal tiro
    const int damage = std::max(0, m_attackHpBefore - mob->GetCurrentHP());
    if (m_attackHit && damage > 0) {
        if (!mob->IsAlive()) {
            m_game->AwardXp(40);
            m_statusText = mob->GetName() + lang::Get("forest.defeated");
            // Bottino piccolo: spesso qualche moneta, a volte un pezzo
            // d'armatura semplice (le cose forti stanno nelle torri).
            if (Player* p = m_game->GetPlayer()) {
                core::Character& sheet = p->GetCharacterMutable();
                const std::uint32_t roll = worldseed::RandomValue() % 100u;
                if (roll < 10u) {
                    static constexpr core::ItemId kPieces[] = {
                        core::items::IronHelmet, core::items::ReinforcedBoots,
                        core::items::WoolCloak };
                    const core::ItemId piece =
                        kPieces[worldseed::RandomValue() % 3u];
                    sheet.AddItem(piece);
                    const core::ItemDef* def = core::GetItem(piece);
                    if (def) m_statusText += " " + lang::Get("forest.loot") +
                                             lang::ItemName(def->key);
                } else if (roll < 45u) {
                    const int gold = 5 + static_cast<int>(worldseed::RandomValue() % 11u);
                    sheet.gold += gold;
                    m_statusText += " +" + std::to_string(gold) + " " +
                                    lang::Get("currency.gold");
                }
            }
        } else {
            m_statusText = lang::Get("forest.hit") + mob->GetName() +
                lang::Get("forest.for_damage") + std::to_string(damage) +
                lang::Get("forest.damage");
        }
    } else {
        m_statusText = lang::Get("forest.missed") + mob->GetName();
    }
    m_statusTimer = 2.5f;
    if (!HasLivingEnemies()) {
        m_movesLeft = kPlayerMovesPerTurn;
        m_hasAction = true;
    } else if (m_movesLeft <= 0 && !m_moving) {
        BeginEnemyTurn();
    }
}

void ForestEncounterState::Update(float deltaTime) {
    Player* player = m_game->GetPlayer();
    if (!player) return;

    if (m_statusTimer > 0.0f) {
        m_statusTimer = std::max(0.0f, m_statusTimer - deltaTime);
    }

    for (auto& mob : m_game->GetForestEncounterMobs()) {
        if (!mob || mob->IsDeathFinished()) continue;
        if (mob->IsAlive() && mob->HasHumanVisual()) mob->FaceToward(player->GetPosition());
        mob->Update(deltaTime);
    }

    if (m_turnPhase == TurnPhase::PlayerTurn) {
        if (m_moving && m_pathIndex < m_path.size()) {
            const Vector3 before = player->GetPosition();
            const Vector3 waypoint = m_path[m_pathIndex];
            const float dx = waypoint.x - before.x;
            const float dz = waypoint.z - before.z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const float step = 3.6f * std::min(deltaTime, 0.05f);
            const float ratio = distance > 0.001f ? std::min(1.0f, step / distance) : 1.0f;
            const float nextX = before.x + dx * ratio;
            const float nextZ = before.z + dz * ratio;

            // Uscita andando alla fine del bosco (nord): sempre
            // aperta, anche con nemici vivi, come piace a lordcambion.
            // Sud = indietro: solo a bosco libero. In entrambi i casi
            // si torna esattamente dov'eri prima, niente avanti.
            if (std::fabs(nextX) <= 1.0f &&
                (nextZ <= -5.2f || (nextZ >= 5.2f && !HasLivingEnemies()))) {
                m_game->ExitForestEncounter(false);
                return;
            }

            player->MoveBy({ nextX - before.x, 0.0f, nextZ - before.z }, deltaTime);
            if (Camera3DController* camera = m_game->GetCamera()) {
                camera->FollowTarget(player->GetPosition());
            }
            if (distance <= step + 0.001f) {
                ++m_pathIndex;
                if (HasLivingEnemies() && m_movesLeft > 0) --m_movesLeft;
            }
            if (m_pathIndex >= m_path.size()) {
                m_path.clear();
                m_pathIndex = 0;
                m_moving = false;
                player->MoveBy({}, deltaTime);
                if (m_pendingTarget && m_pendingTarget->IsAlive() && m_hasAction) {
                    Mob* target = m_pendingTarget;
                    m_pendingTarget = nullptr;
                    const float d = Vector3Distance(player->GetPosition(), target->GetPosition());
                    if (d <= player->GetCharacter().ActiveWeapon().range + 0.6f) {
                        AttackMob(target);
                        return;
                    }
                }
                if (HasLivingEnemies() && m_movesLeft <= 0 && !m_hasAction) {
                    BeginEnemyTurn();
                }
            }
        } else {
            player->MoveBy({}, deltaTime);
        }
        return;
    }

    // Turno nemici: uno alla volta, casella per casella come nel
    // dungeon. Spawn e arrivo sempre al centro casella, movimento
    // ortogonale BFS (alberi ai bordi, altri mob e player bloccano).
    player->MoveBy({}, deltaTime);
    m_enemyStepTimer -= deltaTime;
    if (m_enemyStepTimer > 0.0f) return;

    auto& mobs = m_game->GetForestEncounterMobs();
    while (m_activeEnemyIndex < mobs.size() && (!mobs[m_activeEnemyIndex] || !mobs[m_activeEnemyIndex]->IsAlive())) {
        ++m_activeEnemyIndex;
        m_enemyPhase = 0;
    }
    if (m_activeEnemyIndex >= mobs.size()) {
        BeginPlayerTurn();
        return;
    }

    Mob* mob = mobs[m_activeEnemyIndex].get();
    const Vector3 pPos = player->GetPosition();

    if (m_enemyPhase == 0) {
        // Prepara: aggancia al centro casella e cerca il percorso
        // fino a una casella adiacente al player, max 3 passi.
        const Vector3 snap = SnapToCellCenter(mob->GetPosition());
        mob->SetPosition(snap);
        m_enemyPath.clear();
        m_enemyPathIndex = 0;
        if (Vector3Distance(pPos, snap) > 1.5f) {
            const auto [sx, sz] = ForestCellForPosition(snap.x, snap.z);
            const auto [px, pz] = ForestCellForPosition(pPos.x, pPos.z);
            std::array<int, kForestCellCount> parents;
            parents.fill(-1);
            std::queue<int> open;
            const int startIdx = ForestCellIndex(sx, sz);
            parents[static_cast<std::size_t>(startIdx)] = startIdx;
            open.push(startIdx);
            int goalIdx = -1;
            constexpr int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
            auto occupied = [&](int cx, int cz) {
                if (cx == px && cz == pz) return true;
                for (const auto& other : mobs) {
                    if (!other || other.get() == mob || !other->IsAlive()) continue;
                    const auto [ox, oz] = ForestCellForPosition(
                        other->GetPosition().x, other->GetPosition().z);
                    if (ox == cx && oz == cz) return true;
                }
                return false;
            };
            while (!open.empty() && goalIdx < 0) {
                const int cur = open.front(); open.pop();
                const int cx = cur % kForestGridSizeX;
                const int cz = cur / kForestGridSizeX;
                if (std::abs(cx - px) + std::abs(cz - pz) == 1) { goalIdx = cur; break; }
                for (const auto& d : dirs) {
                    const int nx = cx + d[0], nz = cz + d[1];
                    if (nx < 0 || nx >= kForestGridSizeX ||
                        nz < 0 || nz >= kForestGridSizeZ) continue;
                    if (!IsForestCellWalkable(nx, nz)) continue;
                    if (occupied(nx, nz)) continue;
                    const int nIdx = ForestCellIndex(nx, nz);
                    if (parents[static_cast<std::size_t>(nIdx)] >= 0) continue;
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
                for (const int cell : reversed) {
                    const Vector2 pos = ForestGridPosition(
                        cell % kForestGridSizeX, cell / kForestGridSizeX);
                    m_enemyPath.push_back({ pos.x, 0.0f, pos.y });
                }
            }
        }
        m_enemyPhase = m_enemyPath.empty() ? 2 : 1;
        m_enemyStepTimer = 0.05f;
        return;
    }
    if (m_enemyPhase == 1) {
        // Cammina una casella alla volta, orientato verso il passo.
        if (m_enemyPathIndex < m_enemyPath.size()) {
            mob->MoveToAnimated(m_enemyPath[m_enemyPathIndex], 0.28f);
            ++m_enemyPathIndex;
            m_enemyStepTimer = 0.32f;
            return;
        }
        mob->SetPosition(SnapToCellCenter(mob->GetPosition()));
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
        core::CombatSystem* combat = m_game->GetCombatSystem();
        if (combat) {
            const int ac = player->GetCharacter().ArmorClass();
            const core::AttackRollResult atk = combat->RollAttack(2, ac);
            if (atk.isHit) {
                const int dmg = std::max(1, core::RollDie(4));
                player->TakeDamage(dmg);
                m_statusText = mob->GetName() + lang::Get("forest.enemy_hits") + std::to_string(dmg) + " HP!";
            } else {
                m_statusText = mob->GetName() + lang::Get("forest.enemy_miss");
            }
            m_statusTimer = 2.2f;
        }
    } else {
        m_statusText = mob->GetName() + lang::Get("forest.enemy_advance");
        m_statusTimer = 1.6f;
    }

    ++m_activeEnemyIndex;
    m_enemyPhase = 0;
    m_enemyPath.clear();
    m_enemyPathIndex = 0;
    m_enemyStepTimer = 0.45f;
}


// Box-menu ancorata al player, come nel dungeon: cornice gialla,
// opzioni testuali. Esci solo se sei all'uscita (fine bosco a nord,
// o sud a bosco libero).
std::vector<ForestEncounterState::ActionButton>
ForestEncounterState::PlayerMenuOptions() const {
    if (!m_playerMenuOpen) return {};
    Player* player = m_game->GetPlayer();
    Camera3DController* camera = m_game->GetCamera();
    if (!player || !camera) return {};
    const bool playerTurn = m_turnPhase == TurnPhase::PlayerTurn;
    const Vector3 pp = player->GetPosition();
    const bool atExit = std::fabs(pp.x) <= 1.5f &&
        (pp.z <= -3.5f || (pp.z >= 3.5f && !HasLivingEnemies()));
    struct Row { int id; bool enabled; std::string label; };
    std::vector<Row> rows;
    rows.push_back({ 3, true, lang::Get("dungeon.btn_inventory") });
    rows.push_back({ 4, playerTurn && HasLivingEnemies(),
                     lang::Get("dungeon.end_turn") });
    if (atExit) rows.push_back({ 5, playerTurn, lang::Get("dungeon.btn_exit") });
    const float bw = 210.0f, bh = 36.0f;
    const Vector2 anchor = GetWorldToScreen(
        { pp.x, pp.y + 1.9f, pp.z }, camera->GetCamera());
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

// Box-menu sul nemico cliccato: nome/HP + tastino Attacca, come nel
// dungeon. Solo il click su Attacca attacca (e apre la board dadi).
std::vector<ForestEncounterState::ActionButton>
ForestEncounterState::EnemyMenuOptions() const {
    if (!m_enemyMenuMob || !m_enemyMenuMob->IsAlive()) return {};
    Camera3DController* camera = m_game->GetCamera();
    if (!camera) return {};
    const Vector3 pp = m_enemyMenuMob->GetPosition();
    const float bw = 210.0f, bh = 36.0f;
    const Vector2 anchor = GetWorldToScreen(
        { pp.x, pp.y + 1.9f, pp.z }, camera->GetCamera());
    float x = anchor.x + 46.0f;
    if (x + bw > GetScreenWidth() - 12.0f) x = anchor.x - 46.0f - bw;
    float y = std::clamp(anchor.y - bh, 92.0f,
                         GetScreenHeight() - 16.0f - bh * 2.0f);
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

void ForestEncounterState::RenderEnemies(const Camera3D& camera) {
    // Stessa outline gialla del dungeon: hover o menu aperto.
    const Ray ray = GetMouseRay(GetMousePosition(), camera);
    for (auto& mob : m_game->GetForestEncounterMobs()) {
        if (!mob || mob->IsDeathFinished()) continue;
        mob->Render(camera);
        mob->SetSelected(m_enemyMenuMob == mob.get());
        mob->SetHovered(mob->IsAlive() &&
                        GetRayCollisionBox(ray, mob->GetBounds()).hit);
        mob->RenderOutline();
    }
    if (Player* player = m_game->GetPlayer()) {
        const Vector3 pp = player->GetPosition();
        const BoundingBox box = { { pp.x - 0.4f, 0.0f, pp.z - 0.4f },
                                  { pp.x + 0.4f, 1.8f, pp.z + 0.4f } };
        if (m_playerMenuOpen || GetRayCollisionBox(ray, box).hit)
            DrawBoundingBox(box, YELLOW);
    }
}

void ForestEncounterState::Render() {
    const Font& font = ui::theme::UIFont();
    const std::string title = lang::Get("forest.title");
    const std::string turnLabel = (m_turnPhase == TurnPhase::PlayerTurn)
        ? (lang::Get("forest.turn_player") + std::to_string(m_movesLeft) +
           lang::Get("forest.action") + lang::Get(m_hasAction ? "forest.action_ready" : "forest.action_used"))
        : lang::Get("forest.turn_enemies");

    ui::theme::DrawTextCentered(font, title.c_str(), GetScreenWidth() * 0.5f, 16.0f, 24.0f, ui::theme::kGoldBright);
    ui::theme::DrawTextCentered(font, turnLabel.c_str(), GetScreenWidth() * 0.5f, 44.0f, 20.0f,
        m_turnPhase == TurnPhase::PlayerTurn ? Color{ 140, 235, 140, 255 } : Color{ 240, 120, 110, 255 });

    if (m_statusTimer > 0.0f && !m_statusText.empty()) {
        ui::theme::DrawTextCentered(font, m_statusText.c_str(), GetScreenWidth() * 0.5f, 72.0f, 19.0f, Color{ 255, 215, 130, 255 });
    }

    const Rectangle banner = { 24.0f, GetScreenHeight() - 68.0f, 680.0f, 44.0f };
    DrawRectangleRounded(banner, 0.08f, 6, Color{ 18, 15, 15, 225 });
    DrawRectangleRoundedLines(banner, 0.08f, 6, ui::theme::kGoldDim);
    ui::theme::DrawTextCentered(font, lang::Get(HasLivingEnemies() ? "forest.banner" : "forest.banner_clear").c_str(),
        banner.x + banner.width * 0.5f, banner.y + 13.0f, 16.0f, ui::theme::kBone);

    // Box-menu player e nemico: cornice gialla come nel dungeon,
    // niente menu in basso.
    auto drawMenu = [&](const std::vector<ActionButton>& options) {
        if (options.empty()) return;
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
    };
    drawMenu(PlayerMenuOptions());
    drawMenu(EnemyMenuOptions());

    if (Camera3DController* camera = m_game->GetCamera()) {
        const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());
        for (auto& mob : m_game->GetForestEncounterMobs()) {
            if (!mob || !mob->IsAlive()) continue;
            mob->SetHovered(GetRayCollisionBox(ray, mob->GetBounds()).hit);
            mob->RenderOverlay(camera->GetCamera());
        }
    }
}

void ForestEncounterState::HandleInput() {
    if (IsKeyPressed(KEY_I)) {
        m_game->OpenOverlayState(std::make_unique<InventoryState>(m_game));
        return;
    }

    if (m_turnPhase != TurnPhase::PlayerTurn) return;

    if (IsKeyPressed(KEY_SPACE) && HasLivingEnemies()) {
        BeginEnemyTurn();
        return;
    }

    Player* player = m_game->GetPlayer();
    if ((core::KeyBindings::Pressed(core::KeyBindings::Action::Confirm) || IsKeyPressed(KEY_E)) && player) {
        const Vector3 pPos = player->GetPosition();
        // E a sud con nemici vivi: niente fuga indietro. A nord
        // (fine del bosco) si esce tranquillamente sempre.
        if (std::fabs(pPos.x) <= 1.5f && pPos.z >= 3.5f && HasLivingEnemies()) {
            m_statusText = lang::Get("forest.no_flee");
            m_statusTimer = 2.5f;
            return;
        }
        if (std::fabs(pPos.x) <= 1.5f &&
            (pPos.z <= -3.5f || (pPos.z >= 3.5f && !HasLivingEnemies()))) {
            m_game->ExitForestEncounter(false);
            return;
        }
    }

    if (!IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;
    const Vector2 mouse = GetMousePosition();

    // Menu nemico aperto: solo Attacca attacca, fuori chiude.
    if (m_enemyMenuMob) {
        for (const ActionButton& b : EnemyMenuOptions()) {
            if (!CheckCollisionPointRec(mouse, b.rect)) continue;
            if (b.id != 7 || !b.enabled) return; // resta aperto
            Mob* target = m_enemyMenuMob;
            m_enemyMenuMob = nullptr;
            AttackMob(target);
            return;
        }
        m_enemyMenuMob = nullptr;
        return;
    }
    // Menu player aperto: voce spenta resta, fuori chiude senza muoversi.
    if (m_playerMenuOpen) {
        for (const ActionButton& b : PlayerMenuOptions()) {
            if (!CheckCollisionPointRec(mouse, b.rect)) continue;
            if (!b.enabled) return;
            m_playerMenuOpen = false;
            if (b.id == 3)
                m_game->OpenOverlayState(std::make_unique<InventoryState>(m_game));
            else if (b.id == 4)
                BeginEnemyTurn();
            else if (b.id == 5)
                m_game->ExitForestEncounter(false);
            return;
        }
        m_playerMenuOpen = false;
        return;
    }

    Camera3DController* camera = m_game->GetCamera();
    if (!camera) return;
    const Ray ray = GetMouseRay(mouse, camera->GetCamera());

    // Click sul player: stessa box gialla dei nemici, apre le opzioni.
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
    // Click sul nemico: apre la box con Attacca, non attacca diretto.
    for (auto& mob : m_game->GetForestEncounterMobs()) {
        if (!mob || !mob->IsAttackable()) continue;
        if (GetRayCollisionBox(ray, mob->GetBounds()).hit) {
            m_enemyMenuMob = mob.get();
            m_playerMenuOpen = false;
            return;
        }
    }

    if (std::fabs(ray.direction.y) <= 0.0001f) return;
    const float floorDist = -ray.position.y / ray.direction.y;
    if (floorDist <= 0.0f) return;
    const float hitX = ray.position.x + ray.direction.x * floorDist;
    const float hitZ = ray.position.z + ray.direction.z * floorDist;
    if (hitX < kForestGridMinX || hitX > -kForestGridMinX ||
        hitZ < kForestGridMinZ || hitZ > -kForestGridMinZ) {
        return;
    }
    m_pendingTarget = nullptr;
    SetMoveTarget(hitX, hitZ);
}

void ForestEncounterState::RenderClearing(Game* game, Vector3 cameraPosition, Vector3 playerPosition, Ray hoverRay) {
    (void)cameraPosition;
    (void)playerPosition;
    DrawCube({ 0.0f, -0.25f, 0.0f }, 12.0f, 0.5f, 12.0f, Color{ 34, 88, 34, 255 });
    DrawCube({ 0.0f, 0.005f, 0.0f }, 2.0f, 0.02f, 12.0f, Color{ 140, 110, 75, 255 });

    DrawCube({ 0.0f, 0.03f, -5.5f }, 1.8f, 0.04f, 0.9f, Color{ 220, 190, 90, 200 });
    // Uscita sud spenta con nemici vivi: indietro non si fugge.
    bool enemiesAlive = false;
    if (game) for (const auto& mob : game->GetForestEncounterMobs())
        if (mob && mob->IsAlive()) enemiesAlive = true;
    DrawCube({ 0.0f, 0.03f,  5.5f }, 1.8f, 0.04f, 0.9f,
             enemiesAlive ? Color{ 90, 85, 75, 200 } : Color{ 220, 190, 90, 200 });

    for (int cx = 0; cx < kForestGridSizeX; ++cx) {
        for (int cz = 0; cz < kForestGridSizeZ; ++cz) {
            if (!IsForestCellWalkable(cx, cz)) continue;
            const Vector2 pos = ForestGridPosition(cx, cz);
            DrawCubeWires({ pos.x, 0.01f, pos.y }, 0.96f, 0.01f, 0.96f, Color{ 25, 60, 25, 110 });
        }
    }
    if (std::fabs(hoverRay.direction.y) > 0.0001f) {
        const float d = -hoverRay.position.y / hoverRay.direction.y;
        if (d > 0.0f) {
            const float hx = hoverRay.position.x + hoverRay.direction.x * d;
            const float hz = hoverRay.position.z + hoverRay.direction.z * d;
            if (hx >= kForestGridMinX && hx <= -kForestGridMinX &&
                hz >= kForestGridMinZ && hz <= -kForestGridMinZ) {
                const auto [cx, cz] = ForestCellForPosition(hx, hz);
                if (IsForestCellWalkable(cx, cz)) {
                    const Vector2 pos = ForestGridPosition(cx, cz);
                    DrawCube({ pos.x, 0.025f, pos.y }, 0.92f, 0.025f, 0.92f, Color{ 224, 184, 92, 115 });
                }
            }
        }
    }

    World* world = game ? game->GetWorld() : nullptr;
    Model* roundTree = world ? world->GetForestRoundTreeModel() : nullptr;
    Model* pineTree = world ? world->GetForestPineTreeModel() : nullptr;
    for (int cz = 0; cz < kForestGridSizeZ; ++cz) {
        for (int cx = 0; cx < kForestGridSizeX; ++cx) {
            if (IsForestCellWalkable(cx, cz)) continue;
            const Vector2 pos = ForestGridPosition(cx, cz);
            const bool isPine = ((cx + cz) & 1) != 0;
            Model* m = isPine ? pineTree : roundTree;
            if (!m || m->meshCount == 0) m = isPine ? roundTree : pineTree;
            if (m && m->meshCount > 0) {
                const float yaw = static_cast<float>(((cx * 73 + cz * 137) & 255)) * (360.0f / 256.0f);
                DrawModelEx(*m, { pos.x, 0.0f, pos.y }, { 0.0f, 1.0f, 0.0f }, yaw, { 1.0f, 1.0f, 1.0f }, WHITE);
            }
        }
    }
}
