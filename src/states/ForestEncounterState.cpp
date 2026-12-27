#include "states/ForestEncounterState.h"
#include "states/InventoryState.h"
#include "core/CombatSystem.h"
#include "core/Game.h"
#include "core/KeyBindings.h"
#include "core/Localization.h"
#include "entities/Mob.h"
#include "entities/Player.h"
#include "rendering/Camera3DController.h"
#include "ui/GothicTheme.h"
#include "world/World.h"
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

bool IsForestCellWalkable(int cellX, int cellZ) {
    if (cellX <= 0 || cellX >= kForestGridSizeX - 1) return false;
    if (cellZ <= 0 || cellZ >= kForestGridSizeZ - 1) {
        return cellX >= 5 && cellX <= 6;
    }
    return true;
}

Rectangle EndTurnButtonRect() {
    return { GetScreenWidth() - 190.0f, GetScreenHeight() - 72.0f, 166.0f, 44.0f };
}

} // namespace

ForestEncounterState::ForestEncounterState(Game* game)
    : GameState(game) {
    m_type = GameStateType::ForestEncounter;
}

void ForestEncounterState::Enter() {
    if (m_entered) return; // ripresa da pausa: turno e mosse restano
    m_entered = true;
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
    m_turnPhase = TurnPhase::EnemyTurn;
    m_activeEnemyIndex = 0;
    m_enemyStepTimer = 0.45f;
    m_statusText = lang::Get("forest.enemy_turn");
    m_statusTimer = 2.0f;
}

