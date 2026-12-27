#include "world/DungeonTowers.h"

#include "assets/AssetManager.h"
#include "core/Game.h"
#include "rendering/LightingSystem.h"

#include <algorithm>
#include <cmath>

namespace dungeon {
namespace {

// Modelli del nostro Dungeon Pack usati all'ingresso della torre.
// Se l'AssetManager cambia (nuova sessione), i modelli si ricaricano:
// i vecchi puntatori non sarebbero piu' validi.
struct TowerModels {
    Model* pillarBroken = nullptr;
    Model* sword = nullptr;
    AssetManager* owner = nullptr;
};

TowerModels& Models(Game* game) {
    static TowerModels models;
    if (game && game->GetAssetManager() && models.owner != game->GetAssetManager()) {
        models = TowerModels{};
        models.owner = game->GetAssetManager();
        auto load = [&](const char* path) {
            Model* model = game->GetAssetManager()->LoadModel(path);
            if (model && game->GetLightingSystem()) {
                for (int m = 0; m < model->materialCount; ++m)
                    model->materials[m].shader = game->GetLightingSystem()->GetShader();
            }
            return model;
        };
        models.pillarBroken = load("models/dungeon/pillar_broken.glb");
        models.sword = load("models/dungeon/sword_in_stone.glb");
    }
    return models;
}

// Blocco di pietra con normali vere, ruotato attorno a Y.
// DrawCube non manda le normali allo shader di illuminazione: con la luce
// del gioco la torre usciva bluastra a chiazze. Come per i villaggi si usa
// un cubo-mesh (GenMeshCube) col materiale collegato allo shader.
Model& LitCube(Game* game) {
    static Model cube{};
    static bool ready = false;
    if (!ready) {
        cube = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f));
        ready = true;
    }
    if (game && game->GetLightingSystem())
        cube.materials[0].shader = game->GetLightingSystem()->GetShader();
    return cube;
}

void DrawCubeYaw(Game* game, Vector3 center, float width, float height, float depth,
                 float yawDegrees, Color color) {
    DrawModelEx(LitCube(game), center, { 0.0f, 1.0f, 0.0f }, yawDegrees,
                { width, height, depth }, color);
}

} // namespace

