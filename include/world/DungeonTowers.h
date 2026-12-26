#pragma once

#include "world/WorldSeed.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <raylib.h>

class Game;

// Le cinque boss tower sparse nel Regno di Dusk: ognuna e' l'ingresso di una
// cripta (DungeonState) con difficolta' e progresso propri.
//
// Dove stanno le torri lo decide il seed del mondo: TowerOffset() qui sotto
// e' una funzione pura (stesso seed = stesse posizioni, sempre), e usa il
// sotto-seed Towers, cosi' aggiungere le torri non ha spostato terreno,
// villaggi o strade. Per cambiare quante torri ci sono o quanto sono lontane
// tocca kTowers e kTowerDistance qui sotto (e l'array del progresso in Game).
namespace dungeon {

struct TowerDef {
    const char* nameKey; // chiave in lang/it.json e lang/en.json
    Color accent;
};

constexpr std::array<TowerDef, 5> kTowers = {{
    { "dungeon.tower0", { 235, 120,  60, 255 } }, // Cenere, la piu' vicina
    { "dungeon.tower1", { 150, 110, 235, 255 } }, // Vespro
    { "dungeon.tower2", {  70, 190, 220, 255 } }, // Maree
    { "dungeon.tower3", { 170, 225, 255, 255 } }, // Brina
    { "dungeon.tower4", { 235,  70,  90, 255 } }, // Eclisse, la piu' lontana
}};

constexpr int TowerCount() { return static_cast<int>(kTowers.size()); }
const TowerDef& Tower(int index);

// Distanza dal villaggio iniziale per ogni torre, in metri: minima e massima.
// La prima e' una passeggiata, l'ultima e' un viaggio vero.
constexpr std::array<std::pair<float, float>, 5> kTowerDistance = {{
    { 26.0f,  40.0f },
    { 55.0f,  80.0f },
    { 75.0f, 105.0f },
    { 90.0f, 125.0f },
    {105.0f, 145.0f },
}};

// Posizione di una torre rispetto al centro del villaggio iniziale.
// Le torri si generano in ordine e ognuna cerca di stare lontana dalle
// precedenti: se un tentativo cade troppo vicino, se ne prova un altro
// (sempre dallo stesso seed, quindi il risultato non cambia mai).
inline std::pair<float, float> TowerOffset(std::uint32_t worldSeed, int index) {
    const std::uint32_t towerSeed = worldseed::SubSeed(worldSeed, worldseed::System::Towers);
    std::array<std::pair<float, float>, 5> placed{};
    const int wanted = std::clamp(index, 0, TowerCount() - 1);

    for (int i = 0; i <= wanted; ++i) {
        std::pair<float, float> candidate{ 0.0f, 0.0f };
        for (int attempt = 0; attempt < 64; ++attempt) {
            const std::uint32_t hash = worldseed::Mix(
                towerSeed ^ (static_cast<std::uint32_t>(i + 1) * 0x85EBCA6Bu) ^
                (static_cast<std::uint32_t>(attempt) * 0x27D4EB2Fu));
            const float angle = static_cast<float>(hash % 3600u) / 3600.0f * 6.2831853f;
            const float span = kTowerDistance[static_cast<std::size_t>(i)].second -
                               kTowerDistance[static_cast<std::size_t>(i)].first;
            const float radius = kTowerDistance[static_cast<std::size_t>(i)].first +
                static_cast<float>((hash >> 12) % 1000u) / 1000.0f * span;
            candidate = { std::cos(angle) * radius, std::sin(angle) * radius };

            bool farEnough = true;
            for (int j = 0; j < i; ++j) {
                const float dx = candidate.first - placed[static_cast<std::size_t>(j)].first;
                const float dz = candidate.second - placed[static_cast<std::size_t>(j)].second;
                if (dx * dx + dz * dz < 34.0f * 34.0f) farEnough = false;
            }
            if (farEnough) break;
        }
        placed[static_cast<std::size_t>(i)] = candidate;
    }
    return placed[static_cast<std::size_t>(wanted)];
}

// Numero deterministico per l'interno di una cripta: stessa torre e stesso
// seed danno sempre lo stesso valore. Serve per layout, spawn e ricompense.
inline std::uint32_t DungeonHash(std::uint32_t worldSeed, int towerIndex, std::uint32_t salt) {
    const std::uint32_t dungeonSeed = worldseed::SubSeed(worldSeed, worldseed::System::Dungeon);
    return worldseed::Mix(dungeonSeed ^
                          (static_cast<std::uint32_t>(towerIndex + 1) * 0x9E3779B9u) ^ salt);
}

// Alcune cripte sono specchiate (cripta e sala rituale si scambiano lato):
// lo decide il seed, torre per torre.
inline bool LayoutMirrored(std::uint32_t worldSeed, int towerIndex) {
    return (DungeonHash(worldSeed, towerIndex, 0x4C41594Fu) & 1u) != 0u;
}

// Disegna la boss tower alla base data (quota del terreno): altissima, quattro
// piani che si restringono salendo, finestre accese a spirale, cristallo a
// facce in cima. yawDegrees orienta la porta. cleared = boss sconfitto.
void RenderTower(Game* game, Vector3 base, float yawDegrees, int index, bool cleared);

} // namespace dungeon
