#include "ui/GothicTheme.h"
#include "core/Game.h"

#include "navigation/NavigationSystem.h"

#include "states/GameState.h"

#include "states/PauseState.h"

#include "states/MainMenuState.h"

#include "states/DiceRollState.h"

#include "states/PlayingState.h"

#include "states/LoadingState.h"

#include "states/VillageInteractionState.h"

#include "states/VillageInteriorState.h"

#include "states/ForestEncounterState.h"
#include "states/DungeonState.h"
#include "world/DungeonTowers.h"

#include "entities/Player.h"
#include "entities/Chicken.h"

#include "core/Timer.h"

#include "core/KeyBindings.h"

#include "core/Localization.h"

#include "core/SaveGame.h"

#include "rendering/Renderer.h"

#include "rendering/Camera3DController.h"

#include "world/World.h"

#include "world/Chunk.h"

#include "world/Village.h"

#include "assets/AssetManager.h"

#include "audio/AudioManager.h"

#include "ui/HUD.h"

#include <raylib.h>

#include "ui/InteractionMenu.h"

#include "rendering/ItemVisuals.h" 

#include "world/TerrainGenerator.h"
#include "world/WorldSeed.h"

#include <raymath.h>

#include <iostream>

#include <cmath>

#include <algorithm>

#include "utils/Logger.h"

#include <cstdarg>

#include <cstdio>



static void RaylibLogToFile(int level, const char* text, va_list args) {

    char buffer[1024];

    vsnprintf(buffer, sizeof(buffer), text, args);

    switch (level) {

        case LOG_ERROR:   Logger::LogError(buffer);   break;

        case LOG_FATAL:   Logger::LogFatal(buffer);   break;

        case LOG_WARNING: Logger::LogWarning(buffer); break;

        case LOG_DEBUG:   Logger::LogDebug(buffer);   break;

        default:          Logger::LogInfo(buffer);    break;

    }

    printf("%s\n", buffer);   // la callback sostituisce l'output di default: lo rimettiamo

}

// Dati stradali dei villaggi per World: ostacoli (mura/case, le
// strade esterne non li attraversano) e porte (le strade esterne
// arrivano al varco, non al centro dentro le mura). Da chiamare
// prima di ogni UpdateRoadNetwork che puo' costruire strade nuove.
static void SyncVillageRoadData(World* world, Village* village) {
    if (!world || !village) return;
    world->SetRoadObstacles(village->RoadExclusionBounds());
    std::vector<std::pair<Vector2, Vector2>> gates;
    for (const auto& [center, gate] : village->VillageGates())
        gates.emplace_back(Vector2{ center.x, center.z },
                           Vector2{ gate.x, gate.z });
    world->SetVillageGates(gates);
}

// Encounter nella foresta densa (regole di lordcambion, 2026-12-28).
// Numeri da tarare qui, in un posto solo:
// - raggio e soglia: quanti alberi veri nelle caselle intorno al
//   player fanno "foresta densa" (il bioma da solo non basta);
// - probabilita' a ogni casella densa nuova in cui entri;
// - CD della prova di Percezione (Saggezza) per evitarlo;
// - cooldown dopo encounter o tiro riuscito: secondi E metri.
constexpr int kForestTreeRadius = 2;        // caselle intorno: area 5x5
constexpr int kForestDenseTreeCount = 4;    // alberi veri minimi in quell'area
constexpr int kForestEncounterChance = 15;  // percentuale per casella densa nuova
constexpr int kForestPerceptionDc = 12;     // CD Percezione per accorgersi del pericolo
constexpr float kForestCooldownSeconds = 30.0f;
constexpr float kForestCooldownMetres = 30.0f;





Game::Game()

    : m_isRunning(false)

    , m_debugMode(false)

    , m_gameState(nullptr)

    , m_renderer(nullptr)

    , m_camera(nullptr)

    , m_world(nullptr)

    , m_assetManager(nullptr)

    , m_audioManager(nullptr)

    , m_timer(nullptr)

    , m_hud(nullptr)

    , m_combatSystem(nullptr)

    , m_lightingSystem(nullptr)

{

}



Game::~Game() {

    Shutdown();

}



bool Game::Initialize() {

    try {

        Logger::Initialize();                    // crea logs/game.log

        SetTraceLogCallback(RaylibLogToFile);



        lang::Initialize();

        SetTraceLogLevel(LOG_WARNING); // la console non va piu' controllata: silenzia i log informativi di raylib, restano warning/errori



        m_timer = std::make_unique<Timer>();

        m_assetManager = std::make_unique<AssetManager>();

        m_audioManager = std::make_unique<AudioManager>();

        m_renderer = std::make_unique<Renderer>();

        m_camera = std::make_unique<Camera3DController>();

        m_world = std::make_unique<World>();

        m_hud = std::make_unique<HUD>();

        m_combatSystem = std::make_unique<core::CombatSystem>();

        m_combatSystem->Initialize();



        m_lightingSystem = std::make_unique<core::LightingSystem>();

        // NOTE: LightingSystem::Initialize() (LoadShader) is called AFTER InitWindow below.



        if (!m_renderer->Initialize(SCREEN_WIDTH, SCREEN_HEIGHT, WINDOW_TITLE)) {

            TraceLog(LOG_ERROR, "Failed to initialize renderer!");

            return false;

        }



        core::KeyBindings::Load();



        // Shaders require an active OpenGL context: must be loaded after InitWindow.

        m_lightingSystem->Initialize();



        m_lightingSystem->InitShadows(2048);

        Village::SetCubeShader(m_lightingSystem->GetShader());

        if (!m_assetManager->Initialize()) {

            TraceLog(LOG_ERROR, "Failed to initialize asset manager!");

            return false;

        }



        if (!m_audioManager->Initialize()) {

            TraceLog(LOG_ERROR, "Failed to initialize audio manager!");

            return false;

        }



        m_camera->Initialize();

        m_camera->SetIsometricView();



        WorldConfig worldConfig;

        // Mondo provvisorio dietro il menu: la sessione vera (nuova partita
        // o caricamento) lo ricrea col seed scelto/salvato.
        worldConfig.seed = worldseed::kLegacySeed;

        worldConfig.chunkSize = 16;

        worldConfig.tileSize = 1.0f;

        worldConfig.renderDistance = 3;



        m_world->SetGlobalShader(m_lightingSystem->GetShader());

        auto loadForestModel = [&](const char* path) -> Model* {
            Model* m = m_assetManager ? m_assetManager->LoadModel(path) : nullptr;
            if (m && m_lightingSystem) {
                for (int mat = 0; mat < m->materialCount; ++mat)
                    m->materials[mat].shader = m_lightingSystem->GetShader();
            }
            return m;
        };
        m_world->SetForestTreeModels(
            loadForestModel("models/village/props/tree_round.glb"),
            loadForestModel("models/village/props/tree_pine.glb"));

        if (!m_world->Initialize(worldConfig)) {

            TraceLog(LOG_ERROR, "Failed to initialize world!");

            return false;

        }



        // Spawn provvisorio all'origine: quello vero (Village::FindSpawnPosition, costoso: scansiona

        // chunk su chunk) viene calcolato solo quando si avvia davvero una sessione, in modo incrementale,

        // in Game::CreateGameSession() + Game::AdvanceSessionLoading() (loading screen), cosi' l'avvio

        // dell'app non resta bloccato a cercare uno spawn prima ancora di mostrare il menu principale.

        const float spawnX = 0.5f * worldConfig.tileSize;

        const float spawnY = 0.0f;

        const float spawnZ = 0.5f * worldConfig.tileSize;



        m_itemVisuals = std::make_unique<ItemVisuals>(m_assetManager.get(), m_lightingSystem->GetShader());

        m_player = std::make_unique<Player>();
        m_player->SetTileSize(worldConfig.tileSize);
        m_player->SetItemVisuals(m_itemVisuals.get());
        SetupPlayerVisuals();

        m_player->SetPosition({spawnX, spawnY, spawnZ});

        m_world->SetPlayerPosition({spawnX, spawnY, spawnZ});



        m_navigation.Initialize(m_world.get(), MAX_STEP_HEIGHT);



        m_renderer->SetWorld(m_world.get());

        m_renderer->SetCamera(m_camera.get());



        m_gameState = std::make_unique<MainMenuState>(this);

        m_gameState->Enter();



        m_isRunning = true;

        m_debugMode = false; // debug spento: F3 lo attiva



        return true;

    }

    catch (const std::exception& e) {

        TraceLog(LOG_ERROR, "Exception during initialization: %s", e.what());

        return false;

    }

}



void Game::Run() {

    while (m_isRunning && !m_renderer->ShouldClose()) {

        m_timer->Update();

        // Clamp difensivo: un deltaTime anomalo (hitch, breakpoint, primo frame) non deve far

        // esplodere camera/movimento/streaming dei chunk in un frame solo.

        const float deltaTime = std::min(m_timer->GetDeltaTime(), 0.1f);



        HandleInput();

        Update(deltaTime);

        Render();

    }

}



void Game::SetState(std::unique_ptr<GameState> state) {

    if (m_gameState) { m_gameState->Exit(); }

    m_gameState = std::move(state);

    m_stateChangedThisFrame = true;

    if (m_gameState) m_gameState->Enter();

}



void Game::OpenOverlayState(std::unique_ptr<GameState> overlay) {
    if (m_suspendedState) return; // un solo livello di sospensione
    m_suspendedState = std::move(m_gameState); // niente Exit: resta vivo
    m_gameState = std::move(overlay);
    m_stateChangedThisFrame = true;
    if (m_gameState) m_gameState->Enter();
}

bool Game::ResumeSuspendedState() {
    if (!m_suspendedState) return false;
    if (m_gameState) m_gameState->Exit(); // qui la board applica il danno
    m_gameState = std::move(m_suspendedState);
    m_stateChangedThisFrame = true;
    if (m_gameState) m_gameState->Enter(); // DungeonState riconosce la ripresa
    return true;
}

void Game::Shutdown() {

    if (m_gameState) {

        m_gameState->Exit();

        m_gameState.reset();

    }

    m_suspendedState.reset();



    if (m_testMob) m_testMob.reset();
    m_wildChickens.clear();
    m_chickenSpawnTimer = 4.0f;
    m_forestMobs.clear();
    m_forestEncounterCooldown = 0.0f;
    m_forestEncounterStepCooldown = 0.0f;
    m_forestTileReady = false;
    m_forestCheckPending = false;
    m_inForestEncounter = false;
    m_dungeonProgress.clear();
    m_towers.clear();
    m_strongholdSiteReady = false;
    m_strongholdMaterialized = false;
    m_strongholdPathAdded = false;
    m_elvenSiteReady = false;
    m_elvenMaterialized = false;
    m_elfDialogueLine = -1;
    m_inStrongholdDungeon = false;
    m_sunReturnValue = 0.0f;
    m_inDungeon = false;

    if (m_world) m_world.reset();

    if (m_hud) m_hud.reset();

    if (m_audioManager) m_audioManager.reset();

    m_itemVisuals.reset();

    if (m_assetManager) m_assetManager.reset();

    if (m_camera) m_camera.reset();

    if (m_renderer) m_renderer.reset();

    if (m_timer) m_timer.reset();

    if (m_combatSystem) m_combatSystem.reset();

    if (m_lightingSystem) {

        m_lightingSystem->Unload();

        m_lightingSystem.reset();

    }

    Village::UnloadResources();
    ui::theme::UnloadFonts();
    Logger::Shutdown();

    m_isRunning = false;

}



// Avvia la generazione di una sessione (mondo + spawn + villaggio) in modo NON bloccante: prepara solo

// l'elenco dei passi da fare (chunk da caricare, modelli del villaggio, NPC) e passa a LoadingState.

// Il lavoro vero e proprio viene spalmato su piu' frame da AdvanceSessionLoading().

void Game::CreateGameSession() {

    WorldConfig worldConfig;

    worldConfig.seed = m_worldSeedValue;

    worldConfig.chunkSize = 16;

    worldConfig.tileSize = 1.0f;

    worldConfig.renderDistance = 3;



    if (!m_world) m_world = std::make_unique<World>();

    if (!m_world->IsInitialized()) {

        m_world->SetGlobalShader(m_lightingSystem->GetShader());

        auto loadForestModel = [&](const char* path) -> Model* {
            Model* m = m_assetManager ? m_assetManager->LoadModel(path) : nullptr;
            if (m && m_lightingSystem) {
                for (int mat = 0; mat < m->materialCount; ++mat)
                    m->materials[mat].shader = m_lightingSystem->GetShader();
            }
            return m;
        };
        m_world->SetForestTreeModels(
            loadForestModel("models/village/props/tree_round.glb"),
            loadForestModel("models/village/props/tree_pine.glb"));

        m_world->Initialize(worldConfig);

    } else if (m_world->GetSeed() != worldConfig.seed) {
        m_world->SetSeed(worldConfig.seed);
    }



    // Chunk minimi attorno all'origine, necessari per poter cercare uno spawn valido.

    const int preRadius = 1;

    for (int cx = -preRadius; cx <= preRadius; ++cx) {

        for (int cz = -preRadius; cz <= preRadius; ++cz) {

            if (!m_world->GetChunk(cx, cz)) m_world->LoadChunkAt(cx, cz);

        }

    }



        const Vector3 spawn = Village::FindSpawnPosition(*m_world);



    // 1. Registra/asciuga l'area PRIMA di leggere la quota

    float r = 35.0f + (World::VillageHash(spawn.x, spawn.z, worldseed::SeedSalt(m_world->GetSeed(), worldseed::System::Villages)) * 15.0f);

    m_world->ForceDryArea(spawn.x, spawn.z, r);



    // 2. Crea player

    if (!m_player) m_player = std::make_unique<Player>();

    m_player->SetTileSize(worldConfig.tileSize);

    m_player->SetItemVisuals(m_itemVisuals.get());

    SetupPlayerVisuals();



    // 3. Quota DOPO il flatten: 6.0 = villageHeight usato in World::ForceDryArea.

    //    Se il chunk attorno allo spawn non è ancora caricato, GetHeightAt darebbe

    //    il valore procedurale (sbagliato): usiamo direttamente la costante del flatten.

    Vector3 spawnPos = spawn;
    spawnPos.y = m_world->GetHeightAt(spawnPos.x, spawnPos.z);

    m_player->SetPosition(spawnPos);

    m_world->SetPlayerPosition(spawnPos);



    m_questLog.story.playerFaction = m_pendingFaction;
    m_village = std::make_unique<Village>(spawn);
    m_village->SetVillageFaction(spawn, VillageFaction(spawn));

    if (m_camera) m_camera->CenterOn(spawnPos);

    m_navigation.Initialize(m_world.get(), MAX_STEP_HEIGHT);

    

    m_hoveredNpc = nullptr;

    m_testMob.reset();
    if (m_assetManager) {
        if (!m_chickenModel) {
            m_chickenModel = m_assetManager->LoadModel("models/entities/gallo.glb");
            if (m_chickenModel && m_lightingSystem) {
                for (int mat = 0; mat < m_chickenModel->materialCount; ++mat)
                    m_chickenModel->materials[mat].shader = m_lightingSystem->GetShader();
            }
            m_chickenAnims = m_assetManager->LoadAnimations("models/entities/gallo.glb", m_chickenAnimCount);
        }
    }
    {
        const float ts = m_world ? m_world->GetConfig().tileSize : 1.0f;
        Vector3 chickenPos = {
            (std::floor((spawnPos.x + 2.0f) / ts) + 0.5f) * ts,
            spawnPos.y,
            (std::floor((spawnPos.z + 1.0f) / ts) + 0.5f) * ts
        };
        m_testMob = CreateChicken(chickenPos, 35.0f);
        m_wildChickens.clear();
        m_chickenSpawnTimer = 4.0f;
    }

    m_hoveredMob = nullptr;



    // Elenco dei chunk attorno allo spawn, ordinati per distanza: verranno caricati un po' per frame.

    m_sessionChunks.clear();

    int spawnChunkX = 0, spawnChunkZ = 0;

    m_world->WorldToChunk(spawn.x, spawn.z, spawnChunkX, spawnChunkZ);

    const int radius = m_world->GetGenerationRadius();

    for (int dx = -radius; dx <= radius; ++dx) {

        for (int dz = -radius; dz <= radius; ++dz) {

            if (dx * dx + dz * dz <= radius * radius) {

                m_sessionChunks.push_back({ spawnChunkX + dx, spawnChunkZ + dz });

            }

        }

    }

    std::sort(m_sessionChunks.begin(), m_sessionChunks.end(),

        [](const std::pair<int, int>& a, const std::pair<int, int>& b) {

            const int da = a.first * a.first + a.second * a.second;

            const int db = b.first * b.first + b.second * b.second;

            return da < db;

        });

    m_sessionChunkIndex = 0;



    // Modelli del villaggio e NPC: caricati un po' per frame in AdvanceSessionLoading(), non qui.

    m_sessionVillageAssets = m_village->RequiredModelAssets();

    m_sessionVillageAssetIndex = 0;

    m_sessionNpcAssetIndex = 0;

    m_sessionNpcLoadStage = 0;



    m_sessionLoadTotalSteps = static_cast<int>(m_sessionChunks.size() + m_sessionVillageAssets.size() + 1 + 1);

    m_sessionLoadCompletedSteps = 0;

    m_sessionLoadTimer = 0.0f;

    m_loadingMessage = lang::Get("loading.world");
    TraceLog(LOG_INFO, "[LOADING] passi totali: %d (chunk %d, modelli %d)", m_sessionLoadTotalSteps, (int)m_sessionChunks.size(), (int)m_sessionVillageAssets.size());

    m_sessionLoading = true;

    m_sessionLoadComplete = false;



    SetState(std::make_unique<LoadingState>(this));

}



// Chiamato ogni frame da LoadingState mentre m_sessionLoading e' true: fa avanzare il caricamento

// di un passo ogni ~25ms (budget), cosi' il frame resta leggero e la barra di progresso si muove.

void Game::AdvanceSessionLoading(float deltaTime) {
    // Piu' passi per frame con budget di tempo: la barra avanza
    // sempre e il caricamento finisce in pochi secondi anche con
    // tanti modelli. Almeno un passo a frame, garantito.
    const double start = GetTime();
    do {
        AdvanceSessionLoadingStep(deltaTime);
    } while (m_sessionLoading && GetTime() - start < 0.012);
}

