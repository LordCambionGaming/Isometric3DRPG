#pragma once

// Il seed del mondo, in un posto solo.
//
// Idea semplice: il giocatore scrive un testo (un numero o una parola).
// Da quel testo ricaviamo un numero a 32 bit, e da quel numero ogni sistema
// di generazione (terreno, biomi, villaggi, strade...) ricava il suo
// sotto-seed personale. Cosi' domani, se aggiungi un sistema nuovo, gli dai
// un sotto-seed suo e gli altri sistemi non si spostano di un millimetro.
//
// Regola d'oro per non rompere i vecchi salvataggi: il seed storico
// (kLegacySeed, quello che prima era scritto a mano nel codice) deve dare
// esattamente il mondo di prima. Per questo SubSeed() con il seed storico
// restituisce il seed storico stesso, senza mescolarlo.

#include <chrono>
#include <cstdint>
#include <random>
#include <string>

namespace worldseed {

// Il seed usato da sempre, prima che il giocatore potesse sceglierlo.
// I vecchi salvataggi (senza seed nel file) ripartono da questo mondo.
inline constexpr std::uint32_t kLegacySeed = 12345u;

// I sistemi che generano il mondo. Per aggiungerne uno nuovo domani:
// aggiungi una voce qui in fondo (mai in mezzo: cambieresti i sotto-seed
// dei sistemi dopo di lui) e chiedi SubSeed(seed, System::NuovoSistema).
enum class System : std::uint32_t {
    Terrain = 1,
    Biomes = 2,
    Villages = 3,
    Roads = 4,
    Vegetation = 5,
    Rocks = 6,
    Towers = 7,   // posizioni delle torri dungeon nel mondo
    Dungeon = 8,  // interno delle cripte (layout e spawn per torre)
};

// Mescola bene un numero: piccoli cambiamenti in ingresso danno
// cambiamenti grandi in uscita. E' la solita funzione di splitmix32.
inline std::uint32_t Mix(std::uint32_t x) {
    x += 0x9E3779B9u;
    x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
    x = (x ^ (x >> 13)) * 0xC2B2AE35u;
    return x ^ (x >> 16);
}

// Il sotto-seed di un sistema. Stesso seed del mondo = stessi sotto-seed,
// sempre, su qualsiasi computer: qui non c'e' niente di casuale.
inline std::uint32_t SubSeed(std::uint32_t worldSeed, System system) {
    if (worldSeed == kLegacySeed) return kLegacySeed; // mondo storico intatto
    return Mix(worldSeed ^ (static_cast<std::uint32_t>(system) * 0x9E3779B9u));
}

// Come SubSeed, ma vale 0 per il seed storico. Serve ai pezzi di generazione
// che prima non avevano nessun seed (rocce, raggio asciutto dei villaggi):
// con 0 si comportano come prima, con gli altri seed cambiano col mondo.
inline std::uint32_t SeedSalt(std::uint32_t worldSeed, System system) {
    if (worldSeed == kLegacySeed) return 0u;
    return SubSeed(worldSeed, system);
}

// Un seed nuovo di zecca, quando il giocatore non ne scrive uno.
// Questo si' che e' casuale: serve solo a proporre un mondo diverso
// ogni volta, poi il numero scelto viene salvato nella partita.
inline std::uint32_t RandomValue() {
    std::random_device device;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::uint32_t value = Mix(device() ^ static_cast<std::uint32_t>(now) ^
                              static_cast<std::uint32_t>(now >> 32));
    if (value == 0u) value = 1u;
    return value;
}

inline std::string RandomText() {
    return std::to_string(RandomValue());
}

// Quello che il giocatore ha scritto, ripulito e tradotto in numero.
struct ParsedSeed {
    std::string text;        // il testo da mostrare e salvare
    std::uint32_t value = 0; // il numero che genera davvero il mondo
};

// Traduce il testo del giocatore:
// - vuoto (o solo spazi)  -> seed casuale nuovo
// - un numero (anche negativo, anche enorme) -> quel numero, ripiegato a 32 bit
// - una parola qualsiasi  -> hash FNV-1a della parola: stessa parola,
//   stesso mondo, per sempre. Se vuoi cambiare come le parole diventano
//   numeri, e' qui che devi toccare (ma poi le vecchie parole daranno
//   mondi diversi: fallo solo se lo vuoi davvero).
inline ParsedSeed Parse(const std::string& rawText) {
    const std::size_t first = rawText.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        const std::uint32_t value = RandomValue();
        return { std::to_string(value), value };
    }
    const std::size_t last = rawText.find_last_not_of(" \t\r\n");
    const std::string text = rawText.substr(first, last - first + 1);

    // E' un numero? Un eventuale segno, poi solo cifre.
    std::size_t i = (text[0] == '-' || text[0] == '+') ? 1 : 0;
    bool isNumber = i < text.size();
    for (; isNumber && i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') isNumber = false;
    }
    if (isNumber) {
        // Accumulo a 64 bit con ripiegamento: anche un numero lunghissimo
        // resta stabile e non esplode.
        std::uint64_t acc = 0;
        for (std::size_t j = (text[0] == '-' || text[0] == '+') ? 1 : 0; j < text.size(); ++j) {
            acc = acc * 10u + static_cast<std::uint64_t>(text[j] - '0');
            acc &= 0xFFFFFFFFull;
        }
        std::uint32_t value = static_cast<std::uint32_t>(acc);
        if (text[0] == '-') value = static_cast<std::uint32_t>(0u - value);
        return { text, value };
    }

    // E' una parola: FNV-1a a 32 bit, semplice e stabile ovunque.
    std::uint32_t hash = 2166136261u;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 16777619u;
    }
    return { text, hash };
}

} // namespace worldseed
