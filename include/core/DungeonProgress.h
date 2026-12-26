#pragma once

namespace core {

// Progresso permanente di una boss tower a piani.
// Vive in Game (non nello stato), cosi' uscire e rientrare non rigenera
// nemici uccisi o loot gia' preso. Viene salvato nel quick save.
struct DungeonProgress {
    // Identita' della torre nel mondo open world: coordinate della sua
    // regione (l'id si ricava da li') e sua forza.
    int regionX = 0;
    int regionZ = 0;
    int tier = 0;
    // Un bit per nemico, nell'ordine di spawn di DungeonState:
    // 0-2 piano terra, 3-5 piano 2, 6-8 piano 3, 9-10 guardie, 11 Custode.
    unsigned int defeatedMask = 0;
    bool visited = false;       // entrato almeno una volta in questa torre
    bool gateOpen = false;      // saracinesca della sala del Custode (piano 4)
    bool cryptLooted = false;   // bara piano terra: oro + pugnale
    bool ritualLooted = false;  // calderone piano 2: cura
    bool floor3Looted = false;  // bara piano 3: oro
    bool altarLooted = false;   // altare in cima: oro
    bool swordTaken = false;    // spada nella roccia dopo il boss
    bool bossDefeated = false;
    // Torre conquistata e crollata: Custode sconfitto, loot preso e
    // giocatore uscito dalla porta. Da fuori si vede distrutta, non
    // si rientra piu'. Le torri sono secondarie: loot e XP, non la storia.
    bool collapsed = false;
    // Trappole nascoste: un bit per piano (4 piani, posti dal seed).
    unsigned int trapsRevealedMask = 0;
    unsigned int trapsSprungMask = 0;

    bool IsDefeated(int index) const {
        return index >= 0 && index < 32 && (defeatedMask & (1u << index)) != 0;
    }
    void MarkDefeated(int index) {
        if (index >= 0 && index < 32) defeatedMask |= (1u << index);
    }
    // Piani 1-3 ripuliti: la saracinesca in cima si puo' sollevare.
    bool LowerFloorsCleared() const {
        constexpr unsigned int kLower = 0x1FFu; // bit 0..8
        return (defeatedMask & kLower) == kLower;
    }
};

} // namespace core
