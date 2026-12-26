#pragma once

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <raylib.h>
#include "entities/Player.h"
#include "navigation/NavigationSystem.h"
#include "core/CombatSystem.h"
#include "core/DungeonProgress.h"
#include "core/QuestLog.h"
#include "core/SaveGame.h"
#include "world/WorldSeed.h"
#include <entities/Mob.h>
#include "ui/HUD.h"
#include "ui/InteractionMenu.h"
#include "rendering/LightingSystem.h"


class GameState;
class Renderer;
class Camera3DController;
class World;
class AssetManager;
class AudioManager;
class Timer;
class HUD;
class ItemVisuals; 
class Village;
struct VillageNpc;
class Chicken;

class Game {
public:
    Game();
    ~Game();

    bool Initialize();
    void ResetGameSession();
    void CreateGameSession();
    void StartNewGameLoading(const core::Character& character, const std::string& seedText);
    void SetupPlayerVisuals();
    void AdvanceSessionLoading(float deltaTime);
    float GetLoadingProgress() const;
    const std::string& GetLoadingMessage() const { return m_loadingMessage; }
    bool SaveGame();
    bool LoadGame();
    bool HasSave() const;
    // Il seed della partita in corso: testo scritto dal giocatore e numero.
    const std::string& GetWorldSeedText() const { return m_worldSeedText; }
    unsigned int GetWorldSeedValue() const { return m_worldSeedValue; }
    core::QuestLog& GetQuestLog() { return m_questLog; }
    void EnterVillageBuilding(int buildingIndex);
    void ExitVillageBuilding();
    void EnterForestEncounter();
    void ExitForestEncounter(bool forwardShortcut);
    bool IsInForestEncounter() const { return m_inForestEncounter; }
    // Torri dungeon: ingresso dal mondo, uscita, progresso per torre.
    void EnterDungeon(int towerIndex);
    void ExitDungeon();
    bool IsInDungeon() const { return m_activeDungeonTower >= 0; }
    int GetActiveDungeonTower() const { return m_activeDungeonTower; }
    core::DungeonProgress& GetDungeonProgress(int towerIndex) {
        return m_dungeonProgress[static_cast<std::size_t>(std::clamp(towerIndex, 0, 4))];
    }
    std::string DungeonTowerName(int towerIndex) const;
    Color DungeonTowerColor(int towerIndex) const;
    Vector3 DungeonEntrancePosition(int towerIndex);
    // Orientamento della torre: sempre a squadra con la griglia (0/90/180/270),
    // col portone rivolto verso il villaggio. Mai storta.
    float DungeonTowerYaw(int towerIndex);
    // Punto davanti al portone: l'unico da cui si entra nel dungeon.
    Vector3 DungeonDoorPosition(int towerIndex);
    bool NearDungeonDoor(int towerIndex, Vector3 pos);
    std::vector<std::unique_ptr<Mob>>& GetForestEncounterMobs() { return m_forestMobs; }
    void Run();
    void Shutdown();

    bool IsRunning() const { return m_isRunning; }
    void RequestExit() { m_isRunning = false; }
    void SetState(std::unique_ptr<GameState> state);
    // Stato "sopra" (board dadi, inventario) senza distruggere quello sotto:
    // il dungeon resta sospeso e riprende identico alla chiusura.
    void OpenOverlayState(std::unique_ptr<GameState> overlay);
    bool ResumeSuspendedState();
    bool HasSuspendedState() const { return m_suspendedState != nullptr; }

    Renderer* GetRenderer() const { return m_renderer.get(); }
    Camera3DController* GetCamera() const { return m_camera.get(); }
    World* GetWorld() const { return m_world.get(); }
    AssetManager* GetAssetManager() const { return m_assetManager.get(); }
    AudioManager* GetAudioManager() const { return m_audioManager.get(); }
    Timer* GetTimer() const { return m_timer.get(); }
    Player* GetPlayer() const { return m_player.get(); }
    HUD* GetHUD() const { return m_hud.get(); }
    core::CombatSystem* GetCombatSystem() const { return m_combatSystem.get(); }
    Mob* GetHoveredMob() const { return m_hoveredMob; }
    void SetHoveredMob(Mob* mob) { m_hoveredMob = mob; }
    core::LightingSystem* GetLightingSystem() const { return m_lightingSystem.get(); }
    ItemVisuals* GetItemVisuals() const { return m_itemVisuals.get(); }
    Village* GetVillage() const { return m_village.get(); }
    int GetActiveBuilding() const { return m_activeBuilding; }
private:
    void Update(float deltaTime);
    void Render();
    void HandleInput();
    void FinishSessionLoading();
    void RefreshNavigationBounds(); // villaggi + basi delle torri

