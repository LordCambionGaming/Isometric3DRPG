#include "entities/Chicken.h"
#include "core/Localization.h"
#include <raymath.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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
    : Animal(lang::Get("mob.rooster"), pos, maxHP, armorClass)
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
    if (!IsAlive()) {
        if (m_deathTimer > 0.0f) {
            m_deathTimer = std::max(0.0f, m_deathTimer - dt);
        }
        return;
    }
    const float clampedDt = std::min(dt, 0.05f);
    if (m_fleeCooldown > 0.0f) {
        m_fleeCooldown = std::max(0.0f, m_fleeCooldown - clampedDt);
    }

    // Se il pollo e' sotto attacco o e' stato attaccato, resta fermo sul posto (AI in pausa).
    if (m_aiPauseTimer > 0.0f) {
        m_aiPauseTimer = std::max(0.0f, m_aiPauseTimer - clampedDt);
        m_hasMoveTarget = false;
        m_state = ChickenState::Idle;
        if (m_model && m_animations && m_animCount > 0) {
            const int clipIdx = FindClipIndex("Idle");
            const ModelAnimation& anim = m_animations[clipIdx];
            if (anim.frameCount > 0) {
                m_animTime += clampedDt;
                m_appliedClip = clipIdx;
                m_appliedFrame = static_cast<int>(std::fmod(m_animTime, 2.0f) / 2.0f * anim.frameCount) % anim.frameCount;
            }
        }
        return;
    }

    // Reazione di fuga solo se il player entra nel cono visivo frontale del pollo.
    // Avvicinandosi da dietro (fuori dal campo visivo) non si spaventa ed e' possibile attaccarlo.
    if (m_hasThreat && m_state != ChickenState::Flee && m_fleeCooldown <= 0.0f) {
        const float toPlayerX = m_threatPos.x - m_position.x;
        const float toPlayerZ = m_threatPos.z - m_position.z;
        const float distSq = toPlayerX * toPlayerX + toPlayerZ * toPlayerZ;
        const float detectRadius = (m_state == ChickenState::Peck) ? 1.8f : 2.6f;
        if (distSq > 0.0001f && distSq < detectRadius * detectRadius) {
            const float dist = std::sqrt(distSq);
            const float yawRad = m_facing * DEG2RAD;
            // In glTF (export_yup=True) il fronte del gallo e' -Z, quindi dopo rotazione attorno a +Y:
            const float forwardX = -std::sin(yawRad);
            const float forwardZ = -std::cos(yawRad);
            const float dot = (toPlayerX * forwardX + toPlayerZ * forwardZ) / dist;
            // Cono visivo frontale di ~140 gradi (±70° dal becco).
            constexpr float kFrontConeCos = 0.342f;
            if (dot > kFrontConeCos) {
                EnterState(ChickenState::Flee);
            }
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
            m_appliedClip = clipIdx;
            m_appliedFrame = static_cast<int>(std::fmod(m_animTime, clipDuration) / clipDuration * anim.frameCount) % anim.frameCount;
        }
    }
}

void Chicken::Render(const Camera3D& camera) {
    if (IsDeathFinished()) return;
    // Applica la posa specifica di QUESTO pollo subito prima del draw,
    // perche' tutti i polli condividono lo stesso Model*.
    if (m_model && m_animations && m_appliedClip >= 0 && m_appliedClip < m_animCount) {
        const ModelAnimation& anim = m_animations[m_appliedClip];
        if (anim.frameCount > 0) {
            UpdateModelAnimation(*m_model, anim, m_appliedFrame % anim.frameCount);
        }
    }
    Mob::Render(camera);
}
