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

        m_debugMode = true;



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



    if (m_testMob) m_testMob.reset();
    m_wildChickens.clear();
    m_chickenSpawnTimer = 4.0f;
    m_forestMobs.clear();
    m_forestEncounterCooldown = 0.0f;
    m_inForestEncounter = false;
    m_dungeonProgress = {};
    m_dungeonEntrancesReady = false;
    m_activeDungeonTower = -1;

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
    // La quota del villaggio livellato e asciugato da ForceDryArea e 6.0f
    spawnPos.y = 6.0f;

    m_player->SetPosition(spawnPos);

    m_world->SetPlayerPosition(spawnPos);



    m_village = std::make_unique<Village>(spawn);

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



    m_sessionLoadTotalSteps = static_cast<int>(m_sessionChunks.size() + m_sessionVillageAssets.size() + 5 + 1);

    m_sessionLoadCompletedSteps = 0;

    m_sessionLoadTimer = 0.0f;

    m_loadingMessage = "Preparazione del mondo";

    m_sessionLoading = true;

    m_sessionLoadComplete = false;



    SetState(std::make_unique<LoadingState>(this));

}



// Chiamato ogni frame da LoadingState mentre m_sessionLoading e' true: fa avanzare il caricamento

// di un passo ogni ~25ms (budget), cosi' il frame resta leggero e la barra di progresso si muove.

