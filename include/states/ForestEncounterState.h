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
    // Nemici + outline gialla: chiamato da Game::Render in BeginMode3D,
    // come DungeonState::RenderEnemies.
    void RenderEnemies(const Camera3D& camera);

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
    // Percorso nemico casella per casella (centri casella, ortogonale).
    std::vector<Vector3> m_enemyPath;
    std::size_t m_enemyPathIndex = 0;
    int m_enemyPhase = 0; // 0 prepara, 1 cammina, 2 attacca
    // Box-menu come nel dungeon: stessa box gialla, click apre le
    // opzioni ancorate. Player: 3 Inventario, 4 Fine turno, 5 Esci.
    struct ActionButton { Rectangle rect; int id; bool enabled; std::string label; };
    std::vector<ActionButton> PlayerMenuOptions() const;
    std::vector<ActionButton> EnemyMenuOptions() const;
    bool m_playerMenuOpen = false;
    Mob* m_enemyMenuMob = nullptr;
    // Esito board dadi al rientro (pattern dungeon).
    Mob* m_attackMob = nullptr;
    int m_attackHpBefore = 0;
    bool m_attackRolled = false;
    bool m_attackHit = false;
    float m_statusTimer = 0.0f;
    std::string m_statusText;

    void SetMoveTarget(float x, float z);
    void AttackMob(Mob* mob);
    void ProcessAttackOutcome();
    Mob* NearestLivingEnemy() const;
    void BeginEnemyTurn();
    void BeginPlayerTurn();
    bool HasLivingEnemies() const;
};
