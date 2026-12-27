#pragma once

#include <cstdint>

namespace core {

enum class QuestStatus : std::uint8_t {
    NotStarted,
    Accepted,
    Completed
};

// Tipo di missione. Delivery e' quella giocabile ora: portare un
// carico da un villaggio della propria fazione a un altro villaggio.
// Raid e' predisposta per le missioni contro i villaggi nemici
// (le fazioni si odiano): quando i villaggi nemici saranno veri,
// la stessa struttura reggera' obiettivo e ricompensa.
enum class QuestKind : std::uint8_t {
    Delivery,
    Raid
};

// Missione attiva: una alla volta, cosi' la bussola ha un solo ago
// quest da seguire. Destinazione e ricompensa si decidono quando la
// accetti e restano nel salvataggio.
struct ActiveQuest {
    bool active = false;
    QuestKind kind = QuestKind::Delivery;
    int cargoKind = 0;        // indice del carico (lettera, viveri...)
    float originX = 0.0f;     // villaggio che ti ha dato la missione
    float originZ = 0.0f;
    float destX = 0.0f;       // villaggio di arrivo: li' punta la bussola
    float destZ = 0.0f;
    int rewardGold = 0;
    int rewardXp = 0;
    int serial = 0;           // quante missioni hai gia' fatto: cambia il carico
};

// Le tre fazioni di Dusk. Ognuna accusa le altre due di stregoneria:
// "ci avete rubato il sole". Di giorno resta solo il crepuscolo.
enum class Faction : std::int8_t {
    CrimsonDawn = 0,  // Alba Cremisi
    LunarTide = 1,    // Marea Lunare
    GoldenEclipse = 2 // Eclisse Dorata
};
constexpr int kFactionCount = 3;

// Storia principale: le fazioni si accusano a vicenda, ma la verita'
// la sanno gli elfi della Foresta di Lirien. Il vero colpevole e' il
// Culto del Vespro Eterno, chiuso nello Stronghold: sconfiggerlo
// restituisce a Dusk il ciclo giorno/notte normale.
// I vecchi "frammenti" sono ora sigilli elfici: prove e indizi che
// rendono l'ago della bussola verso la foresta sempre piu' preciso.
enum class StoryStep : std::uint8_t {
    HearTheVillage = 0,   // ascolta le accuse nel villaggio di partenza
    FirstDelivery = 1,    // aiuta la tua fazione: prima voce sugli elfi
    GatherClues = 2,      // raccogli sigilli elfici (quest fazione, torri)
    FindElvenForest = 3,  // segui l'ago: la Foresta di Lirien e' vicina
    FindStronghold = 4,   // gli elfi hanno parlato: raggiungi lo Stronghold
    DefeatTheCult = 5,    // entra nello Stronghold e sconfiggi il culto
    DawnRestored = 6,     // sole tornato: mondo libero, ciclo normale
};

struct StoryProgress {
    int chapter = 1;
    StoryStep step = StoryStep::HearTheVillage;
    int clues = 0;            // sigilli elfici raccolti (0..4)
    bool portalOpen = false;  // cancello dello Stronghold aperto dagli elfi
    int playerFaction = -1;   // fazione del player (-1: da assegnare)
    bool elvesMet = false;    // rivelazione degli elfi ascoltata
    bool cultDefeated = false;
    bool sunRestored = false; // finale: giorno/notte normale
    bool endingSeen = false;  // schermata finale gia' mostrata
};

struct QuestLog {
    StoryProgress story;
    // Vecchia missione della lettera: resta per i salvataggi vecchi,
    // le missioni nuove sono quelle qui sotto.
    QuestStatus villageLetter = QuestStatus::NotStarted;
    ActiveQuest current;
    int completedCount = 0;
};

}