void Game::AdvanceSessionLoading(float deltaTime) {

    (void)deltaTime;

    if (!m_sessionLoading) return;



    if (m_sessionChunkIndex < m_sessionChunks.size()) {

        const std::pair<int, int>& coord = m_sessionChunks[m_sessionChunkIndex];

        if (!m_world->GetChunk(coord.first, coord.second)) {

            m_world->LoadChunkAt(coord.first, coord.second);

        }

        m_sessionChunkIndex++;

        m_sessionLoadCompletedSteps++;

        m_loadingMessage = "Preparazione del terreno";

        if (m_audioManager) m_audioManager->UpdateMusic();



        // FIX: appena l'ultimo chunk e' stato caricato, asciuga le aree villaggio sui

        // chunk ORA presenti in m_chunks. In CreateGameSession ForceDryArea girava quando

        // i chunk attorno allo spawn non erano ancora caricati (spawn spesso fuori dai 9

        // chunk di preRadius), quindi l'acqua restava. Qui invece tutti i chunk della

        // sessione sono caricati e ForceDryArea li trova.

        if (m_sessionChunkIndex == m_sessionChunks.size() && m_village && m_world) {

            m_world->SetRoadObstacles(m_village->RoadExclusionBounds());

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

        m_loadingMessage = "Costruzione del villaggio";

        if (m_audioManager) m_audioManager->UpdateMusic();

        return;

    }



    static const std::array<const char*, 5> residentAssets = { {

        "models/villagers/blacksmith.glb", "models/villagers/mayor.glb", "models/villagers/cleric.glb",

        "models/villagers/farmer.glb", "models/villagers/innkeeper.glb"

    } };

    if (m_sessionNpcAssetIndex < static_cast<int>(residentAssets.size())) {

        const std::string asset = residentAssets[static_cast<std::size_t>(m_sessionNpcAssetIndex)];

        Model* model = m_assetManager->LoadModel(asset);

        if (model) {

            for (int material = 0; material < model->materialCount; ++material)

                model->materials[material].shader = m_lightingSystem->GetShader();

        }

        int animationCount = 0;

        ModelAnimation* animations = m_assetManager->LoadAnimations(asset, animationCount);

        m_village->SetNpcAssets(m_sessionNpcAssetIndex, model, animations, animationCount);

        m_sessionNpcAssetIndex++;

        m_sessionLoadCompletedSteps++;

        m_loadingMessage = "Risveglio degli abitanti";

        if (m_audioManager) m_audioManager->UpdateMusic();

        return;

    }



    // Ultimo passo: collega il villaggio alla navigazione, poi si entra in gioco.

    RefreshNavigationBounds();

    m_navigation.SetOccupiedTiles(m_village->NpcPositions());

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

    FinishSessionLoading();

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
        m_dungeonEntrancesReady = false;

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
        static const Color s_skinPalettes[8] = {
            { (unsigned char)(0.86f * 255), (unsigned char)(0.70f * 255), (unsigned char)(0.60f * 255), 255 },
            { (unsigned char)(0.77f * 255), (unsigned char)(0.515f * 255), (unsigned char)(0.365f * 255), 255 },
            { (unsigned char)(0.66f * 255), (unsigned char)(0.43f * 255), (unsigned char)(0.30f * 255), 255 },
            { (unsigned char)(0.57f * 255), (unsigned char)(0.335f * 255), (unsigned char)(0.225f * 255), 255 },
            { (unsigned char)(0.47f * 255), (unsigned char)(0.31f * 255), (unsigned char)(0.20f * 255), 255 },
            { (unsigned char)(0.38f * 255), (unsigned char)(0.23f * 255), (unsigned char)(0.16f * 255), 255 },
            { (unsigned char)(0.30f * 255), (unsigned char)(0.18f * 255), (unsigned char)(0.13f * 255), 255 },
            { (unsigned char)(0.19f * 255), (unsigned char)(0.105f * 255), (unsigned char)(0.075f * 255), 255 }
        };
        const int skinIdx = std::clamp(character.appearance.skinColorIndex, 0, 7);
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
            static const Color s_hairPalettes[10] = {
                { (unsigned char)(0.025f * 255), (unsigned char)(0.018f * 255), (unsigned char)(0.016f * 255), 255 }, // black
                { (unsigned char)(0.10f * 255),  (unsigned char)(0.040f * 255), (unsigned char)(0.020f * 255), 255 }, // dark_brown
                { (unsigned char)(0.30f * 255),  (unsigned char)(0.085f * 255), (unsigned char)(0.030f * 255), 255 }, // chestnut
                { (unsigned char)(0.50f * 255),  (unsigned char)(0.320f * 255), (unsigned char)(0.110f * 255), 255 }, // dark_blonde
                { (unsigned char)(0.72f * 255),  (unsigned char)(0.460f * 255), (unsigned char)(0.130f * 255), 255 }, // blonde
                { (unsigned char)(0.55f * 255),  (unsigned char)(0.160f * 255), (unsigned char)(0.050f * 255), 255 }, // ginger
                { (unsigned char)(0.48f * 255),  (unsigned char)(0.075f * 255), (unsigned char)(0.025f * 255), 255 }, // auburn
                { (unsigned char)(0.48f * 255),  (unsigned char)(0.500f * 255), (unsigned char)(0.550f * 255), 255 }, // silver
                { (unsigned char)(0.86f * 255),  (unsigned char)(0.860f * 255), (unsigned char)(0.880f * 255), 255 }, // white
                { (unsigned char)(0.84f * 255),  (unsigned char)(0.770f * 255), (unsigned char)(0.610f * 255), 255 }  // platinum
            };
            const int hairColIdx = std::clamp(character.appearance.hairColorIndex, 0, 9);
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
    const bool wearingDress = (bodyDef && bodyDef->model && std::string(bodyDef->model).find("dress") != std::string::npos);
    const core::ItemId equipSlots[3] = { character.equipment.body, character.equipment.legs, character.equipment.feet };
    for (int i = 0; i < 3; ++i) {
        if (i == 1 && wearingDress) continue;
        if (equipSlots[i] != core::kNoItem) {
            const core::ItemDef* def = core::GetItem(equipSlots[i]);
            if (def && def->model && def->model[0] != '\0') {
                Model* eqModel = m_assetManager->LoadModel(def->model);
                if (eqModel) {
                    if (m_lightingSystem) {
                        for (int m = 0; m < eqModel->materialCount; ++m) {
                            eqModel->materials[m].shader = m_lightingSystem->GetShader();
                        }
                    }
                    m_player->SetEquipmentModel(i, eqModel);
                }
            }
        }
    }
}



void Game::StartNewGameLoading(const core::Character& character, const std::string& seedText) {

    // Il seed si fissa qui, prima di creare il mondo: da questo momento
    // spawn, terreno, villaggi e strade nascono tutti da lui.
    // Testo vuoto = seed casuale (lo decide worldseed::Parse).
    const worldseed::ParsedSeed seed = worldseed::Parse(seedText);
    m_worldSeedText = seed.text;
    m_worldSeedValue = seed.value;
    TraceLog(LOG_INFO, "New game world seed: %s (%u)", m_worldSeedText.c_str(), m_worldSeedValue);

    ResetGameSession();

    m_pendingCharacter = character;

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
    data.playerPosition = IsInDungeon() ? m_exteriorPosition : m_player->GetPosition();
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
        m_forestMobs.push_back(std::make_unique<Animal>("Lupo Selvatico", Vector3{ -1.5f, 0.0f, -1.5f }, 10, 11));
        m_forestMobs.push_back(std::make_unique<Animal>("Lupo Selvatico", Vector3{  1.8f, 0.0f, -2.2f }, 10, 11));
    } else if (roll == 2) {
        m_forestMobs.push_back(std::make_unique<Enemy>("Bandito del Bosco", Vector3{ 0.5f, 0.0f, -2.0f }, 16, 12));
    } else {
        m_forestMobs.push_back(std::make_unique<Animal>("Cinghiale Selvatico", Vector3{ -1.2f, 0.0f, -1.8f }, 12, 11));
    }

    m_player->StopMovement({ 0.0f, 0.0f, 3.8f });
    m_interactionMenu.Close();
    m_inForestEncounter = true;
    SetState(std::make_unique<ForestEncounterState>(this));
}

