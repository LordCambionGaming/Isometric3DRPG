#pragma once

#include "core/Character.h"
#include "core/DungeonProgress.h"
#include <array>
#include <map>
#include "core/QuestLog.h"
#include "world/WorldSeed.h"
#include <cstdint>
#include <string>
#include <raylib.h>

namespace core {

struct SaveGameData {
    Character character;
    QuestLog quests;
    Vector3 playerPosition{};
    bool hasTestMob = false;
    Vector3 testMobPosition{};
    int testMobCurrentHP = 0;
    int testMobMaxHP = 0;
    float timeOfDay = 0.3f;
    // Il seed del mondo: il testo scritto dal giocatore e il suo numero.
    // I vecchi salvataggi non ce l'hanno e ripartono dal mondo storico.
    std::string worldSeedText = std::to_string(worldseed::kLegacySeed);
    std::uint32_t worldSeedValue = worldseed::kLegacySeed;
    // Progresso torri per id (regione): open world, nessun limite.
    // I vecchi salvataggi con 5 torri vengono migrati alla lettura.
    std::map<std::int64_t, DungeonProgress> dungeon;
};

class SaveGame {
public:
    static bool Exists();
    static bool Write(const SaveGameData& data);
    static bool Read(SaveGameData& data);
};

}
