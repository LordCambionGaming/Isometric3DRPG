#include "core/SaveGame.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace core {
namespace {

using Json = nlohmann::json;
// Nuovo formato .ws (World Save): binario compattato, tipo Minecraft.
// Il vecchio quick_save.json resta leggibile e fa da riserva: al primo
// salvataggio il gioco scrive il .ws e non tocca piu' il .json.
constexpr const char* kSavePath = "saves/quick_save.ws";
constexpr const char* kSaveTmpPath = "saves/quick_save.ws.tmp";
constexpr const char* kLegacySavePath = "saves/quick_save.json";
constexpr int kSaveVersion = 8; // v8: slot guanti/mantello/amuleto/anelli (v7 e prima caricano, slot nuovi vuoti)
// Intestazione .ws (20 byte): magic "CDWS", versione formato, dimensione
// dei dati non compressi, dimensione compressa, CRC32 dei dati originali.
// Dopo l'intestazione ci sono i dati CBOR compressi con DEFLATE (raylib).
constexpr char kWsMagic[4] = { 'C', 'D', 'W', 'S' };
constexpr std::uint32_t kWsFormatVersion = 1;
constexpr std::size_t kWsHeaderSize = 20;
constexpr std::uint32_t kWsMaxRawSize = 64u * 1024u * 1024u; // tetto anti file assurdi

void AppendU32(std::vector<unsigned char>& out, std::uint32_t value) {
    out.push_back(static_cast<unsigned char>(value & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 16) & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 24) & 0xFFu));
}

