#include "states/VillageInteriorState.h"
#include "states/InventoryState.h"

#include "core/Game.h"
#include "core/KeyBindings.h"
#include "core/Localization.h"
#include "entities/Player.h"
#include "rendering/Camera3DController.h"
#include "states/VillageInteractionState.h"
#include "world/Village.h"
#include "ui/GothicTheme.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <queue>
#include <raylib.h>
#include <raymath.h>

namespace {

constexpr int kInteriorGridSizeX = 10;
constexpr int kInteriorGridSizeZ = 9;
constexpr float kInteriorGridStep = 1.0f;
constexpr float kInteriorGridMinimumX = -5.0f;
constexpr float kInteriorGridMinimumZ = -4.5f;
constexpr int kInteriorCellCount = kInteriorGridSizeX * kInteriorGridSizeZ;

// Rettangoli di collisione dei mobili: stesse coordinate disegnate da
// Village::RenderInterior. Il player non attraversa camino, letto,
// tavolo+sedie, credenza, ceste e barile.
bool HitsInteriorFurniture(const std::string& buildingKind, float x, float z) {
    const Vector2 point{ x, z };
    const auto hit = [&](float rx, float rz, float rw, float rd) {
        return CheckCollisionPointRec(point, { rx, rz, rw, rd });
    };
    // Camino a ovest, cesta legna, barile e cesta mele: comuni.
    const bool fireplace = hit(-4.80f, -3.25f, 1.20f, 2.10f);
    const bool logBasket = hit(-4.32f, -0.98f, 0.80f, 0.80f);
    const bool barrel = hit(3.78f, 1.44f, 0.88f, 0.88f);
    const bool appleBasket = hit(3.52f, 2.52f, 0.86f, 0.86f);
    if (buildingKind == "forge") {
        return hit(-4.72f, -4.35f, 2.30f, 1.55f) ||   // forgia + mantice
               hit(-0.25f, -0.55f, 2.50f, 1.10f) ||   // banco da lavoro
               hit(2.52f, -1.38f, 0.76f, 0.76f) ||    // incudine
               hit(0.55f, -4.35f, 2.70f, 0.62f) ||    // rastrelliera
               hit(-4.32f, -2.35f, 0.80f, 0.80f) ||   // cesta carbone
               hit(-1.12f, 0.58f, 0.54f, 0.54f) ||    // sgabello
               barrel;
    }
    if (buildingKind == "hall") {
        return fireplace || logBasket || barrel || appleBasket ||
               hit(-2.25f, -2.45f, 4.50f, 1.70f) ||   // tavolo lungo + sedie
               hit(-4.42f, -4.35f, 2.24f, 0.72f) ||   // credenza
               hit(-3.62f, -0.37f, 0.54f, 0.54f) ||   // candelabri
               hit(3.08f, -0.37f, 0.54f, 0.54f);
    }
    if (buildingKind == "chapel") {
        return appleBasket ||
               hit(-2.12f, -3.42f, 4.24f, 1.18f) ||   // altare + candelieri
               hit(-3.75f, 0.18f, 2.10f, 2.05f) ||    // panche ovest
               hit(1.65f, 0.18f, 2.10f, 2.05f);       // panche est
    }
    // Abitazioni (cottage, farmhouse, inn, townhouse).
    return fireplace || logBasket || barrel || appleBasket ||
           hit(-2.68f, -4.35f, 2.56f, 0.78f) ||       // credenza
           hit(2.68f, -4.35f, 1.74f, 2.48f) ||        // letto
           hit(-1.08f, -0.02f, 3.00f, 1.94f);         // tavolo + sedie
}

Vector2 InteriorGridPosition(int cellX, int cellZ) {
    return { kInteriorGridMinimumX + (cellX + 0.5f) * kInteriorGridStep,
             kInteriorGridMinimumZ + (cellZ + 0.5f) * kInteriorGridStep };
}

int InteriorCellIndex(int cellX, int cellZ) {
    return cellZ * kInteriorGridSizeX + cellX;
}

Vector2 InteriorCellForPosition(float x, float z) {
    return {
        static_cast<float>(std::clamp(static_cast<int>(std::floor((x - kInteriorGridMinimumX) /
            kInteriorGridStep)), 0, kInteriorGridSizeX - 1)),
        static_cast<float>(std::clamp(static_cast<int>(std::floor((z - kInteriorGridMinimumZ) /
            kInteriorGridStep)), 0, kInteriorGridSizeZ - 1))
    };
}

// Un punto e' calpestabile se tutto il corpo (raggio 0.24) resta dentro
// la stanza e fuori dai mobili. A sud si puo' sforare solo nel varco
// della porta (|x| piccolo): uscita solo dalla porta, mai dai muri.
bool IsInteriorPointWalkable(const std::string& buildingKind, float x, float z) {
    constexpr float bodyRadius = 0.24f;
    const std::array<Vector2, 5> footprint = {{
        { 0.0f, 0.0f }, { -bodyRadius, 0.0f }, { bodyRadius, 0.0f },
        { 0.0f, -bodyRadius }, { 0.0f, bodyRadius }
    }};
    for (const Vector2 offset : footprint) {
        const float px = x + offset.x;
        const float pz = z + offset.y;
        if (px < -4.45f || px > 4.45f || pz < -3.98f || pz > 4.42f) return false;
        if (pz > 4.08f && std::fabs(px) > 0.82f) return false; // muro sud
        if (HitsInteriorFurniture(buildingKind, px, pz)) return false;
    }
    return true;
}

bool IsInteriorCellWalkable(const std::string& buildingKind, int cellX, int cellZ) {
    const Vector2 center = InteriorGridPosition(cellX, cellZ);
    return IsInteriorPointWalkable(buildingKind, center.x, center.y);
}

// Anche il tratto fra due celle deve restare libero: niente tagli
// d'angolo attraverso sedie, camino o spigoli del letto.
bool IsInteriorSegmentWalkable(const std::string& buildingKind,
                               int fromX, int fromZ, int toX, int toZ) {
    const Vector2 from = InteriorGridPosition(fromX, fromZ);
    const Vector2 to = InteriorGridPosition(toX, toZ);
    for (const float t : { 0.25f, 0.5f, 0.75f }) {
        if (!IsInteriorPointWalkable(buildingKind,
                from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t))
            return false;
    }
    return true;
}

}