void Game::AdvanceSessionLoadingStep(float deltaTime) {

    (void)deltaTime;

    if (!m_sessionLoading) return;



    if (m_sessionChunkIndex < m_sessionChunks.size()) {

        const std::pair<int, int>& coord = m_sessionChunks[m_sessionChunkIndex];

        if (!m_world->GetChunk(coord.first, coord.second)) {

            m_world->LoadChunkAt(coord.first, coord.second);

        }

        m_sessionChunkIndex++;

        m_sessionLoadCompletedSteps++;

        m_loadingMessage = lang::Get("loading.terrain");

        if (m_audioManager) m_audioManager->UpdateMusic();



        // FIX: appena l'ultimo chunk e' stato caricato, asciuga le aree villaggio sui

        // chunk ORA presenti in m_chunks. In CreateGameSession ForceDryArea girava quando

        // i chunk attorno allo spawn non erano ancora caricati (spawn spesso fuori dai 9

        // chunk di preRadius), quindi l'acqua restava. Qui invece tutti i chunk della

        // sessione sono caricati e ForceDryArea li trova.

        if (m_sessionChunkIndex == m_sessionChunks.size() && m_village && m_world) {

            SyncVillageRoadData(m_world.get(), m_village.get());

            for (const Vector3& center : m_village->GetVillageCenters()) {

                const float rr = 35.0f + (World::VillageHash(center.x, center.z, worldseed::SeedSalt(m_world->GetSeed(), worldseed::System::Villages)) * 15.0f);

                m_world->ForceDryArea(center.x, center.z, rr);

            }

            m_world->UpdateRoadNetwork(m_player ? m_player->GetPosition() : Vector3{ 0.0f, 0.0f, 0.0f });

        }

        return;

    }



    if (m_sessionVillageAssetIndex < m_sessionVillageAssets.size()) {

        const std::string& asset = m_sessionVillageAssets[m_sessionVillageAssetIndex];

        const std::string modelPath = "models/" + asset;

        Model* model = m_assetManager->LoadModel(modelPath);

        if (model) {

            for (int material = 0; material < model->materialCount; ++material)

                model->materials[material].shader = m_lightingSystem->GetShader();

        }

        m_village->SetModel(asset, model);

        m_sessionVillageAssetIndex++;

        m_sessionLoadCompletedSteps++;

        m_loadingMessage = lang::Get("loading.village");

        if (m_audioManager) m_audioManager->UpdateMusic();

        return;

    }



    // Abitanti veri sul modello del player: un passo di caricamento
    // per tutti, i modelli sono in cache nell'AssetManager.
    if (m_sessionNpcAssetIndex < 1) {
        if (m_village && m_assetManager && m_lightingSystem) {
            Shader lighting = m_lightingSystem->GetShader();
            m_village->SetHumanoidAssets(m_assetManager.get(), &lighting);
        }
        m_sessionNpcAssetIndex++;
        m_sessionLoadCompletedSteps++;
        m_loadingMessage = lang::Get("loading.inhabitants");
        TraceLog(LOG_INFO, "[LOADING] abitanti: %d/%d", m_sessionLoadCompletedSteps, m_sessionLoadTotalSteps);
        if (m_audioManager) m_audioManager->UpdateMusic();
        return;
    }



    // Ultimo passo: collega il villaggio alla navigazione, poi si entra in gioco.
    TraceLog(LOG_INFO, "[LOADING] ultimo passo: navigazione %d/%d", m_sessionLoadCompletedSteps, m_sessionLoadTotalSteps);
    RefreshNavigationBounds();
    TraceLog(LOG_INFO, "[LOADING] bounds ok");

    m_navigation.SetOccupiedTiles(m_village->NpcPositions());
    TraceLog(LOG_INFO, "[LOADING] occupate ok");

    // Assicura che il player sia esattamente sulla quota reale del terreno asciugato
    if (m_player && m_world && !m_loadingSave) {
        Vector3 curPos = m_player->GetPosition();
        curPos.y = m_world->GetHeightAt(curPos.x, curPos.z);
        m_player->SetPosition(curPos);
        m_world->SetPlayerPosition(curPos);
        if (m_camera) m_camera->CenterOn(curPos);
    }

    m_sessionLoadCompletedSteps++;

    m_sessionLoadComplete = true;

    TraceLog(LOG_INFO, "[LOADING] finish...");
    FinishSessionLoading();
    TraceLog(LOG_INFO, "[LOADING] entrato in gioco");

}



float Game::GetLoadingProgress() const {

    if (m_sessionLoadTotalSteps <= 0) return 1.0f;

    return std::min(1.0f, static_cast<float>(m_sessionLoadCompletedSteps) / static_cast<float>(m_sessionLoadTotalSteps));

}



// Applica il personaggio appena creato o il salvataggio in corso di caricamento, poi entra in gioco.

void Game::FinishSessionLoading() {

    m_sessionLoading = false;



    if (m_hasPendingCharacter) {

        if (m_player) m_player->SetCharacter(m_pendingCharacter);

        m_hasPendingCharacter = false;

        SetupPlayerVisuals();

    }



    if (m_loadingSave) {

        if (m_player) {

            m_player->SetCharacter(m_pendingSaveData.character);

            m_player->SetPosition(m_pendingSaveData.playerPosition);

        }

        m_questLog = m_pendingSaveData.quests;
        m_dungeonProgress = m_pendingSaveData.dungeon;
        m_towers.clear();
        m_strongholdSiteReady = false;
    m_strongholdMaterialized = false;
    m_strongholdPathAdded = false;
    m_elvenSiteReady = false;
    m_elvenMaterialized = false;
    m_elfDialogueLine = -1;
    m_inStrongholdDungeon = false;
    m_sunReturnValue = m_questLog.story.sunRestored ? 1.0f : 0.0f;
    
        SetupPlayerVisuals();

        if (m_world) m_world->SetPlayerPosition(m_pendingSaveData.playerPosition);

        if (m_pendingSaveData.hasTestMob && m_testMob &&

            m_pendingSaveData.testMobMaxHP == m_testMob->GetMaxHP()) {

            m_testMob->SetPosition(m_pendingSaveData.testMobPosition);

            m_testMob->TakeDamage(m_testMob->GetCurrentHP() - m_pendingSaveData.testMobCurrentHP);

        }

        if (m_lightingSystem) m_lightingSystem->SetTimeOfDay(m_pendingSaveData.timeOfDay);

        m_loadingSave = false;

    }



    if (m_renderer) {

        m_renderer->SetWorld(m_world.get());

        m_renderer->SetCamera(m_camera.get());

    }

    if (m_audioManager) {

        // Keep music playing per user request

        m_audioManager->PlaySound("sounds/play.mp3");

    }



    m_interactionMenu.Close();

    m_hoveredMob = nullptr;

    m_hoverTileX = -1;

    m_hoverTileZ = -1;

    m_cameraLocked = true;

if (m_camera && m_player) m_camera->CenterOn(m_player->GetPosition());

    SetState(std::make_unique<PlayingState>(this));

}



void Game::SetupPlayerVisuals() {
    if (!m_player || !m_assetManager) return;

    const core::Character& character = m_player->GetCharacter();
    const bool isFemale = (character.appearance.gender == core::Gender::Female);
    const std::string bodyModelPath = isFemale
        ? "models/characters/bases/human_female_base.glb"
        : "models/characters/bases/human_male_base.glb";

    m_playerModel = m_assetManager->LoadModel(bodyModelPath);
    if (!m_playerModel) {
        TraceLog(LOG_WARNING, "[PLAYER VISUAL] Could not load %s, falling back to player_animated.glb", bodyModelPath.c_str());
        m_playerModel = m_assetManager->LoadModel("models/entities/player_animated.glb");
    }

    if (m_playerModel) {
        if (m_lightingSystem) {
            for (int i = 0; i < m_playerModel->materialCount; ++i) {
                m_playerModel->materials[i].shader = m_lightingSystem->GetShader();
            }
        }

        // Apply skin color palette to body model
        // In character_customization.json: 0=areola, 1=skin, 2=brows, 3=sclera, 4=iris, 5=pupil, 6=glint, 7=nipple
        // Palettes: 0: porcelain, 1: fair_warm, 2: tan, 3: warm_medium, 4: olive, 5: brown, 6: deep_brown, 7: dark
        static const Color s_skinPalettes[20] = {
            { (unsigned char)(0.86f * 255), (unsigned char)(0.70f * 255), (unsigned char)(0.60f * 255), 255 },
            { (unsigned char)(0.77f * 255), (unsigned char)(0.515f * 255), (unsigned char)(0.365f * 255), 255 },
            { (unsigned char)(0.66f * 255), (unsigned char)(0.43f * 255), (unsigned char)(0.30f * 255), 255 },
            { (unsigned char)(0.57f * 255), (unsigned char)(0.335f * 255), (unsigned char)(0.225f * 255), 255 },
            { (unsigned char)(0.47f * 255), (unsigned char)(0.31f * 255), (unsigned char)(0.20f * 255), 255 },
            { (unsigned char)(0.38f * 255), (unsigned char)(0.23f * 255), (unsigned char)(0.16f * 255), 255 },
            { (unsigned char)(0.30f * 255), (unsigned char)(0.18f * 255), (unsigned char)(0.13f * 255), 255 },
            { (unsigned char)(0.19f * 255), (unsigned char)(0.105f * 255), (unsigned char)(0.075f * 255), 255 },
            { 242, 214, 190, 255 }, // ivory
            { 238, 195, 180, 255 }, // pale_rose
            { 232, 198, 175, 255 }, // fair_cool
            { 225, 180, 135, 255 }, // golden_fair
            { 205, 155, 105, 255 }, // honey
            { 180, 120, 75, 255 }, // amber
            { 165, 125, 85, 255 }, // warm_olive
            { 125, 80, 55, 255 }, // rich_brown
            { 85, 55, 40, 255 }, // ebony
            { 60, 38, 28, 255 }, // deep_ebony
            { 200, 185, 170, 255 }, // ashen
            { 215, 160, 115, 255 }, // sun_kissed
        };
        const int skinIdx = std::clamp(character.appearance.skinColorIndex, 0, 19);
        const Color skinCol = s_skinPalettes[skinIdx];

        // Raylib carica i materiali GLTF con offset +1: materials[0]=default, materials[1]=Areola, materials[2]=Skin, ..., materials[8]=Nipple
        if (m_playerModel->materialCount > 2) {
            m_playerModel->materials[2].maps[MATERIAL_MAP_DIFFUSE].color = skinCol;
        }
        if (m_playerModel->materialCount > 1) {
            m_playerModel->materials[1].maps[MATERIAL_MAP_DIFFUSE].color = Color{
                (unsigned char)(skinCol.r * 0.88f), (unsigned char)(skinCol.g * 0.73f), (unsigned char)(skinCol.b * 0.72f), 255
            };
        }
        if (m_playerModel->materialCount > 8) {
            m_playerModel->materials[8].maps[MATERIAL_MAP_DIFFUSE].color = Color{
                (unsigned char)(skinCol.r * 0.82f), (unsigned char)(skinCol.g * 0.63f), (unsigned char)(skinCol.b * 0.62f), 255
            };
        }

        m_playerAnims = m_assetManager->LoadAnimations(bodyModelPath, m_playerAnimCount);
    }

    // Load hair model
    m_playerHairModel = nullptr;
    const std::string& hairStyle = character.appearance.hairStyle;
    if (!hairStyle.empty() && hairStyle != "bald" && hairStyle != "none") {
        const std::string hairModelPath = "models/characters/bases/hair_" +
            std::string(isFemale ? "female_" : "male_") + hairStyle + ".glb";
        m_playerHairModel = m_assetManager->LoadModel(hairModelPath);
        if (m_playerHairModel) {
            if (m_lightingSystem) {
                for (int i = 0; i < m_playerHairModel->materialCount; ++i) {
                    m_playerHairModel->materials[i].shader = m_lightingSystem->GetShader();
                }
            }

            // Hair palette
            static const Color s_hairPalettes[40] = {
                { (unsigned char)(0.025f * 255), (unsigned char)(0.018f * 255), (unsigned char)(0.016f * 255), 255 }, // black
                { (unsigned char)(0.10f * 255),  (unsigned char)(0.040f * 255), (unsigned char)(0.020f * 255), 255 }, // dark_brown
                { (unsigned char)(0.30f * 255),  (unsigned char)(0.085f * 255), (unsigned char)(0.030f * 255), 255 }, // chestnut
                { (unsigned char)(0.50f * 255),  (unsigned char)(0.320f * 255), (unsigned char)(0.110f * 255), 255 }, // dark_blonde
                { (unsigned char)(0.72f * 255),  (unsigned char)(0.460f * 255), (unsigned char)(0.130f * 255), 255 }, // blonde
                { (unsigned char)(0.55f * 255),  (unsigned char)(0.160f * 255), (unsigned char)(0.050f * 255), 255 }, // ginger
                { (unsigned char)(0.48f * 255),  (unsigned char)(0.075f * 255), (unsigned char)(0.025f * 255), 255 }, // auburn
                { (unsigned char)(0.48f * 255),  (unsigned char)(0.500f * 255), (unsigned char)(0.550f * 255), 255 }, // silver
                { (unsigned char)(0.86f * 255),  (unsigned char)(0.860f * 255), (unsigned char)(0.880f * 255), 255 }, // white
                { (unsigned char)(0.84f * 255),  (unsigned char)(0.770f * 255), (unsigned char)(0.610f * 255), 255 }, // platinum
                { 38, 32, 92, 255 }, // josuke_violet
                { 12, 16, 40, 255 }, // blue_black
                { 24, 38, 110, 255 }, // midnight_blue
                { 35, 80, 200, 255 }, // royal_blue
                { 90, 170, 235, 255 }, // sky_blue
                { 170, 215, 245, 255 }, // ice_blue
                { 40, 200, 195, 255 }, // turquoise
                { 20, 130, 130, 255 }, // teal
                { 25, 160, 90, 255 }, // emerald
                { 55, 170, 60, 255 }, // green
                { 150, 230, 180, 255 }, // mint
                { 245, 210, 50, 255 }, // yellow
                { 240, 175, 35, 255 }, // golden_yellow
                { 240, 120, 30, 255 }, // orange
                { 190, 95, 45, 255 }, // copper
                { 225, 35, 35, 255 }, // bright_red
                { 170, 20, 45, 255 }, // crimson
                { 110, 25, 45, 255 }, // burgundy
                { 245, 150, 190, 255 }, // pink
                { 235, 70, 150, 255 }, // hot_pink
                { 250, 205, 220, 255 }, // pastel_pink
                { 190, 170, 235, 255 }, // lavender
                { 155, 115, 225, 255 }, // light_violet
                { 120, 65, 200, 255 }, // violet
                { 95, 40, 150, 255 }, // purple
                { 210, 45, 180, 255 }, // magenta
                { 120, 100, 85, 255 }, // ash_brown
                { 165, 115, 70, 255 }, // light_brown
                { 220, 170, 95, 255 }, // honey_blonde
                { 55, 55, 62, 255 }, // charcoal
            };
            const int hairColIdx = std::clamp(character.appearance.hairColorIndex, 0, 39);
            const Color hairCol = s_hairPalettes[hairColIdx];
            for (int i = 0; i < m_playerHairModel->materialCount; ++i) {
                m_playerHairModel->materials[i].maps[MATERIAL_MAP_DIFFUSE].color = hairCol;
            }
            // Eyebrows on the body model: material 3 (GLTF material 2)
            if (m_playerModel && m_playerModel->materialCount > 3) {
                m_playerModel->materials[3].maps[MATERIAL_MAP_DIFFUSE].color = Color{
                    (unsigned char)(hairCol.r * 0.62f), (unsigned char)(hairCol.g * 0.60f), (unsigned char)(hairCol.b * 0.58f), 255
                };
            }
        }
    }

    m_player->SetModel(m_playerModel);
    m_player->SetHairModel(m_playerHairModel);
    m_player->SetAnimations(m_playerAnims, m_playerAnimCount);

    // Load and attach equipped garments (Body, Legs, Feet)
    // Skip rendering Legs (shorts) when a full dress is equipped in Body so it never pokes through.
    m_player->ClearEquipmentModels();
    const core::ItemDef* bodyDef = (character.equipment.body != core::kNoItem) ? core::GetItem(character.equipment.body) : nullptr;
    const core::ItemId bodyId = character.equipment.body;
    const bool wearingFullArmor =
        bodyId == core::items::PlateArmor ||
        bodyId == core::items::PlateArmorPlus1 ||
        bodyId == core::items::AegisOfDusk ||
        bodyId == core::items::HalfPlate ||
        bodyId == core::items::SplintArmor ||
        bodyId == core::items::Chainmail ||
        bodyId == core::items::ChainmailPlus1 ||
        bodyId == core::items::RingMail ||
        bodyId == core::items::ScaleMail ||
        bodyId == core::items::Breastplate;
    const bool wearingDress = (bodyDef && bodyDef->model && std::string(bodyDef->model).find("dress") != std::string::npos);
    const core::ItemId equipSlots[4] = {
        character.equipment.body,
        character.equipment.legs,
        character.equipment.feet,
        character.equipment.head
    };
    const bool female = character.appearance.gender == core::Gender::Female;
    const core::ItemId outfitSlots[3] = {
        female ? core::items::MedievalDress : core::items::MedievalTunic,
        female ? core::items::MedievalShorts : core::items::MedievalTrousers,
        female ? core::items::MedievalBoots : core::items::MaleLeatherBoots };
    for (int i = 0; i < 4; ++i) {
        if (i == 1 && wearingDress) continue;
        if (equipSlots[i] == core::kNoItem) continue;
        const core::ItemDef* def = core::GetItem(equipSlots[i]);
        if (!def) continue;
        const char* modelPath = (def->model && def->model[0] != '\0') ? def->model : nullptr;
        if (!modelPath) {
            if (i == 0 && wearingFullArmor) {
                modelPath = female
                    ? "models/equipment/armor/chest_female.glb"
                    : "models/equipment/armor/chest_male.glb";
            } else if (i == 1) {
                modelPath = female
                    ? "models/equipment/armor/legs_female.glb"
                    : "models/equipment/armor/legs_male.glb";
            } else if (i == 2) {
                modelPath = female
                    ? "models/equipment/armor/boots_female.glb"
                    : "models/equipment/armor/boots_male.glb";
            } else if (i == 3) {
                modelPath = female
                    ? "models/equipment/armor/helmet_female.glb"
                    : "models/equipment/armor/helmet_male.glb";
            }
        }
        if (!modelPath && i < 3) {
            const core::ItemDef* outfit = core::GetItem(outfitSlots[i]);
            if (outfit) modelPath = outfit->model;
        }
        if (!modelPath || modelPath[0] == '\0') continue;
        Model* eqModel = m_assetManager->LoadModel(modelPath);
        if (!eqModel) continue;
        if (m_lightingSystem) {
            for (int m = 0; m < eqModel->materialCount; ++m) {
                eqModel->materials[m].shader = m_lightingSystem->GetShader();
            }
        }
        m_player->SetEquipmentModel(i, eqModel);
        // Non sovrascrivere le texture PBR delle armature modulari scolpite con tinte scure/fango.
        const bool isModularArmor = std::string(modelPath).find("models/equipment/armor/") != std::string::npos;
        if (isModularArmor) {
            m_player->SetEquipmentTint(i, WHITE);
        } else if (def->tintR || def->tintG || def->tintB) {
            m_player->SetEquipmentTint(i, Color{ def->tintR, def->tintG, def->tintB, 255 });
        }
    }
}