std::uint32_t ReadU32(const unsigned char* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

Json WritePosition(Vector3 position) {
    return Json{ { "x", position.x }, { "y", position.y }, { "z", position.z } };
}

bool ReadPosition(const Json& value, Vector3& position) {
    if (!value.is_object() || !value.contains("x") || !value.contains("y") || !value.contains("z")) return false;
    position.x = value.at("x").get<float>();
    position.y = value.at("y").get<float>();
    position.z = value.at("z").get<float>();
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
}

bool IsValidItem(ItemId id) {
    return id == kNoItem || GetItem(id) != nullptr;
}

Json WriteCharacter(const Character& character) {
    Json inventory = Json::array();
    for (const ItemStack& item : character.inventory) {
        inventory.push_back({ { "id", item.id }, { "count", item.count } });
    }

    const Equipment& equipment = character.equipment;
    return {
        { "race", static_cast<int>(character.race) },
        { "gender", static_cast<int>(character.appearance.gender) },
        { "name", character.appearance.name },
        { "hair_style", character.appearance.hairStyle },
        { "skin_color_index", character.appearance.skinColorIndex },
        { "hair_color_index", character.appearance.hairColorIndex },
        { "class", static_cast<int>(character.characterClass) },
        { "level", character.level },
        { "xp", character.xp },
        { "gold", character.gold },
        { "abilities", character.abilities },
        { "inventory", inventory },
        { "equipment", {
            { "head", equipment.head }, { "body", equipment.body },
            { "legs", equipment.legs }, { "feet", equipment.feet },
            { "right_hand", equipment.rightHand }, { "left_hand", equipment.leftHand },
            { "gloves", equipment.gloves }, { "cloak", equipment.cloak },
            { "amulet", equipment.amulet }, { "ring1", equipment.ring1 },
            { "ring2", equipment.ring2 },
            { "quiver_id", equipment.quiver.id }, { "quiver_count", equipment.quiver.count }
        } },
        { "vitals", {
            { "hp", character.vitals.currentHP },
            { "temp_hp", character.vitals.tempHP },
            { "mp", character.vitals.currentMP }
        } }
    };
}

bool ReadCharacter(const Json& value, Character& character) {
    if (!value.is_object()) return false;
    const int race = value.at("race").get<int>();
    const int characterClass = value.at("class").get<int>();
    const int level = value.at("level").get<int>();
    const int xp = value.at("xp").get<int>();
    if (race < 0 || race > static_cast<int>(Race::Human) ||
        characterClass < 0 || characterClass >= kCharacterClassCount || level < 1 || level > 9999 || xp < 0) return false;

    const Json& abilities = value.at("abilities");
    if (!abilities.is_array() || abilities.size() != kAbilityCount) return false;
    character.race = static_cast<Race>(race);
    if (value.contains("gender")) {
        const int g = value.at("gender").get<int>();
        character.appearance.gender = (g == static_cast<int>(Gender::Female)) ? Gender::Female : Gender::Male;
    }
    if (value.contains("name") && value.at("name").is_string()) {
        character.appearance.name = value.at("name").get<std::string>();
    }
    if (value.contains("hair_style") && value.at("hair_style").is_string()) {
        character.appearance.hairStyle = value.at("hair_style").get<std::string>();
    }
    if (value.contains("skin_color_index") && value.at("skin_color_index").is_number_integer()) {
        character.appearance.skinColorIndex = value.at("skin_color_index").get<int>();
    }
    if (value.contains("hair_color_index") && value.at("hair_color_index").is_number_integer()) {
        character.appearance.hairColorIndex = value.at("hair_color_index").get<int>();
    }
    character.characterClass = static_cast<CharacterClass>(characterClass);
    character.level = level;
    character.xp = xp;
    character.gold = value.value("gold", 35);
    if (character.gold < 0 || character.gold > 100000000) return false;
    for (std::size_t index = 0; index < kAbilityCount; ++index) {
        const int score = abilities.at(index).get<int>();
        if (score < 1 || score > 30) return false;
        character.abilities[index] = score;
    }

    const Json& inventory = value.at("inventory");
    if (!inventory.is_array() || inventory.size() > 1000) return false;
    character.inventory.clear();
    for (const Json& entry : inventory) {
        const int id = entry.at("id").get<int>();
        const int count = entry.at("count").get<int>();
        if (!IsValidItem(id) || id == kNoItem || count < 1 || count > 100000) return false;
        character.inventory.push_back({ id, count });
    }

    const Json& equipment = value.at("equipment");
    Equipment restoredEquipment;
    restoredEquipment.head = equipment.at("head").get<int>();
    restoredEquipment.body = equipment.at("body").get<int>();
    restoredEquipment.legs = equipment.at("legs").get<int>();
    restoredEquipment.feet = equipment.at("feet").get<int>();
    restoredEquipment.rightHand = equipment.at("right_hand").get<int>();
    restoredEquipment.leftHand = equipment.at("left_hand").get<int>();
    // Slot nuovi v8: nei salvataggi vecchi mancano e restano vuoti.
    restoredEquipment.gloves = equipment.value("gloves", kNoItem);
    restoredEquipment.cloak = equipment.value("cloak", kNoItem);
    restoredEquipment.amulet = equipment.value("amulet", kNoItem);
    restoredEquipment.ring1 = equipment.value("ring1", kNoItem);
    restoredEquipment.ring2 = equipment.value("ring2", kNoItem);
    restoredEquipment.quiver.id = equipment.at("quiver_id").get<int>();
    restoredEquipment.quiver.count = equipment.at("quiver_count").get<int>();
    if (!IsValidItem(restoredEquipment.head) || !IsValidItem(restoredEquipment.body) ||
        !IsValidItem(restoredEquipment.legs) || !IsValidItem(restoredEquipment.feet) ||
        !IsValidItem(restoredEquipment.rightHand) || !IsValidItem(restoredEquipment.leftHand) ||
        !IsValidItem(restoredEquipment.gloves) || !IsValidItem(restoredEquipment.cloak) ||
        !IsValidItem(restoredEquipment.amulet) || !IsValidItem(restoredEquipment.ring1) ||
        !IsValidItem(restoredEquipment.ring2) ||
        !IsValidItem(restoredEquipment.quiver.id) || restoredEquipment.quiver.count < 0 ||
        restoredEquipment.quiver.count > 100000) return false;
    // Torcia solo mano secondaria: vecchi salvataggi con torcia
    // in mano principale la spostano a sinistra o in inventario.
    if (restoredEquipment.rightHand == items::Torch) {
        restoredEquipment.rightHand = kNoItem;
        if (restoredEquipment.leftHand == kNoItem)
            restoredEquipment.leftHand = items::Torch;
        else
            character.inventory.push_back({ items::Torch, 1 });
    }
    character.equipment = restoredEquipment;

    const Json& vitals = value.at("vitals");
    character.vitals.currentHP = std::clamp(vitals.at("hp").get<int>(), 0, character.MaxHP());
    character.vitals.tempHP = std::max(0, vitals.at("temp_hp").get<int>());
    character.vitals.currentMP = std::max(0, vitals.at("mp").get<int>());
    return true;
}

}