VillageInteriorState::VillageInteriorState(Game* game, int buildingIndex)
    : GameState(game), m_buildingIndex(buildingIndex) {
    m_type = GameStateType::VillageInterior;
}

void VillageInteriorState::Enter() {
    // Ripresa da pausa/inventario: percorso e posizione restano.
    if (m_entered) return;
    m_entered = true;
    m_path.clear();
    m_pathIndex = 0;
    m_moving = false;
}
void VillageInteriorState::Exit() {}

void VillageInteriorState::SetMoveTarget(float x, float z) {
    Player* player = m_game->GetPlayer();
    if (!player) return;

    const Vector2 startCell = InteriorCellForPosition(player->GetPosition().x, player->GetPosition().z);
    const Vector2 targetCell = InteriorCellForPosition(x, z);
    const int startX = static_cast<int>(startCell.x);
    const int startZ = static_cast<int>(startCell.y);
    int targetX = static_cast<int>(targetCell.x);
    int targetZ = static_cast<int>(targetCell.y);
    const Village* village = m_game->GetVillage();
    const std::string buildingKind = village ? village->BuildingKind(m_buildingIndex) : std::string{};
    if (!IsInteriorCellWalkable(buildingKind, targetX, targetZ)) {
        // Click su un mobile (o vicino a NPC/cassa dietro un mobile):
        // vai alla cella libera piu' vicina al punto cliccato.
        float bestDistance = 1e9f;
        int bestX = -1, bestZ = -1;
        for (int cellZ = 0; cellZ < kInteriorGridSizeZ; ++cellZ) {
            for (int cellX = 0; cellX < kInteriorGridSizeX; ++cellX) {
                if (std::abs(cellX - targetX) > 2 || std::abs(cellZ - targetZ) > 2) continue;
                if (!IsInteriorCellWalkable(buildingKind, cellX, cellZ)) continue;
                const Vector2 center = InteriorGridPosition(cellX, cellZ);
                const float dx = center.x - x, dz = center.y - z;
                const float distance = dx * dx + dz * dz;
                if (distance < bestDistance) { bestDistance = distance; bestX = cellX; bestZ = cellZ; }
            }
        }
        if (bestX < 0) return;
        targetX = bestX;
        targetZ = bestZ;
    }

    std::array<int, kInteriorCellCount> parents;
    parents.fill(-1);
    std::queue<int> open;
    const int startIndex = InteriorCellIndex(startX, startZ);
    const int targetIndex = InteriorCellIndex(targetX, targetZ);
    parents[static_cast<std::size_t>(startIndex)] = startIndex;
    open.push(startIndex);
    constexpr std::array<Vector2, 4> directions = {{
        { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f }
    }};

    while (!open.empty() && parents[static_cast<std::size_t>(targetIndex)] < 0) {
        const int current = open.front();
        open.pop();
        const int currentX = current % kInteriorGridSizeX;
        const int currentZ = current / kInteriorGridSizeX;
        for (const Vector2 direction : directions) {
            const int nextX = currentX + static_cast<int>(direction.x);
            const int nextZ = currentZ + static_cast<int>(direction.y);
            if (nextX < 0 || nextX >= kInteriorGridSizeX || nextZ < 0 || nextZ >= kInteriorGridSizeZ ||
                !IsInteriorCellWalkable(buildingKind, nextX, nextZ) ||
                !IsInteriorSegmentWalkable(buildingKind, currentX, currentZ, nextX, nextZ)) continue;
            const int next = InteriorCellIndex(nextX, nextZ);
            if (parents[static_cast<std::size_t>(next)] >= 0) continue;
            parents[static_cast<std::size_t>(next)] = current;
            open.push(next);
        }
    }
    if (parents[static_cast<std::size_t>(targetIndex)] < 0) return;

    std::vector<int> reversedPath;
    for (int current = targetIndex; current != startIndex;
         current = parents[static_cast<std::size_t>(current)]) {
        reversedPath.push_back(current);
    }
    std::reverse(reversedPath.begin(), reversedPath.end());

    m_path.clear();
    m_path.reserve(reversedPath.size());
    for (const int cell : reversedPath) {
        const Vector2 position = InteriorGridPosition(cell % kInteriorGridSizeX, cell / kInteriorGridSizeX);
        m_path.push_back({ position.x, 0.0f, position.y });
    }
    m_pathIndex = 0;
    m_moving = !m_path.empty();
    if (!m_moving) player->MoveBy({}, GetFrameTime());
}

