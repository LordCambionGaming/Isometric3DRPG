#include "entities/Mob.h"
#include "core/Localization.h"
#include <raymath.h>
#include <algorithm>
#include <cmath>

Mob::Mob(std::string name, MobType type, Vector3 pos, int maxHP, int armorClass)
    : Entity(std::move(name), pos)
    , m_type(type)
    , m_maxHP(maxHP)
    , m_currentHP(maxHP)
    , m_armorClass(armorClass)
    , m_color(GRAY)
{}

void Mob::FaceToward(Vector3 target) {
    const float dx = target.x - m_position.x;
    const float dz = target.z - m_position.z;
    if (dx * dx + dz * dz < 1e-6f) return;
    m_targetFacing = std::atan2(dx, dz) * RAD2DEG;
    m_hasTargetFacing = true;
}

void Mob::MoveToAnimated(Vector3 target, float durationSeconds) {
    m_moveFrom = m_position;
    m_moveTo = target;
    m_moveTimer = 0.0f;
    m_moveDuration = std::max(0.05f, durationSeconds);
    FaceToward(target);
}

BoundingBox Mob::GetBounds() const {
    // Altezza umana (1.8 m, il Custode di piu'): hover e click sul corpo.
    const float h = m_visual.Ready() ? 1.8f * m_scale : 1.2f;
    return { { m_position.x - 0.4f, m_position.y,        m_position.z - 0.4f },
             { m_position.x + 0.4f, m_position.y + h,    m_position.z + 0.4f } };
}

void Mob::Update(float dt) {
    if (!IsAlive()) {
        if (m_deathTimer > 0.0f) {
            m_deathTimer = std::max(0.0f, m_deathTimer - dt);
            if (m_visual.Ready()) m_visual.Update(dt, false, 0.0f);
        }
        return;
    }

    if (m_aiPauseTimer > 0.0f) {
        m_aiPauseTimer = std::max(0.0f, m_aiPauseTimer - dt);
        if (m_visual.Ready()) m_visual.Update(dt, false, 0.0f);
        return;
    }

    // Movimento animato: interpola la posizione e misura la distanza
    // percorsa, cosi' la clip Walk avanza coi piedi sul terreno.
    float movedDistance = 0.0f;
    bool moving = false;
    if (m_moveDuration > 0.0f && m_moveTimer < m_moveDuration) {
        const Vector3 before = m_position;
        m_moveTimer = std::min(m_moveDuration, m_moveTimer + dt);
        const float t = m_moveTimer / m_moveDuration;
        const float eased = t * t * (3.0f - 2.0f * t); // smoothstep
        m_position = Vector3Lerp(m_moveFrom, m_moveTo, eased);
        movedDistance = Vector3Distance(before, m_position);
        moving = m_moveTimer < m_moveDuration;
        if (!moving) m_position = m_moveTo;
    }

    // Rotazione morbida verso la direzione voluta.
    if (m_hasTargetFacing) {
        float diff = std::fmod(m_targetFacing - m_facing + 540.0f, 360.0f) - 180.0f;
        const float maxStep = 360.0f * dt;
        if (std::fabs(diff) <= maxStep) m_facing = m_targetFacing;
        else m_facing += (diff > 0.0f) ? maxStep : -maxStep;
    }

    if (m_visual.Ready()) {
        m_visual.Update(dt, moving, movedDistance);
        return;
    }
    Entity::Update(dt);
}

void Mob::Render(const Camera3D& camera) {
    if (IsDeathFinished()) return;

    if (m_visual.Ready()) {
        m_visual.Render(m_position, m_facing, m_scale);
        return;
    }
    if (m_model && m_model->meshCount > 0) {
        Entity::Render(camera);
        return;
    }

    DrawCylinder(m_position, 0.4f, 0.4f, 1.2f, 8, m_color);
    DrawCylinderWires(m_position, 0.41f, 0.41f, 1.21f, 8, DARKGRAY);
}

std::vector<ui::InteractionAction> Mob::GetInteractionActions() const {
    std::vector<ui::InteractionAction> actions;
    if (!IsAlive()) return actions;
    if (IsAttackable()) {
        actions.push_back({ "interaction.attack", []() {} });
        actions.push_back({ "interaction.approach", []() {} });
    }
    if (m_type != MobType::Enemy) {
        actions.push_back({ "interaction.interact", []() {} });
    }
    return actions;
}

void Mob::RenderOverlay(const Camera3D& camera) {
    if (!IsAlive()) return;

    // Solo se in hover oppure danneggiato
    const bool showBar = m_hovered || m_currentHP < m_maxHP;
    if (!showBar) return;

    const float headY = m_visual.Ready() ? 1.95f * m_scale : 1.5f;
    const Vector3 barPos = { m_position.x, m_position.y + headY, m_position.z };
    const Vector2 screenPos = GetWorldToScreen(barPos, camera);

    if (screenPos.x > 0 && screenPos.x < GetScreenWidth() &&
        screenPos.y > 0 && screenPos.y < GetScreenHeight()) {

        const std::string localizedName = lang::Get(m_name);
        DrawText(localizedName.c_str(), (int)screenPos.x - MeasureText(localizedName.c_str(), 12) / 2,
                 (int)screenPos.y - 18, 12, WHITE);

        const float barWidth = 40.0f;
        const float barHeight = 5.0f;
        const Rectangle bg   = { screenPos.x - barWidth / 2.0f, screenPos.y, barWidth, barHeight };
        const Rectangle fill = { screenPos.x - barWidth / 2.0f, screenPos.y, barWidth * GetHPFraction(), barHeight };

        DrawRectangleRec(bg, DARKGRAY);
        DrawRectangleRec(fill, m_type == MobType::Pacific ? GREEN : RED);
        DrawRectangleLinesEx(bg, 1.0f, BLACK);
    }
}
