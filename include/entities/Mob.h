#pragma once
#include <raylib.h>
#include <string>
#include <algorithm>
#include "core/Items.h"

enum class MobType {
    Enemy,   // Ostile: attaccabile
    Animal,  // Animale: neutrale/ostile, attaccabile
    Pacific  // NPC Pacifico: non attaccabile
};

class Mob {
public:
    Mob(std::string name, MobType type, Vector3 pos, int maxHP, int armorClass);
    virtual ~Mob() = default;

    virtual void Update(float dt);
    virtual void Render(const Camera3D& camera);
    virtual void RenderOverlay(const Camera3D& camera); 

    const std::string& GetName() const { return m_name; }
    MobType GetType() const { return m_type; }
    Vector3 GetPosition() const { return m_position; }
    void SetPosition(Vector3 pos) { m_position = pos; }

    int GetCurrentHP() const { return m_currentHP; }
    int GetMaxHP() const { return m_maxHP; }
    int GetArmorClass() const { return m_armorClass; }
    float GetHPFraction() const { return m_maxHP > 0 ? (float)m_currentHP / (float)m_maxHP : 0.0f; }

    bool IsAlive() const { return m_currentHP > 0; }
    bool IsAttackable() const { return m_type != MobType::Pacific && IsAlive(); }
    void SetHovered(bool hovered) { m_hovered = hovered; }
    void SetModel(Model* model, ModelAnimation* animations = nullptr, int animCount = 0) {
        m_model = model;
        m_animations = animations;
        m_animCount = animCount;
    }
    void SetFacing(float yawDegrees) { m_facing = yawDegrees; }
    void SetScale(float scale) { m_scale = scale; }

    virtual void TakeDamage(int damage) {
        m_currentHP = std::max(0, m_currentHP - damage);
    }

    virtual void Heal(int amount) {
        m_currentHP = std::min(m_maxHP, m_currentHP + amount);
    }
    // Arma del mob: solo un ItemId, i dati (dadi, portata, impugnatura) stanno nel catalogo Items.cpp.
    // Senza arma (kNoItem) vale il pugno.
    void SetWeapon(core::ItemId id) { m_weaponId = core::IsWeapon(id) ? id : core::kNoItem; }
    core::ItemId GetWeaponId() const { return m_weaponId; }
    core::WeaponDef ActiveWeapon() const { return core::ResolveWeapon(m_weaponId); }

    BoundingBox GetBounds() const {
    return { { m_position.x - 0.4f, m_position.y,        m_position.z - 0.4f },
             { m_position.x + 0.4f, m_position.y + 1.2f, m_position.z + 0.4f } };
    }

protected:
    std::string m_name;
    MobType m_type;
    Vector3 m_position;
    int m_maxHP;
    int m_currentHP;
    int m_armorClass;
    Color m_color;
    bool m_hovered = false;
    core::ItemId m_weaponId = core::kNoItem;
    Model* m_model = nullptr;
    ModelAnimation* m_animations = nullptr;
    int m_animCount = 0;
    float m_animTime = 0.0f;
    float m_facing = 0.0f;
    float m_scale = 1.0f;
};

// --- Nemico Ostile ---
class Enemy : public Mob {
public:
    Enemy(std::string name, Vector3 pos, int maxHP = 15, int armorClass = 12)
        : Mob(std::move(name), MobType::Enemy, pos, maxHP, armorClass) {
        m_color = RED;
    }
};

// --- Animale ---
class Animal : public Mob {
public:
    Animal(std::string name, Vector3 pos, int maxHP = 8, int armorClass = 10)
        : Mob(std::move(name), MobType::Animal, pos, maxHP, armorClass) {
        m_color = ORANGE;
    }
};

// --- Pollo / Gallo ---
class Chicken : public Animal {
public:
    explicit Chicken(Vector3 pos, int maxHP = 15, int armorClass = 10)
        : Animal("Gallo", pos, maxHP, armorClass) {}
};

// --- NPC Pacifico ---
class PacificMob : public Mob {
public:
    PacificMob(std::string name, Vector3 pos)
        : Mob(std::move(name), MobType::Pacific, pos, 30, 10) {
        m_color = GREEN;
    }
};