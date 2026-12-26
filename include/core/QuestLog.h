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

// Storia principale a capitoli, tipo Skyrim, verso lo Stronghold:
// un unico luogo nascosto lontano nel mondo, dal seed. Non sai dov'e':
// missioni, fazioni e cultisti lasciano indizi e frammenti, e solo con
// gli indizi l'ago della bussola comincia a puntare, sempre piu' preciso.
// Con tutti i frammenti il portale dello Stronghold si apre verso il
// mondo infernale (capitolo successivo). Le torri sono secondarie.
enum class StoryStep : std::uint8_t {
    HearTheVillage = 0,   // parla con chi vive nel villaggio di partenza
    FirstDelivery = 1,    // una consegna: la prima voce sullo Stronghold
    GatherClues = 2,      // raccogli frammenti/indizi (consegne, torri, cultisti)
    FindStronghold = 3,   // hai tutti i frammenti: segui l'ago preciso
    OpenPortal = 4,       // sei allo Stronghold: apri il portale
    ChapterOneDone = 5,   // portale aperto: il mondo infernale ti aspetta
};

struct StoryProgress {
    int chapter = 1;
    StoryStep step = StoryStep::HearTheVillage;
    int clues = 0;            // frammenti/indizi raccolti
    bool portalOpen = false;  // portale dello Stronghold aperto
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
