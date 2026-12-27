#pragma once

#include "states/GameState.h"
#include <raylib.h>
#include <string>
#include <vector>

class Mob;

class ForestEncounterState : public GameState {
public:
    explicit ForestEncounterState(Game* game);

    void Enter() override;
    void Exit() override;
    void Update(float deltaTime) override;
    void Render() override;
    void HandleInput() override;

    static void RenderClearing(Game* game, Vector3 cameraPosition, Vector3 playerPosition, Ray hoverRay);

private:
    enum class TurnPhase {
        PlayerTurn,
        EnemyTurn
    };

    bool m_entered = false;
    TurnPhase m_turnPhase = TurnPhase::PlayerTurn;
    int m_movesLeft = 4;
    bool m_hasAction = true;
    std::size_t m_activeEnemyIndex = 0;
    float m_enemyStepTimer = 0.0f;

    std::vector<Vector3> m_path;
    std::size_t m_pathIndex = 0;
    bool m_moving = false;
    Mob* m_pendingTarget = nullptr;
    float m_statusTimer = 0.0f;
    std::string m_statusText;

    void SetMoveTarget(float x, float z);
    void AttackMob(Mob* mob);
    Mob* NearestLivingEnemy() const;
    void BeginEnemyTurn();
    void BeginPlayerTurn();
    bool HasLivingEnemies() const;
};