void VillageInteriorState::Update(float deltaTime) {
    Player* player = m_game->GetPlayer();
    if (!player) return;
    if (!m_moving || m_pathIndex >= m_path.size()) {
        if (!m_moving) player->MoveBy({}, deltaTime);
        return;
    }

    const Vector3 before = player->GetPosition();
    const Vector3 waypoint = m_path[m_pathIndex];
    const float deltaX = waypoint.x - before.x;
    const float deltaZ = waypoint.z - before.z;
    const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);
    const float step = 3.2f * std::min(deltaTime, 0.05f);
    const float ratio = distance > 0.001f ? std::min(1.0f, step / distance) : 1.0f;
    const float nextX = before.x + deltaX * ratio;
    const float nextZ = before.z + deltaZ * ratio;

    if (std::fabs(nextX) <= 0.65f && before.z < 3.95f && nextZ >= 3.95f) {
        m_game->ExitVillageBuilding();
        return;
    }
    player->MoveBy({ nextX - before.x, 0.0f, nextZ - before.z }, deltaTime);
    if (Camera3DController* camera = m_game->GetCamera()) {
        camera->FollowTarget(player->GetPosition());
    }
    if (distance <= step + 0.001f) ++m_pathIndex;
    if (m_pathIndex >= m_path.size()) {
        m_path.clear();
        m_pathIndex = 0;
        m_moving = false;
        player->MoveBy({}, deltaTime);
    }
}

void VillageInteriorState::Render() {
    const Font& font = ui::theme::UIFont();
    const Village* village = m_game->GetVillage();
    const std::string title = lang::Get(village
        ? village->BuildingNameKey(m_buildingIndex) : "village.building.home");
    const std::string hint = lang::Get("village.interior.exit_hint");
    const std::string movementHint = lang::Get("village.interior.move_hint");
    const Rectangle button = { GetScreenWidth() * 0.5f - 210.0f, GetScreenHeight() - 76.0f, 420.0f, 48.0f };
    DrawRectangleRounded(button, 0.08f, 6, Color{ 18, 15, 15, 230 });
    DrawRectangleRoundedLines(button, 0.08f, 6, ui::theme::kGoldDim);
    ui::theme::DrawTextCentered(font, title.c_str(), GetScreenWidth() * 0.5f, 18.0f, 24.0f, ui::theme::kGoldBright);
    ui::theme::DrawTextCentered(font, movementHint.c_str(), GetScreenWidth() * 0.5f, button.y - 30.0f,
                                18.0f, ui::theme::kBone);
    ui::theme::DrawTextCentered(font, hint.c_str(), GetScreenWidth() * 0.5f, button.y + 14.0f, 18.0f, ui::theme::kBone);

    if (Village* village = m_game->GetVillage()) {
        if (Camera3DController* camera = m_game->GetCamera()) {
            VillageNpc hoveredNpc;
            const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());
            if (village->NpcAtInteriorRay(ray, m_buildingIndex, hoveredNpc)) {
                const Vector3 anchor{ hoveredNpc.position.x, hoveredNpc.position.y + 2.0f,
                                      hoveredNpc.position.z };
                const Vector2 screen = GetWorldToScreen(anchor, camera->GetCamera());
                const std::string name = hoveredNpc.name.empty() ? lang::Get(hoveredNpc.id) : hoveredNpc.name;
                const Vector2 size = MeasureTextEx(font, name.c_str(), 22.0f, 1.5f);
                const Rectangle label = { screen.x - size.x * 0.5f - 10.0f, screen.y - 34.0f,
                                           size.x + 20.0f, 30.0f };
                DrawRectangleRounded(label, 0.12f, 5, Color{ 18, 15, 15, 235 });
                DrawRectangleRoundedLines(label, 0.12f, 5, ui::theme::kGoldDim);
                DrawTextEx(font, name.c_str(), { label.x + 10.0f, label.y + 4.0f },
                           22.0f, 1.5f, ui::theme::kGoldBright);
            } else if (InteriorChest* hoveredChest = village->ChestAtInteriorRay(ray, m_buildingIndex)) {
                const Vector3 anchor{ hoveredChest->position.x, hoveredChest->position.y + 1.0f,
                                      hoveredChest->position.z };
                const Vector2 screen = GetWorldToScreen(anchor, camera->GetCamera());
                const std::string name = lang::Get(hoveredChest->looted ? "interior.chest_empty" : "interior.chest_loot");
                const Vector2 size = MeasureTextEx(font, name.c_str(), 20.0f, 1.5f);
                const Rectangle label = { screen.x - size.x * 0.5f - 8.0f, screen.y - 30.0f,
                                           size.x + 16.0f, 26.0f };
                DrawRectangleRounded(label, 0.12f, 5, Color{ 18, 15, 15, 235 });
                DrawRectangleRoundedLines(label, 0.12f, 5, hoveredChest->looted ? ui::theme::kBone : ui::theme::kGoldBright);
                DrawTextEx(font, name.c_str(), { label.x + 8.0f, label.y + 3.0f },
                           20.0f, 1.5f, hoveredChest->looted ? ui::theme::kBone : ui::theme::kGoldBright);
            }
        }
    }
}