void Game::StartNewGameLoading(const core::Character& character, const std::string& seedText,
                               int chosenFaction) {

    // Il seed si fissa qui, prima di creare il mondo: da questo momento
    // spawn, terreno, villaggi e strade nascono tutti da lui.
    // Testo vuoto = seed casuale (lo decide worldseed::Parse).
    const worldseed::ParsedSeed seed = worldseed::Parse(seedText);
    m_worldSeedText = seed.text;
    m_worldSeedValue = seed.value;
    TraceLog(LOG_INFO, "New game world seed: %s (%u)", m_worldSeedText.c_str(), m_worldSeedValue);

    ResetGameSession();

    m_pendingCharacter = character;
    m_pendingFaction = (chosenFaction >= 0 && chosenFaction < core::kFactionCount)
        ? chosenFaction : -1;

    m_hasPendingCharacter = true;

    m_loadingSave = false;

    CreateGameSession();

}



bool Game::HasSave() const {

    return core::SaveGame::Exists();

}



bool Game::SaveGame() {

    if (!m_player) return false;

    core::SaveGameData data;

    data.character = m_player->GetCharacter();

    data.quests = m_questLog;

    // Se salvi dentro una cripta, la posizione salvata e' quella fuori
    // dalla torre: le coordinate locali del dungeon non devono finire nel file.
    data.playerPosition = (IsInDungeon() || m_activeBuilding >= 0 ||
                           m_inForestEncounter)
                              ? m_exteriorPosition
                              : m_player->GetPosition();
    data.dungeon = m_dungeonProgress;

    data.worldSeedText = m_worldSeedText;
    data.worldSeedValue = m_worldSeedValue;

    if (m_lightingSystem) data.timeOfDay = m_lightingSystem->GetTimeOfDay();

    if (m_testMob) {

        data.hasTestMob = true;

        data.testMobPosition = m_testMob->GetPosition();

        data.testMobCurrentHP = m_testMob->GetCurrentHP();

        data.testMobMaxHP = m_testMob->GetMaxHP();

    }

    return core::SaveGame::Write(data);

}



bool Game::LoadGame() {

    core::SaveGameData data;

    if (!core::SaveGame::Read(data)) return false;



    // Il seed salvato (o il mondo storico per i vecchi salvataggi) va
    // fissato prima di CreateGameSession(), come per la nuova partita.
    m_worldSeedText = data.worldSeedText;
    m_worldSeedValue = data.worldSeedValue;

    ResetGameSession();

    m_pendingSaveData = data;

    m_loadingSave = true;

    m_hasPendingCharacter = false;

    CreateGameSession();

    return true;

}



void Game::EnterVillageBuilding(int buildingIndex) {

    if (!m_player || !m_village || buildingIndex < 0 ||

        buildingIndex >= m_village->BuildingCount()) return;

    m_pendingBuildingIndex = -1;

    m_doorTransitionTimer = 0.0f;

    m_exteriorPosition = m_player->GetPosition();

    if (m_camera) {

        m_exteriorCameraTarget = m_camera->GetTarget();

        m_exteriorCameraRotation = m_camera->GetRotation();

        m_exteriorCameraZoom = m_camera->GetZoom();

    }

    m_activeBuilding = buildingIndex;

    m_player->StopMovement({ 0.0f, 0.0f, 2.8f });

    if (m_world) m_world->SetPlayerPosition(m_exteriorPosition);

    if (m_camera) m_camera->SetView(Vector3{ 0.0f, 0.8f, 0.0f }, 3.14159265f * 0.5f, 1.45f);

    m_interactionMenu.Close();

    SetState(std::make_unique<VillageInteriorState>(this, buildingIndex));

}



void Game::ExitVillageBuilding() {

    if (m_gameState && m_gameState->GetType() != GameStateType::VillageInterior) return;

    if (m_player) m_player->StopMovement(m_exteriorPosition);

    if (m_world) m_world->SetPlayerPosition(m_exteriorPosition);

    if (m_camera) {

        m_camera->SetView(m_exteriorCameraTarget, m_exteriorCameraRotation, m_exteriorCameraZoom);

        m_camera->FollowTarget(m_exteriorPosition);

    }

    m_activeBuilding = -1;

    m_pendingBuildingIndex = -1;

    SetState(std::make_unique<PlayingState>(this));

}

// Conta gli alberi veri (tile con vegetazione generata) nelle caselle
// intorno al player. IsTreeAt legge i chunk reali: niente bioma generico.
int Game::CountTreesAround(Vector3 pos) const {
    if (!m_world) return 0;
    const int centerX = static_cast<int>(std::floor(pos.x));
    const int centerZ = static_cast<int>(std::floor(pos.z));
    int count = 0;
    for (int dz = -kForestTreeRadius; dz <= kForestTreeRadius; ++dz) {
        for (int dx = -kForestTreeRadius; dx <= kForestTreeRadius; ++dx) {
            if (dx == 0 && dz == 0) continue; // la casella del player non conta
            if (m_world->IsTreeAt(centerX + dx + 0.5f, centerZ + dz + 0.5f)) ++count;
        }
    }
    return count;
}

// Pericolo in agguato: prima dell'encounter il giocatore lancia lui
// la prova di Percezione (Saggezza) sulla board gotica, mai automatica.
// L'esito si applica in ProcessForestCheckOutcome il frame dopo la
// chiusura della board, come le prove del dungeon.
void Game::StartForestPerceptionCheck() {
    if (!m_player || m_suspendedState) return;
    m_forestCheckMod = m_player->GetCharacter().Modifier(core::Ability::Wis);
    m_forestCheckRolled = false;
    m_forestCheckValue = 0;
    m_forestCheckPending = true;
    const int mod = m_forestCheckMod;
    DiceRollOptions options;
    options.resumeSuspendedOnFinish = true;
    options.checkTitle = lang::Get("forest.check_perception");
    options.summary = [mod](const std::vector<int>& dice) {
        const int roll = dice.empty() ? 0 : dice[0];
        const int total = roll + mod;
        return std::to_string(roll) + (mod >= 0 ? "+" : "") +
               std::to_string(mod) + "=" + std::to_string(total) +
               lang::Get("dungeon.vs_dc") + std::to_string(kForestPerceptionDc) + ": " +
               lang::Get(total >= kForestPerceptionDc ? "dungeon.check_ok" : "dungeon.check_fail");
    };
    options.onCheckFinish = [this](bool rolled, int value) {
        m_forestCheckRolled = rolled;
        m_forestCheckValue = value;
    };
    OpenOverlayState(std::make_unique<DiceRollState>(
        this, core::DiceExpr{ 1, 20 }, std::move(options)));
}

void Game::ProcessForestCheckOutcome() {
    if (!m_forestCheckPending) return;
    if (!m_gameState || m_gameState->GetType() != GameStateType::Playing) return;
    if (!m_forestCheckRolled) {
        // Board chiusa senza lanciare: la prova si lancia, si riapre.
        StartForestPerceptionCheck();
        return;
    }
    m_forestCheckPending = false;
    const int total = m_forestCheckValue + m_forestCheckMod;
    if (total >= kForestPerceptionDc) {
        // Ti sei accorto del pericolo e lo hai evitato: niente
        // combattimento, ma parte il cooldown come dopo un encounter.
        m_forestEncounterCooldown = kForestCooldownSeconds;
        m_forestEncounterStepCooldown = kForestCooldownMetres;
        m_toastText = lang::Get("forest.perception_avoided");
        m_toastTimer = 4.0f;
        return;
    }
    EnterForestEncounter();
}

void Game::EnterForestEncounter() {
    if (!m_player || !m_world) return;
    if (m_gameState && m_gameState->GetType() != GameStateType::Playing) return;

    m_exteriorPosition = m_player->GetPosition();
    const Vector3 toTarget = {
        m_player->GetMoveTarget().x - m_exteriorPosition.x,
        0.0f,
        m_player->GetMoveTarget().z - m_exteriorPosition.z
    };
    const float len = std::sqrt(toTarget.x * toTarget.x + toTarget.z * toTarget.z);
    if (len > 0.01f) {
        m_forestEntryDir = { toTarget.x / len, 0.0f, toTarget.z / len };
    } else {
        m_forestEntryDir = { 0.0f, 0.0f, -1.0f };
    }

    if (m_camera) {
        m_exteriorCameraTarget = m_camera->GetTarget();
        m_exteriorCameraRotation = m_camera->GetRotation();
        m_exteriorCameraZoom = m_camera->GetZoom();
        m_camera->SetView(Vector3{ 0.0f, 0.8f, 0.0f }, 3.14159265f * 0.5f, 1.35f);
    }

    m_forestMobs.clear();
    const int roll = core::RollDie(3);
    if (roll == 1) {
        m_forestMobs.push_back(std::make_unique<Animal>(lang::Get("mob.wild_wolf"), Vector3{ -1.5f, 0.0f, -1.5f }, 10, 11));
        m_forestMobs.push_back(std::make_unique<Animal>(lang::Get("mob.wild_wolf"), Vector3{  1.5f, 0.0f, -2.5f }, 10, 11));
    } else if (roll == 2) {
        auto bandit = std::make_unique<Enemy>(lang::Get("mob.forest_bandit"), Vector3{ 0.5f, 0.0f, -2.5f }, 16, 12);
        if (m_assetManager) {
            Shader lighting{};
            const Shader* lightingPtr = nullptr;
            if (m_lightingSystem) {
                lighting = m_lightingSystem->GetShader();
                lightingPtr = &lighting;
            }
            bandit->SetupHumanVisual(*m_assetManager, lightingPtr,
                                     MonsterKind::Bandit, 0xBA9D17u);
        }
        m_forestMobs.push_back(std::move(bandit));
    } else {
        m_forestMobs.push_back(std::make_unique<Animal>(lang::Get("mob.wild_boar"), Vector3{ -1.5f, 0.0f, -1.5f }, 12, 11));
    }

    m_player->StopMovement({ 0.5f, 0.0f, 3.5f }); // centro casella
    m_interactionMenu.Close();
    m_inForestEncounter = true;
    SetState(std::make_unique<ForestEncounterState>(this));
}

void Game::ExitForestEncounter(bool forwardShortcut) {
    if (m_gameState && m_gameState->GetType() != GameStateType::ForestEncounter) return;
    (void)forwardShortcut; // niente scorciatoia: si torna dove si era

    m_inForestEncounter = false;
    m_forestMobs.clear();
    // Cooldown vero: secondi e metri prima del prossimo encounter,
    // cosi' non riparte al passo successivo nella stessa foresta.
    m_forestEncounterCooldown = kForestCooldownSeconds;
    m_forestEncounterStepCooldown = kForestCooldownMetres;

    // Esattamente nel posto dov'era prima dell'encounter: niente
    // teletrasporto avanti. Da li' puo' avanzare a suo rischio.
    const Vector3 exitPos = m_exteriorPosition;
    if (m_player) m_player->StopMovement(exitPos);
    if (m_world) m_world->SetPlayerPosition(exitPos);
    if (m_camera) {
        m_camera->SetView(m_exteriorCameraTarget, m_exteriorCameraRotation, m_exteriorCameraZoom);
        m_camera->FollowTarget(exitPos);
    }

    SetState(std::make_unique<PlayingState>(this));
}



std::unique_ptr<Chicken> Game::CreateChicken(Vector3 pos, float facingDeg) {
    const float ts = m_world ? m_world->GetConfig().tileSize : 1.0f;
    auto chicken = std::make_unique<Chicken>(pos);
    chicken->SetModel(m_chickenModel, m_chickenAnims, m_chickenAnimCount);
    chicken->SetFacing(facingDeg);
    chicken->SetTileSize(ts);
    chicken->SetHomePosition(pos);
    chicken->SetTileWalkValidator([this, ts](int fromX, int fromZ, int toX, int toZ, float& outY) -> bool {
        if (!m_world) return false;
        if (!m_navigation.IsWalkable(toX, toZ)) return false;
        if (std::abs(toX - fromX) <= 1 && std::abs(toZ - fromZ) <= 1) {
            if (!m_navigation.CanTraverse(fromX, fromZ, toX, toZ)) return false;
        } else {
            const int midX = fromX + (toX > fromX ? 1 : (toX < fromX ? -1 : 0));
            const int midZ = fromZ + (toZ > fromZ ? 1 : (toZ < fromZ ? -1 : 0));
            if (!m_navigation.CanTraverse(fromX, fromZ, midX, midZ)) return false;
            if (!m_navigation.CanTraverse(midX, midZ, toX, toZ)) return false;
        }
        const float cx = (static_cast<float>(toX) + 0.5f) * ts;
        const float cz = (static_cast<float>(toZ) + 0.5f) * ts;
        outY = m_navigation.GetTileHeight(toX, toZ); (void)cx; (void)cz;
        return true;
    });
    return chicken;
}

std::size_t Game::CountAliveAnimals() const {
    std::size_t count = 0;
    if (m_testMob && m_testMob->IsAlive() && m_testMob->GetType() == MobType::Animal) {
        ++count;
    }
    for (const auto& c : m_wildChickens) {
        if (c && c->IsAlive()) ++count;
    }
    return count;
}

std::size_t Game::CountAliveEnemies() const {
    std::size_t count = 0;
    if (m_testMob && m_testMob->IsAlive() && m_testMob->GetType() == MobType::Enemy) {
        ++count;
    }
    for (const auto& m : m_forestMobs) {
        if (m && m->IsAlive() && m->GetType() == MobType::Enemy) ++count;
    }
    return count;
}


// Confini che il pathfinding non deve attraversare: edifici dei villaggi
// piu' il basamento di ogni boss tower (11x11 metri attorno al centro).
// L'unica via per arrivare al portone e' la scalinata sul fronte: le sue
// caselle sono rialzate (quota propria sopra il terreno) e calpestabili,
// dal suolo fino al pianerottolo davanti alla porta.
void Game::RefreshNavigationBounds() {
    // Solo bounds VICINI al player: la navigazione e' locale, come in
    // Minecraft. Con tutti i villaggi del mondo, ogni casella dell'A*
    // controllava migliaia di rettangoli e il gioco si congelava.
    std::vector<Rectangle> bounds;
    if (m_player) m_lastNavBoundsPos = m_player->GetPosition();
    if (m_village && m_player) {
        const Vector3 p = m_player->GetPosition();
        for (const Rectangle& r : m_village->CollisionBounds()) {
            // Distanza dal RETTANGOLO, non dal suo centro: una corsa
            // di muro e' lunga 54 m, col centro come riferimento i
            // tratti lontani dal centro sparivano dai bound pur
            // essendo vicini al player, e li' si passava attraverso.
            const float dx = std::max({ r.x - p.x, 0.0f,
                                        p.x - (r.x + r.width) });
            const float dz = std::max({ r.y - p.z, 0.0f,
                                        p.z - (r.y + r.height) });
            if (dx * dx + dz * dz <= 100.0f * 100.0f) bounds.push_back(r);
        }
    }
    std::vector<NavigationSystem::RaisedTile> raised;
    if (m_world && m_player) {
        const Vector3 pPos = m_player->GetPosition();
        // Niente generazione qui: RefreshNavigationBounds e' anche
        // l'ultimo passo del caricamento. Le strutture si
        // materializzano in gioco (UpdateStructureStreaming, una per
        // frame), qui si usano solo quelle gia' materializzate.
        for (const auto& [id, tower] : m_towers) {
            const Vector3 base = tower.position;
            const float dx = pPos.x - base.x, dz = pPos.z - base.z;
            if (dx * dx + dz * dz > 90.0f * 90.0f) continue; // solo vicino
            bounds.push_back({ base.x - 5.5f, base.z - 5.5f, 11.0f, 11.0f });
            // Scalinata in coordinate locali (+Z = fronte), larga 3 caselle,
            // dal pianerottolo (dz 5) giu' al suolo (dz 11).
            const float yaw = tower.yawDegrees * DEG2RAD;
            const int cosY = static_cast<int>(std::round(std::cos(yaw)));
            const int sinY = static_cast<int>(std::round(std::sin(yaw)));
            const int centerTileX = static_cast<int>(std::floor(base.x));
            const int centerTileZ = static_cast<int>(std::floor(base.z));
            for (int dz2 = 5; dz2 <= 11; ++dz2) {
                const float localHeight =
                    std::clamp((11.5f - static_cast<float>(dz2)) * 0.375f, 0.0f, 2.25f);
                for (int dx2 = -1; dx2 <= 1; ++dx2) {
                    raised.push_back({ centerTileX + dx2 * cosY + dz2 * sinY,
                                       centerTileZ - dx2 * sinY + dz2 * cosY,
                                       base.y + localHeight });
                }
            }
        }
        if (m_strongholdMaterialized) {
            const float dx = pPos.x - m_strongholdPos.x, dz = pPos.z - m_strongholdPos.z;
            if (dx * dx + dz * dz < 90.0f * 90.0f)
                bounds.push_back({ m_strongholdPos.x - 9.0f, m_strongholdPos.z - 9.0f, 18.0f, 18.0f });
        }
    }
    m_navigation.SetStructureBounds(bounds);
    m_navigation.SetRaisedTiles(raised);
}


// Quante torri sono cadute: e' il numero che fa tornare il sole.
// Una torre conta quando e' crollata, cioe' Custode sconfitto,
// loot preso e tu uscito dalla porta.
int Game::ConqueredTowerCount() const {
    int count = 0;
    for (const auto& [id, progress] : m_dungeonProgress)
        if (progress.collapsed) ++count;
    return count;
}

