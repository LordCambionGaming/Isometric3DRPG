#pragma once

#include "states/GameState.h"
#include <raylib.h>
#include <memory>
#include <string>
#include <vector>
#include "world/DungeonTowers.h"

class Mob;

// Interno della boss tower: quattro piani veri, uno sopra l'altro come i
// gradoni esterni. Entri dal portone al piano terra, sali le scale interne
// piano dopo piano (ogni piano piu' stretto e piu' duro) e in cima, dietro
// la saracinesca, c'e' il Custode. Combat a turni coi dadi sulla board
// gotica, prove D&D lanciate dal giocatore, loot per piano.
// I modelli sono quelli del nostro Dungeon Pack (assets/models/dungeon/)
// piu' decorazioni del kit modulare (assets/models/dungeon_kit/).
class DungeonState : public GameState {
public:
    DungeonState(Game* game, dungeon::TowerId towerId = 0);
    ~DungeonState() override;

    void Enter() override;
    void Exit() override;
    void Update(float deltaTime) override;
    void Render() override;
    void HandleInput() override;

    // Disegno 3D del piano corrente: chiamato da Game::Render dentro
    // BeginMode3D, come ForestEncounterState::RenderClearing.
    static void RenderDungeon(Game* game, Ray hoverRay);
    // Posizioni fiamma delle torce vere del piano corrente.
    static std::vector<Vector3> CurrentTorchPositions();
    // Nemici 3D del piano corrente: chiamato da Game::Render in BeginMode3D.
    void RenderEnemies(const Camera3D& camera);

private:
    enum class TurnPhase { PlayerTurn, EnemyTurn };

    struct DungeonEnemy {
        std::unique_ptr<Mob> mob;
        int index = 0;          // bit in DungeonProgress::defeatedMask
        int floor = 0;          // 0 = piano terra ... 3 = cima
        int kind = 0;           // 0 scheletro, 1 cultista, 2 guardia, 3 boss
        int attackBonus = 2;
        int damageSides = 6;
        int xpReward = 25;
        int goldReward = 0;
        bool isBoss = false;
    };

    dungeon::TowerId m_towerIndex = 0; // id torre (regione), nome storico
    int m_floor = 0;            // piano corrente, 0..3
    TurnPhase m_turnPhase = TurnPhase::PlayerTurn;
    int m_movesLeft = 5;
    bool m_hasAction = true;
    std::size_t m_activeEnemyIndex = 0;
    float m_enemyStepTimer = 0.0f;
    // Percorso nemico casella per casella (centri interi della griglia).
    std::vector<Vector3> m_enemyPath;
    std::size_t m_enemyPathIndex = 0;
    int m_enemyPhase = 0; // 0 prepara, 1 cammina, 2 attacca
    // Box-menu sul player (idea lordcambion): stessa box gialla dei
    // nemici, click sul player apre le opzioni ancorate a lui.
    // Niente menu in basso. id: 1 Usa contestuale, 2 Furtivita',
    // 3 Inventario, 4 Fine turno, 5 Esci, 6 Annulla passi.
    struct ActionButton { Rectangle rect; int id; bool enabled; std::string label; };
    std::vector<ActionButton> PlayerMenuOptions() const;
    bool m_playerMenuOpen = false;
    // Box-menu sul nemico: click sul nemico la apre (nome/HP + tastino
    // Attacca), solo il click su Attacca esegue l'attacco.
    std::vector<ActionButton> EnemyMenuOptions() const;
    Mob* m_enemyMenuMob = nullptr;
    // Snapshot inizio turno per Annulla passi.
    Vector3 m_turnStartPos{};
    int m_turnStartFloor = 0;
    int m_turnStartMoves = 5;
    void SnapshotTurnStart();
    void UndoMoves();

    std::vector<DungeonEnemy> m_enemies;
    std::vector<Vector3> m_path;
    std::size_t m_pathIndex = 0;
    bool m_moving = false;
    Mob* m_pendingTarget = nullptr;
    int m_pendingStair = 0; // +1 sali, -1 scendi, 0 niente (clic scala)
    float m_statusTimer = 0.0f;
    std::string m_statusText;

    void SpawnEnemies();
    bool FloorHasLivingEnemies(int floor) const;
    bool CombatActive() const; // nemici vivi sul piano del giocatore
    Mob* NearestLivingEnemy() const;
    bool SetMoveTarget(float x, float z); // false: nessun percorso
    void StartStairTravel(bool up); // clic scala: cammina e sali/scendi
    void AttackMob(Mob* mob);
    void ProcessAttackOutcome(); // esito board dadi al rientro nel dungeon
    void GoToFloor(int floor, bool arrivingFromBelow);
    bool m_entered = false;      // true dopo il primo Enter: le riprese non respawnano
    Mob* m_attackMob = nullptr;  // bersaglio dell'attacco in board
    int m_attackHpBefore = 0;
    bool m_attackRolled = false;
    bool m_attackHit = false;
    void BeginEnemyTurn();
    void BeginPlayerTurn();
    void InteractNearby();     // E vicino a scale / saracinesca / loot / uscita
    void SetStatus(std::string text, float seconds = 2.5f);
    void AddLog(std::string text);          // status + riga nel log HUD
    std::string CurrentPrompt() const;      // prompt contestuale [E] / [C]
    void TryStealth();                      // C: prova di Furtivita' D&D
    void UpdateTrapsAndStealth();           // percezione trappole, scatti, scoperta
    // Prove D&D: il dado lo lancia SEMPRE il giocatore sulla board gotica,
    // mai tiri automatici. OpenCheck apre la board, ProcessCheckOutcome
    // applica l'esito quando il dungeon riprende.
    enum class CheckKind { None, Perception, TrapSave, TrapDamage, Stealth };
    void OpenCheck(CheckKind kind, int trapIndex, int dc, int modifier,
                   const std::string& title);
    void ProcessCheckOutcome();
    CheckKind m_checkKind = CheckKind::None;
    int m_checkTrap = -1;
    int m_checkDc = 0;
    int m_checkMod = 0;
    bool m_checkRolled = false;
    int m_checkValue = 0;

    // Log eventi HUD (ultime righe) e stato D&D della visita corrente.
    std::vector<std::string> m_log;
    bool m_stealth = false;                 // furtivita' riuscita: niente aggro
    float m_stealthCooldown = 0.0f;         // attesa dopo una prova fallita
    bool m_trapChecked[4] = {};             // percezione gia' tirata, per piano
    float m_gateAnim = -1.0f;               // -1 fermo, 0..1 apertura in corso
};
