#include "entities/Mob.h"
#include "core/Localization.h"
#include <raymath.h>
#include <cmath>
#include <cstring>
#include <vector>

Mob::Mob(std::string name, MobType type, Vector3 pos, int maxHP, int armorClass)
    : m_name(std::move(name))
    , m_type(type)
    , m_position(pos)
    , m_maxHP(maxHP)
    , m_currentHP(maxHP)
    , m_armorClass(armorClass)
    , m_color(GRAY)
{}

void Mob::Update(float dt) {
    if (m_model && m_animations && m_animCount > 0 && IsAlive()) {
        m_animTime += dt;
        const ModelAnimation& anim = m_animations[0];
        if (anim.frameCount > 0) {
            constexpr float kClipDuration = 1.6f;
            const int frame = static_cast<int>(std::fmod(m_animTime, kClipDuration) / kClipDuration * anim.frameCount) % anim.frameCount;
            UpdateModelAnimation(*m_model, anim, frame);
        }
    }
}

void Mob::Render(const Camera3D& camera) {
    (void)camera;
    if (!IsAlive()) return;

    if (m_model && m_model->meshCount > 0) {
        DrawModelEx(*m_model, m_position, { 0.0f, 1.0f, 0.0f }, m_facing,
                    { m_scale, m_scale, m_scale }, WHITE);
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

namespace {

float ChickenRand01(unsigned int& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float WrapAngleDeg(float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

} // namespace

Chicken::Chicken(Vector3 pos, int maxHP, int armorClass)
    : Animal("Gallo", pos, maxHP, armorClass)
    , m_homePos(pos) {
    const unsigned int sx = static_cast<unsigned int>(std::abs(static_cast<int>(std::floor(pos.x * 13.0f))) + 17);
    const unsigned int sz = static_cast<unsigned int>(std::abs(static_cast<int>(std::floor(pos.z * 31.0f))) + 53);
    m_rngState = 0x9E3779B9u ^ (sx * 2654435761u) ^ (sz * 2246822519u);
    if (m_rngState == 0u) m_rngState = 0x51A7F00Du;
    m_stateTimer = 1.5f + ChickenRand01(m_rngState) * 1.5f;
}

int Chicken::FindClipIndex(const char* name) const {
    if (!m_animations || m_animCount <= 0 || !name) return 0;
    for (int i = 0; i < m_animCount; ++i) {
        if (m_animations[i].frameCount > 0 && std::strcmp(m_animations[i].name, name) == 0) {
            return i;
        }
    }
    for (int i = 0; i < m_animCount; ++i) {
        if (m_animations[i].frameCount > 0 && std::strstr(m_animations[i].name, name) != nullptr) {
            return i;
        }
    }
    return 0;
}

bool Chicken::PickNextTile(bool awayFromThreat) {
    const float ts = m_tileSize > 0.01f ? m_tileSize : 1.0f;
    const int curX = static_cast<int>(std::floor(m_position.x / ts));
    const int curZ = static_cast<int>(std::floor(m_position.z / ts));
    const int maxStep = awayFromThreat ? 2 : 1;

    struct Candidate {
        int tx;
        int tz;
        float y;
        float score;
    };
    std::vector<Candidate> candidates;

    for (int dz = -maxStep; dz <= maxStep; ++dz) {
        for (int dx = -maxStep; dx <= maxStep; ++dx) {
            if (dx == 0 && dz == 0) continue;
            // Per il passo singolo includi 4-vicinato o diagonali leggere; per fuga usa fino a 2 caselle.
            const int tx = curX + dx;
            const int tz = curZ + dz;
            const float cx = (static_cast<float>(tx) + 0.5f) * ts;
            const float cz = (static_cast<float>(tz) + 0.5f) * ts;
            const float homeDistSq = (cx - m_homePos.x) * (cx - m_homePos.x) + (cz - m_homePos.z) * (cz - m_homePos.z);
            const float maxHomeRadius = awayFromThreat ? 8.5f : 5.0f;
            if (homeDistSq > maxHomeRadius * maxHomeRadius) continue;

            float outY = m_position.y;
            if (m_walkValidator && !m_walkValidator(curX, curZ, tx, tz, outY)) continue;

            float score = ChickenRand01(m_rngState) * 0.25f;
            if (awayFromThreat && m_hasThreat) {
                const float tdx = cx - m_threatPos.x;
                const float tdz = cz - m_threatPos.z;
                score += std::sqrt(tdx * tdx + tdz * tdz);
            }
            candidates.push_back({ tx, tz, outY, score });
        }
    }

    if (candidates.empty()) return false;

    size_t bestIdx = 0;
    if (awayFromThreat) {
        for (size_t i = 1; i < candidates.size(); ++i) {
            if (candidates[i].score > candidates[bestIdx].score) bestIdx = i;
        }
    } else {
        bestIdx = static_cast<size_t>(ChickenRand01(m_rngState) * static_cast<float>(candidates.size())) % candidates.size();
    }

    const Candidate& chosen = candidates[bestIdx];
    m_moveTarget = {
        (static_cast<float>(chosen.tx) + 0.5f) * ts,
        chosen.y,
        (static_cast<float>(chosen.tz) + 0.5f) * ts
    };
    m_hasMoveTarget = true;
    return true;
}

void Chicken::EnterState(ChickenState next) {
    m_state = next;
    m_animTime = 0.0f;
    m_hasMoveTarget = false;

    switch (next) {
        case ChickenState::Idle:
            m_stateTimer = 1.4f + ChickenRand01(m_rngState) * 1.8f;
            break;
        case ChickenState::Peck:
            m_stateTimer = 1.2f + ChickenRand01(m_rngState) * 1.0f;
            break;
        case ChickenState::LookAround:
            m_stateTimer = 1.4f + ChickenRand01(m_rngState) * 1.0f;
            break;
        case ChickenState::Wander:
            if (PickNextTile(false)) {
                m_stateTimer = 3.5f;
            } else {
                m_state = ChickenState::LookAround;
                m_stateTimer = 1.5f;
            }
            break;
        case ChickenState::Flee:
            if (PickNextTile(true)) {
                m_stateTimer = 2.2f;
            } else {
                m_state = ChickenState::LookAround;
                m_stateTimer = 1.2f;
            }
            break;
    }
}

void Chicken::TakeDamage(int damage) {
    Mob::TakeDamage(damage);
    if (IsAlive() && damage > 0) {
        m_fleeCooldown = 0.0f;
        EnterState(ChickenState::Flee);
    }
}

void Chicken::Update(float dt) {
    if (!IsAlive()) return;
    const float clampedDt = std::min(dt, 0.05f);
    if (m_fleeCooldown > 0.0f) {
        m_fleeCooldown = std::max(0.0f, m_fleeCooldown - clampedDt);
    }

    // Reazione di fuga se il player si avvicina troppo
    if (m_hasThreat && m_state != ChickenState::Flee && m_fleeCooldown <= 0.0f) {
        const float dx = m_position.x - m_threatPos.x;
        const float dz = m_position.z - m_threatPos.z;
        if (dx * dx + dz * dz < 1.6f * 1.6f) {
            EnterState(ChickenState::Flee);
        }
    }

    m_stateTimer -= clampedDt;

    if ((m_state == ChickenState::Wander || m_state == ChickenState::Flee) && m_hasMoveTarget) {
        const float speed = (m_state == ChickenState::Flee) ? 3.2f : 1.35f;
        const float dx = m_moveTarget.x - m_position.x;
        const float dz = m_moveTarget.z - m_position.z;
        const float dist = std::sqrt(dx * dx + dz * dz);

        if (dist > 0.01f) {
            const float targetYaw = std::atan2(-dx, -dz) * RAD2DEG;
            const float deltaYaw = WrapAngleDeg(targetYaw - m_facing);
            const float turnStep = 540.0f * clampedDt;
            if (std::fabs(deltaYaw) <= turnStep) {
                m_facing = targetYaw;
            } else {
                m_facing = WrapAngleDeg(m_facing + (deltaYaw > 0.0f ? turnStep : -turnStep));
            }
        }

        const float step = speed * clampedDt;
        if (dist <= step || dist < 0.02f) {
            m_position = m_moveTarget;
            m_hasMoveTarget = false;
            if (m_state == ChickenState::Flee) {
                m_fleeCooldown = 2.5f;
                EnterState(ChickenState::LookAround);
            } else {
                const float r = ChickenRand01(m_rngState);
                if (r < 0.45f) EnterState(ChickenState::Peck);
                else if (r < 0.75f) EnterState(ChickenState::Idle);
                else EnterState(ChickenState::LookAround);
            }
        } else {
            m_position.x += (dx / dist) * step;
            m_position.z += (dz / dist) * step;
            m_position.y += (m_moveTarget.y - m_position.y) * std::min(1.0f, 10.0f * clampedDt);
            if (m_stateTimer <= 0.0f) {
                m_position = m_moveTarget;
                m_hasMoveTarget = false;
                EnterState(ChickenState::Idle);
            }
        }
    } else if (m_stateTimer <= 0.0f) {
        const float r = ChickenRand01(m_rngState);
        if (m_state == ChickenState::Idle) {
            if (r < 0.45f) EnterState(ChickenState::Wander);
            else if (r < 0.80f) EnterState(ChickenState::Peck);
            else EnterState(ChickenState::LookAround);
        } else if (m_state == ChickenState::Peck) {
            if (r < 0.50f) EnterState(ChickenState::LookAround);
            else if (r < 0.85f) EnterState(ChickenState::Wander);
            else EnterState(ChickenState::Idle);
        } else {
            if (r < 0.55f) EnterState(ChickenState::Wander);
            else if (r < 0.85f) EnterState(ChickenState::Peck);
            else EnterState(ChickenState::Idle);
        }
    }

    if (m_model && m_animations && m_animCount > 0) {
        const char* clipName = "Idle";
        float clipDuration = 1.6f;
        switch (m_state) {
            case ChickenState::Idle:       clipName = "Idle";       clipDuration = 2.0f; break;
            case ChickenState::Peck:       clipName = "Peck";       clipDuration = 1.3f; break;
            case ChickenState::LookAround: clipName = "LookAround"; clipDuration = 2.0f; break;
            case ChickenState::Wander:     clipName = "Walk";       clipDuration = 0.75f; break;
            case ChickenState::Flee:       clipName = "Run";        clipDuration = 0.45f; break;
        }
        const int clipIdx = FindClipIndex(clipName);
        const ModelAnimation& anim = m_animations[clipIdx];
        if (anim.frameCount > 0) {
            m_animTime += clampedDt;
            const int frame = static_cast<int>(std::fmod(m_animTime, clipDuration) / clipDuration * anim.frameCount) % anim.frameCount;
            UpdateModelAnimation(*m_model, anim, frame);
        }
    }
}