void ForestEncounterState::SetMoveTarget(float x, float z) {
    if (m_turnPhase != TurnPhase::PlayerTurn) return;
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
    core::CombatSystem* combat = m_game->GetCombatSystem();
    if (!player || !mob || !mob->IsAttackable() || !combat) return;

    const core::Character& ch = player->GetCharacter();
    const core::WeaponDef weapon = ch.ActiveWeapon();
    const float dist = Vector3Distance(player->GetPosition(), mob->GetPosition());
    if (dist > weapon.range + 0.6f) {
        // Auto-approach the enemy and attack on arrival if in range.
        if (m_movesLeft > 0) {
            m_pendingTarget = mob;
            SetMoveTarget(mob->GetPosition().x, mob->GetPosition().z);
            m_statusText = lang::Get("forest.approach") + mob->GetName() + "...";
            m_statusTimer = 1.6f;
        } else {
            m_statusText = lang::Get("forest.too_far");
            m_statusTimer = 2.0f;
        }
        return;
    }
    m_pendingTarget = nullptr;

    m_hasAction = false;

    const int mod = ((weapon.grip == core::WeaponGrip::Bow)
        ? ch.Modifier(core::Ability::Dex)
        : ch.Modifier(core::Ability::Str)) + weapon.magicBonus;
    const core::AttackRollResult atk = combat->RollAttack(
        mod + ch.ProficiencyBonus(), mob->GetArmorClass());
    if (atk.isHit) {
        const core::DamageRollResult dmg = combat->RollDamage(weapon.damage, mod,
            atk.resultType == core::CombatResult::CriticalSuccess);
        const int totalDmg = dmg.totalDamage;
        const bool willDie = (mob->GetCurrentHP() - totalDmg) <= 0;
        Game* game = m_game;
        mob->PauseAI(3.0f);
        const bool started = player->StartAttack(mob->GetPosition(), [game, mob, totalDmg]() {
            if (!mob) return;
            mob->ResumeAI();
            if (!mob->IsAlive()) return;
            mob->TakeDamage(totalDmg);
            if (!mob->IsAlive() && game) game->AwardXp(40);
        });
        if (!started) {
            mob->ResumeAI();
            mob->TakeDamage(totalDmg);
            if (!mob->IsAlive()) m_game->AwardXp(40);
        }
        m_statusText = willDie
            ? (mob->GetName() + " sconfitto!")
            : (lang::Get("forest.hit") + mob->GetName() + lang::Get("forest.for_damage") + std::to_string(totalDmg) + lang::Get("forest.damage"));
    } else {
        player->StartAttack(mob->GetPosition());
        m_statusText = lang::Get("forest.missed") + mob->GetName() + lang::Get("forest.roll_vs_ac") + std::to_string(atk.totalAttack) + " vs CA " + std::to_string(mob->GetArmorClass()) + ")";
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

            // Nord = avanti, sempre aperto. Sud = indietro: solo a
            // bosco libero, con nemici vivi non si fugge.
            if (std::fabs(nextX) <= 1.0f &&
                (nextZ <= -5.2f || (nextZ >= 5.2f && !HasLivingEnemies()))) {
                m_game->ExitForestEncounter(nextZ <= -5.2f);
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

    // EnemyTurn: process one living enemy at a time in turn-based sequence.
    player->MoveBy({}, deltaTime);
    m_enemyStepTimer -= deltaTime;
    if (m_enemyStepTimer > 0.0f) return;

    auto& mobs = m_game->GetForestEncounterMobs();
    while (m_activeEnemyIndex < mobs.size() && (!mobs[m_activeEnemyIndex] || !mobs[m_activeEnemyIndex]->IsAlive())) {
        ++m_activeEnemyIndex;
    }
    if (m_activeEnemyIndex >= mobs.size()) {
        BeginPlayerTurn();
        return;
    }

    Mob* mob = mobs[m_activeEnemyIndex].get();
    const Vector3 pPos = player->GetPosition();
    Vector3 mPos = mob->GetPosition();
    const float dx = pPos.x - mPos.x;
    const float dz = pPos.z - mPos.z;
    const float dist = std::sqrt(dx * dx + dz * dz);

    if (dist > 1.5f) {
        const float advance = std::min(3.0f, dist - 1.25f);
        mPos.x += (dx / dist) * advance;
        mPos.z += (dz / dist) * advance;
        mob->MoveToAnimated(mPos, 0.45f); // cammina, non si teletrasporta
    }

    const float newDist = Vector3Distance(pPos, mPos);
    if (newDist <= 1.65f) {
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
    m_enemyStepTimer = 0.65f;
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

    if (m_turnPhase == TurnPhase::PlayerTurn && HasLivingEnemies()) {
        const Rectangle btn = EndTurnButtonRect();
        const bool hover = CheckCollisionPointRec(GetMousePosition(), btn);
        DrawRectangleRounded(btn, 0.12f, 6, hover ? Color{ 58, 42, 26, 240 } : Color{ 28, 22, 18, 230 });
        DrawRectangleRoundedLines(btn, 0.12f, 6, ui::theme::kGoldBright);
        ui::theme::DrawTextCentered(font, lang::Get("forest.end_turn").c_str(), btn.x + btn.width * 0.5f, btn.y + 12.0f, 17.0f, ui::theme::kGoldBright);
    }

    if (Camera3DController* camera = m_game->GetCamera()) {
        const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());
        for (auto& mob : m_game->GetForestEncounterMobs()) {
            if (!mob || !mob->IsAlive()) continue;
            const RayCollision hit = GetRayCollisionBox(ray, mob->GetBounds());
            mob->SetHovered(hit.hit);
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

    if (IsKeyPressed(KEY_F) && m_hasAction && HasLivingEnemies()) {
        if (Mob* nearest = NearestLivingEnemy()) {
            AttackMob(nearest);
        }
        return;
    }

    Player* player = m_game->GetPlayer();
    if ((core::KeyBindings::Pressed(core::KeyBindings::Action::Confirm) || IsKeyPressed(KEY_E)) && player) {
        const Vector3 pPos = player->GetPosition();
        // E a nord: vai avanti. E a sud con nemici vivi: niente fuga.
        if (std::fabs(pPos.x) <= 1.5f && pPos.z >= 3.5f && HasLivingEnemies()) {
            m_statusText = lang::Get("forest.no_flee");
            m_statusTimer = 2.5f;
            return;
        }
        if (std::fabs(pPos.x) <= 1.5f &&
            (pPos.z <= -3.5f || (pPos.z >= 3.5f && !HasLivingEnemies()))) {
            m_game->ExitForestEncounter(pPos.z <= -3.5f);
            return;
        }
    }

    if (!IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;

    if (HasLivingEnemies() && CheckCollisionPointRec(GetMousePosition(), EndTurnButtonRect())) {
        BeginEnemyTurn();
        return;
    }

    Camera3DController* camera = m_game->GetCamera();
    if (!camera) return;

    const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());

    for (auto& mob : m_game->GetForestEncounterMobs()) {
        if (!mob || !mob->IsAttackable()) continue;
        const RayCollision hit = GetRayCollisionBox(ray, mob->GetBounds());
        if (hit.hit) {
            AttackMob(mob.get());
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