void RenderTower(Game* game, Vector3 base, float yawDegrees, int variant, bool collapsed) {
    (void)variant; // i dettagli per-torre arrivano con lo stendardo fisico
    const float yaw = yawDegrees * DEG2RAD;
    const float cosY = std::cos(yaw), sinY = std::sin(yaw);
    // Coordinate locali alla torre: +Z e' il fronte con il portone.
    auto local = [&](float x, float y, float z) {
        return Vector3{ base.x + x * cosY + z * sinY, base.y + y,
                        base.z - x * sinY + z * cosY };
    };
    // Blocco squadrato orientato come la torre.
    auto box = [&](float x, float y, float z, float w, float h, float d, Color c) {
        DrawCubeYaw(game, local(x, y, z), w, h, d, yawDegrees, c);
    };
    const Color stone{ 122, 112, 98, 255 }; // grigio caldo, mai blu
    const Color stoneDark{ 88, 80, 68, 255 };

    // Basamento a gradoni: la torre deve sembrare piantata nel suolo.
    box(0.0f, 0.8f, 0.0f, 11.0f, 1.6f, 11.0f, stoneDark);
    box(0.0f, 1.9f, 0.0f, 10.0f, 0.7f, 10.0f, stone);

    // Quattro piani quadrati a gradoni, sempre piu' stretti salendo.
    // Altezza totale circa 35 metri: e' una boss tower, si vede da lontano.
    struct Floor { float y, width; };
    constexpr Floor kFloors[4] = {
        { 2.25f, 8.6f }, { 10.25f, 7.8f }, { 18.25f, 7.0f }, { 26.25f, 6.2f },
    };
    // Torre crollata: i piani alti sono caduti, resta un moncone
    // irregolare. Altezze per piano quando collapsed e' vero.
    constexpr float kRuinedHeight[4] = { 8.0f, 8.0f, 4.6f, 0.0f };
    for (int f = 0; f < 4; ++f) {
        const Floor& floor = kFloors[f];
        const float floorHeight = collapsed ? kRuinedHeight[f] : 8.0f;
        if (floorHeight <= 0.0f) continue;
        const float shade = 1.0f - f * 0.04f;
        const Color wall{ static_cast<unsigned char>(stone.r * shade),
                          static_cast<unsigned char>(stone.g * shade),
                          static_cast<unsigned char>(stone.b * shade), 255 };
        box(0.0f, floor.y + floorHeight * 0.5f, 0.0f, floor.width, floorHeight, floor.width, wall);
        // Pilastri d'angolo scuri su tutti e quattro gli angoli.
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                box(sx * (floor.width / 2 - 0.45f), floor.y + floorHeight * 0.5f,
                    sz * (floor.width / 2 - 0.45f), 1.3f, floorHeight, 1.3f, stoneDark);
        // Cornice sporgente a chiusura di ogni piano (non sul
        // moncone crollato: li' il bordo resta spezzato).
        if (!collapsed || f < 2)
            box(0.0f, floor.y + floorHeight, 0.0f, floor.width + 0.9f, 0.7f,
                floor.width + 0.9f, stoneDark);
        // Feritoie scure quasi spente, fronte e fianco. La luce vera
        // arrivera' dal sistema di luci animate, qui niente fiamme finte.
        if (collapsed && f >= 2) continue;
        const float wy = floor.y + 5.75f;
        const Color slit{ 70, 48, 28, 255 };
        box(-2.2f, wy, floor.width / 2 + 0.14f, 0.55f, 1.3f, 0.2f, slit);
        box(2.2f, wy, floor.width / 2 + 0.14f, 0.55f, 1.3f, 0.2f, slit);
        box(floor.width / 2 + 0.14f, wy + 1.0f, 0.0f, 0.2f, 1.3f, 0.55f, slit);
        box(-floor.width / 2 - 0.14f, wy + 1.0f, 0.0f, 0.2f, 1.3f, 0.55f, slit);
        box(-2.2f, wy, -floor.width / 2 - 0.14f, 0.55f, 1.3f, 0.2f, slit);
        box(2.2f, wy, -floor.width / 2 - 0.14f, 0.55f, 1.3f, 0.2f, slit);
    }

    // Merli quadrati simmetrici su tutto il perimetro, nessuno mancante.
    if (collapsed) {
        // Monconi spezzati in cima al piano rimasto e macerie ovunque:
        // la torre e' caduta e si vede da lontano.
        const float stubY = 18.25f + 4.6f;
        box(-2.6f, stubY + 0.8f, -2.6f, 1.6f, 1.6f, 1.6f, stone);
        box(2.4f, stubY + 0.5f, -2.8f, 1.4f, 1.0f, 1.4f, stoneDark);
        box(2.8f, stubY + 1.1f, 2.2f, 1.5f, 2.2f, 1.5f, stone);
        box(-2.8f, stubY + 0.4f, 2.6f, 1.3f, 0.8f, 1.3f, stoneDark);
        box(0.2f, stubY + 0.35f, 0.4f, 2.2f, 0.7f, 1.8f, stoneDark);
    }
    constexpr float kTopY = 34.25f;
    constexpr float kHalf = 3.1f;
    constexpr float kMerlonPos[5] = { -kHalf, -kHalf / 2, 0.0f, kHalf / 2, kHalf };
    if (!collapsed) {
        for (float x : kMerlonPos)
            for (int sz = -1; sz <= 1; sz += 2)
                box(x, kTopY + 0.7f, sz * kHalf, 1.0f, 1.4f, 1.0f, stone);
        for (int i = 1; i < 4; ++i)
            for (int sx = -1; sx <= 1; sx += 2)
                box(sx * kHalf, kTopY + 0.7f, kMerlonPos[i], 1.0f, 1.4f, 1.0f, stone);
    }

    // Portone a due ante in legno, a misura d'uomo ma imponente:
    // largo 2.8, alto 3.6 sopra la soglia del pianerottolo (quota 2.25).
    // Doghe, bande di ferro con borchie, maniglie e cornice in pietra.
    const Color wood{ 105, 68, 38, 255 };
    const Color woodDark{ 82, 52, 28, 255 };
    const Color iron{ 38, 38, 44, 255 };
    const Color rivet{ 150, 150, 158, 255 };
    constexpr float kSill = 2.25f; // quota pianerottolo = cima basamento
    box(0.0f, kSill + 1.95f, 4.32f, 3.5f, 4.1f, 0.3f, stoneDark);
    box(-1.72f, kSill + 1.95f, 4.48f, 0.55f, 4.1f, 0.55f, stoneDark);
    box(1.72f, kSill + 1.95f, 4.48f, 0.55f, 4.1f, 0.55f, stoneDark);
    box(0.0f, kSill + 4.05f, 4.48f, 4.0f, 0.55f, 0.55f, stoneDark);
    box(0.0f, kSill + 4.5f, 4.42f, 3.4f, 0.4f, 0.45f, stone);
    for (int side = -1; side <= 1; side += 2) {
        const float cx = side * 0.7f;
        box(cx, kSill + 1.8f, 4.5f, 1.36f, 3.6f, 0.2f, wood);
        for (float gx : { -0.34f, 0.0f, 0.34f })
            box(cx + gx, kSill + 1.8f, 4.62f, 0.07f, 3.6f, 0.04f, woodDark);
        for (float by : { kSill + 0.55f, kSill + 1.8f, kSill + 3.05f }) {
            box(cx, by, 4.63f, 1.36f, 0.24f, 0.06f, iron);
            for (float bx : { -0.5f, 0.0f, 0.5f })
                box(cx + bx, by, 4.67f, 0.13f, 0.13f, 0.05f, rivet);
        }
        box(side * 0.22f, kSill + 1.75f, 4.68f, 0.28f, 0.42f, 0.1f, iron);
        box(side * 0.22f, kSill + 1.52f, 4.72f, 0.18f, 0.3f, 0.08f, rivet);
    }
    box(0.0f, kSill + 1.8f, 4.61f, 0.09f, 3.6f, 0.08f, Color{ 20, 14, 10, 255 });

    // Scalinata vera dal suolo al pianerottolo: 8 gradini larghi 4, alzata
    // 0.25 e pedata 0.67, parapetti a gradoni ai lati. E' l'unica via per
    // arrivare alla porta: le caselle calpestabili sono registrate nella
    // navigazione (Game::RefreshNavigationBounds), qui si disegna soltanto.
    box(0.0f, kSill - 0.325f, 4.95f, 4.4f, 0.65f, 1.5f, stone); // pianerottolo
    for (int step = 0; step < 8; ++step) {
        const float top = kSill - 0.25f * static_cast<float>(step + 1);
        const float z = 5.5f + 0.335f + 0.67f * static_cast<float>(step);
        box(0.0f, top * 0.5f, z, 4.0f, top, 0.72f, step % 2 ? stoneDark : stone);
        for (int side = -1; side <= 1; side += 2)
            box(side * 2.15f, (top + 0.55f) * 0.5f, z, 0.35f, top + 0.55f, 0.72f, stoneDark);
    }
    for (int side = -1; side <= 1; side += 2)
        box(side * 2.15f, (kSill + 0.55f) * 0.5f, 4.95f, 0.35f, kSill + 0.55f, 1.5f, stoneDark);

    // Bracieri ai lati del portone, sul pianerottolo: palo e coppa,
    // niente carbone/quad nero dentro: solo la fiamma, che disegna
    // il sistema luci con base dentro la coppa (bordo kSill+2.06,
    // Game registra la luce a +4.30 dal suolo della torre).
    for (int side = -1; side <= 1; side += 2) {
        const float tx = side * 2.75f;
        box(tx, kSill + 0.12f, 5.0f, 0.5f, 0.25f, 0.5f, stoneDark);
        box(tx, kSill + 0.95f, 5.0f, 0.16f, 1.7f, 0.16f, woodDark);
        box(tx, kSill + 1.9f, 5.0f, 0.46f, 0.32f, 0.46f,
            Color{ 74, 66, 58, 255 });
    }

    // Macerie alla base, sempre uguali per la stessa torre.
    for (int i = 0; i < 8; ++i) {
        const float a = (i * 2.39996f) + variant * 0.7f;
        const float r = 6.8f + (i % 3) * 1.0f;
        const float s = 0.6f + (i % 4) * 0.25f;
        float rx = std::sin(a) * r;
        const float rz = std::cos(a) * r;
        if (rz > 4.0f && std::fabs(rx) < 3.4f) rx = (rx < 0.0f ? -3.6f : 3.6f);
        box(rx, s * 0.5f, rz, s, s, s, stoneDark);
    }

    if (collapsed) {
        // Macerie che seppelliscono portone e scalinata: da qui non
        // si entra piu', e si capisce al primo sguardo.
        box(0.0f, kSill + 1.1f, 5.1f, 4.6f, 2.2f, 1.8f, stoneDark);
        box(-1.4f, kSill + 2.4f, 4.9f, 1.8f, 1.2f, 1.4f, stone);
        box(1.5f, kSill + 2.2f, 5.2f, 1.5f, 0.9f, 1.2f, stoneDark);
        box(0.3f, 1.0f, 7.2f, 3.6f, 2.0f, 2.0f, stoneDark);
        box(-1.2f, 0.6f, 9.0f, 2.4f, 1.2f, 1.6f, stone);
        box(1.6f, 0.45f, 10.2f, 1.8f, 0.9f, 1.4f, stoneDark);
        for (int i = 0; i < 10; ++i) {
            const float a = i * 2.39996f + variant * 1.3f;
            const float r = 6.2f + (i % 4) * 1.1f;
            const float s = 0.8f + (i % 3) * 0.45f;
            box(std::sin(a) * r, s * 0.5f, std::cos(a) * r, s, s, s,
                i % 2 ? stone : stoneDark);
        }
    }

    // Colonne rotte del nostro Dungeon Pack ai lati dell'ingresso.
    // Se la torre e' caduta resta la spada nella roccia come segno.
    TowerModels& models = Models(game);
    auto drawProp = [&](Model* model, float x, float z, float propYaw, float scale) {
        if (model && model->meshCount > 0) {
            DrawModelEx(*model, local(x, 0.0f, z), { 0.0f, 1.0f, 0.0f },
                        yawDegrees + propYaw, { scale, scale, scale }, WHITE);
        }
    };
    drawProp(models.pillarBroken, -5.8f, 3.4f, 25.0f, 2.2f);
    drawProp(models.pillarBroken, 5.8f, 2.6f, -20.0f, 2.2f);
    if (collapsed) drawProp(models.sword, 3.6f, 6.2f, 0.0f, 1.6f);
}

} // namespace dungeon