// XP veri: se sali di livello lo vedi subito, con HP e statistiche
// aggiornate dalla scheda (Character::GainXp).
void Game::AwardXp(int amount) {
    if (!m_player || amount <= 0) return;
    core::Character& sheet = m_player->GetCharacterMutable();
    const int gained = sheet.GainXp(amount);
    if (gained > 0) {
        m_toastText = TextFormat(lang::Get("story.level_up").c_str(), sheet.level);
        m_toastTimer = 5.0f;
    }
}

// Un sigillo elfico: arriva da quest della propria fazione e torri
// conquistate. Quattro sigilli rendono l'ago verso la Foresta di
// Lirien preciso: gli elfi riconoscono chi li porta.
void Game::GrantStrongholdClue() {
    core::StoryProgress& story = m_questLog.story;
    if (story.clues >= 4 || !m_player) return;
    ++story.clues;
    m_player->GetCharacterMutable().AddItem(core::items::StrongholdFragment, 1);
    m_toastText = TextFormat(lang::Get("story.clue_found").c_str(), story.clues);
    m_toastTimer = 5.0f;
    if (story.step == core::StoryStep::FirstDelivery)
        story.step = core::StoryStep::GatherClues;
    if (story.clues >= 4 && story.step == core::StoryStep::GatherClues)
        story.step = core::StoryStep::FindElvenForest;
}

// Avanzamento capitolo 1: condizioni semplici e libere, in qualsiasi
// ordine. Chi conquista una torre prima della prima consegna non resta
// bloccato: gli indizi contano comunque.
void Game::UpdateStory() {
    core::StoryProgress& story = m_questLog.story;
    if (!m_player) return;
    const Vector3 pPos = m_player->GetPosition();
    if (story.step == core::StoryStep::HearTheVillage && m_village) {
        const Vector3 center = m_village->CenterPosition();
        const float dx = pPos.x - center.x, dz = pPos.z - center.z;
        if (dx * dx + dz * dz < 20.0f * 20.0f)
            story.step = core::StoryStep::FirstDelivery;
    }
    if (story.playerFaction < 0) PlayerFaction(); // fazione di partenza
    if (story.clues >= 4 && story.step < core::StoryStep::FindElvenForest)
        story.step = core::StoryStep::FindElvenForest;
    if (story.elvesMet && story.step < core::StoryStep::FindStronghold)
        story.step = core::StoryStep::FindStronghold;
    if (story.step == core::StoryStep::FindStronghold && NearStrongholdPortal(pPos))
        story.step = core::StoryStep::DefeatTheCult;
    if (story.sunRestored) story.step = core::StoryStep::DawnRestored;
    // Alba finale: il sole sale piano piano fino al ciclo normale.
    if (story.sunRestored && m_sunReturnValue < 1.0f)
        m_sunReturnValue = std::min(1.0f, m_sunReturnValue + 0.002f);
}

// Lo Stronghold: uno solo in tutto Dusk, lontano dal villaggio di
// partenza (900-1400 metri), in un punto che decide il seed. Come in
// Minecraft la POSIZIONE esiste da subito (serve a bussola e indizi),
// ma la struttura si materializza solo quando ti avvicini: prima di
// allora nel mondo non c'e' niente, niente terreno appiattito e
// niente sentiero. Niente ago finche' non hai indizi.
void Game::ResolveStrongholdSite() {
    if (m_strongholdSiteReady || !m_village || !m_world) return;
    m_strongholdSiteReady = true;
    const Vector3 center = m_village->CenterPosition();
    const std::uint32_t hash = worldseed::Mix(
        worldseed::SubSeed(m_worldSeedValue, worldseed::System::Dungeon) ^ 0x5354524Eu);
    const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
    const float radius = 900.0f + static_cast<float>((hash >> 12) % 500u);
    const float baseX = center.x + std::cos(angle) * radius;
    const float baseZ = center.z + std::sin(angle) * radius;
    // Tentativi deterministici in ordine fisso: il primo punto asciutto
    // e lontano dai villaggi vince, uguale per tutti e in ogni sessione.
    // L'acqua si guarda sul solo terreno del seed (IsTerrainWaterAt),
    // cosi' appiattimenti e strade gia' fatti non spostano il sito.
    float wantX = std::floor(baseX) + 0.5f;
    float wantZ = std::floor(baseZ) + 0.5f;
    for (int attempt = 0; attempt < 24; ++attempt) {
        float x = wantX, z = wantZ;
        if (attempt > 0) {
            const std::uint32_t h = worldseed::Mix(hash ^ (attempt * 0x9E3779B9u));
            x = std::floor(baseX + static_cast<float>(h % 129u) - 64.0f) + 0.5f;
            z = std::floor(baseZ + static_cast<float>((h >> 8) % 129u) - 64.0f) + 0.5f;
        }
        if (m_world->IsTerrainWaterAt(x, z)) continue;
        bool nearVillage = false;
        const int rx = dungeon::RegionOf(x), rz = dungeon::RegionOf(z);
        for (int vx = rx - 1; vx <= rx + 1 && !nearVillage; ++vx)
            for (int vz = rz - 1; vz <= rz + 1 && !nearVillage; ++vz) {
                Vector3 site{};
                if (!Village::SiteForRegion(*m_world, vx, vz, site)) continue;
                const float dx = x - site.x, dz = z - site.z;
                if (dx * dx + dz * dz < 70.0f * 70.0f) nearVillage = true;
            }
        if (nearVillage) continue;
        wantX = x; wantZ = z;
        break;
    }
    m_strongholdPos = { wantX, 6.0f, wantZ };
}

// La posizione dello Stronghold: solo lettura, niente generazione.
// Se il sito non e' ancora risolto (primi frame) restituisce il punto
// principale dal seed senza controlli: la risoluzione vera avviene
// in Update, mai in Render o nel caricamento.
Vector3 Game::StrongholdPosition() {
    if (m_strongholdSiteReady) return m_strongholdPos;
    if (!m_village) return m_strongholdPos;
    const Vector3 center = m_village->CenterPosition();
    const std::uint32_t hash = worldseed::Mix(
        worldseed::SubSeed(m_worldSeedValue, worldseed::System::Dungeon) ^ 0x5354524Eu);
    const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
    const float radius = 900.0f + static_cast<float>((hash >> 12) % 500u);
    return { std::floor(center.x + std::cos(angle) * radius) + 0.5f, 6.0f,
             std::floor(center.z + std::sin(angle) * radius) + 0.5f };
}

// Materializzazione: da qui la fortezza esiste davvero nel mondo
// (terreno piatto, strade che la aggirano, sentiero con 4 frammenti).
void Game::MaterializeStronghold() {
    if (m_strongholdMaterialized || !m_world) return;
    ResolveStrongholdSite();
    if (!m_strongholdSiteReady) return;
    m_strongholdMaterialized = true;
    m_world->FlattenAreaLikeVillage(m_strongholdPos.x, m_strongholdPos.z, 24.0f);
    m_strongholdPos.y = m_world->GetHeightAt(m_strongholdPos.x, m_strongholdPos.z);
    m_world->AddRoadObstacle({ m_strongholdPos.x - 10.0f, m_strongholdPos.z - 10.0f, 20.0f, 20.0f });
    if (m_questLog.story.elvesMet && !m_strongholdPathAdded) {
        m_strongholdPathAdded = true;
        m_world->AddRoadEndpoint(m_strongholdPos.x, m_strongholdPos.z + 16.0f);
    }
    RefreshNavigationBounds();
}

bool Game::NearStrongholdPortal(Vector3 pos) {
    if (!m_world || !m_village) return false;
    const Vector3 portal = StrongholdPosition();
    const float dx = pos.x - portal.x, dz = pos.z - portal.z;
    return dx * dx + dz * dz < 14.0f * 14.0f;
}

void Game::TryOpenStrongholdPortal() {
    core::StoryProgress& story = m_questLog.story;
    if (story.sunRestored) {
        m_toastText = lang::Get("story.portal_after_dawn");
        m_toastTimer = 5.0f;
        return;
    }
    if (!story.elvesMet) {
        // Il cancello del culto non si apre con la forza: servono gli
        // elfi, che conoscono il nome vero e il sigillo per entrare.
        m_toastText = TextFormat(lang::Get("story.portal_locked").c_str(), story.clues);
        m_toastTimer = 5.0f;
        return;
    }
    story.portalOpen = true;
    if (story.step < core::StoryStep::DefeatTheCult)
        story.step = core::StoryStep::DefeatTheCult;
    // Dentro: il dungeon dello Stronghold, stessa struttura a piani
    // delle torri ma id riservato e boss = capo del culto.
    m_inStrongholdDungeon = true;
    EnterDungeon(dungeon::MakeId(2000000, 2000000));
    if (!m_inDungeon) m_inStrongholdDungeon = false;
}

// Fazione di un villaggio: pura funzione di seed e posizione, cosi'
// lo stesso villaggio e' sempre della stessa fazione in ogni sessione.
// Se il giocatore ha scelto un reame alla creazione, il villaggio di
// partenza appartiene a quel reame.
int Game::VillageFaction(Vector3 villageCenter) const {
    if (m_village && m_questLog.story.playerFaction >= 0) {
        const Vector3 home = m_village->CenterPosition();
        if (std::fabs(villageCenter.x - home.x) < 1.0f &&
            std::fabs(villageCenter.z - home.z) < 1.0f) {
            return std::clamp(m_questLog.story.playerFaction, 0, core::kFactionCount - 1);
        }
    }
    const std::uint32_t h = worldseed::Mix(
        m_worldSeedValue ^ 0x46414354u ^
        (static_cast<std::uint32_t>(std::llround(villageCenter.x)) * 73856093u) ^
        (static_cast<std::uint32_t>(std::llround(villageCenter.z)) * 19349663u));
    return static_cast<int>(h % static_cast<std::uint32_t>(core::kFactionCount));
}

// La fazione del player e' quella del villaggio di partenza: li' e'
// cresciuto, li' lo accusano di essere uno stregone come gli altri.
int Game::PlayerFaction() {
    core::StoryProgress& story = m_questLog.story;
    if (story.playerFaction < 0 && m_village)
        story.playerFaction = VillageFaction(m_village->CenterPosition());
    return story.playerFaction < 0 ? 0 : story.playerFaction;
}

std::string Game::FactionName(int faction) const {
    return lang::Get("faction.name." + std::to_string(std::clamp(faction, 0, 2)));
}

// Nuova consegna: il carico e la direzione cambiano a ogni missione
// (serial), la meta e' sempre un ALTRO villaggio, mai quello di
// partenza. Ricompensa in base alla distanza: viaggio lungo, paga
// di piu'. L'ago dorato sulla bussola punta alla meta.
bool Game::StartDeliveryQuest(Vector3 originVillage) {
    if (!m_world || m_questLog.current.active) return false;
    const int serial = m_questLog.completedCount;
    const std::uint32_t hash = worldseed::Mix(
        m_worldSeedValue ^ (static_cast<std::uint32_t>(serial + 1) * 0x9E3779B9u) ^
        static_cast<std::uint32_t>(static_cast<int>(originVillage.x) * 73856093) ^
        static_cast<std::uint32_t>(static_cast<int>(originVillage.z) * 19349663));
    const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
    const Vector3 searchFrom{ originVillage.x + std::cos(angle) * 130.0f,
                              originVillage.y,
                              originVillage.z + std::sin(angle) * 130.0f };
    // Solo villaggi della STESSA fazione: le altre due ti accusano di
    // stregoneria e non ti affidano niente. Si cercano i siti dal seed
    // attorno alla direzione scelta e vince il piu' vicino di fazione.
    const int faction = VillageFaction(originVillage);
    if (faction != PlayerFaction()) return false;
    Vector3 dest = originVillage;
    float bestScore = 1e30f;
    const int centerRx = dungeon::RegionOf(searchFrom.x);
    const int centerRz = dungeon::RegionOf(searchFrom.z);
    for (int rx = centerRx - 2; rx <= centerRx + 2; ++rx)
        for (int rz = centerRz - 2; rz <= centerRz + 2; ++rz) {
            Vector3 site{};
            if (!Village::SiteForRegion(*m_world, rx, rz, site)) continue;
            const float sx = site.x - originVillage.x;
            const float sz = site.z - originVillage.z;
            if (sx * sx + sz * sz < 60.0f * 60.0f) continue;
            if (VillageFaction(site) != faction) continue;
            const float dx = site.x - searchFrom.x, dz = site.z - searchFrom.z;
            const float score = dx * dx + dz * dz;
            if (score < bestScore) { bestScore = score; dest = site; }
        }
    if (bestScore >= 1e29f) return false; // nessun villaggio alleato vicino
    const float dx = dest.x - originVillage.x;
    const float dz = dest.z - originVillage.z;
    const float distance = std::sqrt(dx * dx + dz * dz);
    if (distance < 30.0f) return false; // meta troppo vicina: non e' un viaggio

    core::ActiveQuest& quest = m_questLog.current;
    quest.active = true;
    quest.kind = core::QuestKind::Delivery;
    quest.cargoKind = static_cast<int>((hash >> 8) % 5u);
    quest.originX = originVillage.x;
    quest.originZ = originVillage.z;
    quest.destX = dest.x;
    quest.destZ = dest.z;
    quest.rewardGold = 20 + static_cast<int>(distance * 0.35f);
    quest.rewardXp = 15 + static_cast<int>(distance * 0.25f);
    quest.serial = serial;
    return true;
}

// Consegna riuscita se sei nel villaggio di arrivo: oro e XP subito,
// e la prossima missione sara' diversa.
bool Game::CompleteQuestAt(Vector3 villageCenter) {
    core::ActiveQuest& quest = m_questLog.current;
    if (!quest.active || !m_player) return false;
    const float dx = villageCenter.x - quest.destX;
    const float dz = villageCenter.z - quest.destZ;
    if (dx * dx + dz * dz > 35.0f * 35.0f) return false;
    core::Character& sheet = m_player->GetCharacterMutable();
    sheet.gold += quest.rewardGold;
    AwardXp(quest.rewardXp);
    quest.active = false;
    ++m_questLog.completedCount;
    GrantStrongholdClue(); // la tua fazione parla: una voce sugli elfi
    return true;
}

core::DungeonProgress& Game::GetDungeonProgress(dungeon::TowerId towerId) {
    core::DungeonProgress& progress = m_dungeonProgress[towerId];
    progress.regionX = dungeon::RegionX(towerId);
    progress.regionZ = dungeon::RegionZ(towerId);
    return progress;
}

std::string Game::DungeonTowerName(dungeon::TowerId towerId) const {
    if (m_inStrongholdDungeon) return lang::Get("story.stronghold_name");
    const int nameIndex = dungeon::NameIndex(m_worldSeedValue, towerId);
    const std::string epithet =
        lang::Get("dungeon.name." + std::to_string(nameIndex));
    return TextFormat(lang::Get("dungeon.tower_name").c_str(), epithet.c_str());
}

Color Game::DungeonTowerColor(dungeon::TowerId towerId) const {
    if (m_inStrongholdDungeon) return Color{ 96, 64, 140, 255 };
    return dungeon::Accent(m_worldSeedValue, towerId);
}

// Forza della torre: funzione pura di seed e regione (distanza del
// punto candidato dal villaggio di partenza). Non materializza niente,
// quindi il DungeonState puo' chiederla in qualsiasi momento.
int Game::DungeonTowerTier(dungeon::TowerId towerId) {
    if (m_inStrongholdDungeon) return 5; // finale: il culto e' forte
    const auto it = m_towers.find(towerId);
    if (it != m_towers.end()) return it->second.tier;
    if (!m_village) return 0;
    const auto candidate = dungeon::TowerCandidate(
        m_worldSeedValue, dungeon::RegionX(towerId), dungeon::RegionZ(towerId));
    const Vector3 start = m_village->CenterPosition();
    const float dx = candidate.first - start.x, dz = candidate.second - start.z;
    return dungeon::TierForDistance(std::sqrt(dx * dx + dz * dz), m_worldSeedValue, towerId);
}

// Materializza UNA torre: da questo momento esiste davvero nel mondo
// (terreno piatto come i villaggi, ostacolo per le strade future,
// sentiero fino ai piedi della scalinata, confini di navigazione).
// La posizione si decide provando i candidati deterministici in ordine
// fisso (TowerCandidate attempt 0,1,2...): il primo punto asciutto,
// lontano dai villaggi e senza strade addosso vince. Niente spirali,
// niente ricerche su 9 regioni: solo i siti villaggio attorno a
// QUESTA regione, una volta sola, e al massimo una torre per frame
// (vedi UpdateStructureStreaming).
void Game::MaterializeTower(dungeon::TowerId towerId) {
    if (!m_world || !m_village || m_towers.count(towerId)) return;
    const int rx = dungeon::RegionX(towerId), rz = dungeon::RegionZ(towerId);
    // Siti villaggio attorno a questa regione: deterministici dal seed
    // (Village::SiteForRegion) e in cache, servono per la distanza
    // minima e per orientare il portone verso il villaggio piu' vicino.
    std::vector<Vector3> villageSites;
    for (int vx = rx - 1; vx <= rx + 1; ++vx)
        for (int vz = rz - 1; vz <= rz + 1; ++vz) {
            Vector3 site{};
            if (Village::SiteForRegion(*m_world, vx, vz, site))
                villageSites.push_back(site);
        }
    auto badSpot = [&](float x, float z) {
        // Acqua sul solo terreno del seed: identico in ogni sessione,
        // anche se chunk/appiattimenti/strade sono gia' stati fatti.
        if (m_world->IsTerrainWaterAt(x, z)) return true;
        for (const Vector3& site : villageSites) {
            const float dx = x - site.x, dz = z - site.z;
            if (dx * dx + dz * dz < 55.0f * 55.0f) return true;
        }
        // Mai su un percorso gia' costruito: niente caselle stradali
        // entro 13 metri. Controllo locale al materializzare; le
        // strade future invece aggirano il basamento (ostacolo sotto).
        const int cx = static_cast<int>(std::floor(x));
        const int cz = static_cast<int>(std::floor(z));
        for (int dz = -13; dz <= 13; ++dz)
            for (int dx = -13; dx <= 13; ++dx) {
                if (dx * dx + dz * dz > 13 * 13) continue;
                if (m_world->IsRoadTile(cx + dx, cz + dz)) return true;
            }
        return false;
    };
    float wantX = 0.0f, wantZ = 0.0f;
    for (int attempt = 0; attempt < dungeon::kTowerAttempts; ++attempt) {
        const auto candidate = dungeon::TowerCandidate(m_worldSeedValue, rx, rz, attempt);
        wantX = candidate.first; wantZ = candidate.second;
        if (!badSpot(wantX, wantZ)) break;
        // Se tutti i tentativi sono brutti resta l'ultimo: la torre
        // deve esistere comunque, l'appiattimento la mette in secca.
    }
    const Vector3 start = m_village->CenterPosition();
    const float distStart = std::sqrt((wantX - start.x) * (wantX - start.x) +
                                      (wantZ - start.z) * (wantZ - start.z));
    dungeon::TowerInstance tower;
    tower.id = towerId;
    tower.position = { wantX, 6.0f, wantZ };
    // Portone verso il villaggio piu' vicino, a squadra con la griglia.
    Vector3 faceTo = start;
    float bestDist = 1e30f;
    for (const Vector3& site : villageSites) {
        const float dx = site.x - wantX, dz = site.z - wantZ;
        const float d = dx * dx + dz * dz;
        if (d < bestDist) { bestDist = d; faceTo = site; }
    }
    const float rawYaw = std::atan2(faceTo.x - wantX, faceTo.z - wantZ);
    tower.yawDegrees = std::round(rawYaw / (3.14159265f * 0.5f)) * 90.0f;
    tower.tier = dungeon::TierForDistance(distStart, m_worldSeedValue, towerId);
    m_world->FlattenAreaLikeVillage(wantX, wantZ, 17.0f);
    tower.position.y = m_world->GetHeightAt(wantX, wantZ);
    m_world->AddRoadObstacle({ wantX - 6.5f, wantZ - 6.5f, 13.0f, 13.0f });
    const float yawRad = tower.yawDegrees * DEG2RAD;
    m_world->AddRoadEndpoint(wantX + std::sin(yawRad) * 13.0f,
                             wantZ + std::cos(yawRad) * 13.0f);
    m_towers[towerId] = tower;
    GetDungeonProgress(towerId).tier = tower.tier;
    RefreshNavigationBounds();
}

