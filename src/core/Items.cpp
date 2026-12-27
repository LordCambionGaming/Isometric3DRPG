#include "core/Items.h"
#include "core/Localization.h"
#include <cstring>

namespace core {

const char* ToString(ItemCategory category) {
    switch (category) {
        case ItemCategory::Weapon:     return "Arma";
        case ItemCategory::Armor:      return "Armatura";
        case ItemCategory::Consumable: return "Consumabile";
        case ItemCategory::Misc:       return "Varie";
    }
    return "?";
}

const char* ToString(WeaponGrip grip) {
    switch (grip) {
        case WeaponGrip::Unarmed:   return "Pugni";
        case WeaponGrip::OneHanded: return "Una mano";
        case WeaponGrip::TwoHanded: return "Due mani";
        case WeaponGrip::Bow:       return "Arco";
    }
    return "?";
}

namespace {

ItemDef MakeWeapon(ItemId id, const char* key, const char* name, DiceExpr damage, float range,
                   WeaponGrip grip, const char* model) {
    ItemDef d;
    d.id = id;
    d.key = key;
    d.name = name;
    d.category = ItemCategory::Weapon;
    d.validSlot = EquipSlot::AnyHand;
    d.weapon = WeaponDef{ id, name, damage, range, grip, false, {1,1} };
    d.model = model;
    return d;
}

ItemDef MakeVersatileWeapon(ItemId id, const char* key, const char* name, DiceExpr damage, float range,
                            WeaponGrip grip, DiceExpr versDamage, const char* model) {
    ItemDef d = MakeWeapon(id, key, name, damage, range, grip, model);
    d.weapon.isVersatile = true;
    d.weapon.versatileDamage = versDamage;
    return d;
}

} // namespace

// L'ORDINE delle righe e' quello di items:: in Items.h (l'id e' l'indice).
const std::vector<ItemDef>& AllItems() {
    static const std::vector<ItemDef> table = {
        //         id                 key           name          damage    range  grip                    model
        MakeWeapon(items::Dagger,     "dagger",     "Dagger",     { 1, 4 }, 1.5f,  WeaponGrip::OneHanded,  "models/items/dagger.glb"),
        MakeWeapon(items::Shortsword, "shortsword", "Shortsword", { 1, 6 }, 1.5f,  WeaponGrip::OneHanded,  "models/items/shortsword.glb"),
        MakeVersatileWeapon(items::Longsword,  "longsword",  "Longsword",  { 1, 8 }, 1.5f,  WeaponGrip::OneHanded, { 1, 10 }, "models/items/longsword.glb"),
        MakeWeapon(items::Greatsword, "greatsword", "Greatsword", { 2, 6 }, 1.5f,  WeaponGrip::TwoHanded,  "models/items/greatsword.glb"),
        MakeWeapon(items::Greataxe,   "greataxe",   "Greataxe",   { 1, 12 }, 1.5f, WeaponGrip::TwoHanded,  "models/items/greataxe.glb"),
        MakeWeapon(items::Bow,        "bow",        "Bow",        { 1, 8 }, 8.0f,  WeaponGrip::Bow,        "models/items/bow.glb"),
        MakeWeapon(items::Longbow,    "longbow",    "Longbow",    { 1, 8 }, 12.0f, WeaponGrip::Bow,        "models/items/longbow.glb"),
        ItemDef{ items::Arrow, "arrow", "Arrow", ItemCategory::Misc, EquipSlot::Quiver, {}, "models/items/arrow.glb", "", 99 },
        ItemDef{ items::Quiver, "quiver", "Quiver", ItemCategory::Misc, EquipSlot::None, {}, "models/items/quiver.glb", "", 1 },
        ItemDef{ items::MedievalDress, "medieval_dress", "Medieval Dress", ItemCategory::Armor, EquipSlot::Body, {}, "models/equipment/female/medieval_outfit_02/female_dress_body_detailed_rigged.glb", "", 1, 1 },
        ItemDef{ items::MedievalShorts, "medieval_shorts", "Linen Shorts", ItemCategory::Armor, EquipSlot::Legs, {}, "models/equipment/female/medieval_outfit_02/female_shorts_under_skirt_detailed_rigged.glb", "", 1, 1 },
        ItemDef{ items::MedievalBoots, "medieval_boots", "Leather Boots", ItemCategory::Armor, EquipSlot::Feet, {}, "models/equipment/female/medieval_outfit_02/female_leather_boots_detailed_rigged.glb", "", 1 },
        ItemDef{ items::MedievalTunic, "medieval_tunic", "Medieval Tunic", ItemCategory::Armor, EquipSlot::Body, {}, "models/equipment/male/medieval_outfit_01/male_tunic_body_rigged.glb", "", 1, 1 },
        ItemDef{ items::MedievalTrousers, "medieval_trousers", "Medieval Trousers", ItemCategory::Armor, EquipSlot::Legs, {}, "models/equipment/male/medieval_outfit_01/male_trousers_legs_rigged.glb", "", 1, 1 },
        ItemDef{ items::MaleLeatherBoots, "male_leather_boots", "Leather Boots", ItemCategory::Armor, EquipSlot::Feet, {}, "models/equipment/male/medieval_outfit_01/male_leather_boots_rigged.glb", "", 1 },
        // Bottino delle galline: si vende alla locanda.
        ItemDef{ items::Egg, "egg", "Egg", ItemCategory::Consumable, EquipSlot::None, {}, "", "", 99 },
        ItemDef{ items::ChickenMeat, "chicken_meat", "Chicken Meat", ItemCategory::Consumable, EquipSlot::None, {}, "", "", 99 },
        ItemDef{ items::Feather, "feather", "Feather", ItemCategory::Misc, EquipSlot::None, {}, "", "", 99 },
        // Armature vere da trovare in giro (torri, loot): cambiano la CA.
        ItemDef{ items::LeatherArmor, "leather_armor", "Leather Armor", ItemCategory::Armor, EquipSlot::Body, {}, "", "", 1, 2, Rarity::Uncommon },
        ItemDef{ items::Chainmail, "chainmail", "Chainmail", ItemCategory::Armor, EquipSlot::Body, {}, "", "", 1, 4, Rarity::Rare },
        ItemDef{ items::PlateArmor, "plate_armor", "Plate Armor", ItemCategory::Armor, EquipSlot::Body, {}, "", "", 1, 6, Rarity::VeryRare },
        // Frammento dello Stronghold: indizio/chiave della storia principale.
        ItemDef{ items::StrongholdFragment, "stronghold_fragment", "Stronghold Fragment", ItemCategory::Misc, EquipSlot::None, {}, "", "", 99 },
        // Leggendari D&D: drop rarissimi dei dungeon, forti e riconoscibili.
        [] { ItemDef d = MakeWeapon(items::Dawnblade, "dawnblade", "Dawnblade, Sword of the First Morning", { 2, 8 }, 1.5f, WeaponGrip::OneHanded, "models/items/longsword.glb");
             d.weapon.magicBonus = 3; d.rarity = Rarity::Legendary; return d; }(),
        ItemDef{ items::AegisOfDusk, "aegis_of_dusk", "Aegis of Dusk", ItemCategory::Armor, EquipSlot::Body, {}, "", "", 1, 9, Rarity::Legendary },
        [] { ItemDef d = MakeWeapon(items::StarfallBow, "starfall_bow", "Starfall Bow", { 2, 6 }, 12.0f, WeaponGrip::Bow, "models/items/bow.glb");
             d.weapon.magicBonus = 3; d.rarity = Rarity::Legendary; return d; }(),
        // Torcia iniziale: illuminazione portatile nei dungeon e di notte.
        ItemDef{ items::Torch, "torch", "Torch", ItemCategory::Misc, EquipSlot::LeftHand, {}, "models/items/torch.glb", "", 1 },
    };
    return table;
}

const ItemDef* GetItem(ItemId id) {
    const std::vector<ItemDef>& t = AllItems();
    if (id < 0 || id >= static_cast<ItemId>(t.size())) return nullptr;
    return &t[static_cast<size_t>(id)];
}

ItemId FindItemId(const char* key) {
    if (!key) return kNoItem;
    for (const ItemDef& d : AllItems()) {
        if (std::strcmp(d.key, key) == 0) return d.id;
    }
    return kNoItem;
}

bool IsWeapon(ItemId id) {
    const ItemDef* d = GetItem(id);
    return d && d->category == ItemCategory::Weapon;
}

WeaponDef UnarmedStrike() {
    WeaponDef w;
    w.id = kNoItem;
    w.name = lang::Get("item.unarmed");
    w.damage = DiceExpr{ 1, 1 };               // 1d1: danno fisso 1 (+ modificatore)
    w.range = 1.5f;
    w.grip = WeaponGrip::Unarmed;
    return w;
}

WeaponDef ResolveWeapon(ItemId id) {
    const ItemDef* d = GetItem(id);
    return (d && d->category == ItemCategory::Weapon) ? d->weapon : UnarmedStrike();
}

} // namespace core
