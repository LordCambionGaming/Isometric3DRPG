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
                   WeaponGrip grip, const char* model, int price = 0, float weightKg = 0.0f) {
    ItemDef d;
    d.id = id;
    d.key = key;
    d.name = name;
    d.category = ItemCategory::Weapon;
    d.validSlot = EquipSlot::AnyHand;
    d.weapon = WeaponDef{ id, name, damage, range, grip, false, {1,1} };
    d.model = model;
    d.price = price;
    d.weightKg = weightKg;
    d.maxStack = 1;
    return d;
}

// Armatura del corpo D&D: CA base + regola Destrezza della classe.
// magicBonus e' il +N magico sopra la CA base (armatura +1 ecc.).
ItemDef MakeBodyArmor(ItemId id, const char* key, const char* name, int armorClass,
                      ArmorKind kind, int magicBonus, Rarity rarity, int price,
                      float weightKg, bool stealthDisadvantage,
                      unsigned char tintR, unsigned char tintG, unsigned char tintB) {
    ItemDef d;
    d.id = id; d.key = key; d.name = name;
    d.category = ItemCategory::Armor;
    d.validSlot = EquipSlot::Body;
    d.armorBonus = magicBonus;
    d.rarity = rarity;
    d.armorClass = armorClass;
    d.armorKind = kind;
    d.price = price;
    d.weightKg = weightKg;
    d.stealthDisadvantage = stealthDisadvantage;
    d.tintR = tintR; d.tintG = tintG; d.tintB = tintB;
    d.maxStack = 1;
    return d;
}

// Pezzo singolo (elmo, guanti, scudo, mantello, amuleto, anello...):
// bonus piatto alla CA dichiarato in tabella. Nel D&D da tavolo elmo e
// guanti non danno CA da soli: qui e' l'adattamento del gioco, dichiarato.
ItemDef MakePiece(ItemId id, const char* key, const char* name, EquipSlot slot,
                  int armorBonus, Rarity rarity, int price, float weightKg,
                  unsigned char tintR, unsigned char tintG, unsigned char tintB,
                  ArmorKind kind = ArmorKind::None) {
    ItemDef d;
    d.id = id; d.key = key; d.name = name;
    d.category = ItemCategory::Armor;
    d.validSlot = slot;
    d.armorBonus = armorBonus;
    d.rarity = rarity;
    d.armorKind = kind;
    d.price = price;
    d.weightKg = weightKg;
    d.tintR = tintR; d.tintG = tintG; d.tintB = tintB;
    d.maxStack = 1;
    return d;
}

ItemDef MakeVersatileWeapon(ItemId id, const char* key, const char* name, DiceExpr damage, float range,
                            WeaponGrip grip, DiceExpr versDamage, const char* model,
                            int price = 0, float weightKg = 0.0f) {
    ItemDef d = MakeWeapon(id, key, name, damage, range, grip, model, price, weightKg);
    d.weapon.isVersatile = true;
    d.weapon.versatileDamage = versDamage;
    return d;
}

} // namespace