// Streaming delle strutture, tipo Minecraft: le posizioni esistono
// dal seed per tutto il mondo, ma una struttura si materializza solo
// quando il giocatore si avvicina (entro 180 metri dal suo punto,
// cioe' quando i suoi chunk stanno caricando). Budget: UNA struttura
// per frame, la piu' vicina prima, cosi' non ci sono mai scatti ne'
// blocchi nel caricamento. Chiamata solo da Update, mai da Render.
void Game::UpdateStructureStreaming(Vector3 around) {
    if (!m_world || !m_village) return;
    // Sito Stronghold: risolto una volta (serve alla bussola), la
    // struttura vera solo da vicino; il sentiero quando hai 4 frammenti.
    ResolveStrongholdSite();
    if (m_strongholdSiteReady) {
        const float dx = around.x - m_strongholdPos.x;
        const float dz = around.z - m_strongholdPos.z;
        if (!m_strongholdMaterialized && dx * dx + dz * dz < 200.0f * 200.0f) {
            MaterializeStronghold();
            return; // una struttura per frame
        }
        if (m_strongholdMaterialized && !m_strongholdPathAdded &&
            m_questLog.story.elvesMet) {
            m_strongholdPathAdded = true;
            m_world->AddRoadEndpoint(m_strongholdPos.x, m_strongholdPos.z + 16.0f);
        }
    }
    ResolveElvenForestSite();
    if (m_elvenSiteReady && !m_elvenMaterialized) {
        const float dx = around.x - m_elvenPos.x;
        const float dz = around.z - m_elvenPos.z;
        if (dx * dx + dz * dz < 200.0f * 200.0f) {
            MaterializeElvenForest();
            return; // una struttura per frame
        }
    }
    // Torri: guarda solo le regioni attorno al giocatore e calcola le
    // loro posizioni dal seed (funzione pura, costa niente). Si
    // materializza solo la piu' vicina entro il raggio, una per frame:
    // le altre aspettano il frame dopo, intanto non esistono.
    constexpr float kMaterializeRadius = 180.0f;
    const int centerRx = dungeon::RegionOf(around.x);
    const int centerRz = dungeon::RegionOf(around.z);
    dungeon::TowerId nearestId = 0;
    float nearestDistSq = kMaterializeRadius * kMaterializeRadius;
    bool found = false;
    for (int rx = centerRx - 1; rx <= centerRx + 1; ++rx) {
        for (int rz = centerRz - 1; rz <= centerRz + 1; ++rz) {
            const dungeon::TowerId id = dungeon::MakeId(rx, rz);
            if (m_towers.count(id)) continue;
            const auto candidate = dungeon::TowerCandidate(m_worldSeedValue, rx, rz);
            const float dx = around.x - candidate.first;
            const float dz = around.z - candidate.second;
            const float distSq = dx * dx + dz * dz;
            if (distSq < nearestDistSq) {
                nearestDistSq = distSq;
                nearestId = id;
                found = true;
            }
        }
    }
    if (found) MaterializeTower(nearestId);
}

// Posizione della torre: se materializzata e' quella vera; se non lo
// e' ancora, e' il punto candidato dal seed (per bussola e distanze).
// Non genera niente: la materializzazione avviene da vicino, in Update.
Vector3 Game::DungeonEntrancePosition(dungeon::TowerId towerId) {
    const auto it = m_towers.find(towerId);
    if (it != m_towers.end()) return it->second.position;
    const auto candidate = dungeon::TowerCandidate(
        m_worldSeedValue, dungeon::RegionX(towerId), dungeon::RegionZ(towerId));
    return { candidate.first, 6.0f, candidate.second };
}

float Game::DungeonTowerYaw(dungeon::TowerId towerId) {
    const auto it = m_towers.find(towerId);
    return it != m_towers.end() ? it->second.yawDegrees : 0.0f;
}

Vector3 Game::DungeonDoorPosition(dungeon::TowerId towerId) {
    const Vector3 base = DungeonEntrancePosition(towerId);
    const float yaw = DungeonTowerYaw(towerId) * DEG2RAD;
    return { base.x + std::sin(yaw) * 5.0f, base.y + 2.25f,
             base.z + std::cos(yaw) * 5.0f };
}

bool Game::NearDungeonDoor(dungeon::TowerId towerId, Vector3 pos) {
    if (!m_towers.count(towerId)) return false; // non materializzata: niente porta
    const Vector3 door = DungeonDoorPosition(towerId);
    const float dx = pos.x - door.x, dz = pos.z - door.z;
    return dx * dx + dz * dz <= 1.7f * 1.7f;
}

void Game::EnterDungeon(dungeon::TowerId towerId) {
    if (!m_player || !m_world) return;
    if (!m_inStrongholdDungeon && GetDungeonProgress(towerId).collapsed) return;
    if (m_gameState && m_gameState->GetType() != GameStateType::Playing) return;
    if (!m_inStrongholdDungeon) MaterializeTower(towerId); // per sicurezza
    m_activeDungeonTower = towerId;
    m_inDungeon = true;
    m_exteriorPosition = m_player->GetPosition();
    if (m_camera) {
        m_exteriorCameraTarget = m_camera->GetTarget();
        m_exteriorCameraRotation = m_camera->GetRotation();
        m_exteriorCameraZoom = m_camera->GetZoom();
        m_camera->SetView(Vector3{ 0.0f, 0.8f, 6.0f }, 3.14159265f * 0.5f, 1.25f);
        m_camera->CenterOn(Vector3{ 0.0f, 0.8f, 6.0f });
    }
    m_player->StopMovement({ 0.0f, 0.0f, 6.0f });
    m_world->SetPlayerPosition(m_exteriorPosition);
    m_interactionMenu.Close();
    SetState(std::make_unique<DungeonState>(this, m_activeDungeonTower));
}

void Game::ExitDungeon() {
    if (m_gameState && m_gameState->GetType() != GameStateType::Dungeon) return;
    if (m_inDungeon && m_inStrongholdDungeon) {
        core::DungeonProgress& progress = GetDungeonProgress(m_activeDungeonTower);
        if (progress.bossDefeated && !m_questLog.story.sunRestored) {
            // Capo del Culto del Vespro Eterno sconfitto: l'alba torna.
            m_questLog.story.cultDefeated = true;
            m_questLog.story.sunRestored = true;
            m_questLog.story.step = core::StoryStep::DawnRestored;
            m_sunReturnValue = 0.35f;
            AwardXp(1000);
        }
        m_inStrongholdDungeon = false;
    } else if (m_inDungeon) {
        core::DungeonProgress& progress = GetDungeonProgress(m_activeDungeonTower);
        if (!progress.collapsed && progress.bossDefeated &&
            progress.altarLooted && progress.swordTaken) {
            progress.collapsed = true;
            GrantStrongholdClue(); // tra le rovine, un sigillo elfico
        }
    }
    m_inDungeon = false;
    if (m_player) m_player->StopMovement(m_exteriorPosition);
    if (m_world) m_world->SetPlayerPosition(m_exteriorPosition);
    if (m_camera) {
        m_camera->SetView(m_exteriorCameraTarget, m_exteriorCameraRotation, m_exteriorCameraZoom);
        m_camera->FollowTarget(m_exteriorPosition);
    }
    SetState(std::make_unique<PlayingState>(this));
}

// Foresta elfica di Lirien: unico luogo, 550-850 m dal villaggio di
// partenza in direzione diversa dallo Stronghold, dal seed. Come le
// strutture: posizione nota alla bussola, materializza solo da vicino.
void Game::ResolveElvenForestSite() {
    if (m_elvenSiteReady || !m_village || !m_world) return;
    m_elvenSiteReady = true;
    const Vector3 center = m_village->CenterPosition();
    const std::uint32_t hash = worldseed::Mix(
        worldseed::SubSeed(m_worldSeedValue, worldseed::System::Dungeon) ^ 0x454C4645u);
    const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
    const float radius = 550.0f + static_cast<float>((hash >> 12) % 300u);
    const float baseX = center.x + std::cos(angle) * radius;
    const float baseZ = center.z + std::sin(angle) * radius;
    float wantX = std::floor(baseX) + 0.5f;
    float wantZ = std::floor(baseZ) + 0.5f;
    for (int attempt = 0; attempt < 24; ++attempt) {
        float x = wantX, z = wantZ;
        if (attempt > 0) {
            const std::uint32_t h = worldseed::Mix(hash ^ (attempt * 0x85EBCA6Bu));
            x = std::floor(baseX + static_cast<float>(h % 129u) - 64.0f) + 0.5f;
            z = std::floor(baseZ + static_cast<float>((h >> 8) % 129u) - 64.0f) + 0.5f;
        }
        if (m_world->IsTerrainWaterAt(x, z)) continue;
        bool nearVillage = false;
        const int rx = dungeon::RegionOf(x), rz = dungeon::RegionOf(z);
        for (int vx = rx - 1; vx <= rx + 1 && !nearVillage; ++vx)
            for (int vz = rz - 1; vz <= rz + 1 && !nearVillage; ++vz) {
                Vector3 site{};
                if (!Village::SiteForRegion(*m_world, vx, vz, site)) continue;
                const float dx = x - site.x, dz = z - site.z;
                if (dx * dx + dz * dz < 80.0f * 80.0f) nearVillage = true;
            }
        if (nearVillage) continue;
        wantX = x; wantZ = z;
        break;
    }
    m_elvenPos = { wantX, 6.0f, wantZ };
}

Vector3 Game::ElvenForestPosition() {
    if (m_elvenSiteReady) return m_elvenPos;
    if (!m_village) return m_elvenPos;
    const Vector3 center = m_village->CenterPosition();
    const std::uint32_t hash = worldseed::Mix(
        worldseed::SubSeed(m_worldSeedValue, worldseed::System::Dungeon) ^ 0x454C4645u);
    const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
    const float radius = 550.0f + static_cast<float>((hash >> 12) % 300u);
    return { std::floor(center.x + std::cos(angle) * radius) + 0.5f, 6.0f,
             std::floor(center.z + std::sin(angle) * radius) + 0.5f };
}

void Game::MaterializeElvenForest() {
    if (m_elvenMaterialized || !m_world) return;
    ResolveElvenForestSite();
    if (!m_elvenSiteReady) return;
    m_elvenMaterialized = true;
    m_world->FlattenAreaLikeVillage(m_elvenPos.x, m_elvenPos.z, 26.0f);
    m_elvenPos.y = m_world->GetHeightAt(m_elvenPos.x, m_elvenPos.z);
    m_world->AddRoadObstacle({ m_elvenPos.x - 12.0f, m_elvenPos.z - 12.0f, 24.0f, 24.0f });
    if (m_assetManager && m_lightingSystem && !m_elvesReady) {
        Shader lighting = m_lightingSystem->GetShader();
        const Color skin{ 238, 214, 190, 255 };
        const Color cloth[3] = { { 52, 96, 64, 255 }, { 72, 110, 88, 255 }, { 44, 78, 92, 255 } };
        for (int i = 0; i < 3; ++i)
            m_elves[static_cast<std::size_t>(i)].SetupVillager(
                *m_assetManager, &lighting, 0xE1F000u + static_cast<std::uint32_t>(i) * 7919u,
                skin, cloth[i]);
        m_elvesReady = true;
    }
    RefreshNavigationBounds();
}

bool Game::NearElvenElder(Vector3 pos) {
    if (!m_elvenMaterialized) return false;
    const float dx = pos.x - m_elvenPos.x, dz = pos.z - (m_elvenPos.z - 2.0f);
    return dx * dx + dz * dz < 4.5f * 4.5f;
}

// Radura elfica: anello di alberi alti squadrati, pietre in cerchio,
// tre elfi veri sul modello del player, lucciole nel crepuscolo.
void Game::RenderElvenForest() {
    if (!m_player || !m_world || !m_elvenMaterialized) return;
    const Vector3 base = ElvenForestPosition();
    const Vector3 pPos = m_player->GetPosition();
    const float dx = pPos.x - base.x, dz = pPos.z - base.z;
    if (dx * dx + dz * dz > 220.0f * 220.0f) return;
    static Model cube{};
    static bool cubeReady = false;
    if (!cubeReady) { cube = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f)); cubeReady = true; }
    if (m_lightingSystem) cube.materials[0].shader = m_lightingSystem->GetShader();
    auto box = [&](Vector3 pos, float w, float h, float d, Color color, float yaw = 0.0f) {
        DrawModelEx(cube, pos, { 0.0f, 1.0f, 0.0f }, yaw, { w, h, d }, color);
    };
    const Color trunk{ 92, 66, 48, 255 };
    const Color leafA{ 46, 104, 62, 255 };
    const Color leafB{ 66, 128, 74, 255 };
    const Color stone{ 150, 148, 138, 255 };
    // Alberi in anello attorno alla radura, dal seed: sempre uguali.
    for (int i = 0; i < 26; ++i) {
        const std::uint32_t h = worldseed::Mix(m_worldSeedValue ^ (0x7EE5u + i * 2654435761u));
        const float a = static_cast<float>(i) / 26.0f * 6.2831853f +
                        static_cast<float>(h % 20u) * 0.01f;
        const float r = 15.0f + static_cast<float>((h >> 8) % 9u);
        const float x = base.x + std::cos(a) * r;
        const float z = base.z + std::sin(a) * r;
        const float th = 4.5f + static_cast<float>((h >> 16) % 25u) * 0.1f;
        box({ x, base.y + th * 0.5f, z }, 0.7f, th, 0.7f, trunk);
        const Color leaf = (i % 2 == 0) ? leafA : leafB;
        box({ x, base.y + th + 1.6f, z }, 3.6f, 3.2f, 3.6f, leaf, static_cast<float>(h % 45u));
        box({ x, base.y + th + 3.6f, z }, 2.5f, 2.4f, 2.5f, leaf, static_cast<float>(h % 45u) + 22.0f);
        box({ x, base.y + th + 5.2f, z }, 1.4f, 1.6f, 1.4f, leafB, static_cast<float>(h % 45u));
    }
    // Cerchio di pietre e altare basso al centro-nord della radura.
    for (int i = 0; i < 9; ++i) {
        const float a = static_cast<float>(i) / 9.0f * 6.2831853f;
        box({ base.x + std::cos(a) * 6.5f, base.y + 1.0f, base.z + std::sin(a) * 6.5f },
            0.9f, 2.0f, 0.7f, stone, a * RAD2DEG);
    }
    box({ base.x, base.y + 0.45f, base.z - 3.4f }, 2.6f, 0.9f, 1.2f, stone);
    box({ base.x, base.y + 1.05f, base.z - 3.4f }, 0.5f, 0.35f, 0.5f, { 120, 220, 160, 255 });
    // Lucciole: puntini di luce che salgono piano nella radura.
    const float t = static_cast<float>(GetTime());
    for (int i = 0; i < 24; ++i) {
        const std::uint32_t h = worldseed::Mix(0xF17Eu + i * 40503u);
        const float a = static_cast<float>(h % 628u) * 0.01f + t * 0.07f;
        const float r = 3.0f + static_cast<float>((h >> 8) % 10u);
        const float y = base.y + 1.0f + std::fmod(t * 0.25f + static_cast<float>(i) * 0.37f, 2.4f);
        DrawSphere({ base.x + std::cos(a) * r, y, base.z + std::sin(a) * r },
                   0.07f, { 190, 255, 170, 255 });
    }
    // I tre elfi: anziana al centro, due ai lati, guardano il player.
    if (m_elvesReady) {
        const Vector3 spots[3] = {
            { base.x, base.y, base.z - 2.0f },
            { base.x - 2.6f, base.y, base.z + 0.6f },
            { base.x + 2.6f, base.y, base.z + 0.6f } };
        for (int i = 0; i < 3; ++i) {
            const float facing = std::atan2(pPos.x - spots[i].x, pPos.z - spots[i].z) * RAD2DEG;
            m_elves[static_cast<std::size_t>(i)].Render(spots[i], facing, 1.02f);
        }
        if (m_player) m_player->RefreshPose();
    }
    if (NearElvenElder(pPos) && m_elfDialogueLine < 0) {
        const std::string label = m_questLog.story.elvesMet
            ? lang::Get("story.elf_prompt_again") : lang::Get("story.elf_prompt");
        ui::theme::DrawTextCentered(ui::theme::UIFont(), label.c_str(),
            GetScreenWidth() * 0.5f, GetScreenHeight() - 140.0f, 24.0f,
            ui::theme::kGoldBright);
    }
}