void Game::ExitForestEncounter(bool forwardShortcut) {
    if (m_gameState && m_gameState->GetType() != GameStateType::ForestEncounter) return;

    m_inForestEncounter = false;
    m_forestMobs.clear();
    m_forestEncounterCooldown = 6.0f;

    Vector3 exitPos = m_exteriorPosition;
    if (m_world) {
        const float baseX = forwardShortcut ? (m_exteriorPosition.x + m_forestEntryDir.x * 10.0f) : m_exteriorPosition.x;
        const float baseZ = forwardShortcut ? (m_exteriorPosition.z + m_forestEntryDir.z * 10.0f) : m_exteriorPosition.z;
        const int centerTX = static_cast<int>(std::floor(baseX));
        const int centerTZ = static_cast<int>(std::floor(baseZ));
        const std::vector<Rectangle> villageBounds = m_village ? m_village->RoadExclusionBounds() : std::vector<Rectangle>{};

        auto isSafeExitTile = [&](int tx, int tz) -> bool {
            const float wx = tx + 0.5f;
            const float wz = tz + 0.5f;
            if (m_world->IsWaterAt(wx, wz) || m_world->IsTreeAt(wx, wz) || m_world->IsRockAt(wx, wz)) return false;
            for (const Rectangle& r : villageBounds) {
                if (CheckCollisionPointRec({ wx, wz }, r)) return false;
            }
            return true;
        };

        bool foundSafe = false;
        for (int radius = 0; radius <= 8 && !foundSafe; ++radius) {
            for (int dz = -radius; dz <= radius && !foundSafe; ++dz) {
                for (int dx = -radius; dx <= radius && !foundSafe; ++dx) {
                    if (std::abs(dx) != radius && std::abs(dz) != radius) continue;
                    const int tx = centerTX + dx;
                    const int tz = centerTZ + dz;
                    if (isSafeExitTile(tx, tz)) {
                        const float wx = tx + 0.5f;
                        const float wz = tz + 0.5f;
                        exitPos = { wx, m_world->GetHeightAt(wx, wz), wz };
                        foundSafe = true;
                    }
                }
            }
        }
    }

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
    std::vector<Rectangle> bounds = m_village ? m_village->CollisionBounds()
                                              : std::vector<Rectangle>{};
    std::vector<NavigationSystem::RaisedTile> raised;
    if (m_village && m_world) {
        for (int i = 0; i < dungeon::TowerCount(); ++i) {
            const Vector3 base = DungeonEntrancePosition(i);
            bounds.push_back({ base.x - 5.5f, base.z - 5.5f, 11.0f, 11.0f });
            // Scalinata in coordinate locali alla torre (+Z = fronte):
            // larga 3 caselle, dal pianerottolo (dz 5, quota basamento)
            // giu' fino al suolo (dz 11). Le quote seguono i gradini
            // disegnati in RenderTower: soglia a 2.25 sopra il terreno.
            const float yaw = DungeonTowerYaw(i) * DEG2RAD;
            const int cosY = static_cast<int>(std::round(std::cos(yaw)));
            const int sinY = static_cast<int>(std::round(std::sin(yaw)));
            const int centerTileX = static_cast<int>(std::floor(base.x));
            const int centerTileZ = static_cast<int>(std::floor(base.z));
            for (int dz = 5; dz <= 11; ++dz) {
                const float localHeight =
                    std::clamp((11.5f - static_cast<float>(dz)) * 0.375f, 0.0f, 2.25f);
                for (int dx = -1; dx <= 1; ++dx) {
                    raised.push_back({ centerTileX + dx * cosY + dz * sinY,
                                       centerTileZ - dx * sinY + dz * cosY,
                                       base.y + localHeight });
                }
            }
        }
    }
    m_navigation.SetStructureBounds(bounds);
    m_navigation.SetRaisedTiles(raised);
}