    bool m_isRunning;
    bool m_debugMode;
    bool m_stateChangedThisFrame = false;
    bool m_sessionLoading = false;
    bool m_sessionLoadComplete = false;
    bool m_loadingSave = false;
    bool m_hasPendingCharacter = false;
    bool m_cameraLocked = true;

    std::unique_ptr<GameState> m_gameState;
    std::unique_ptr<GameState> m_suspendedState; // dungeon sotto board/inventario
    std::unique_ptr<Renderer> m_renderer;
    std::unique_ptr<Camera3DController> m_camera;
    std::unique_ptr<World> m_world;
    std::unique_ptr<AssetManager> m_assetManager;
    std::unique_ptr<AudioManager> m_audioManager;
    std::unique_ptr<Timer> m_timer;
    std::unique_ptr<Player> m_player;
    Model* m_playerModel = nullptr; // loaded once via AssetManager (which owns it)
    Model* m_playerHairModel = nullptr;
    ModelAnimation* m_playerAnims = nullptr; // Idle/Walk/Attack, loaded once via AssetManager (which owns it)
    int m_playerAnimCount = 0;
    Model* m_chickenModel = nullptr;
    ModelAnimation* m_chickenAnims = nullptr;
    int m_chickenAnimCount = 0;
    std::unique_ptr<HUD> m_hud;
    NavigationSystem m_navigation;
    std::unique_ptr<core::CombatSystem> m_combatSystem;
    Mob* m_hoveredMob = nullptr;
    int m_hoverTileX = -1;
    int m_hoverTileZ = -1;
    std::unique_ptr<ItemVisuals> m_itemVisuals;
    std::unique_ptr<core::LightingSystem> m_lightingSystem;
    std::unique_ptr<Village> m_village;
    std::vector<std::pair<int, int>> m_sessionChunks;
    std::size_t m_sessionChunkIndex = 0;
    std::vector<std::string> m_sessionVillageAssets;
    std::size_t m_sessionVillageAssetIndex = 0;
    int m_sessionNpcAssetIndex = 0;
    int m_sessionNpcLoadStage = 0;
    int m_sessionLoadTotalSteps = 1;
    int m_sessionLoadCompletedSteps = 0;
    float m_sessionLoadTimer = 0.0f;
    std::string m_loadingMessage = "Preparazione del mondo";
    core::Character m_pendingCharacter;
    // Seed della sessione: si decide PRIMA di CreateGameSession() e da li'
    // in poi comanda tutta la generazione (spawn, terreno, villaggi, strade).
    std::string m_worldSeedText = std::to_string(worldseed::kLegacySeed);
    unsigned int m_worldSeedValue = worldseed::kLegacySeed;
    core::SaveGameData m_pendingSaveData;
    const VillageNpc* m_hoveredNpc = nullptr;
    core::QuestLog m_questLog;
    Vector3 m_exteriorPosition{};
    Vector3 m_exteriorCameraTarget{};
    float m_exteriorCameraRotation = 0.0f;
    float m_exteriorCameraZoom = 1.0f;
    int m_activeBuilding = -1;
    int m_pendingBuildingIndex = -1;
    float m_doorTransitionTimer = 0.0f;
    float m_forestEncounterCooldown = 0.0f;
    bool m_inForestEncounter = false;
    Vector3 m_forestEntryDir{ 0.0f, 0.0f, -1.0f };
    std::vector<std::unique_ptr<Mob>> m_forestMobs;
    // Progresso permanente delle 5 torri e loro posizioni (dal seed,
    // calcolate una volta per sessione alla prima richiesta).
    std::array<core::DungeonProgress, 5> m_dungeonProgress{};
    std::array<Vector3, 5> m_dungeonEntrances{};
    bool m_dungeonEntrancesReady = false;
    int m_activeDungeonTower = -1;
    std::vector<std::unique_ptr<Chicken>> m_wildChickens;
    float m_chickenSpawnTimer = 4.0f;
    unsigned int m_chickenSpawnRng = 0xC0FFEE42u;

    std::unique_ptr<Chicken> CreateChicken(Vector3 pos, float facingDeg);
    void UpdateWildChickenSpawner(float dt);
    std::size_t CountAliveAnimals() const;
    std::size_t CountAliveEnemies() const;

    static constexpr std::size_t kAnimalMobCap = 6;
    static constexpr std::size_t kEnemyMobCap = 8;
    static constexpr float kMobDespawnStartRadius = 28.0f;
    static constexpr float kMobDespawnDelaySec = 15.0f;
    static constexpr float kMobHardDespawnRadius = 56.0f;

    ui::InteractionMenu m_interactionMenu;

    static constexpr float MAX_STEP_HEIGHT = 1.5f;

    static constexpr int SCREEN_WIDTH = 1280;
    static constexpr int SCREEN_HEIGHT = 720;
    static constexpr const char* WINDOW_TITLE = "Isometric RPG";
std::unique_ptr<Mob> m_testMob;
};