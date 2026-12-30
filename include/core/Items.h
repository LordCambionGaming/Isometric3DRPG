#pragma once
#include <string>
#include <vector>
#include "core/Dice.h"

// Catalogo degli oggetti del gioco: UNA tabella, fuori da Character e da Mob.
// Character e Mob conservano solo ItemId (e quantita'); nome, dadi, portata, impugnatura, modello 3D e icona
// si leggono sempre da qui. Aggiungere un oggetto = una riga in Items.cpp (e una voce in items:: qui sotto).

namespace core {

using ItemId = int;
constexpr ItemId kNoItem = -1;

enum class ItemCategory { Weapon, Armor, Consumable, Misc };

// Rarita' degli oggetti magici D&D 5e, come nei manuali: comune,
// non comune, raro, molto raro, leggendario. I dungeon sono il posto
// dove si trovano quelli forti; il leggendario e' rarissimo ma possibile.
enum class Rarity { Common, Uncommon, Rare, VeryRare, Legendary };

enum class EquipSlot { None, Head, Body, Legs, Feet, RightHand, LeftHand, Quiver, AnyHand,
                       Hands, Cloak, Amulet, Ring, Ring1, Ring2 };

// Classe dell'armatura del corpo (D&D 5e): decide quanta Destrezza conta.
//   Light  -> CA base + tutta la Destrezza
//   Medium -> CA base + Destrezza fino a +2
//   Heavy  -> CA base, niente Destrezza
//   Shield -> scudo in mano secondaria, bonus piatto alla CA
//   None   -> vestiti e pezzi singoli: bonus piatto (armorBonus)
enum class ArmorKind { None, Light, Medium, Heavy, Shield };


// Come si impugna un'arma: decide l'animazione d'attacco.
//   Unarmed   -> Attack      (pugni, nessuna arma)
//   OneHanded -> Attack1H    (mano destra)
//   TwoHanded -> Attack2H    (due mani sull'impugnatura)
//   Bow       -> Bow         (arco nella mano sinistra, corda nella destra)
enum class WeaponGrip { Unarmed, OneHanded, TwoHanded, Bow };

const char* ToString(ItemCategory category);
const char* ToString(WeaponGrip grip);          // "Pugni", "Una mano", "Due mani", "Arco"

// Un'arma "risolta": quello che serve in combattimento. Si ottiene con ResolveWeapon(id) / Character::ActiveWeapon().
struct WeaponDef {
    ItemId id = kNoItem;                         // kNoItem per i pugni
    std::string name; // proprietario: puo contenere il nome tradotto
    DiceExpr damage{ 1, 8 };                     // Default: 1d8
    float range = 1.5f;                          // Portata in metri (1.5m = mischia, 8m = distanza)
    WeaponGrip grip = WeaponGrip::OneHanded;
    bool isVersatile = false;
    DiceExpr versatileDamage{ 1, 10 };
    int magicBonus = 0; // +N a colpire e danno (armi magiche D&D)
};

struct ItemDef {
    ItemId id = kNoItem;                         // = indice nella tabella (vedi items::)
    const char* key = "";                        // chiave stabile, per salvataggi e script ("longsword")
    const char* name = "";                       // nome mostrato
    ItemCategory category = ItemCategory::Misc;
    EquipSlot validSlot = EquipSlot::None;
    WeaponDef weapon{};                          // valido solo se category == Weapon
    const char* model = "";                      // asset .glb sotto assets/ ("" finche' non esiste)
    const char* icon = "";                       // immagine dell'inventario ("" finche' non esiste)
    int maxStack = 1;                            // massima quantita' impilabile in uno slot (99 oggetti/risorse, 1 armi/armature/vestiario)
    int armorBonus = 0;                          // bonus piatto alla CA (pezzi, scudo, +N magico)
    Rarity rarity = Rarity::Common;
    int armorClass = 0;                          // CA base D&D, solo armature del corpo (0 = non lo e')
    ArmorKind armorKind = ArmorKind::None;
    int price = 0;                               // prezzo/valore in monete d'oro (0 = non in vendita)
    float weightKg = 0.0f;                       // peso in kg (manuali D&D in libbre, convertito)
    bool stealthDisadvantage = false;            // svantaggio a Furtivita' (D&D: CD +5 nel gioco)
    unsigned char tintR = 0, tintG = 0, tintB = 0; // tinta del modello outfit finche' manca il modello vero (0,0,0 = nessuna)
};

// Una riga della lista oggetti di chi li possiede (Character, Mob, bauli...).
struct ItemStack {
    ItemId id = kNoItem;
    int count = 1;
};

// Id degli oggetti: l'ordine DEVE coincidere con la tabella in Items.cpp.
namespace items {
enum : ItemId { Dagger, Shortsword, Longsword, Greatsword, Greataxe, Bow, Longbow, Arrow, Quiver, MedievalDress, MedievalShorts, MedievalBoots, MedievalTunic, MedievalTrousers, MaleLeatherBoots, Egg, ChickenMeat, Feather, LeatherArmor, Chainmail, PlateArmor, StrongholdFragment, Dawnblade, AegisOfDusk, StarfallBow, Torch,
    // Armature del corpo D&D (append in fondo: gli id vecchi non cambiano, i save restano validi)
    PaddedArmor, StuddedLeather, HideArmor, ScaleMail, Breastplate, HalfPlate, RingMail, SplintArmor,
    Shield, ShieldPlus1, ShieldPlus2,
    LeatherArmorPlus1, ChainmailPlus1, PlateArmorPlus1,
    IronHelmet, LeatherGloves, SteelGauntlets, ChainLeggings, PlateGreaves, ReinforcedBoots,
    WoolCloak, CloakOfProtection, AmuletOfProtection, RingOfProtection,
    Count };
}

const std::vector<ItemDef>& AllItems();
const ItemDef* GetItem(ItemId id);               // nullptr se l'id non esiste
ItemId FindItemId(const char* key);              // kNoItem se la chiave non esiste
bool IsWeapon(ItemId id);
bool IsShield(ItemId id);                        // scudo: mano secondaria, esclude torcia/arco

WeaponDef UnarmedStrike();                       // pugni: 1 di danno fisso, mischia
WeaponDef ResolveWeapon(ItemId id);              // pugni se id non e' un'arma

} // namespace core