std::string Game::DungeonTowerName(int towerIndex) const {
    return lang::Get(dungeon::Tower(towerIndex).nameKey);
}

Color Game::DungeonTowerColor(int towerIndex) const {
    return dungeon::Tower(towerIndex).accent;
}

// Posizione di una torre nel mondo: l'offset lo decide il seed, qui si cerca
// solo il punto asciutto e libero piu' vicino (niente acqua, villaggio o strada).
Vector3 Game::DungeonEntrancePosition(int towerIndex) {
    towerIndex = std::clamp(towerIndex, 0, dungeon::TowerCount() - 1);
    if (!m_dungeonEntrancesReady && m_village && m_world) {
        m_dungeonEntrancesReady = true;
        const Vector3 center = m_village->CenterPosition();
        for (int i = 0; i < dungeon::TowerCount(); ++i) {
            const auto offset = dungeon::TowerOffset(m_worldSeedValue, i);
            // Centro esatto di un blocco: la torre sta a squadra con la griglia.
            const float wantX = std::floor(center.x + offset.first) + 0.5f;
            const float wantZ = std::floor(center.z + offset.second) + 0.5f;
            Vector3 best{ wantX, m_world->GetHeightAt(wantX, wantZ), wantZ };
            bool found = false;
            // La torre non puo' stare su una strada ne' addosso a una strada:
            // niente caselle stradali entro 13 metri dal centro (basamento,
            // scalinata e margine). Si riprova ad anelli crescenti attorno
            // al punto del seed: deterministico, stesso seed stessa torre.
            auto roadTooClose = [&](float x, float z) {
                const int cx = static_cast<int>(std::floor(x));
                const int cz = static_cast<int>(std::floor(z));
                for (int dz = -13; dz <= 13; ++dz)
                    for (int dx = -13; dx <= 13; ++dx) {
                        if (dx * dx + dz * dz > 13 * 13) continue;
                        if (m_world->IsRoadTile(cx + dx, cz + dz)) return true;
                    }
                return false;
            };
            for (int radius = 0; radius <= 48 && !found; ++radius) {
                for (int dz = -radius; dz <= radius && !found; ++dz) {
                    for (int dx = -radius; dx <= radius && !found; ++dx) {
                        if (std::abs(dx) != radius && std::abs(dz) != radius) continue;
                        const float x = wantX + dx, z = wantZ + dz;
                        const float fromCenterX = x - center.x, fromCenterZ = z - center.z;
                        if (fromCenterX * fromCenterX + fromCenterZ * fromCenterZ < 18.0f * 18.0f) continue;
                        if (m_world->IsWaterAt(x, z)) continue;
                        float flatH = 0.0f;
                        if (m_world->GetFlattenedHeight(x, z, flatH)) continue; // dentro un villaggio
                        if (roadTooClose(x, z)) continue; // mai su un percorso
                        bool overlapsTower = false;
                        for (int j = 0; j < i; ++j) {
                            const Vector3 other = m_dungeonEntrances[static_cast<std::size_t>(j)];
                            const float ox = x - other.x, oz = z - other.z;
                            if (ox * ox + oz * oz < 34.0f * 34.0f) overlapsTower = true;
                        }
                        if (overlapsTower) continue;
                        best = { x, m_world->GetHeightAt(x, z), z };
                        found = true;
                    }
                }
            }
            // Appiattimento come i villaggi: raggio 17, bordo irregolare,
            // quota 6.0. La torre non diventa un centro villaggio (niente
            // NPC), ma un sentiero sterrato la raggiunge: registriamo il
            // piede della scalinata come arrivo della rete stradale e il
            // basamento come ostacolo, cosi' le strade future la aggirano
            // e un percorso porta dal villaggio/strada piu' vicino alla porta.
            best.y = 6.0f;
            m_world->FlattenAreaLikeVillage(best.x, best.z, 17.0f);
            m_dungeonEntrances[static_cast<std::size_t>(i)] = best;
            const float rawYaw = std::atan2(center.x - best.x, center.z - best.z);
            const float yaw = std::round(rawYaw / (3.14159265f * 0.5f)) * (3.14159265f * 0.5f);
            m_world->AddRoadObstacle({ best.x - 6.5f, best.z - 6.5f, 13.0f, 13.0f });
            m_world->AddRoadEndpoint(best.x + std::sin(yaw) * 13.0f,
                                     best.z + std::cos(yaw) * 13.0f);
        }
    }
    return m_dungeonEntrances[static_cast<std::size_t>(towerIndex)];
}

