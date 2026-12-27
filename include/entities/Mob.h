#pragma once
#include "entities/Entity.h"
#include "core/Items.h"
#include "rendering/HumanoidVisual.h"
#include <cstdint>
#include <algorithm>

enum class MobType {
    Enemy,   // Ostile: attaccabile
    Animal,  // Animale: neutrale/ostile, attaccabile
    Pacific  // NPC Pacifico: non attaccabile
};

class Mob : public Entity {
public:
    Mob(std::string name, MobType type, Vector3 pos, int maxHP, int armorClass);
    ~Mob() override = default;

    void Update(float dt) override;
    void Render(const Camera3D& camera) override;
    void RenderOverlay(const Camera3D& camera) override;

    MobType GetType() const { return m_type; }

    int GetCurrentHP() const { return m_currentHP; }
    int GetMaxHP() const { return m_maxHP; }
    int GetArmorClass() const { return m_armorClass; }
    float GetHPFraction() const { return m_maxHP > 0 ? (float)m_currentHP / (float)m_maxHP : 0.0f; }

    bool IsAlive() const { return m_currentHP > 0; }
    bool IsAttackable() const { return m_type != MobType::Pacific && IsAlive(); }
    void SetHovered(bool hovered) { m_hovered = hovered; }

    // Timer di despawn quando il player si allontana dal mob.
    bool UpdateDespawnTimer(float dt, bool isFar, float despawnDelaySec) {
        if (isFar) {
            m_despawnTimer += dt;
            return m_despawnTimer >= despawnDelaySec;
        }
        m_despawnTimer = 0.0f;
        return false;
    }
    void ResetDespawnTimer() { m_despawnTimer = 0.0f; }
    float GetDespawnTimer() const { return m_despawnTimer; }

    virtual void TakeDamage(int damage) {
        m_currentHP = std::max(0, m_currentHP - damage);
        if (damage > 0 && IsAlive()) m_visual.PlayHurt();
    }

    // Aspetto umanoide (stesso human base del player, animazioni vere).
    // Lo impostano dungeon e incontro nel bosco; gli animali non lo usano.
    void SetupHumanVisual(AssetManager& assets, const Shader* lightingShader,
                          MonsterKind kind, std::uint32_t seed) {
        m_visual.Setup(assets, lightingShader, kind, seed);
    }
    bool HasHumanVisual() const { return m_visual.Ready(); }
    void PlayAttackVisual() { m_visual.PlayAttack(); }
    // Si gira verso un punto del mondo (di solito il player).
    void FaceToward(Vector3 target);
    // Movimento animato verso la destinazione: cammina invece di
    // teletrasportarsi, con la clip Walk legata alla distanza.
    void MoveToAnimated(Vector3 target, float durationSeconds);
    bool IsMoving() const { return m_moveDuration > 0.0f && m_moveTimer < m_moveDuration; }
    BoundingBox GetBounds() const override;

    virtual void Heal(int amount) {
        m_currentHP = std::min(m_maxHP, m_currentHP + amount);
    }

    // Arma del mob: solo un ItemId, i dati (dadi, portata, impugnatura) stanno nel catalogo Items.cpp.
    // Senza arma (kNoItem) vale il pugno.
    void SetWeapon(core::ItemId id) { m_weaponId = core::IsWeapon(id) ? id : core::kNoItem; }
    core::ItemId GetWeaponId() const { return m_weaponId; }
    core::WeaponDef ActiveWeapon() const { return core::ResolveWeapon(m_weaponId); }

protected:
    MobType m_type;
    int m_maxHP;
    int m_currentHP;
    int m_armorClass;
    Color m_color;
    HumanoidVisual m_visual;
    float m_targetFacing = 0.0f;
    bool m_hasTargetFacing = false;
    Vector3 m_moveFrom{};
    Vector3 m_moveTo{};
    float m_moveTimer = 0.0f;
    float m_moveDuration = 0.0f;
    bool m_hovered = false;
    float m_despawnTimer = 0.0f;
    core::ItemId m_weaponId = core::kNoItem;
};

// --- Nemico Ostile ---
class Enemy : public Mob {
public:
    Enemy(std::string name, Vector3 pos, int maxHP = 15, int armorClass = 12)
        : Mob(std::move(name), MobType::Enemy, pos, maxHP, armorClass) {
        m_color = RED;
    }
};

// --- NPC Pacifico ---
class PacificMob : public Mob {
public:
    PacificMob(std::string name, Vector3 pos)
        : Mob(std::move(name), MobType::Pacific, pos, 30, 10) {
        m_color = GREEN;
    }
};