// Dialogo con gli elfi e schermata finale: pannelli 2D, si va avanti
// con un click (niente tastiera obbligatoria).
void Game::RenderStoryOverlays() {
    const int w = GetScreenWidth(), h = GetScreenHeight();
    if (m_elfDialogueLine >= 0) {
        DrawRectangle(0, h - 230, w, 230, { 10, 14, 12, 225 });
        DrawRectangleLines(24, h - 206, w - 48, 182, { 150, 200, 150, 255 });
        ui::theme::DrawTextCentered(ui::theme::UIFont(),
            lang::Get("story.elf_name").c_str(), w * 0.5f, h - 196.0f, 26.0f,
            ui::theme::kGoldBright);
        const std::string line =
            lang::Get("story.elf_line." + std::to_string(m_elfDialogueLine));
        ui::theme::DrawTextCentered(ui::theme::UIFont(), line.c_str(),
            w * 0.5f, h - 140.0f, 24.0f, { 235, 240, 225, 255 });
        ui::theme::DrawTextCentered(ui::theme::UIFont(),
            lang::Get("story.click_continue").c_str(), w * 0.5f, h - 56.0f, 20.0f,
            { 170, 190, 170, 255 });
        return;
    }
    if (m_questLog.story.sunRestored && !m_questLog.story.endingSeen) {
        DrawRectangle(0, 0, w, h, { 20, 16, 10, 170 });
        ui::theme::DrawTextCentered(ui::theme::UIFont(),
            lang::Get("story.ending_title").c_str(), w * 0.5f, h * 0.30f, 54.0f,
            ui::theme::kGoldBright);
        ui::theme::DrawTextCentered(ui::theme::UIFont(),
            lang::Get("story.ending_text").c_str(), w * 0.5f, h * 0.46f, 26.0f,
            { 245, 238, 220, 255 });
        ui::theme::DrawTextCentered(ui::theme::UIFont(),
            lang::Get("story.ending_continue").c_str(), w * 0.5f, h * 0.64f, 22.0f,
            { 220, 205, 170, 255 });
    }
}

// Lo Stronghold a schermo: fortezza in rovina attorno a un portale di
// pietra nera. Gli asset del mondo infernale arriveranno dopo: qui c'e'
// la struttura e il portale, chiuso finche' non hai i 4 frammenti.
void Game::RenderStronghold() {
    // Non materializzato = non esiste ancora nel mondo, non si disegna.
    if (!m_player || !m_world || !m_village || !m_strongholdMaterialized) return;
    const Vector3 base = StrongholdPosition();
    const Vector3 pPos = m_player->GetPosition();
    const float dx = pPos.x - base.x, dz = pPos.z - base.z;
    if (dx * dx + dz * dz > 220.0f * 220.0f) return;
    // Cubo con normali vere: DrawCube sotto lo shader di luce esce blu.
    static Model cube{};
    static bool cubeReady = false;
    if (!cubeReady) { cube = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f)); cubeReady = true; }
    if (m_lightingSystem) cube.materials[0].shader = m_lightingSystem->GetShader();
    auto box = [&](Vector3 pos, float w, float h, float d, Color color) {
        DrawModelEx(cube, pos, { 0.0f, 1.0f, 0.0f }, 0.0f, { w, h, d }, color);
    };
    const Color stone{ 96, 88, 92, 255 };
    const Color dark{ 44, 40, 50, 255 };
    // Mura basse in rovina su quattro lati, con varco a sud.
    for (int side = 0; side < 4; ++side) {
        for (int i = -4; i <= 4; ++i) {
            if (side == 0 && i >= -1 && i <= 1) continue; // varco sud
            const float along = static_cast<float>(i) * 2.0f;
            const float h = 3.0f + static_cast<float>((i * i + side) % 3);
            Vector3 pos = base;
            if (side == 0) { pos.x += along; pos.z += 9.0f; }
            if (side == 1) { pos.x += along; pos.z -= 9.0f; }
            if (side == 2) { pos.x += 9.0f; pos.z += along; }
            if (side == 3) { pos.x -= 9.0f; pos.z += along; }
            pos.y = base.y + h * 0.5f;
            box(pos, 2.0f, h, 2.0f, stone);
        }
    }
    // Portale: due pilastri e architrave di pietra nera.
    box({ base.x - 2.2f, base.y + 3.5f, base.z }, 1.4f, 7.0f, 1.4f, dark);
    box({ base.x + 2.2f, base.y + 3.5f, base.z }, 1.4f, 7.0f, 1.4f, dark);
    box({ base.x, base.y + 7.4f, base.z }, 6.0f, 1.2f, 1.6f, dark);
    // Dentro il portale: buio, o luce infernale se aperto.
    const Color inside = (m_questLog.story.elvesMet && !m_questLog.story.sunRestored)
        ? Color{ 255, 90, 40, 220 } : Color{ 10, 8, 16, 255 };
    box({ base.x, base.y + 3.2f, base.z }, 3.2f, 6.4f, 0.4f, inside);
    // Prompt quando sei vicino.
    if (NearStrongholdPortal(pPos)) {
        const std::string label = m_questLog.story.sunRestored
            ? lang::Get("story.portal_after_dawn")
            : (m_questLog.story.elvesMet
                   ? lang::Get("story.portal_prompt_open")
                   : TextFormat(lang::Get("story.portal_prompt").c_str(),
                                m_questLog.story.clues));
        ui::theme::DrawTextCentered(ui::theme::UIFont(), label.c_str(),
            GetScreenWidth() * 0.5f, GetScreenHeight() - 140.0f, 24.0f,
            ui::theme::kGoldBright);
    }
}

// Gallina uccisa: bottino vero in inventario, vendibile alla
// locanda. Carne sempre, piume quasi sempre, uovo a volte.
void Game::GrantChickenDrop() {
    if (!m_player) return;
    core::Character& sheet = m_player->GetCharacterMutable();
    sheet.AddItem(core::items::ChickenMeat, 1);
    sheet.AddItem(core::items::Feather, 1 + static_cast<int>(worldseed::RandomValue() % 2u));
    if ((worldseed::RandomValue() & 1u) != 0u) sheet.AddItem(core::items::Egg, 1);
    AwardXp(15); // anche solo coi polli si sale di livello
}

void Game::UpdateWildChickenSpawner(float dt) {
    if (!m_world || !m_player || !m_chickenModel) return;

    const Vector3 playerPos = m_player->GetPosition();
    const float despawnStartSq = kMobDespawnStartRadius * kMobDespawnStartRadius;
    const float hardDespawnSq = kMobHardDespawnRadius * kMobHardDespawnRadius;

    // Galline uccise: bottino in inventario solo a fine animazione di morte.
    for (const auto& c : m_wildChickens)
        if (c && c->IsDeathFinished()) GrantChickenDrop();
    // Rimuove polli morti (a fine animazione), troppo lontani (hard despawn) o rimasti lontani oltre il timer di despawn.
    m_wildChickens.erase(
        std::remove_if(m_wildChickens.begin(), m_wildChickens.end(),
            [&](const std::unique_ptr<Chicken>& c) {
                if (!c || c->IsDeathFinished()) return true;
                const Vector3 cp = c->GetPosition();
                const float dx = cp.x - playerPos.x;
                const float dz = cp.z - playerPos.z;
                const float distSq = dx * dx + dz * dz;
                if (distSq > hardDespawnSq) return true;
                return c->UpdateDespawnTimer(dt, distSq > despawnStartSq, kMobDespawnDelaySec);
            }),
        m_wildChickens.end());

    // Aggiorna AI e minaccia di tutti i polli selvatici attivi (e il timer di morte di quelli caduti).
    for (auto& chicken : m_wildChickens) {
        if (chicken && !chicken->IsDeathFinished()) {
            if (chicken->IsAlive()) chicken->SetThreatPosition(playerPos, true);
            chicken->Update(dt);
        }
    }

    // Lo spawn automatico avviene solo di giorno (0.25..0.75 del ciclo giorno/notte).
    const float timeOfDay = m_lightingSystem ? m_lightingSystem->GetTimeOfDay() : 0.5f;
    const bool isDaytime = (timeOfDay >= 0.25f && timeOfDay <= 0.75f);
    if (!isDaytime) return;

    // Mob cap separato per gli animali.
    if (CountAliveAnimals() >= kAnimalMobCap) return;

    m_chickenSpawnTimer -= dt;
    if (m_chickenSpawnTimer > 0.0f) return;

    auto rand01 = [&]() -> float {
        m_chickenSpawnRng ^= m_chickenSpawnRng << 13;
        m_chickenSpawnRng ^= m_chickenSpawnRng >> 17;
        m_chickenSpawnRng ^= m_chickenSpawnRng << 5;
        return static_cast<float>(m_chickenSpawnRng & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };

    m_chickenSpawnTimer = 5.0f + rand01() * 4.0f;

    const float ts = m_world->GetConfig().tileSize;
    constexpr float kMinSpawnRadius = 7.0f;
    constexpr float kMaxSpawnRadius = 22.0f;

    auto isTileOccupied = [&](int tx, int tz) -> bool {
        if (m_player && m_player->GetTileX() == tx && m_player->GetTileZ() == tz) return true;
        if (m_testMob && m_testMob->IsAlive()) {
            const Vector3 mp = m_testMob->GetPosition();
            if (static_cast<int>(std::floor(mp.x / ts)) == tx && static_cast<int>(std::floor(mp.z / ts)) == tz) return true;
        }
        for (const auto& c : m_wildChickens) {
            if (!c || !c->IsAlive()) continue;
            const Vector3 cp = c->GetPosition();
            if (static_cast<int>(std::floor(cp.x / ts)) == tx && static_cast<int>(std::floor(cp.z / ts)) == tz) return true;
        }
        return false;
    };

    // Cerca una casella valida in un anello attorno al giocatore.
    int anchorX = 0;
    int anchorZ = 0;
    bool found = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const float angle = rand01() * 6.2831853f;
        const float dist = kMinSpawnRadius + rand01() * (kMaxSpawnRadius - kMinSpawnRadius);
        const float wx = playerPos.x + std::cos(angle) * dist;
        const float wz = playerPos.z + std::sin(angle) * dist;
        const int tx = static_cast<int>(std::floor(wx / ts));
        const int tz = static_cast<int>(std::floor(wz / ts));
        if (!m_navigation.IsWalkable(tx, tz)) continue;
        if (isTileOccupied(tx, tz)) continue;
        anchorX = tx;
        anchorZ = tz;
        found = true;
        break;
    }
    if (!found) return;

    // Genera un piccolo gruppo (1-2 polli), stile spawn a branchi di Minecraft.
    const int packSize = (rand01() < 0.55f) ? 2 : 1;
    for (int i = 0; i < packSize && CountAliveAnimals() < kAnimalMobCap; ++i) {
        int tx = anchorX;
        int tz = anchorZ;
        if (i > 0) {
            static constexpr int kOffsets[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
            bool placed = false;
            const int start = static_cast<int>(rand01() * 4.0f) & 3;
            for (int k = 0; k < 4; ++k) {
                const int ox = kOffsets[(start + k) & 3][0];
                const int oz = kOffsets[(start + k) & 3][1];
                if (m_navigation.IsWalkable(anchorX + ox, anchorZ + oz) && !isTileOccupied(anchorX + ox, anchorZ + oz)) {
                    tx = anchorX + ox;
                    tz = anchorZ + oz;
                    placed = true;
                    break;
                }
            }
            if (!placed) continue;
        }
        const float cx = (static_cast<float>(tx) + 0.5f) * ts;
        const float cz = (static_cast<float>(tz) + 0.5f) * ts;
        const float cy = m_world->GetHeightAt(cx, cz);
        const float facing = rand01() * 360.0f - 180.0f;
        m_wildChickens.push_back(CreateChicken({ cx, cy, cz }, facing));
    }
}

void Game::ResetGameSession() {

    m_suspendedState.reset(); // pausa/overlay di una sessione chiusa
    if (m_testMob) m_testMob.reset();
    m_wildChickens.clear();
    m_chickenSpawnTimer = 4.0f;
    // Le galline sono gameplay, non generazione del mondo: il loro RNG
    // riparte casuale a ogni sessione, non deve seguire il seed.
    m_chickenSpawnRng = worldseed::RandomValue();
    m_forestMobs.clear();
    m_forestEncounterCooldown = 0.0f;
    m_forestEncounterStepCooldown = 0.0f;
    m_forestTileReady = false;
    m_forestCheckPending = false;
    m_inForestEncounter = false;
    m_dungeonProgress.clear();
    m_towers.clear();
    m_strongholdSiteReady = false;
    m_strongholdMaterialized = false;
    m_strongholdPathAdded = false;
    m_elvenSiteReady = false;
    m_elvenMaterialized = false;
    m_elfDialogueLine = -1;
    m_inStrongholdDungeon = false;
    m_sunReturnValue = 0.0f;
    m_inDungeon = false;

    m_village.reset();

    m_hoveredNpc = nullptr;

    m_questLog = {};

    m_activeBuilding = -1;

    m_pendingBuildingIndex = -1;

    m_doorTransitionTimer = 0.0f;

    if (m_player) m_player.reset();

    if (m_world) m_world.reset();

    m_hoveredMob = nullptr;

    m_navigation.Initialize(nullptr, MAX_STEP_HEIGHT);

    m_navigation.SetStructureBounds({});

    m_hoverTileX = -1;

    m_hoverTileZ = -1;

}



void Game::Update(float deltaTime) {

    m_debugMenu.Update(*this);

    for (auto& ent : m_debugEntities) {
        if (ent) ent->Update(deltaTime);
    }
    if (m_camera && !m_debugEntities.empty()) {
        const Ray mouseRay = GetScreenToWorldRay(GetMousePosition(), m_camera->GetCamera());
        for (auto& ent : m_debugEntities) {
            if (!ent) continue;
            const RayCollision hit = GetRayCollisionBox(mouseRay, ent->GetBounds());
            ent->SetHovered(hit.hit);
        }
    }

    m_stateChangedThisFrame = false;



    if (m_pendingBuildingIndex >= 0) {

        m_doorTransitionTimer -= deltaTime;

        if (m_doorTransitionTimer <= 0.0f) EnterVillageBuilding(m_pendingBuildingIndex);

    }



    const bool frozen = m_gameState &&

        (m_gameState->GetType() == GameStateType::DiceRoll ||

         m_gameState->GetType() == GameStateType::Paused   || 

         m_gameState->GetType() == GameStateType::Inventory ||

         m_gameState->GetType() == GameStateType::VillageDialogue ||

         m_gameState->GetType() == GameStateType::VillageInterior ||

         m_gameState->GetType() == GameStateType::ForestEncounter ||

         m_gameState->GetType() == GameStateType::Dungeon ||

         // Durante il caricamento il villaggio/i confini di navigazione non sono ancora pronti

         // (SetStructureBounds e' l'ultimo passo di AdvanceSessionLoading): simulare NPC/mondo/camera

         // qui sarebbe lavoro sprecato e con dati incompleti per tutta la durata del loading screen.

         m_gameState->GetType() == GameStateType::Loading) || m_pendingBuildingIndex >= 0;



    if (m_player && !frozen) {

        m_player->Update(deltaTime);

        if (m_world) {

            m_world->SetPlayerPosition(m_player->GetPosition());

        }

        if (m_camera && m_cameraLocked) m_camera->CenterOn(m_player->GetPosition());
        UpdateStructureStreaming(m_player->GetPosition());
        UpdateStory();
        if (m_toastTimer > 0.0f) m_toastTimer -= deltaTime;
        // XP da esplorazione: ogni 100 metri percorsi, 5 XP. Nessuna
        // via obbligata per salire di livello.
        {
            const Vector3 pPos = m_player->GetPosition();
            if (m_exploreReady && !IsInDungeon()) {
                const float dx = pPos.x - m_lastExplorePos.x;
                const float dz = pPos.z - m_lastExplorePos.z;
                const float step = std::sqrt(dx * dx + dz * dz);
                if (step < 10.0f) { // niente teleport nei conti
                    m_exploreDistance += step;
                    if (m_exploreDistance >= 100.0f) {
                        m_exploreDistance -= 100.0f;
                        AwardXp(5);
                    }
                }
            }
            m_lastExplorePos = pPos;
            m_exploreReady = true;
        }

        // Encounter: solo dentro la foresta densa vera (alberi nelle
        // caselle intorno), controllato quando entri in una casella
        // nuova, non a ogni frame nel bioma Foresta come prima: era
        // quello il bug, encounter continuo a ogni passo.
        ProcessForestCheckOutcome();
        if (m_forestEncounterCooldown > 0.0f) {
            m_forestEncounterCooldown = std::max(0.0f, m_forestEncounterCooldown - deltaTime);
        }
        {
            const Vector3 pPos = m_player->GetPosition();
            const int tx = static_cast<int>(std::floor(pPos.x));
            const int tz = static_cast<int>(std::floor(pPos.z));
            const bool newTile = !m_forestTileReady || tx != m_forestLastTileX || tz != m_forestLastTileZ;
            if (newTile) {
                if (m_forestTileReady && m_forestEncounterStepCooldown > 0.0f) {
                    const float dx = static_cast<float>(tx - m_forestLastTileX);
                    const float dz = static_cast<float>(tz - m_forestLastTileZ);
                    m_forestEncounterStepCooldown =
                        std::max(0.0f, m_forestEncounterStepCooldown - std::sqrt(dx * dx + dz * dz));
                }
                m_forestLastTileX = tx;
                m_forestLastTileZ = tz;
                m_forestTileReady = true;
                if (m_forestEncounterCooldown <= 0.0f &&
                    m_forestEncounterStepCooldown <= 0.0f &&
                    !m_forestCheckPending && m_world && m_gameState &&
                    m_gameState->GetType() == GameStateType::Playing &&
                    m_player->IsMoving()) {
                    float flatH = 0.0f;
                    const bool inVillage = m_world->GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH);
                    const bool onRoad = m_world->IsRoadTile(tx, tz);
                    bool nearTower = false;
                    for (const auto& [id, tower] : m_towers) {
                        const float tdx = pPos.x - tower.position.x, tdz = pPos.z - tower.position.z;
                        if (tdx * tdx + tdz * tdz < 9.0f * 9.0f) nearTower = true;
                    }
                    if (!nearTower && !inVillage && !onRoad &&
                        CountTreesAround(pPos) >= kForestDenseTreeCount &&
                        core::RollDie(100) <= kForestEncounterChance) {
                        StartForestPerceptionCheck();
                        return;
                    }
                }
            }
        }
    }



    if (m_testMob && !frozen) {

        if (auto* chicken = dynamic_cast<Chicken*>(m_testMob.get())) {

            if (m_player) chicken->SetThreatPosition(m_player->GetPosition(), true);

        }

        m_testMob->Update(deltaTime);
        if (m_testMob->IsDeathFinished()) {
            GrantChickenDrop();
            m_testMob.reset();
        }

    }

    if (!frozen && m_activeBuilding < 0 &&
        (!m_gameState || m_gameState->GetType() != GameStateType::ForestEncounter)) {
        UpdateWildChickenSpawner(deltaTime);
    }

    if (m_village && m_world && !frozen) {

    const float timeOfDay = m_lightingSystem ? m_lightingSystem->GetTimeOfDay() : 0.5f;

    std::vector<Vector3> occupiedPositions = m_village->NpcPositions();

    if (m_player) occupiedPositions.push_back(m_player->GetPosition());

    if (m_testMob && m_testMob->IsAlive()) occupiedPositions.push_back(m_testMob->GetPosition());

    for (const auto& chicken : m_wildChickens) {
        if (chicken && chicken->IsAlive()) occupiedPositions.push_back(chicken->GetPosition());
    }

    m_navigation.SetOccupiedTiles(occupiedPositions);

    const Vector3 villageUpdatePlayerPos = m_player ? m_player->GetPosition() : Vector3{ 0.0f, 0.0f, 0.0f };

    

   const std::size_t centersBefore = m_village->GetVillageCenters().size();
   bool added = m_village->EnsureVillagesNear(*m_world, villageUpdatePlayerPos);

if (added) {

    // Villaggio nuovo: carica i modelli che mancano (case varianti
    // e oggetti del suo seed), altrimenti resterebbero invisibili.
    if (m_assetManager) {
        for (const std::string& asset : m_village->RequiredModelAssets()) {
            if (m_village->HasModel(asset)) continue;
            Model* model = m_assetManager->LoadModel("models/" + asset);
            if (model && m_lightingSystem)
                for (int material = 0; material < model->materialCount; ++material)
                    model->materials[material].shader = m_lightingSystem->GetShader();
            m_village->SetModel(asset, model);
        }
    }

    SyncVillageRoadData(m_world.get(), m_village.get());

    // Asciuga SOLO i villaggi appena nati, non tutti ogni volta:
    // ForceDryArea riscansiona tutti i chunk caricati.
    const auto& centersNow = m_village->GetVillageCenters();
    for (std::size_t ci = centersBefore; ci < centersNow.size(); ++ci) {
        Vector3 c = centersNow[ci];
        m_village->SetVillageFaction(c, VillageFaction(c));
        float r = 35.0f + (World::VillageHash(c.x, c.z, worldseed::SeedSalt(m_world->GetSeed(), worldseed::System::Villages)) * 15.0f);
        m_world->ForceDryArea(c.x, c.z, r);
    }

    m_world->UpdateRoadNetwork(villageUpdatePlayerPos);

    RefreshNavigationBounds();

}



    // Bound di collisione sempre quelli del posto dove sei: prima
    // si registravano solo al caricamento e alla nascita di un
    // villaggio, filtrati entro 100 m dal player di quel momento.
    // Tornando in un villaggio gia' noto da lontano, mura e case
    // non erano piu' nei bound e player/NPC ci passavano attraverso.
    {
        const float ndx = villageUpdatePlayerPos.x - m_lastNavBoundsPos.x;
        const float ndz = villageUpdatePlayerPos.z - m_lastNavBoundsPos.z;
        if (ndx * ndx + ndz * ndz >= 8.0f * 8.0f)
            RefreshNavigationBounds();
    }

    m_village->Update(*m_world, m_navigation, villageUpdatePlayerPos, deltaTime, timeOfDay);

}



    if (m_gameState) {

        m_gameState->Update(deltaTime);

    }



    if (m_camera && !frozen) {

        m_camera->Update(deltaTime);

    }



    if (m_world && !frozen) {

        m_world->Update(deltaTime);

    }



    if (m_audioManager) {

        m_audioManager->UpdateMusic();

    }

    

    if (m_lightingSystem && !frozen) {

        m_lightingSystem->UpdateTimeOfDay(deltaTime);

    }

}