bool SaveGame::Exists() {
    return std::filesystem::exists(kSavePath) ||
           std::filesystem::exists(kLegacySavePath);
}

// Costruisce il documento dei dati: stessa struttura del vecchio JSON,
// cosi' versioni e migrazioni esistenti valgono anche per il .ws.
static Json BuildJson(const SaveGameData& data) {
    Json dungeon = Json::array();
    for (const auto& [towerId, progress] : data.dungeon) {
        dungeon.push_back({
            { "region_x", progress.regionX },
            { "region_z", progress.regionZ },
            { "tier", progress.tier },
            { "visited", progress.visited },
            { "defeated_mask", progress.defeatedMask },
            { "gate_open", progress.gateOpen },
            { "crypt_looted", progress.cryptLooted },
            { "ritual_looted", progress.ritualLooted },
            { "floor3_looted", progress.floor3Looted },
            { "floors_layout", 1 },
            { "altar_looted", progress.altarLooted },
            { "sword_taken", progress.swordTaken },
            { "boss_defeated", progress.bossDefeated },
            { "collapsed", progress.collapsed },
            { "traps_revealed", progress.trapsRevealedMask },
            { "traps_sprung", progress.trapsSprungMask }
        });
    }
    Json root = {
        { "version", kSaveVersion },
        { "player_position", WritePosition(data.playerPosition) },
        { "time_of_day", data.timeOfDay },
        { "world_seed", { { "text", data.worldSeedText }, { "value", data.worldSeedValue } } },
        { "character", WriteCharacter(data.character) },
        { "quests", {
            { "village_letter", static_cast<int>(data.quests.villageLetter) },
            { "completed_count", data.quests.completedCount },
            { "story", {
                { "chapter", data.quests.story.chapter },
                { "step", static_cast<int>(data.quests.story.step) },
                { "clues", data.quests.story.clues },
                { "portal_open", data.quests.story.portalOpen },
                { "player_faction", data.quests.story.playerFaction },
                { "elves_met", data.quests.story.elvesMet },
                { "cult_defeated", data.quests.story.cultDefeated },
                { "sun_restored", data.quests.story.sunRestored },
                { "ending_seen", data.quests.story.endingSeen }
            } },
            { "current", {
                { "active", data.quests.current.active },
                { "kind", static_cast<int>(data.quests.current.kind) },
                { "cargo", data.quests.current.cargoKind },
                { "origin_x", data.quests.current.originX },
                { "origin_z", data.quests.current.originZ },
                { "dest_x", data.quests.current.destX },
                { "dest_z", data.quests.current.destZ },
                { "reward_gold", data.quests.current.rewardGold },
                { "reward_xp", data.quests.current.rewardXp },
                { "serial", data.quests.current.serial }
            } }
        } },
        { "dungeon", dungeon },
        { "test_mob", data.hasTestMob ? Json{
            { "position", WritePosition(data.testMobPosition) },
            { "hp", data.testMobCurrentHP },
            { "max_hp", data.testMobMaxHP }
        } : Json(nullptr) }
    };
    return root;
}