float Game::DungeonTowerYaw(int towerIndex) {
    const Vector3 base = DungeonEntrancePosition(towerIndex);
    const Vector3 center = m_village ? m_village->CenterPosition() : base;
    const float raw = std::atan2(center.x - base.x, center.z - base.z) * RAD2DEG;
    return std::round(raw / 90.0f) * 90.0f; // a squadra, mai storta
}

Vector3 Game::DungeonDoorPosition(int towerIndex) {
    const Vector3 base = DungeonEntrancePosition(towerIndex);
    const float yaw = DungeonTowerYaw(towerIndex) * DEG2RAD;
    // Sul pianerottolo in cima alla scalinata, davanti al portone
    // (fronte locale +Z della torre, soglia 2.25 sopra il terreno).
    return { base.x + std::sin(yaw) * 5.0f, base.y + 2.25f,
             base.z + std::cos(yaw) * 5.0f };
}

bool Game::NearDungeonDoor(int towerIndex, Vector3 pos) {
    const Vector3 door = DungeonDoorPosition(towerIndex);
    const float dx = pos.x - door.x, dz = pos.z - door.z;
    return dx * dx + dz * dz <= 1.7f * 1.7f; // solo in cima alla scalinata
}

void Game::EnterDungeon(int towerIndex) {
    if (!m_player || !m_world) return;
    if (m_gameState && m_gameState->GetType() != GameStateType::Playing) return;
    m_activeDungeonTower = std::clamp(towerIndex, 0, dungeon::TowerCount() - 1);
    // Da qui in poi il mondo esterno resta congelato: salviamo dove eravamo
    // e dove guardava la camera, per tornare esattamente li' all'uscita.
    m_exteriorPosition = m_player->GetPosition();
    if (m_camera) {
        m_exteriorCameraTarget = m_camera->GetTarget();
        m_exteriorCameraRotation = m_camera->GetRotation();
        m_exteriorCameraZoom = m_camera->GetZoom();
        // Camera centrata sul player all'ingresso della cripta.
        m_camera->SetView(Vector3{ 0.0f, 0.8f, 6.0f }, 3.14159265f * 0.5f, 1.25f);
        m_camera->CenterOn(Vector3{ 0.0f, 0.8f, 6.0f });
    }
    m_player->StopMovement({ 0.0f, 0.0f, 6.0f });
    m_world->SetPlayerPosition(m_exteriorPosition); // lo streaming resta fuori
    m_interactionMenu.Close();
    SetState(std::make_unique<DungeonState>(this, m_activeDungeonTower));
}