void Game::Render() {

    if (!m_renderer) return;
    if (m_lightingSystem) m_lightingSystem->SetSunReturn(m_questLog.story.sunRestored ? std::max(m_sunReturnValue, 0.35f) : 0.0f); // crepuscolo finche' il culto vive



    const GameStateType stateType = m_gameState ? m_gameState->GetType() : GameStateType::Loading;

    const bool interiorDialogue = stateType == GameStateType::VillageDialogue && m_activeBuilding >= 0;

    const bool interiorVisible = stateType == GameStateType::VillageInterior || interiorDialogue;
    const bool forestVisible = (stateType == GameStateType::ForestEncounter) ||
                               (stateType == GameStateType::Inventory && m_inForestEncounter);
    const bool dungeonVisible = stateType == GameStateType::Dungeon;

    if (interiorVisible || forestVisible || dungeonVisible) m_renderer->SetClearColor(BLACK);

    else if (m_lightingSystem) m_renderer->SetClearColor(m_lightingSystem->GetSkyColor());

    m_renderer->BeginFrame();



    const bool worldVisible = m_gameState && !forestVisible && !interiorVisible &&

        (m_gameState->GetType() == GameStateType::Playing ||

         m_gameState->GetType() == GameStateType::DiceRoll|| 

         m_gameState->GetType() == GameStateType::Inventory ||

         (m_gameState->GetType() == GameStateType::VillageDialogue && !interiorDialogue));

    if (((worldVisible && m_world) || (interiorVisible && m_village) || forestVisible || dungeonVisible) && m_camera) {

        const Camera3D camera = m_camera->GetCamera();

        if (m_lightingSystem && !interiorVisible && !forestVisible && !dungeonVisible) {

    m_lightingSystem->BeginShadowPass(m_player ? m_player->GetPosition() : camera.target);

    m_world->Render(false);                         // solo opachi, l'acqua non fa ombra

    if (m_village) m_village->Render(*m_world, m_player ? m_player->GetPosition() : camera.target);

    if (m_player) {
        const Vector3 pPos = m_player->GetPosition();
        for (const auto& [id, tower] : m_towers) {
            const Vector3 base = tower.position;
            const float dx = pPos.x - base.x, dz = pPos.z - base.z;
            if (dx * dx + dz * dz > 170.0f * 170.0f) continue;
            dungeon::RenderTower(this, base, tower.yawDegrees, tower.tier,
                GetDungeonProgress(id).collapsed);
        }
    }

    if (m_player) m_player->Render();

    if (m_testMob && m_testMob->IsAlive()) m_testMob->Render(camera);

    for (const auto& chicken : m_wildChickens) {
        if (chicken && chicken->IsAlive()) chicken->Render(camera);
    }

    m_lightingSystem->EndShadowPass();

}

        // Post vero: scena in RenderTexture (shadow gia' fatta prima,
        // inventario/dadi dopo a schermo: mai RenderTexture annidate).
        if (m_lightingSystem)
            m_lightingSystem->BeginPost(
                (interiorVisible || forestVisible || dungeonVisible)
                    ? BLACK : m_lightingSystem->GetSkyColor(), camera.target);
        if (worldVisible && m_lightingSystem) m_lightingSystem->DrawSkyGradient(camera);
        m_renderer->BeginMode3D(camera);



        // Sistema luci dinamico: registro del frame SOLO da fonti
        // visibili della scena (torce dungeon/torre, bracieri
        // villaggio, forgia/candele/camino interni), alle coordinate
        // esatte della fiamma. Niente luce sul player: senza torcia
        // in mano non emana niente. Le 8 piu' vicine alla camera
        // vanno allo shader.
        if (m_lightingSystem) {
            m_lightingSystem->ClearLights();
            const float darkness = m_lightingSystem->Darkness();
            m_lightingSystem->SetSceneDarkness(
                dungeonVisible ? 0.72f : interiorVisible ? 0.5f :
                forestVisible ? 0.25f : 0.0f);
            if (dungeonVisible) {
                for (const Vector3& tp : DungeonState::CurrentTorchPositions())
                    m_lightingSystem->RegisterTorch(tp, 9.0f, 1.15f);
            } else if (interiorVisible && m_village) {
                // Negli interni camino/candele disegnano gia' la propria fiamma piccola:
                // qui registriamo solo la luce (flame=false, niente doppia fiamma gigante).
                for (const Vector3& lp : m_village->InteriorLightPositions(m_activeBuilding))
                    m_lightingSystem->RegisterLight(
                        { lp, Color{ 255, 174, 92, 255 }, 5.5f, 0.45f, 0.7f, false, 0.0f });
            } else if (worldVisible) {
                if (m_village && m_world && darkness > 0.12f) {
                    // Bracieri del villaggio: la fiamma piccola la
                    // disegna Village::Render nella coppa, qui si
                    // registra solo la luce (flame=false, niente
                    // doppia fiamma billboard volante sopra).
                    for (const Vector3& bp : m_village->BrazierPositions(
                             *m_world, camera.target, 55.0f))
                        m_lightingSystem->RegisterLight(
                            { bp, Color{ 255, 166, 72, 255 }, 10.0f,
                              0.35f + 0.75f * darkness, 0.85f, false });
                }
                // Torce ai lati del portone delle torri vicine (stesse
                // coordinate locali di RenderTower, ruotate col yaw).
                if (m_player) {
                    const Vector3 pPos = m_player->GetPosition();
                    for (const auto& [id, tower] : m_towers) {
                        if (GetDungeonProgress(id).collapsed) continue;
                        const float dx = pPos.x - tower.position.x;
                        const float dz = pPos.z - tower.position.z;
                        if (dx * dx + dz * dz > 70.0f * 70.0f) continue;
                        const float yaw = tower.yawDegrees * 3.14159265f / 180.0f;
                        for (int side = -1; side <= 1; side += 2) {
                            const float lx = side * 2.75f, lz = 5.0f;
                            m_lightingSystem->RegisterTorch(
                                { tower.position.x + lx * std::cos(yaw) + lz * std::sin(yaw),
                                  // Base fiamma dentro la coppa
                                  // (bordo a +4.31), non volante sopra.
                                  tower.position.y + 4.30f,
                                  tower.position.z - lx * std::sin(yaw) + lz * std::cos(yaw) },
                                10.0f, 0.45f + 0.8f * darkness);
                        }
                    }
                }
            }
            // Se il giocatore impugna una torcia, illumina attorno a se'.
            if (m_player) {
                const auto& eq = m_player->GetCharacter().equipment;
                // Solo mano secondaria: fiamma e luce sulla punta
                // vera della torcia, niente luce implicita.
                Vector3 flamePos;
                if (eq.leftHand == core::items::Torch &&
                    m_player->LeftHandTorchFlamePosition(flamePos)) {
                    // Luce e fiamma proporzionate alla torcia impugnata (testa ~0.13 m).
                    m_lightingSystem->RegisterLight(
                        { flamePos, Color{ 255, 168, 76, 255 },
                          5.5f, 0.42f + 0.28f * darkness, 1.0f, true, 0.48f });
                }
            }
            m_lightingSystem->BeginLightingMode(camera.position);
        }



        if (dungeonVisible) {

            const Ray hoverRay = GetMouseRay(GetMousePosition(), camera);
            DungeonState::RenderDungeon(this, hoverRay);
            if (m_player) m_player->Render();
            if (auto* dungeonState = dynamic_cast<DungeonState*>(m_gameState.get()))
                dungeonState->RenderEnemies(camera);
            // I mostri condividono l'human base col player: rimetti la
            // sua posa nei buffer skinnati.
            if (m_player) m_player->RefreshPose();

        } else if (forestVisible) {

            const Vector3 playerPosition = m_player ? m_player->GetPosition() : camera.target;
            const Ray hoverRay = GetMouseRay(GetMousePosition(), camera);
            ForestEncounterState::RenderClearing(this, camera.position, playerPosition, hoverRay);
            if (m_player) m_player->Render();
            if (auto* forestState = dynamic_cast<ForestEncounterState*>(m_gameState.get()))
                forestState->RenderEnemies(camera);
            else
                for (const auto& mob : m_forestMobs)
                    if (mob && mob->IsAlive()) mob->Render(camera);
            if (m_player) m_player->RefreshPose();

        } else if (interiorVisible) {

            const Vector3 playerPosition = m_player ? m_player->GetPosition() : camera.target;

            const Ray hoverRay = GetMouseRay(GetMousePosition(), camera);

            m_village->RenderInterior(m_activeBuilding, camera.position, playerPosition, hoverRay);
            if (m_player) m_player->RefreshPose(); // abitanti sul modello condiviso
            if (m_player) m_player->Render();

        } else {

            m_world->Render();

            if (m_village) m_village->Render(*m_world,

                m_player ? m_player->GetPosition() : camera.target);
            if (m_player) m_player->RefreshPose(); // abitanti sul modello condiviso

            // Boss tower: altissime, si disegnano anche da lontano.
            if (m_player) {
                const Vector3 pPos = m_player->GetPosition();
                    for (const auto& [id, tower] : m_towers) {
                    const Vector3 base = tower.position;
                    const float dx = pPos.x - base.x, dz = pPos.z - base.z;
                    if (dx * dx + dz * dz > 170.0f * 170.0f) continue;
                    dungeon::RenderTower(this, base, tower.yawDegrees, tower.tier,
                        GetDungeonProgress(id).collapsed);
                }
                RenderStronghold();
                RenderElvenForest();
            }

            if (m_hoveredNpc) {

                const Vector3 position = m_hoveredNpc->position;

                DrawBoundingBox({ { position.x - 0.4f, position.y, position.z - 0.4f },

                                  { position.x + 0.4f, position.y + 1.9f, position.z + 0.4f } }, GOLD);

            }

            if (m_player) m_player->Render();

            if (m_testMob) {

                m_testMob->SetHovered(m_hoveredMob == m_testMob.get());

                m_testMob->Render(camera);

            }

            for (const auto& chicken : m_wildChickens) {
                if (chicken && !chicken->IsDeathFinished()) {
                    chicken->SetHovered(chicken->IsAlive() && m_hoveredMob == chicken.get());
                    chicken->Render(camera);
                }
            }

        }



        if (m_lightingSystem) m_lightingSystem->EndLightingMode();
        if (m_lightingSystem) m_lightingSystem->DrawFlames(camera);







        if (worldVisible && m_hoveredMob) m_hoveredMob->RenderOutline();

        if (worldVisible && m_hoverTileX != -9999 && m_hoverTileZ != -9999) {

            const int tx = m_hoverTileX;

            const int tz = m_hoverTileZ;

            const float surfaceY = m_navigation.GetTileHeight(tx, tz) + 0.05f;

            const Vector3 p0 = { static_cast<float>(tx), surfaceY, static_cast<float>(tz) };

            const Vector3 p1 = { static_cast<float>(tx) + 1.0f, surfaceY, static_cast<float>(tz) };

            const Vector3 p2 = { static_cast<float>(tx) + 1.0f, surfaceY, static_cast<float>(tz) + 1.0f };

            const Vector3 p3 = { static_cast<float>(tx), surfaceY, static_cast<float>(tz) + 1.0f };

            DrawLine3D(p0, p1, YELLOW);

            DrawLine3D(p1, p2, YELLOW);

            DrawLine3D(p2, p3, YELLOW);

            DrawLine3D(p3, p0, YELLOW);

        }



        for (const auto& ent : m_debugEntities) {
            if (ent) {
                ent->Render(camera);
                ent->RenderOutline();
                ent->RenderOverlay(camera);
            }
        }

        m_renderer->EndMode3D();
        if (m_lightingSystem) m_lightingSystem->EndPost(); // UI dopo, nitida

        if (worldVisible && m_testMob) {

            m_testMob->RenderOverlay(camera);

        }

        if (worldVisible) {
            for (const auto& chicken : m_wildChickens) {
                if (chicken && chicken->IsAlive()) chicken->RenderOverlay(camera);
            }
        }



        if (worldVisible && m_hud && m_player) {

            // Ago bussola: consegna attiva prima; altrimenti, solo se hai
            // indizi, punta verso lo Stronghold con errore che si stringe
            // a ogni frammento (300/150/60/0 metri). Senza indizi: niente ago.
            bool markerActive = m_questLog.current.active;
            Vector3 markerTarget{ m_questLog.current.destX, 0.0f, m_questLog.current.destZ };
            if (!markerActive && !m_questLog.story.sunRestored) {
                if (m_questLog.story.elvesMet) {
                    // Gli elfi hanno detto dove: ago preciso sullo Stronghold.
                    const Vector3 stronghold = StrongholdPosition();
                    markerTarget = { stronghold.x, 0.0f, stronghold.z };
                    markerActive = true;
                } else if (m_questLog.story.clues > 0) {
                    // Sigilli elfici: ago verso Lirien, errore che si stringe.
                    const Vector3 forest = ElvenForestPosition();
                    static constexpr float kSealError[5] = { 0.0f, 260.0f, 130.0f, 50.0f, 0.0f };
                    const float err = kSealError[std::clamp(m_questLog.story.clues, 0, 4)];
                    const std::uint32_t hash = worldseed::Mix(m_worldSeedValue ^ 0x454C4653u);
                    const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
                    markerTarget = { forest.x + std::cos(angle) * err, 0.0f,
                                     forest.z + std::sin(angle) * err };
                    markerActive = true;
                }
            }
            m_hud->SetQuestMarker(markerActive, markerTarget, m_player->GetPosition());
            // Pannello obiettivo storia (capitolo 1) in alto a sinistra.
            const int stepIndex = static_cast<int>(m_questLog.story.step);
            m_hud->SetObjective(lang::Get(stepIndex >= 4 ? "story.chapter2_title"
                                                         : "story.chapter1_title"),
                TextFormat(lang::Get("story.objective." + std::to_string(stepIndex)).c_str(),
                           m_questLog.story.clues));
            m_hud->Render(*m_player, camera, m_lightingSystem.get());
            if (m_toastTimer > 0.0f && !m_toastText.empty())
                ui::theme::DrawTextCentered(ui::theme::UIFont(), m_toastText.c_str(),
                    GetScreenWidth() * 0.5f, 90.0f, 26.0f, ui::theme::kGoldBright);

            RenderStoryOverlays();
            for (const auto& [id, tower] : m_towers) {
                if (!NearDungeonDoor(id, m_player->GetPosition())) continue;
                const bool collapsed = GetDungeonProgress(id).collapsed;
                const std::string label = collapsed
                    ? DungeonTowerName(id) + lang::Get("dungeon.collapsed_prompt")
                    : lang::Get("dungeon.enter_prompt") + DungeonTowerName(id);
                ui::theme::DrawTextCentered(ui::theme::UIFont(), label.c_str(),
                    GetScreenWidth() * 0.5f, GetScreenHeight() - 110.0f, 24.0f,
                    ui::theme::kGoldBright);
            }

        }

    }



        // Draw interaction menu in 2D screen-space (outside Mode3D & shader)

        if (m_interactionMenu.IsOpen() && m_camera) {

            m_interactionMenu.Draw(m_camera->GetCamera());

        }



    if (m_gameState) {

        m_gameState->Render();

    }



    if (m_debugMode) {

        Vector3 playerPos = m_player ? m_player->GetPosition() : Vector3{0,0,0};

        Vector3 currentVillage{};

        Vector3 nextVillage{};

        const Vector3* currentVillagePos = nullptr;

        const Vector3* nextVillagePos = nullptr;



        static float debugVillageTimer = 0.0f;

        static Vector3 cachedNextVillage{};

        

        if (m_world && m_player && m_village) {

            currentVillage = m_village->CenterPosition();

            currentVillagePos = &currentVillage;

            

            // FindNearestVillage is extremely heavy (evaluates multiple region chunks).

            // Do NOT call this every frame. Cache it and update every 1 second.

            debugVillageTimer -= GetFrameTime();

            if (debugVillageTimer <= 0.0f) {

                cachedNextVillage = Village::FindNearestVillage(*m_world, playerPos, currentVillage);

                debugVillageTimer = 1.0f;

            }

            nextVillage = cachedNextVillage;

            nextVillagePos = &nextVillage;

        }

        m_renderer->RenderDebugInfo(m_player ? &playerPos : nullptr,

                                    currentVillagePos, nextVillagePos);

    }



    if (m_audioManager) {

        m_audioManager->UpdateMusic();

    }



    m_debugMenu.Render(*this);

    m_renderer->EndFrame();

}



   void Game::HandleInput() {

    if (IsKeyPressed(KEY_F3) || IsKeyPressed(KEY_F1)) {

        m_debugMode = !m_debugMode;

    }



    // ESC (o il tasto Indietro rimappato) non fa MAI uscire da
    // dungeon/interni/encounter: apre il menu di pausa, e da li' si
    // riprende esattamente dov'eri. Da dungeon e interni si esce
    // solo dalla porta. La pausa e' un overlay: lo stato sotto
    // (piano del dungeon, turno, interno) resta sospeso e vivo.
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Back) ||
        IsKeyPressed(KEY_ESCAPE)) {

        if (m_pendingBuildingIndex >= 0) {

            m_pendingBuildingIndex = -1;

            m_doorTransitionTimer = 0.0f;

        } else if (m_interactionMenu.IsOpen()) {

            m_interactionMenu.Close();

        } else if (m_gameState && !m_suspendedState &&
                   (m_gameState->GetType() == GameStateType::Playing ||
                    m_gameState->GetType() == GameStateType::Dungeon ||
                    m_gameState->GetType() == GameStateType::VillageInterior ||
                    m_gameState->GetType() == GameStateType::ForestEncounter)) {

            OpenOverlayState(std::make_unique<PauseState>(this));

        }

    }



   if (m_camera && m_player && m_gameState && m_gameState->GetType() == GameStateType::Playing) {

    if (IsKeyPressed(KEY_Y)) {

        m_cameraLocked = !m_cameraLocked;

        if (m_cameraLocked) m_camera->CenterOn(m_player->GetPosition());

    }

    if (IsKeyDown(KEY_SPACE)) m_camera->CenterOn(m_player->GetPosition());

    }



    if (m_gameState && !m_stateChangedThisFrame) {

        m_gameState->HandleInput();

    }



    const bool modalOpen = m_gameState &&

    (m_gameState->GetType() == GameStateType::DiceRoll ||

        m_gameState->GetType() == GameStateType::Inventory ||

        m_gameState->GetType() == GameStateType::VillageDialogue ||

        m_gameState->GetType() == GameStateType::VillageInterior ||

        m_gameState->GetType() == GameStateType::Dungeon ||

        m_gameState->GetType() == GameStateType::Loading);

    if (m_camera && !modalOpen){ 

        m_camera->HandleInput();

    }



    if (m_camera && m_world && m_player && m_gameState && m_gameState->GetType() == GameStateType::Playing) {

        // Storia a click: dialogo elfi, finale, anziana elfica, cancello.
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (m_elfDialogueLine >= 0) {
                ++m_elfDialogueLine;
                if (m_elfDialogueLine > 5) {
                    m_elfDialogueLine = -1;
                    core::StoryProgress& story = m_questLog.story;
                    if (!story.elvesMet) {
                        story.elvesMet = true;
                        story.portalOpen = true;
                        story.step = core::StoryStep::FindStronghold;
                        m_toastText = lang::Get("story.elves_revealed");
                        m_toastTimer = 6.0f;
                        AwardXp(300);
                    }
                }
                return;
            }
            if (m_questLog.story.sunRestored && !m_questLog.story.endingSeen) {
                m_questLog.story.endingSeen = true;
                return;
            }
            if (NearElvenElder(m_player->GetPosition()) &&
                GetMousePosition().y > GetScreenHeight() - 190.0f) {
                m_elfDialogueLine = 0;
                return;
            }
            if (NearStrongholdPortal(m_player->GetPosition()) &&
                GetMousePosition().y > GetScreenHeight() - 190.0f) {
                TryOpenStrongholdPortal();
                return;
            }
        }
        if (IsKeyPressed(KEY_E)) {
            if (NearElvenElder(m_player->GetPosition())) {
                m_elfDialogueLine = 0;
                return;
            }
            if (NearStrongholdPortal(m_player->GetPosition())) {
                TryOpenStrongholdPortal();
                return;
            }
            for (const auto& [id, tower] : m_towers) {
                if (NearDungeonDoor(id, m_player->GetPosition())) {
                    EnterDungeon(id);
                    return;
                }
            }
        }

        const Ray ray = GetMouseRay(GetMousePosition(), m_camera->GetCamera());

        const VillageNpc* hoveredNpc = m_village ? m_village->NpcAtRay(*m_world, ray) : nullptr;

        m_hoveredNpc = hoveredNpc;

        const int rayDoor = m_village ? m_village->BuildingDoorAtRay(*m_world, ray) : -1;

        const bool menuConsumedClick = m_interactionMenu.Update();

        const auto requestBuildingEntry = [this](int buildingIndex) {

            if (!m_village || buildingIndex < 0) return;

            m_interactionMenu.Close();

            const Vector3 door = m_village->BuildingDoorPosition(buildingIndex);

            const Vector3 playerPosition = m_player->GetPosition();

            const float dx = door.x - playerPosition.x;

            const float dz = door.z - playerPosition.z;

            

            // If close enough, show Interaction Menu

            if (dx * dx + dz * dz <= 2.2f * 2.2f) {

                ui::Interactable target;

                target.name = lang::Get("interaction.door"); // we will add this to localization

                target.worldPosition = door;

                target.actions.push_back({ lang::Get("interaction.open").c_str(), [this, buildingIndex]() {

                    // TODO: suono apertura porta

                    m_village->HighlightBuilding(buildingIndex);

                    m_pendingBuildingIndex = buildingIndex;

                    m_doorTransitionTimer = 0.42f;

                }});

                m_interactionMenu.Open(target);

                return;

            }



            // Otherwise walk to it

            const std::vector<TileCoord> path = m_navigation.FindPath(

                m_player->GetTileX(), m_player->GetTileZ(),

                static_cast<int>(std::floor(door.x)), static_cast<int>(std::floor(door.z)));

            if (path.empty()) return;

            std::vector<PathNode> pathWithHeight;

            pathWithHeight.reserve(path.size());

            for (const TileCoord& tile : path) {

                pathWithHeight.emplace_back(tile.x, tile.z,

                    m_navigation.GetTileHeight(tile.x, tile.z));

            }

            m_player->SetPath(pathWithHeight);

        };

        const auto interactWithNpc = [this](const VillageNpc* npc) {

            if (!npc || !m_player || !m_world) return;

            if (Vector3Distance(m_player->GetPosition(), npc->position) <= 2.2f) {

                ui::Interactable target;

                target.name = npc->name.empty() ? lang::Get(npc->id) : npc->name;

                target.worldPosition = npc->position;

                const VillageNpc selectedNpc = *npc;

                target.actions.push_back({ "village.action.talk", [this, selectedNpc]() {

                    // TODO: suono inizio dialogo NPC

                    if (m_player && Vector3Distance(m_player->GetPosition(), selectedNpc.position) <= 2.6f)

                        SetState(std::make_unique<VillageInteractionState>(this, selectedNpc));

                }});

                m_interactionMenu.Open(target);

                return;

            }



            const int npcTileX = static_cast<int>(std::floor(npc->position.x));

            const int npcTileZ = static_cast<int>(std::floor(npc->position.z));

            const int dx[] = { 1, -1, 0, 0 };

            const int dz[] = { 0, 0, 1, -1 };

            for (int direction = 0; direction < 4; ++direction) {

                const int targetX = npcTileX + dx[direction];

                const int targetZ = npcTileZ + dz[direction];

                const std::vector<TileCoord> path = m_navigation.FindPath(

                    m_player->GetTileX(), m_player->GetTileZ(), targetX, targetZ);

                if (path.empty()) continue;

                std::vector<PathNode> pathWithHeight;

                for (const TileCoord& tile : path) {

                    pathWithHeight.emplace_back(tile.x, tile.z,

                        m_navigation.GetTileHeight(tile.x, tile.z));

                }

                m_player->SetPath(pathWithHeight);

                break;

            }

        };

        const float maxDist = 100.0f;

        const float step = 0.5f;

        int bestTileX = -9999;

        int bestTileZ = -9999;



        for (float d = 0.1f; d < maxDist; d += step) {

            const Vector3 point = {

                ray.position.x + ray.direction.x * d,

                ray.position.y + ray.direction.y * d,

                ray.position.z + ray.direction.z * d

            };

            const int tx = (int)std::floor(point.x);

            const int tz = (int)std::floor(point.z);

            // Quota calpestabile vera: sui gradini della scalinata e' quella
            // rialzata, cosi' cliccando uno scalino lo evidenzi e ci sali.
            const float surfaceY = m_navigation.GetTileHeight(tx, tz);



            if (point.x >= (float)tx && point.x <= (float)(tx + 1) &&

                point.z >= (float)tz && point.z <= (float)(tz + 1) &&

                point.y >= 0.0f && point.y <= surfaceY) {

                bestTileX = tx;

                bestTileZ = tz;

                break;

            }

        }



        if (bestTileX == -9999 || bestTileZ == -9999) {

            m_hoverTileX = -9999;

            m_hoverTileZ = -9999;

            m_hoveredMob = nullptr;

            if (!menuConsumedClick && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {

                if (hoveredNpc) interactWithNpc(hoveredNpc);

                else if (rayDoor >= 0) requestBuildingEntry(rayDoor);

            }

            return;

        }



        m_hoverTileX = bestTileX;

        m_hoverTileZ = bestTileZ;

        m_hoveredMob = nullptr;

        if (m_testMob && m_testMob->IsAlive()) {

            const Vector3 mp = m_testMob->GetPosition();

            if ((int)std::floor(mp.x) == bestTileX && (int)std::floor(mp.z) == bestTileZ)

            m_hoveredMob = m_testMob.get();

        }

        if (!m_hoveredMob) {
            for (const auto& chicken : m_wildChickens) {
                if (!chicken || !chicken->IsAlive()) continue;
                const Vector3 cp = chicken->GetPosition();
                if ((int)std::floor(cp.x) == bestTileX && (int)std::floor(cp.z) == bestTileZ) {
                    m_hoveredMob = chicken.get();
                    break;
                }
            }
        }



        



        if (!menuConsumedClick && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {

            if (hoveredNpc) {

                interactWithNpc(hoveredNpc);

            } else if (rayDoor >= 0) {

                requestBuildingEntry(rayDoor);

            } else if (m_hoveredMob) {

                // Click su mob: apri menu interazione

                ui::Interactable target;

                target.name          = m_hoveredMob->GetName();

                target.worldPosition = m_hoveredMob->GetPosition();

                Mob* mob = m_hoveredMob;

                target.actions.push_back({ "interaction.attack", [this, mob]() {

                    if (m_player && mob && mob->IsAttackable()) {

                        const core::Character& character = m_player->GetCharacter();

                        const core::WeaponDef weapon = character.ActiveWeapon();

                        if (weapon.grip == core::WeaponGrip::Bow && character.QuiverArrowCount() == 0) {

                            TraceLog(LOG_INFO, "[COMBAT] Non hai frecce per usare l'arco.");

                            return;

                        }

                        const float range = weapon.range;

                        const float dist = Vector3Distance(m_player->GetPosition(), mob->GetPosition());

                        if (dist <= range) {

                            // TODO: suono inizio combattimento / tiro d20

                            SetState(std::make_unique<DiceRollState>(this, mob));

                        } else {

                            TraceLog(LOG_INFO, "[COMBAT] Bersaglio troppo lontano! Distanza: %.2fm (Raggio: %.2fm)", dist, range);

                        }

                    }

                }});

                target.actions.push_back({ "interaction.approach", [this, mob]() {

                    const Vector3 mp = mob->GetPosition();

                    const int tx = (int)std::floor(mp.x);

                    const int tz = (int)std::floor(mp.z);

                    const int dx[] = {1,-1,0,0};

                    const int dz[] = {0,0,1,-1};

                    for (int d = 0; d < 4; ++d) {

                        int ntx = tx + dx[d], ntz = tz + dz[d];

                        auto path = m_navigation.FindPath(m_player->GetTileX(), m_player->GetTileZ(), ntx, ntz);

                        if (!path.empty()) {

                            std::vector<PathNode> pathWithY;

                            for (const auto& t : path) {

                                float h = m_navigation.GetTileHeight(t.x, t.z);

                                pathWithY.emplace_back(t.x, t.z, h);

                            }

                            m_player->SetPath(pathWithY);

                            break;

                        }

                    }

                }});

                if (mob->GetType() != MobType::Enemy) {

                    target.actions.push_back({ "interaction.interact", []() {} });

                }

                m_interactionMenu.Open(mob->BuildInteractable(std::move(target.actions)));

            } else if (m_village && m_village->BuildingDoorAtTile(bestTileX, bestTileZ) >= 0) {

                const int buildingIndex = m_village->BuildingDoorAtTile(bestTileX, bestTileZ);

                requestBuildingEntry(buildingIndex);

            } else if ([&]() {
                for (const auto& [id, tower] : m_towers) {
                    const Vector3 door = DungeonDoorPosition(id);
                    const float cdx = (bestTileX + 0.5f) - door.x;
                    const float cdz = (bestTileZ + 0.5f) - door.z;
                    if (cdx * cdx + cdz * cdz <= 2.2f * 2.2f &&
                        NearDungeonDoor(id, m_player->GetPosition())) {
                        EnterDungeon(id);
                        return true;
                    }
                }
                return false;
            }()) {

                return;

            } else {

                // Click su casella vuota: muovi player

                m_interactionMenu.Close();

                const int curTileX = m_player->GetTileX();

                const int curTileZ = m_player->GetTileZ();

                std::vector<Vector3> mobPositions = m_village

                    ? m_village->NpcPositions() : std::vector<Vector3>{};

                if (m_testMob && m_testMob->IsAlive())

                    mobPositions.push_back(m_testMob->GetPosition());

                for (const auto& chicken : m_wildChickens) {
                    if (chicken && chicken->IsAlive()) mobPositions.push_back(chicken->GetPosition());
                }

                m_navigation.SetOccupiedTiles(mobPositions);

                const std::vector<TileCoord> path = m_navigation.FindPath(curTileX, curTileZ, bestTileX, bestTileZ);

                if (!path.empty()) {

                    std::vector<PathNode> pathWithY;

                    pathWithY.reserve(path.size());

                    for (const auto& t : path) {

                        const float h = m_navigation.GetTileHeight(t.x, t.z);

                        pathWithY.emplace_back(t.x, t.z, h);

                    }

                    m_player->SetPath(pathWithY);

                }

            }

        }

    }



    if (m_gameState && m_gameState->GetType() == GameStateType::Playing) {

        if (IsKeyPressed(KEY_N) && m_testMob) {

            m_testMob->TakeDamage(3);

        }

        if (IsKeyPressed(KEY_M) && m_testMob) {

            m_testMob->Heal(20);

        }

    }



}

