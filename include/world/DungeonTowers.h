#pragma once

#include "world/WorldSeed.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <raylib.h>

class Game;

// Le torri di Dusk non sono cinque e non sono la storia principale:
// sono dungeon secondari facoltativi sparsi in tutto il regno, per
// loot e XP. Il mondo e' open world e le torri nascono
// dal seed regione per regione (una per regione da 192 metri, la stessa
// griglia dei villaggi), come in Minecraft: la POSIZIONE di ogni torre
// e' decisa dal seed da subito, ma la struttura si materializza solo
// quando il giocatore si avvicina. Non c'e' un numero finale:
// piu' vai lontano, piu' torri trovi e piu' sono forti.
//
// L'identita' di una torre sono le coordinate della sua regione: da quelle
// si ricavano id, nome, colore e (col seed) posizione. Il progresso si
// salva per id, quindi una torre resta la stessa per sempre.
namespace dungeon {

using TowerId = std::int64_t;

constexpr float kRegionSize = 192.0f; // stessa griglia dei villaggi

inline TowerId MakeId(int regionX, int regionZ) {
    return (static_cast<TowerId>(regionX) << 32) ^
           static_cast<TowerId>(static_cast<std::uint32_t>(regionZ));
}
inline int RegionX(TowerId id) { return static_cast<int>(id >> 32); }
inline int RegionZ(TowerId id) {
    return static_cast<int>(static_cast<std::uint32_t>(id & 0xFFFFFFFFll));
}

// Hash stabile di una torre: seed + regione. Da qui escono nome, colore,
// posizione candidata e tutto l'interno del dungeon.
inline std::uint32_t TowerHash(std::uint32_t worldSeed, TowerId id, std::uint32_t salt) {
    const std::uint32_t towerSeed = worldseed::SubSeed(worldSeed, worldseed::System::Towers);
    return worldseed::Mix(towerSeed ^
        (static_cast<std::uint32_t>(RegionX(id)) * 73856093u) ^
        (static_cast<std::uint32_t>(RegionZ(id)) * 19349663u) ^ salt);
}

// Posizione candidata dentro la regione, funzione pura del seed:
// hash(seed, regione, tipo) -> punto fisso, come le strutture di
// Minecraft. La posizione ESISTE sempre (la puoi calcolare per
// qualsiasi regione, anche lontanissima, senza generare niente);
// la torre vera si materializza solo quando il giocatore si avvicina.
//
// attempt = piano B deterministico: se il primo punto cade in acqua,
// in un villaggio o su una strada, si provano gli attempt successivi
// in ordine fisso (stessa sequenza per tutti, niente spirali e niente
// dipendenza dall'ordine in cui hai esplorato). attempt 0 e' il punto
// principale, identico a quello di prima di questo refactor.
constexpr int kTowerAttempts = 12;
inline std::pair<float, float> TowerCandidate(std::uint32_t worldSeed, int regionX, int regionZ,
                                              int attempt = 0) {
    const TowerId id = MakeId(regionX, regionZ);
    const std::uint32_t salt = static_cast<std::uint32_t>(attempt) * 0x9E3779B9u;
    const std::uint32_t hx = TowerHash(worldSeed, id, 0x504F5358u ^ salt);
    const std::uint32_t hz = TowerHash(worldSeed, id, 0x504F535Au ^ salt);
    // Margine dai bordi: la torre e la sua scalinata stanno dentro la regione.
    const float margin = 30.0f;
    const float span = kRegionSize - margin * 2.0f;
    const float x = regionX * kRegionSize + margin +
                    static_cast<float>(hx % 10000u) / 10000.0f * span;
    const float z = regionZ * kRegionSize + margin +
                    static_cast<float>(hz % 10000u) / 10000.0f * span;
    return { std::floor(x) + 0.5f, std::floor(z) + 0.5f }; // centro di blocco
}

// Regione che contiene un punto del mondo.
inline int RegionOf(float worldCoord) {
    return static_cast<int>(std::floor(worldCoord / kRegionSize));
}

// Nomi: "Torre di ..." con epiteto dal seed (chiavi lang dungeon.name.N).
constexpr int kNameCount = 16;
inline int NameIndex(std::uint32_t worldSeed, TowerId id) {
    return static_cast<int>(TowerHash(worldSeed, id, 0x4E414D45u) % kNameCount);
}

inline Color Accent(std::uint32_t worldSeed, TowerId id) {
    static constexpr std::array<Color, 8> kAccents = {{
        { 235, 120,  60, 255 }, { 150, 110, 235, 255 },
        {  70, 190, 220, 255 }, { 170, 225, 255, 255 },
        { 235,  70,  90, 255 }, { 120, 210, 140, 255 },
        { 240, 200,  90, 255 }, { 200, 140, 200, 255 },
    }};
    return kAccents[TowerHash(worldSeed, id, 0x41434354u) % kAccents.size()];
}

// Forza della torre: cresce con la distanza dal villaggio di partenza,
// con una piccola variazione dal seed. Lontano = Custode piu' duro,
// ricompense piu' alte.
inline int TierForDistance(float distanceFromStart, std::uint32_t worldSeed, TowerId id) {
    const int base = static_cast<int>(distanceFromStart / 220.0f);
    const int jitter = static_cast<int>(TowerHash(worldSeed, id, 0x54494552u) % 2u);
    return std::clamp(base + jitter, 0, 6);
}

// Numero deterministico per l'interno di una torre: stessa torre e stesso
// seed danno sempre lo stesso valore (layout, spawn, ricompense, trappole).
inline std::uint32_t DungeonHash(std::uint32_t worldSeed, TowerId id, std::uint32_t salt) {
    const std::uint32_t dungeonSeed = worldseed::SubSeed(worldSeed, worldseed::System::Dungeon);
    return worldseed::Mix(dungeonSeed ^
        (static_cast<std::uint32_t>(RegionX(id)) * 0x9E3779B9u) ^
        (static_cast<std::uint32_t>(RegionZ(id)) * 0x85EBCA6Bu) ^ salt);
}

inline bool LayoutMirrored(std::uint32_t worldSeed, TowerId id) {
    return (DungeonHash(worldSeed, id, 0x4C41594Fu) & 1u) != 0u;
}

// Una torre risolta nel mondo: posizione vera (dopo gli spostamenti per
// acqua/villaggi/strade), orientamento a squadra e forza.
struct TowerInstance {
    TowerId id = 0;
    Vector3 position{};   // centro del basamento, quota 6.0 come i villaggi
    float yawDegrees = 0.0f;
    int tier = 0;
};

// Disegna la boss tower: squadrata, altissima, merli simmetrici, portone
// vero, torce spente. variant sceglie i dettagli dal seed della torre.
// collapsed = conquistata e crollata: macerie, non si rientra.
void RenderTower(Game* game, Vector3 base, float yawDegrees, int variant, bool collapsed);

} // namespace dungeon
