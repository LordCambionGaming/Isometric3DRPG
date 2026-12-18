#include "entities/Mob.h"
#include "core/Localization.h"
#include <raymath.h>
#include <cmath>

Mob::Mob(std::string name, MobType type, Vector3 pos, int maxHP, int armorClass)
    : Entity(std::move(name), pos)
    , m_type(type)
    , m_maxHP(maxHP)
    , m_currentHP(maxHP)
    , m_armorClass(armorClass)
    , m_color(GRAY)
{}

void Mob::Update(float dt) {
    if (!IsAlive()) return;
    Entity::Update(dt);
}

void Mob::Render(const Camera3D& camera) {
    if (!IsAlive()) return;

    if (m_model && m_model->meshCount > 0) {
        Entity::Render(camera);
        return;
    }

    DrawCylinder(m_position, 0.4f, 0.4f, 1.2f, 8, m_color);
    DrawCylinderWires(m_position, 0.41f, 0.41f, 1.21f, 8, DARKGRAY);
}

void Mob::RenderOverlay(const Camera3D& camera) {
    if (!IsAlive()) return;

    // Solo se in hover oppure danneggiato
    const bool showBar = m_hovered || m_currentHP < m_maxHP;
    if (!showBar) return;

    const Vector3 barPos = { m_position.x, m_position.y + 1.5f, m_position.z };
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
