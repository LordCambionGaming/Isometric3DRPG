#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>
#include "core/Dice.h"
#include "core/Items.h"

namespace core {

enum class Race { Human };
enum class Gender { Male, Female };
enum class CharacterClass { Warrior, Ranger, Rogue };
enum class Ability { Str, Dex, Con, Int, Wis, Cha };

constexpr int kCharacterClassCount = 3;
constexpr int kAbilityCount = 6;

using AbilityScores = std::array<int, kAbilityCount>;   // indicizzato con Ability

const char* ToString(Race race);
const char* ToString(Gender gender);
const char* ToString(CharacterClass cls);
const char* ToString(Ability ability);                   // "STR", "DEX", ...

// Modificatore D&D: floor((score - 10) / 2). Divisione per difetto, non troncata:
// 9 -> -1 (con la divisione intera di C++ verrebbe 0).
int AbilityModifier(int score);

// Punteggio da quattro d6 GIA' lanciati (per esempio sulla board dei dadi): somma meno il piu' basso (3..18).
int AbilityScoreFromDice(const std::vector<int>& dice);
// 4d6 scartando il dado piu' basso (3..18), costruito su core::RollDice.
int RollAbilityScore();
// I sei punteggi della Character Creation (sei tiri indipendenti, nell'ordine di lancio).
AbilityScores RollAbilityPool();
// Alternativa D&D 5e al tirare i dadi: l'array standard 15, 14, 13, 12, 10, 8.
AbilityScores StandardArray();

ItemId StartingWeaponId(CharacterClass cls);



struct Vitals {
    int currentHP = 0;
    int tempHP = 0;        // punti ferita temporanei (D&D 5e)
    int currentMP = 0;     // mana (per il futuro)

    bool IsAlive() const { return currentHP > 0; }
};

struct Equipment {
    ItemId head = kNoItem;
    ItemId body = kNoItem;
    ItemId legs = kNoItem;
    ItemId feet = kNoItem;
    ItemId rightHand = kNoItem;
    ItemId leftHand = kNoItem;
    ItemStack quiver{ kNoItem, 0 };
};

struct CharacterAppearance {
    Gender gender = Gender::Male;
    std::string name = "Hero";
    std::string hairStyle = "crop";      // male: crop, side_part, medium, tied_back, basic, mid_part, mullet, wolf_cut, pompadour, goku
    // female: ponytail, bob, long, braid, basic, mid_part, mullet, wolf_cut, pompadour, goku
    int skinColorIndex = 1;              // indice nella palette skin
    int hairColorIndex = 0;              // indice nella palette hair
};

struct Character {
    Race race = Race::Human;
    CharacterAppearance appearance{};
    CharacterClass characterClass = CharacterClass::Warrior;
    int level = 1;
    int xp = 0;
    int gold = 35;
    AbilityScores abilities{};                 // valorizzato da CreateCharacter()
    std::vector<ItemStack> inventory;
    Equipment equipment;

    Vitals vitals{};
    int HitDie()const {
        switch (characterClass) {
            case CharacterClass::Rogue: return 8;
            case CharacterClass::Warrior:
            case CharacterClass::Ranger:
            default: return 10;
        }
    }

    int MaxHP() const {
        const int die = HitDie();
        const int modCon = Modifier(Ability::Con);
        int hp = die + modCon;                      // livello 1
        for (int l = 2; l <= level; ++l)
            hp += (die / 2 + 1) + modCon;           // livelli successivi (media D&D 5e)
        return std::max(1, hp);                     // mai < 1
    }

        int HPPercent() const {
        const int max = MaxHP();
        return (max > 0) ? (vitals.currentHP * 100) / max : 0;
    }

    float HPFraction() const {
        const int max = MaxHP();
        return (max > 0) ? static_cast<float>(vitals.currentHP) / static_cast<float>(max) : 0.0f;
    }

    // Progressione D&D vera: soglie XP 5e, bonus competenza, CA da
    // equipaggiamento. GainXp sale di livello e cura l'aumento di HP;
    // ogni 4 livelli +1 alla caratteristica principale della classe.
    static int XpForLevel(int lvl) {
        static constexpr int kTable[] = {0,0,300,900,2700,6500,14000,23000,34000,48000,64000,
            85000,100000,120000,140000,165000,195000,225000,265000,305000,355000};
        if (lvl <= 1) return 0;
        if (lvl > 20) return kTable[20] + (lvl - 20) * 50000;
        return kTable[lvl];
    }
    int ProficiencyBonus() const { return 2 + (std::max(1, level) - 1) / 4; }
    int ArmorClass() const {
        int ac = 10 + Modifier(Ability::Dex);
        for (ItemId id : {equipment.head, equipment.body, equipment.legs, equipment.feet}) {
            const ItemDef* def = GetItem(id);
            if (def) ac += def->armorBonus;
        }
        return ac;
    }
    // Ritorna quanti livelli hai guadagnato con questi XP.
    int GainXp(int amount) {
        if (amount <= 0) return 0;
        xp += amount;
        int gained = 0;
        while (xp >= XpForLevel(level + 1)) {
            const int hpBefore = MaxHP();
            ++level;
            ++gained;
            if (level % 4 == 0) {
                const Ability primary = characterClass == CharacterClass::Ranger ||
                    characterClass == CharacterClass::Rogue ? Ability::Dex : Ability::Str;
                int& score = abilities[static_cast<std::size_t>(primary)];
                if (score < 20) ++score;
            }
            vitals.currentHP += MaxHP() - hpBefore; // i nuovi HP arrivano pieni
        }
        return gained;
    }
    int Score(Ability a) const { return abilities[static_cast<std::size_t>(a)]; }
    int Modifier(Ability a) const { return AbilityModifier(Score(a)); }
    int QuiverArrowCount() const;
    bool HasEquippedWeapon() const {
        return equipment.rightHand != kNoItem || equipment.leftHand != kNoItem;
    }
    bool CanEquip(ItemId id, EquipSlot slot) const;
    WeaponDef ActiveWeapon() const;
    void AddItem(ItemId id, int count = 1);
    int CountItem(ItemId id) const;
    bool RemoveItem(ItemId id, int count = 1);
    bool RemoveQuiverArrow();
};

// Human, livello 1, XP 0, possiede l'arma iniziale della classe ma non la equipaggia.
Character CreateCharacter(CharacterClass cls, const AbilityScores& abilities, const CharacterAppearance& appearance = {});

} // namespace core