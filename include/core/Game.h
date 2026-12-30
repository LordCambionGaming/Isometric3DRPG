#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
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
#include "world/DungeonTowers.h"
#include "rendering/HumanoidVisual.h"
#include <entities/Mob.h>
#include "ui/HUD.h"
#include "ui/InteractionMenu.h"
#include "ui/DebugMenu.h"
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
    void StartNewGameLoading(const core::Character& character, const std::string& seedText,
                             int chosenFaction = -1);
    void SetupPlayerVisuals();
    void AdvanceSessionLoading(float deltaTime);
    void AdvanceSessionLoadingStep(float deltaTime);
    float GetLoadingProgress() const;
    const std::string& GetLoadingMessage() const { return m_loadingMessage; }
    bool SaveGame();
    bool LoadGame();
    bool HasSave() const;
    // Il seed della partita in corso: testo scritto dal giocatore e numero.
    const std::string& GetWorldSeedText() const { return m_worldSeedText; }
    unsigned int GetWorldSeedValue() const { return m_worldSeedValue; }
    core::QuestLog& GetQuestLog() { return m_questLog; }
    // Missioni: consegna random verso un altro villaggio, ricompensa
    // in oro e XP in base alla distanza. La bussola punta alla meta.
    bool StartDeliveryQuest(Vector3 originVillage);
    bool CompleteQuestAt(Vector3 villageCenter);
    // Torri conquistate (crollate): missioni secondarie per loot/XP.
    int ConqueredTowerCount() const;
    // XP con level up visibile: toast a schermo quando sali di livello.
    void AwardXp(int amount);
    // Lo Stronghold: unico, lontano e nascosto, dal seed. Il portale
    // si apre con tutti i frammenti e porta al mondo infernale.
    Vector3 StrongholdPosition();
    bool NearStrongholdPortal(Vector3 pos);
    void TryOpenStrongholdPortal();
    // Fazioni: ogni villaggio appartiene a una delle tre (dal seed).
    // Le quest si prendono e si consegnano solo nella propria fazione.
    int VillageFaction(Vector3 villageCenter) const;
    int PlayerFaction();
    std::string FactionName(int faction) const;
    // Foresta elfica di Lirien: POI unico dal seed, come lo Stronghold.
    Vector3 ElvenForestPosition();
    bool NearElvenElder(Vector3 pos);
    void EnterVillageBuilding(int buildingIndex);
    void ExitVillageBuilding();
    void EnterForestEncounter();
    void ExitForestEncounter(bool forwardShortcut);
    bool IsInForestEncounter() const { return m_inForestEncounter; }
    // Torri dungeon open world: identita' = coordinate della regione.
    // Generazione tipo Minecraft: le posizioni esistono dal seed,
    // le strutture si materializzano solo vicino al giocatore
    // (UpdateStructureStreaming, una per frame al massimo).
    void UpdateStructureStreaming(Vector3 around);
    void EnterDungeon(dungeon::TowerId towerId);
    void ExitDungeon();
    bool IsInDungeon() const { return m_inDungeon; }
    dungeon::TowerId GetActiveDungeonTower() const { return m_activeDungeonTower; }
    core::DungeonProgress& GetDungeonProgress(dungeon::TowerId towerId);
    std::string DungeonTowerName(dungeon::TowerId towerId) const;
    Color DungeonTowerColor(dungeon::TowerId towerId) const;
    int DungeonTowerTier(dungeon::TowerId towerId);
    Vector3 DungeonEntrancePosition(dungeon::TowerId towerId);
    float DungeonTowerYaw(dungeon::TowerId towerId);
    Vector3 DungeonDoorPosition(dungeon::TowerId towerId);
    bool NearDungeonDoor(dungeon::TowerId towerId, Vector3 pos);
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
    void SpawnDebugEntity(int kind);
    void ClearDebugEntities();
    bool IsDebugMenuOpen() const { return m_debugMenu.IsOpen(); }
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
    // Encounter foresta densa: conta gli alberi veri intorno al player,
    // apre la prova di Percezione sulla board e ne applica l'esito.
    int CountTreesAround(Vector3 pos) const;
    void StartForestPerceptionCheck();
    void ProcessForestCheckOutcome();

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
    Vector3 m_lastNavBoundsPos{ 1e9f, 0.0f, 1e9f }; // refresh bounds al muoversi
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
    std::string m_loadingMessage = "";
    core::Character m_pendingCharacter;
    int m_pendingFaction = -1;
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
    float m_forestEncounterCooldown = 0.0f;      // secondi prima del prossimo encounter
    float m_forestEncounterStepCooldown = 0.0f;  // metri da percorrere prima del prossimo
    int m_forestLastTileX = 0;                   // ultima casella controllata per l'encounter
    int m_forestLastTileZ = 0;
    bool m_forestTileReady = false;
    bool m_forestCheckPending = false;           // esito Percezione da applicare
    bool m_forestCheckRolled = false;
    int m_forestCheckValue = 0;
    int m_forestCheckMod = 0;
    bool m_inForestEncounter = false;
    Vector3 m_forestEntryDir{ 0.0f, 0.0f, -1.0f };
    std::vector<std::unique_ptr<Mob>> m_forestMobs;
    // Torri MATERIALIZZATE (il giocatore si e' avvicinato): solo queste
    // esistono davvero nel mondo, con terreno appiattito, ostacolo
    // stradale e sentiero. Non si potano: sono poche (una per regione
    // visitata) e tenerle garantisce che la torre resti identica.
    // Il progresso permanente per id si salva nel quick save; le
    // posizioni NON si salvano, si ricalcolano dal seed.
    std::map<dungeon::TowerId, dungeon::TowerInstance> m_towers;
    std::map<dungeon::TowerId, core::DungeonProgress> m_dungeonProgress;
    bool m_inDungeon = false;
    dungeon::TowerId m_activeDungeonTower = 0;
    // Stronghold: la posizione (sito) si risolve dal seed una volta e
    // resta in cache per bussola/indizi; la struttura si materializza
    // (terreno appiattito, ostacolo, sentiero) solo da vicino.
    bool m_strongholdSiteReady = false;
    bool m_strongholdMaterialized = false;
    bool m_strongholdPathAdded = false;
    Vector3 m_strongholdPos{};
    bool m_inStrongholdDungeon = false;
    // Foresta elfica: sito dal seed, materializza solo da vicino.
    bool m_elvenSiteReady = false;
    bool m_elvenMaterialized = false;
    Vector3 m_elvenPos{};
    int m_elfDialogueLine = -1; // -1 chiuso, 0..n battute rivelazione
    std::array<HumanoidVisual, 3> m_elves;
    bool m_elvesReady = false;
    float m_sunReturnValue = 0.0f; // sale a 1 dopo il finale (alba)
    std::string m_toastText;      // messaggio temporaneo (level up, indizi)
    float m_toastTimer = 0.0f;
    float m_exploreDistance = 0.0f; // metri percorsi: XP esplorazione
    Vector3 m_lastExplorePos{};
    bool m_exploreReady = false;
    // Materializza una singola torre (chiamata solo da vicino o
    // entrando nel dungeon) e risolve il sito dello Stronghold.
    void MaterializeTower(dungeon::TowerId towerId);
    void ResolveStrongholdSite();
    void MaterializeStronghold();
    void ResolveElvenForestSite();
    void MaterializeElvenForest();
    void RenderElvenForest();
    void RenderStoryOverlays(); // dialogo elfi + schermata finale (click)
    void UpdateStory(); // avanza il capitolo quando le condizioni ci sono
    void GrantStrongholdClue(); // sigillo elfico da missioni e torri
    void RenderStronghold(); // fortezza del Culto del Vespro Eterno
    std::vector<std::unique_ptr<Chicken>> m_wildChickens;
    float m_chickenSpawnTimer = 4.0f;
    unsigned int m_chickenSpawnRng = 0xC0FFEE42u;

    std::unique_ptr<Chicken> CreateChicken(Vector3 pos, float facingDeg);
    void UpdateWildChickenSpawner(float dt);
    void GrantChickenDrop(); // bottino gallina: carne, piume, a volte uovo
    std::size_t CountAliveAnimals() const;
    std::size_t CountAliveEnemies() const;

    static constexpr std::size_t kAnimalMobCap = 6;
    static constexpr std::size_t kEnemyMobCap = 8;
    static constexpr float kMobDespawnStartRadius = 28.0f;
    static constexpr float kMobDespawnDelaySec = 15.0f;
    static constexpr float kMobHardDespawnRadius = 56.0f;

    ui::InteractionMenu m_interactionMenu;
    DebugMenu m_debugMenu;
    std::vector<std::unique_ptr<Entity>> m_debugEntities;

    static constexpr float MAX_STEP_HEIGHT = 1.5f;

    static constexpr int SCREEN_WIDTH = 1280;
    static constexpr int SCREEN_HEIGHT = 720;
    static constexpr const char* WINDOW_TITLE = "Isometric RPG";
std::unique_ptr<Mob> m_testMob;
};