// Interpreta il documento (da .ws o dal vecchio .json) con tutte le
// validazioni e migrazioni di versione gia' esistenti.
static bool ParseJson(const Json& root, SaveGameData& data) {
    try {
        if (!root.is_object()) return false;
        const int version = root.at("version").get<int>();
        if (version < 1 || version > kSaveVersion) return false;

        SaveGameData loaded;
        if (!ReadPosition(root.at("player_position"), loaded.playerPosition) ||
            !ReadCharacter(root.at("character"), loaded.character)) return false;

        if (version >= 4 && root.contains("world_seed")) {
            const Json& seed = root.at("world_seed");
            if (!seed.is_object() || !seed.contains("text") || !seed.contains("value") ||
                !seed.at("text").is_string() || !seed.at("value").is_number_unsigned()) return false;
            loaded.worldSeedText = seed.at("text").get<std::string>();
            if (loaded.worldSeedText.size() > 64) return false;
            const std::uint64_t value = seed.at("value").get<std::uint64_t>();
            if (value > 0xFFFFFFFFull) return false;
            loaded.worldSeedValue = static_cast<std::uint32_t>(value);
        }

        if (version >= 3 && root.contains("time_of_day")) {
        const float t = root.at("time_of_day").get<float>();
        if (!std::isfinite(t)) return false;
        loaded.timeOfDay = t - std::floor(t);   // forza il valore in 0..1
        }

        if (version >= 2 && root.contains("quests")) {
            const int questStatus = root.at("quests").at("village_letter").get<int>();
            if (questStatus < static_cast<int>(QuestStatus::NotStarted) ||
                questStatus > static_cast<int>(QuestStatus::Completed)) return false;
            loaded.quests.villageLetter = static_cast<QuestStatus>(questStatus);
            const Json& quests = root.at("quests");
            loaded.quests.completedCount = quests.value("completed_count", 0);
            if (quests.contains("story") && quests.at("story").is_object()) {
                const Json& story = quests.at("story");
                loaded.quests.story.chapter = std::clamp(story.value("chapter", 1), 1, 99);
                const int rawStep = std::clamp(story.value("step", 0), 0, 6);
                loaded.quests.story.clues = std::clamp(story.value("clues", 0), 0, 4);
                loaded.quests.story.portalOpen = story.value("portal_open", false);
                loaded.quests.story.playerFaction =
                    std::clamp(story.value("player_faction", -1), -1, 2);
                loaded.quests.story.elvesMet = story.value("elves_met", false);
                loaded.quests.story.cultDefeated = story.value("cult_defeated", false);
                loaded.quests.story.sunRestored = story.value("sun_restored", false);
                loaded.quests.story.endingSeen = story.value("ending_seen", false);
                if (version < 7) {
                    // Migrazione vecchia storia: frammenti -> sigilli,
                    // "trova Stronghold/portale aperto" -> prima gli elfi.
                    // Nessun progresso perso: sigilli e portale restano,
                    // ma la rivelazione elfica va comunque ascoltata.
                    if (rawStep >= 3)
                        loaded.quests.story.step = StoryStep::FindElvenForest;
                    else
                        loaded.quests.story.step = static_cast<StoryStep>(rawStep);
                    if (loaded.quests.story.clues >= 4 &&
                        loaded.quests.story.step < StoryStep::FindElvenForest)
                        loaded.quests.story.step = StoryStep::FindElvenForest;
                } else {
                    loaded.quests.story.step = static_cast<StoryStep>(rawStep);
                }
            }
            if (quests.contains("current") && quests.at("current").is_object()) {
                const Json& current = quests.at("current");
                ActiveQuest& quest = loaded.quests.current;
                quest.active = current.value("active", false);
                quest.kind = current.value("kind", 0) == 1 ? QuestKind::Raid
                                                           : QuestKind::Delivery;
                quest.cargoKind = current.value("cargo", 0);
                quest.originX = current.value("origin_x", 0.0f);
                quest.originZ = current.value("origin_z", 0.0f);
                quest.destX = current.value("dest_x", 0.0f);
                quest.destZ = current.value("dest_z", 0.0f);
                quest.rewardGold = current.value("reward_gold", 0);
                quest.rewardXp = current.value("reward_xp", 0);
                quest.serial = current.value("serial", 0);
            }
        }

        // Progresso torri per id regione. Vecchi salvataggi: array di 5
        // senza coordinate, migrati su id speciali (il progresso resta,
        // anche se quelle torri non esistono piu' in quel punto).
        if (root.contains("dungeon") && root.at("dungeon").is_array()) {
            const Json& dungeon = root.at("dungeon");
            int legacyIndex = 0;
            for (const Json& entry : dungeon) {
                if (!entry.is_object()) return false;
                DungeonProgress progress;
                progress.regionX = entry.value("region_x", 1000000 + legacyIndex);
                progress.regionZ = entry.value("region_z", 1000000);
                progress.tier = std::clamp(entry.value("tier", legacyIndex), 0, 6);
                ++legacyIndex;
                progress.visited = entry.value("visited", false);
                progress.defeatedMask = entry.value("defeated_mask", 0u) & 0xFFFu;
                progress.gateOpen = entry.value("gate_open", false);
                progress.cryptLooted = entry.value("crypt_looted", false);
                progress.ritualLooted = entry.value("ritual_looted", false);
                progress.floor3Looted = entry.value("floor3_looted", false);
                progress.altarLooted = entry.value("altar_looted", false);
                progress.swordTaken = entry.value("sword_taken", false);
                progress.bossDefeated = entry.value("boss_defeated", false);
                progress.collapsed = entry.value("collapsed", false);
                progress.trapsRevealedMask = entry.value("traps_revealed", 0u) & 0xFu;
                progress.trapsSprungMask = entry.value("traps_sprung", 0u) & 0xFu;
                if (!entry.contains("floors_layout")) {
                    progress.defeatedMask = progress.bossDefeated ? (1u << 11) : 0u;
                    progress.gateOpen = false;
                    progress.cryptLooted = false;
                    progress.ritualLooted = false;
                    progress.floor3Looted = false;
                    progress.trapsRevealedMask = 0;
                    progress.trapsSprungMask = 0;
                }
                const std::int64_t id =
                    (static_cast<std::int64_t>(progress.regionX) << 32) ^
                    static_cast<std::int64_t>(
                        static_cast<std::uint32_t>(progress.regionZ));
                loaded.dungeon[id] = progress;
            }
        }

        const Json& mob = root.at("test_mob");
        if (!mob.is_null()) {
            if (!ReadPosition(mob.at("position"), loaded.testMobPosition)) return false;
            loaded.testMobMaxHP = mob.at("max_hp").get<int>();
            loaded.testMobCurrentHP = mob.at("hp").get<int>();
            if (loaded.testMobMaxHP < 1 || loaded.testMobMaxHP > 100000 ||
                loaded.testMobCurrentHP < 0 || loaded.testMobCurrentHP > loaded.testMobMaxHP) return false;
            loaded.hasTestMob = true;
        }
        data = std::move(loaded);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Legge un file .ws controllando intestazione, dimensioni e CRC32.
// Qualsiasi problema (file troncato, corrotto, formato sconosciuto)
// restituisce false senza crash: chi chiama puo' ripiegare sul .json.
static bool ReadWsFile(const char* path, SaveGameData& data) {
    try {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) return false;
        const std::streamsize size = file.tellg();
        if (size < static_cast<std::streamsize>(kWsHeaderSize) ||
            size > static_cast<std::streamsize>(kWsMaxRawSize)) return false;
        std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) return false;
        if (std::memcmp(bytes.data(), kWsMagic, 4) != 0) return false;
        if (ReadU32(bytes.data() + 4) != kWsFormatVersion) return false;
        const std::uint32_t rawSize = ReadU32(bytes.data() + 8);
        const std::uint32_t compSize = ReadU32(bytes.data() + 12);
        const std::uint32_t crc = ReadU32(bytes.data() + 16);
        if (rawSize == 0 || rawSize > kWsMaxRawSize) return false;
        if (compSize != bytes.size() - kWsHeaderSize) return false;
        int outSize = 0;
        unsigned char* raw = DecompressData(bytes.data() + kWsHeaderSize,
                                            static_cast<int>(compSize), &outSize);
        if (!raw) return false;
        const bool ok = outSize == static_cast<int>(rawSize) &&
                        ComputeCRC32(raw, outSize) == crc;
        bool parsed = false;
        if (ok) {
            const std::vector<std::uint8_t> rawBytes(raw, raw + outSize);
            parsed = ParseJson(Json::from_cbor(rawBytes), data);
        }
        MemFree(raw);
        if (!parsed)
            TraceLog(LOG_WARNING, "Save .ws illeggibile o corrotto: %s", path);
        return parsed;
    } catch (const std::exception&) {
        return false;
    }
}


