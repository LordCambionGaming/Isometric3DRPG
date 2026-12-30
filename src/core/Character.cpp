#include "core/Character.h"
#include <algorithm>

namespace core {

const char* ToString(Race race) {
    switch (race) {
        case Race::Human: return "Human";
    }
    return "?";
}

const char* ToString(Gender gender) {
    switch (gender) {
        case Gender::Male:   return "Male";
        case Gender::Female: return "Female";
    }
    return "?";
}

const char* ToString(CharacterClass cls) {
    switch (cls) {
        case CharacterClass::Warrior: return "Warrior";
        case CharacterClass::Ranger:  return "Ranger";
        case CharacterClass::Rogue:   return "Rogue";
    }
    return "?";
}

const char* ToString(Ability ability) {
    switch (ability) {
        case Ability::Str: return "STR";
        case Ability::Dex: return "DEX";
        case Ability::Con: return "CON";
        case Ability::Int: return "INT";
        case Ability::Wis: return "WIS";
        case Ability::Cha: return "CHA";
    }
    return "?";
}

int AbilityModifier(int score) {
    const int d = score - 10;
    return (d >= 0) ? d / 2 : -((-d + 1) / 2);   // floor(d / 2)
}

int AbilityScoreFromDice(const std::vector<int>& dice) {
    if (dice.empty()) return 0;
    int total = 0;
    for (int d : dice) total += d;
    return total - *std::min_element(dice.begin(), dice.end());
}

int RollAbilityScore() {
    return AbilityScoreFromDice(RollDice(4, 6).dice);
}

AbilityScores RollAbilityPool() {
    AbilityScores pool{};
    for (int& score : pool) score = RollAbilityScore();
    return pool;
}

AbilityScores StandardArray() {
    return { 15, 14, 13, 12, 10, 8 };
}

ItemId StartingWeaponId(CharacterClass cls) {
    switch (cls) {
        case CharacterClass::Warrior: return items::Longsword;
        case CharacterClass::Ranger:  return items::Bow;
        case CharacterClass::Rogue:   return items::Dagger;
    }
    return items::Dagger;
}

Character CreateCharacter(CharacterClass cls, const AbilityScores& abilities, const CharacterAppearance& appearance) {
    Character c;
    c.race = Race::Human;
    c.appearance = appearance;
    c.characterClass = cls;
    c.level = 1;
    c.xp = 0;
    c.gold = 35;
    c.abilities = abilities;
    c.AddItem(StartingWeaponId(cls));
    c.AddItem(items::Arrow, 20);
    c.AddItem(items::Torch, 1);
    if (appearance.gender == Gender::Female) {
        c.equipment.body = items::MedievalDress;
        c.equipment.legs = items::MedievalShorts;
        c.equipment.feet = items::MedievalBoots;
    } else {
        c.equipment.body = items::MedievalTunic;
        c.equipment.legs = items::MedievalTrousers;
        c.equipment.feet = items::MaleLeatherBoots;
    }
    // equipment starts empty (all slots kNoItem by default)
    c.vitals.currentHP = c.MaxHP();
    return c;
}

bool Character::CanEquip(ItemId id, EquipSlot slot) const {
    if (id == kNoItem) return true;
    const ItemDef* def = GetItem(id);
    if (!def) return false;

    // Check slot compatibility
    bool slotMatch = false;
    if (def->validSlot == EquipSlot::AnyHand) {
        slotMatch = (slot == EquipSlot::RightHand || slot == EquipSlot::LeftHand);
    } else if (def->validSlot == EquipSlot::Ring) {
        slotMatch = (slot == EquipSlot::Ring1 || slot == EquipSlot::Ring2);
    } else {
        slotMatch = (def->validSlot == slot);
    }
    if (!slotMatch) return false;

    if (slot == EquipSlot::LeftHand && def->category == ItemCategory::Weapon &&
        def->weapon.grip == WeaponGrip::OneHanded) {
        return false;
    }
    if (def->category == ItemCategory::Weapon && def->weapon.grip == WeaponGrip::Bow &&
        slot != EquipSlot::LeftHand) {
        return false;
    }

    // Check two-handed constraints
    if (def->category == ItemCategory::Weapon && (def->weapon.grip == WeaponGrip::TwoHanded || def->weapon.grip == WeaponGrip::Bow)) {
        if (slot == EquipSlot::RightHand && equipment.leftHand != kNoItem) return false;
        if (slot == EquipSlot::LeftHand && equipment.rightHand != kNoItem) return false;
    }

    // Check if we are equipping something in one hand while the other has a two-handed weapon
    if (slot == EquipSlot::LeftHand && equipment.rightHand != kNoItem) {
        const ItemDef* mainWep = GetItem(equipment.rightHand);
        if (mainWep && mainWep->category == ItemCategory::Weapon && 
            (mainWep->weapon.grip == WeaponGrip::TwoHanded || mainWep->weapon.grip == WeaponGrip::Bow)) {
            return false;
        }
    }
    if (slot == EquipSlot::RightHand && equipment.leftHand != kNoItem) {
        const ItemDef* offWep = GetItem(equipment.leftHand);
        if (offWep && offWep->category == ItemCategory::Weapon && 
            (offWep->weapon.grip == WeaponGrip::TwoHanded || offWep->weapon.grip == WeaponGrip::Bow)) {
            return false;
        }
    }

    return true;
}

WeaponDef Character::ActiveWeapon() const {
    const ItemId activeId = equipment.rightHand != kNoItem ? equipment.rightHand : equipment.leftHand;
    WeaponDef w = ResolveWeapon(activeId);
    if (w.isVersatile && equipment.leftHand == kNoItem) {
        w.damage = w.versatileDamage;
        w.grip = WeaponGrip::TwoHanded;
    }
    return w;
}

void Character::AddItem(ItemId id, int count) {
    if (count <= 0) return;
    const ItemDef* def = GetItem(id);
    if (!def) return;
    
    // Fill existing stacks first
    for (auto& stack : inventory) {
        if (stack.id == id && stack.count < def->maxStack) {
            int canAdd = def->maxStack - stack.count;
            if (count <= canAdd) {
                stack.count += count;
                return;
            } else {
                stack.count = def->maxStack;
                count -= canAdd;
            }
        }
    }
    // Add remaining in new stacks
    while (count > 0) {
        int add = std::min(count, def->maxStack);
        inventory.push_back({ id, add });
        count -= add;
    }
}

int Character::CountItem(ItemId id) const {
    int total = 0;
    for (const ItemStack& stack : inventory)
        if (stack.id == id) total += stack.count;
    return total;
}

bool Character::RemoveItem(ItemId id, int count) {
    if (count <= 0 || CountItem(id) < count) return false;
    for (ItemStack& stack : inventory) {
        if (stack.id != id || count <= 0) continue;
        const int take = std::min(stack.count, count);
        stack.count -= take;
        count -= take;
        if (stack.count == 0) stack.id = kNoItem;
    }
    return count == 0;
}

int Character::QuiverArrowCount() const {
    return equipment.quiver.id == items::Arrow ? equipment.quiver.count : 0;
}

bool Character::RemoveQuiverArrow() {
    if (QuiverArrowCount() <= 0) return false;
    if (--equipment.quiver.count == 0) equipment.quiver = ItemStack{ kNoItem, 0 };
    return true;
}

} // namespace core
namespace core {

bool Character::StealthDisadvantage() const {
    const ItemDef* body = GetItem(equipment.body);
    return body && body->stealthDisadvantage;
}

float Character::TotalWeightKg() const {
    float total = 0.0f;
    for (const ItemStack& stack : inventory) {
        const ItemDef* def = GetItem(stack.id);
        if (def) total += def->weightKg * static_cast<float>(stack.count);
    }
    for (ItemId id : {equipment.head, equipment.body, equipment.legs, equipment.feet,
                      equipment.rightHand, equipment.leftHand, equipment.gloves,
                      equipment.cloak, equipment.amulet, equipment.ring1,
                      equipment.ring2, equipment.quiver.id}) {
        const ItemDef* def = GetItem(id);
        if (def) total += def->weightKg;
    }
    return total;
}

} // namespace core