void Game::ExitDungeon() {
    if (m_gameState && m_gameState->GetType() != GameStateType::Dungeon) return;
    m_activeDungeonTower = -1;
    if (m_player) m_player->StopMovement(m_exteriorPosition);
    if (m_world) m_world->SetPlayerPosition(m_exteriorPosition);
    if (m_camera) {
        m_camera->SetView(m_exteriorCameraTarget, m_exteriorCameraRotation, m_exteriorCameraZoom);
        m_camera->FollowTarget(m_exteriorPosition);
    }
    SetState(std::make_unique<PlayingState>(this));
}

void Game::UpdateWildChickenSpawner(float dt) {
    if (!m_world || !m_player || !m_chickenModel) return;

    const Vector3 playerPos = m_player->GetPosition();
    const float despawnStartSq = kMobDespawnStartRadius * kMobDespawnStartRadius;
    const float hardDespawnSq = kMobHardDespawnRadius * kMobHardDespawnRadius;

    // Rimuove polli morti, troppo lontani (hard despawn) o rimasti lontani oltre il timer di despawn.
    m_wildChickens.erase(
        std::remove_if(m_wildChickens.begin(), m_wildChickens.end(),
            [&](const std::unique_ptr<Chicken>& c) {
                if (!c || !c->IsAlive()) return true;
                const Vector3 cp = c->GetPosition();
                const float dx = cp.x - playerPos.x;
                const float dz = cp.z - playerPos.z;
                const float distSq = dx * dx + dz * dz;
                if (distSq > hardDespawnSq) return true;
                return c->UpdateDespawnTimer(dt, distSq > despawnStartSq, kMobDespawnDelaySec);
            }),
        m_wildChickens.end());

    // Aggiorna AI e minaccia di tutti i polli selvatici attivi.
    for (auto& chicken : m_wildChickens) {
        if (chicken && chicken->IsAlive()) {
            chicken->SetThreatPosition(playerPos, true);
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

    if (m_testMob) m_testMob.reset();
    m_wildChickens.clear();
    m_chickenSpawnTimer = 4.0f;
    // Le galline sono gameplay, non generazione del mondo: il loro RNG
    // riparte casuale a ogni sessione, non deve seguire il seed.
    m_chickenSpawnRng = worldseed::RandomValue();
    m_forestMobs.clear();
    m_forestEncounterCooldown = 0.0f;
    m_inForestEncounter = false;
    m_dungeonProgress = {};
    m_dungeonEntrancesReady = false;
    m_activeDungeonTower = -1;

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

        if (m_forestEncounterCooldown > 0.0f) {
            m_forestEncounterCooldown = std::max(0.0f, m_forestEncounterCooldown - deltaTime);
        } else if (m_world && m_gameState && m_gameState->GetType() == GameStateType::Playing && m_player->IsMoving()) {
            const Vector3 pPos = m_player->GetPosition();
            const int tx = static_cast<int>(std::floor(pPos.x));
            const int tz = static_cast<int>(std::floor(pPos.z));
            float flatH = 0.0f;
            const bool inVillage = m_world->GetFlattenedHeight(tx + 0.5f, tz + 0.5f, flatH);
            const bool onRoad = m_world->IsRoadTile(tx, tz);
            bool nearTower = false;
            for (int i = 0; i < dungeon::TowerCount(); ++i) {
                const Vector3 t = DungeonEntrancePosition(i);
                const float tdx = pPos.x - t.x, tdz = pPos.z - t.z;
                if (tdx * tdx + tdz * tdz < 9.0f * 9.0f) nearTower = true;
            }
            if (!nearTower && !inVillage && !onRoad && m_world->GetBiomeAt(pPos.x, pPos.z) == static_cast<int>(BiomeType::Forest)) {
                EnterForestEncounter();
                return;
            }
        }

    }



    if (m_testMob && !frozen) {

        if (auto* chicken = dynamic_cast<Chicken*>(m_testMob.get())) {

            if (m_player) chicken->SetThreatPosition(m_player->GetPosition(), true);

        }

        m_testMob->Update(deltaTime);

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

    

   bool added = m_village->EnsureVillagesNear(*m_world, villageUpdatePlayerPos);

if (added) {

    m_world->SetRoadObstacles(m_village->RoadExclusionBounds());

    for (Vector3 c : m_village->GetVillageCenters()) {

        float r = 35.0f + (World::VillageHash(c.x, c.z, worldseed::SeedSalt(m_world->GetSeed(), worldseed::System::Villages)) * 15.0f); // 35..50 per villaggio, dal seed

        m_world->ForceDryArea(c.x, c.z, r);



    }

    m_world->UpdateRoadNetwork(villageUpdatePlayerPos);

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
        for (int i = 0; i < dungeon::TowerCount(); ++i) {
            const Vector3 base = DungeonEntrancePosition(i);
            const float dx = pPos.x - base.x, dz = pPos.z - base.z;
            if (dx * dx + dz * dz > 170.0f * 170.0f) continue;
            const float towerYaw = DungeonTowerYaw(i);
            dungeon::RenderTower(this, base, towerYaw, i,
                m_dungeonProgress[static_cast<std::size_t>(i)].bossDefeated);
        }
    }

    if (m_player) m_player->Render();

    if (m_testMob && m_testMob->IsAlive()) m_testMob->Render(camera);

    for (const auto& chicken : m_wildChickens) {
        if (chicken && chicken->IsAlive()) chicken->Render(camera);
    }

    m_lightingSystem->EndShadowPass();

}

        m_renderer->BeginMode3D(camera);



        if (m_lightingSystem) m_lightingSystem->BeginLightingMode(camera.position);



        if (dungeonVisible) {

            const Ray hoverRay = GetMouseRay(GetMousePosition(), camera);
            DungeonState::RenderDungeon(this, hoverRay);
            if (m_player) m_player->Render();
            if (auto* dungeonState = dynamic_cast<DungeonState*>(m_gameState.get()))
                dungeonState->RenderEnemies(camera);

        } else if (forestVisible) {

            const Vector3 playerPosition = m_player ? m_player->GetPosition() : camera.target;
            const Ray hoverRay = GetMouseRay(GetMousePosition(), camera);
            ForestEncounterState::RenderClearing(this, camera.position, playerPosition, hoverRay);
            if (m_player) m_player->Render();
            for (const auto& mob : m_forestMobs) {
                if (mob && mob->IsAlive()) mob->Render(camera);
            }

        } else if (interiorVisible) {

            const Vector3 playerPosition = m_player ? m_player->GetPosition() : camera.target;

            const Ray hoverRay = GetMouseRay(GetMousePosition(), camera);

            m_village->RenderInterior(m_activeBuilding, camera.position, playerPosition, hoverRay);

            if (m_player) m_player->Render();

        } else {

            m_world->Render();

            if (m_village) m_village->Render(*m_world,

                m_player ? m_player->GetPosition() : camera.target);

            // Boss tower: altissime, si disegnano anche da lontano.
            if (m_player) {
                const Vector3 pPos = m_player->GetPosition();
                for (int i = 0; i < dungeon::TowerCount(); ++i) {
                    const Vector3 base = DungeonEntrancePosition(i);
                    const float dx = pPos.x - base.x, dz = pPos.z - base.z;
                    if (dx * dx + dz * dz > 170.0f * 170.0f) continue;
                    const float towerYaw = DungeonTowerYaw(i);
                    dungeon::RenderTower(this, base, towerYaw, i,
                        m_dungeonProgress[static_cast<std::size_t>(i)].bossDefeated);
                }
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
                if (chicken && chicken->IsAlive()) {
                    chicken->SetHovered(m_hoveredMob == chicken.get());
                    chicken->Render(camera);
                }
            }

        }



        if (m_lightingSystem) m_lightingSystem->EndLightingMode();







        if (worldVisible && m_hoveredMob) DrawBoundingBox(m_hoveredMob->GetBounds(), YELLOW);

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



        m_renderer->EndMode3D();

        if (worldVisible && m_testMob) {

            m_testMob->RenderOverlay(camera);

        }

        if (worldVisible) {
            for (const auto& chicken : m_wildChickens) {
                if (chicken && chicken->IsAlive()) chicken->RenderOverlay(camera);
            }
        }



        if (worldVisible && m_hud && m_player) {

            m_hud->Render(*m_player, camera, m_lightingSystem.get());

            for (int i = 0; i < dungeon::TowerCount(); ++i) {
                if (!NearDungeonDoor(i, m_player->GetPosition())) continue;
                const std::string label = lang::Get("dungeon.enter_prompt") + DungeonTowerName(i);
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



    m_renderer->EndFrame();

}



   void Game::HandleInput() {

    if (IsKeyPressed(KEY_F1)) {

        m_debugMode = !m_debugMode;

    }



    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Back)) {

        if (m_pendingBuildingIndex >= 0) {

            m_pendingBuildingIndex = -1;

            m_doorTransitionTimer = 0.0f;

        } else if (m_interactionMenu.IsOpen()) {

            m_interactionMenu.Close();

        } else if (m_gameState && m_gameState->GetType() == GameStateType::Playing) {

            SetState(std::make_unique<PauseState>(this));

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

        if (IsKeyPressed(KEY_E)) {
            for (int i = 0; i < dungeon::TowerCount(); ++i) {
                if (NearDungeonDoor(i, m_player->GetPosition())) {
                    EnterDungeon(i);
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

                target.name = npc->id;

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

                m_interactionMenu.Open(target);

            } else if (m_village && m_village->BuildingDoorAtTile(bestTileX, bestTileZ) >= 0) {

                const int buildingIndex = m_village->BuildingDoorAtTile(bestTileX, bestTileZ);

                requestBuildingEntry(buildingIndex);

            } else if ([&]() {
                for (int i = 0; i < dungeon::TowerCount(); ++i) {
                    const Vector3 door = DungeonDoorPosition(i);
                    const float cdx = (bestTileX + 0.5f) - door.x;
                    const float cdz = (bestTileZ + 0.5f) - door.z;
                    if (cdx * cdx + cdz * cdz <= 2.2f * 2.2f &&
                        NearDungeonDoor(i, m_player->GetPosition())) {
                        EnterDungeon(i);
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