// Scrive il file .ws: CBOR compattato + compressione DEFLATE di raylib.
// Scrittura su file temporaneo, verifica rileggendolo, poi rinomina:
// un salvataggio interrotto non rovina mai il save buono precedente.
static bool WriteWs(const SaveGameData& data) {
    try {
        const std::vector<std::uint8_t> raw = Json::to_cbor(BuildJson(data));
        if (raw.empty() || raw.size() > kWsMaxRawSize) return false;
        int compSize = 0;
        unsigned char* comp = CompressData(raw.data(), static_cast<int>(raw.size()), &compSize);
        if (!comp || compSize <= 0) {
            if (comp) MemFree(comp);
            return false;
        }
        std::vector<unsigned char> fileBytes;
        fileBytes.insert(fileBytes.end(), kWsMagic, kWsMagic + 4);
        AppendU32(fileBytes, kWsFormatVersion);
        AppendU32(fileBytes, static_cast<std::uint32_t>(raw.size()));
        AppendU32(fileBytes, static_cast<std::uint32_t>(compSize));
        AppendU32(fileBytes, ComputeCRC32(const_cast<unsigned char*>(raw.data()),
                                          static_cast<int>(raw.size())));
        fileBytes.insert(fileBytes.end(), comp, comp + compSize);
        MemFree(comp);

        std::filesystem::create_directories(std::filesystem::path(kSavePath).parent_path());
        {
            std::ofstream tmp(kSaveTmpPath, std::ios::binary | std::ios::trunc);
            if (!tmp) return false;
            tmp.write(reinterpret_cast<const char*>(fileBytes.data()),
                      static_cast<std::streamsize>(fileBytes.size()));
            tmp.flush();
            if (!tmp.good()) return false;
        }
        // Verifica: il temporaneo deve rileggersi e interpretarsi bene
        // prima di sostituire il save vero.
        SaveGameData probe;
        if (!ReadWsFile(kSaveTmpPath, probe)) {
            std::error_code ec;
            std::filesystem::remove(kSaveTmpPath, ec);
            return false;
        }
        std::error_code ec;
        std::filesystem::rename(kSaveTmpPath, kSavePath, ec);
        if (ec) {
            std::filesystem::remove(kSaveTmpPath, ec);
            return false;
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool SaveGame::Write(const SaveGameData& data) {
    return WriteWs(data);
}

bool SaveGame::Read(SaveGameData& data) {
    // Prima il .ws nuovo; se manca o e' illeggibile, il vecchio .json.
    if (std::filesystem::exists(kSavePath) && ReadWsFile(kSavePath, data))
        return true;
    try {
        std::ifstream file(kLegacySavePath);
        if (!file) return false;
        return ParseJson(Json::parse(file), data);
    } catch (const std::exception&) {
        return false;
    }
}

}