// L'ORDINE delle righe e' quello di items:: in Items.h (l'id e' l'indice).
const std::vector<ItemDef>& AllItems() {
    static const std::vector<ItemDef> table = {
        //         id                 key           name          damage    range  grip                    model
        MakeWeapon(items::Dagger,     "dagger",     "Dagger",     { 1, 4 }, 1.5f,  WeaponGrip::OneHanded,  "models/items/dagger.glb", 8, 0.5f),
        MakeWeapon(items::Shortsword, "shortsword", "Shortsword", { 1, 6 }, 1.5f,  WeaponGrip::OneHanded,  "models/items/shortsword.glb", 18, 1.0f),
        MakeVersatileWeapon(items::Longsword,  "longsword",  "Longsword",  { 1, 8 }, 1.5f,  WeaponGrip::OneHanded, { 1, 10 }, "models/items/longsword.glb", 35, 1.5f),
        MakeWeapon(items::Greatsword, "greatsword", "Greatsword", { 2, 6 }, 1.5f,  WeaponGrip::TwoHanded,  "models/items/greatsword.glb", 90, 3.0f),
        MakeWeapon(items::Greataxe,   "greataxe",   "Greataxe",   { 1, 12 }, 1.5f, WeaponGrip::TwoHanded,  "models/items/greataxe.glb", 70, 3.5f),
        MakeWeapon(items::Bow,        "bow",        "Bow",        { 1, 8 }, 8.0f,  WeaponGrip::Bow,        "models/items/bow.glb", 30, 1.0f),
        MakeWeapon(items::Longbow,    "longbow",    "Longbow",    { 1, 8 }, 12.0f, WeaponGrip::Bow,        "models/items/longbow.glb", 80, 1.0f),
        ItemDef{ items::Arrow, "arrow", "Arrow", ItemCategory::Misc, EquipSlot::Quiver, {}, "models/items/arrow.glb", "", 99 },
        ItemDef{ items::Quiver, "quiver", "Quiver", ItemCategory::Misc, EquipSlot::None, {}, "models/items/quiver.glb", "", 99 },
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
        // Armature del corpo D&D 5e: CA base e regola Destrezza della classe.
        // Prezzi adattati all'economia del gioco (oro iniziale 35): il cuoio
        // si compra subito dal fabbro, le piastre sono un obiettivo lungo.
        MakeBodyArmor(items::LeatherArmor, "leather_armor", "Leather Armor", 11, ArmorKind::Light, 0, Rarity::Common, 25, 5.0f, false, 150, 105, 70),
        MakeBodyArmor(items::Chainmail, "chainmail", "Chainmail", 16, ArmorKind::Heavy, 0, Rarity::Common, 160, 27.5f, true, 165, 170, 180),
        MakeBodyArmor(items::PlateArmor, "plate_armor", "Plate Armor", 18, ArmorKind::Heavy, 0, Rarity::Common, 1200, 32.5f, true, 195, 200, 210),
        // Frammento dello Stronghold: indizio/chiave della storia principale.
        ItemDef{ items::StrongholdFragment, "stronghold_fragment", "Stronghold Fragment", ItemCategory::Misc, EquipSlot::None, {}, "", "", 99 },
        // Leggendari D&D: drop rarissimi dei dungeon, forti e riconoscibili.
        [] { ItemDef d = MakeWeapon(items::Dawnblade, "dawnblade", "Dawnblade, Sword of the First Morning", { 2, 8 }, 1.5f, WeaponGrip::OneHanded, "models/items/longsword.glb");
             d.weapon.magicBonus = 3; d.rarity = Rarity::Legendary; return d; }(),
        MakeBodyArmor(items::AegisOfDusk, "aegis_of_dusk", "Aegis of Dusk", 18, ArmorKind::Heavy, 3, Rarity::Legendary, 0, 32.5f, true, 90, 80, 140),
        [] { ItemDef d = MakeWeapon(items::StarfallBow, "starfall_bow", "Starfall Bow", { 2, 6 }, 12.0f, WeaponGrip::Bow, "models/items/bow.glb");
             d.weapon.magicBonus = 3; d.rarity = Rarity::Legendary; return d; }(),
        // Torcia iniziale: illuminazione portatile nei dungeon e di notte.
        ItemDef{ items::Torch, "torch", "Torch", ItemCategory::Misc, EquipSlot::LeftHand, {}, "models/items/torch.glb", "", 99 },
        // Resto del catalogo armature D&D 5e (CA base, classe, svantaggio
        // Furtivita' e pesi dai manuali; prezzi adattati al gioco).
        MakeBodyArmor(items::PaddedArmor, "padded_armor", "Padded Armor", 11, ArmorKind::Light, 0, Rarity::Common, 12, 4.0f, true, 180, 160, 120),
        MakeBodyArmor(items::StuddedLeather, "studded_leather", "Studded Leather", 12, ArmorKind::Light, 0, Rarity::Common, 90, 6.5f, false, 130, 90, 60),
        MakeBodyArmor(items::HideArmor, "hide_armor", "Hide Armor", 12, ArmorKind::Medium, 0, Rarity::Common, 30, 6.0f, false, 160, 125, 85),
        MakeBodyArmor(items::ScaleMail, "scale_mail", "Scale Mail", 14, ArmorKind::Medium, 0, Rarity::Common, 110, 22.5f, true, 150, 160, 165),
        MakeBodyArmor(items::Breastplate, "breastplate", "Breastplate", 14, ArmorKind::Medium, 0, Rarity::Common, 450, 10.0f, false, 185, 190, 200),
        MakeBodyArmor(items::HalfPlate, "half_plate", "Half Plate", 15, ArmorKind::Medium, 0, Rarity::Common, 800, 20.0f, true, 175, 180, 190),
        MakeBodyArmor(items::RingMail, "ring_mail", "Ring Mail", 14, ArmorKind::Heavy, 0, Rarity::Common, 70, 20.0f, true, 140, 145, 150),
        MakeBodyArmor(items::SplintArmor, "splint_armor", "Splint Armor", 17, ArmorKind::Heavy, 0, Rarity::Common, 400, 30.0f, true, 155, 160, 170),
        // Scudo D&D: +2 CA, mano secondaria (esclude torcia e arco).
        MakePiece(items::Shield, "shield", "Shield", EquipSlot::LeftHand, 2, Rarity::Common, 20, 3.0f, 150, 120, 85, ArmorKind::Shield),
        MakePiece(items::ShieldPlus1, "shield_plus1", "Shield +1", EquipSlot::LeftHand, 3, Rarity::Rare, 0, 3.0f, 170, 175, 185, ArmorKind::Shield),
        MakePiece(items::ShieldPlus2, "shield_plus2", "Shield +2", EquipSlot::LeftHand, 4, Rarity::VeryRare, 0, 3.0f, 205, 190, 130, ArmorKind::Shield),
        // Armature magiche +1 (D&D: non comune/raro/molto raro per tipo).
        MakeBodyArmor(items::LeatherArmorPlus1, "leather_armor_plus1", "Leather Armor +1", 11, ArmorKind::Light, 1, Rarity::Uncommon, 0, 5.0f, false, 170, 120, 75),
        MakeBodyArmor(items::ChainmailPlus1, "chainmail_plus1", "Chainmail +1", 16, ArmorKind::Heavy, 1, Rarity::Rare, 0, 27.5f, true, 185, 190, 205),
        MakeBodyArmor(items::PlateArmorPlus1, "plate_armor_plus1", "Plate Armor +1", 18, ArmorKind::Heavy, 1, Rarity::VeryRare, 0, 32.5f, true, 220, 215, 190),
        // Pezzi singoli: bonus piatto piccolo, adattamento del gioco dichiarato.
        MakePiece(items::IronHelmet, "iron_helmet", "Iron Helmet", EquipSlot::Head, 1, Rarity::Common, 30, 2.0f, 160, 165, 175),
        MakePiece(items::LeatherGloves, "leather_gloves", "Leather Gloves", EquipSlot::Hands, 0, Rarity::Common, 10, 0.5f, 150, 105, 70),
        MakePiece(items::SteelGauntlets, "steel_gauntlets", "Steel Gauntlets", EquipSlot::Hands, 1, Rarity::Uncommon, 90, 1.5f, 175, 180, 190),
        MakePiece(items::ChainLeggings, "chain_leggings", "Chain Leggings", EquipSlot::Legs, 1, Rarity::Common, 60, 5.0f, 160, 165, 175),
        MakePiece(items::PlateGreaves, "plate_greaves", "Plate Greaves", EquipSlot::Legs, 2, Rarity::Uncommon, 220, 7.5f, 195, 200, 210),
        MakePiece(items::ReinforcedBoots, "reinforced_boots", "Reinforced Boots", EquipSlot::Feet, 1, Rarity::Common, 35, 1.5f, 130, 95, 65),
        MakePiece(items::WoolCloak, "wool_cloak", "Wool Cloak", EquipSlot::Cloak, 0, Rarity::Common, 15, 1.0f, 110, 90, 80),
        // Oggetti magici D&D di protezione: +1 CA (mantello e anello dai
        // manuali; l'amuleto e' l'equivalente del gioco, dichiarato).
        MakePiece(items::CloakOfProtection, "cloak_of_protection", "Cloak of Protection", EquipSlot::Cloak, 1, Rarity::Uncommon, 0, 0.5f, 90, 70, 130),
        MakePiece(items::AmuletOfProtection, "amulet_of_protection", "Amulet of Protection", EquipSlot::Amulet, 1, Rarity::Rare, 0, 0.1f, 215, 180, 90),
        MakePiece(items::RingOfProtection, "ring_of_protection", "Ring of Protection", EquipSlot::Ring, 1, Rarity::Rare, 0, 0.05f, 225, 195, 110),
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

bool IsShield(ItemId id) {
    const ItemDef* d = GetItem(id);
    return d && d->armorKind == ArmorKind::Shield;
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