void VillageInteriorState::HandleInput() {
    // ESC apre la pausa (Game::HandleInput), non fa uscire:
    // dall'interno si esce solo camminando fino alla porta a sud
    // (vedi Update). Niente pulsante di uscita.

    Player* player = m_game->GetPlayer();
    Camera3DController* camera = m_game->GetCamera();
    if (!player || !camera || !IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;

    const Ray ray = GetMouseRay(GetMousePosition(), camera->GetCamera());
    VillageNpc clickedNpc;
    if (Village* village = m_game->GetVillage();
        village && village->NpcAtInteriorRay(ray, m_buildingIndex, clickedNpc)) {
        const Vector3 playerPosition = player->GetPosition();
        const float dx = playerPosition.x - clickedNpc.position.x;
        const float dz = playerPosition.z - clickedNpc.position.z;
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (distance <= 2.2f) {
            m_path.clear();
            m_pathIndex = 0;
            m_moving = false;
            m_game->SetState(std::make_unique<VillageInteractionState>(m_game, clickedNpc, m_buildingIndex));
        } else {
            const float inverseDistance = distance > 0.001f ? 1.0f / distance : 0.0f;
            SetMoveTarget(clickedNpc.position.x + dx * inverseDistance * 1.05f,
                          clickedNpc.position.z + dz * inverseDistance * 1.05f);
        }
        return;
    }

    // Check chest interaction
    if (Village* village = m_game->GetVillage()) {
        if (InteriorChest* chest = village->ChestAtInteriorRay(ray, m_buildingIndex)) {
            const Vector3 playerPosition = player->GetPosition();
            const float dx = playerPosition.x - chest->position.x;
            const float dz = playerPosition.z - chest->position.z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            if (distance <= 2.2f) {
                m_path.clear();
                m_pathIndex = 0;
                m_moving = false;
                
                m_game->SetState(std::make_unique<InventoryState>(m_game, chest));
            } else {
                const float inverseDistance = distance > 0.001f ? 1.0f / distance : 0.0f;
                SetMoveTarget(chest->position.x + dx * inverseDistance * 1.05f,
                              chest->position.z + dz * inverseDistance * 1.05f);
            }
            return;
        }
    }

    if (std::fabs(ray.direction.y) < 0.0001f) return;
    const float floorDistance = -ray.position.y / ray.direction.y;
    if (floorDistance <= 0.0f) return;
    const Vector3 clickedFloor = {
        ray.position.x + ray.direction.x * floorDistance,
        0.0f,
        ray.position.z + ray.direction.z * floorDistance
    };
    // Click sulla porta/soglia (anche appena oltre): cammina fino al
    // varco a sud ed esci da li'. Altrove i muri fermano il click.
    if (std::fabs(clickedFloor.x) <= 0.70f && clickedFloor.z >= 3.55f &&
        clickedFloor.z <= 5.20f) {
        SetMoveTarget(std::clamp(clickedFloor.x, -0.5f, 0.5f), 4.20f);
        return;
    }
    if (clickedFloor.x < -4.4f || clickedFloor.x > 4.4f ||
        clickedFloor.z < -4.4f || clickedFloor.z > 4.4f) return;
    SetMoveTarget(clickedFloor.x, clickedFloor.z);
}
