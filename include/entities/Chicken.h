#pragma once
#include "entities/Animal.h"
#include <functional>

enum class ChickenState {
    Idle,
    Peck,
    LookAround,
    Wander,
    Flee
};

class Chicken : public Animal {
public:
    using TileWalkFn = std::function<bool(int fromX, int fromZ, int toX, int toZ, float& outY)>;

    explicit Chicken(Vector3 pos, int maxHP = 15, int armorClass = 10);

    void Update(float dt) override;
    void Render(const Camera3D& camera) override;
    void TakeDamage(int damage) override;

    void SetHomePosition(Vector3 pos) { m_homePos = pos; }
    void SetTileSize(float tileSize) { m_tileSize = tileSize; }
    void SetTileWalkValidator(TileWalkFn fn) { m_walkValidator = std::move(fn); }
    void SetThreatPosition(Vector3 threatPos, bool hasThreat) {
        m_threatPos = threatPos;
        m_hasThreat = hasThreat;
    }
    ChickenState GetState() const { return m_state; }

private:
    int FindClipIndex(const char* name) const;
    void EnterState(ChickenState next);
    bool PickNextTile(bool awayFromThreat);

    ChickenState m_state = ChickenState::Idle;
    float m_stateTimer = 2.0f;
    Vector3 m_homePos{};
    Vector3 m_moveTarget{};
    Vector3 m_threatPos{};
    bool m_hasThreat = false;
    bool m_hasMoveTarget = false;
    float m_tileSize = 1.0f;
    float m_fleeCooldown = 0.0f;
    int m_appliedClip = 0;
    int m_appliedFrame = 0;
    unsigned int m_rngState = 0x51A7F00Du;
    TileWalkFn m_walkValidator;
};