void Game::SpawnDebugEntity(int kind) {
    if (!m_player) return;
    Vector3 pos = m_player->GetPosition();
    const float offset = 2.0f + 0.5f * static_cast<float>(m_debugEntities.size() % 4);
    pos.x += offset;

    if (kind == 5) {
        auto chicken = CreateChicken(pos, 0.0f);
        if (chicken) m_debugEntities.push_back(std::move(chicken));
        return;
    }

    MonsterKind mk = MonsterKind::Bandit;
    const char* name = "Bandito (Test)";
    int hp = 20;
    int ac = 12;
    switch (kind) {
        case 0: mk = MonsterKind::Bandit; name = "Bandito (Test)"; hp = 20; ac = 12; break;
        case 1: mk = MonsterKind::Skeleton; name = "Scheletro (Test)"; hp = 15; ac = 13; break;
        case 2: mk = MonsterKind::Cultist; name = "Cultista (Test)"; hp = 18; ac = 12; break;
        case 3: mk = MonsterKind::Guard; name = "Guardia (Test)"; hp = 28; ac = 15; break;
        case 4: mk = MonsterKind::BlackKnight; name = "Cavaliere Nero (Test)"; hp = 50; ac = 18; break;
        default: break;
    }

    auto mob = std::make_unique<Enemy>(name, pos, hp, ac);
    if (m_assetManager) {
        Shader lighting{};
        const Shader* lightingPtr = nullptr;
        if (m_lightingSystem) {
            lighting = m_lightingSystem->GetShader();
            lightingPtr = &lighting;
        }
        mob->SetupHumanVisual(*m_assetManager, lightingPtr, mk,
                              0x12345u + static_cast<unsigned int>(m_debugEntities.size()));
    }
    m_debugEntities.push_back(std::move(mob));
}

void Game::ClearDebugEntities() {
    m_debugEntities.clear();
}