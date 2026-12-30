# Armature e sistema oggetti completo

Zip da estrarre sopra la root del progetto (sostituisce i file con la stessa
struttura). Base: tua `da0325a` (encounter gia' inclusi nel tuo push, quindi
qui ci sono solo i file di questo round). Nessun commit/push da Muse.
Tentativo in attesa della tua compilazione in Visual Studio e prova in gioco.

## Slot
Testa, corpo, gambe, piedi, mano destra, mano secondaria, faretra (come
prima) + **guanti, mantello, amuleto, anello x2** (nuova fila in basso
nell'inventario). Equipaggi: trascina come sempre **oppure click destro**
sull'oggetto nello zaino (click destro sullo slot = squipaggia).
Nella schermata cassa i nuovi slot non ci sono: prendi tutto e equipaggia
dall'inventario normale.

## Classe Armatura (D&D 5e)
- Armatura del corpo: CA base + Destrezza secondo la classe:
  leggera tutta, media fino a +2, pesante niente.
- Senza armatura vera: 10 + Destrezza (+ bonus dei vestiti, come prima).
- Scudo +2 (mano secondaria), elmo/guanti/gambe/stivali/mantello/amuleto/
  anelli: bonus piatto dichiarato nel tooltip.
- CA totale e peso sempre visibili in inventario; HUD e combattimenti
  (dungeon, encounter, overworld) usano gia' `ArmorClass()`, quindi si
  aggiornano da soli.
- Scudo e torcia si escludono: equipaggiando uno, l'altro torna nello zaino
  con messaggio. Arma a due mani/arco + scudo: bloccato con messaggio.
- Armature con svantaggio a Furtivita' (imbottita, scaglie, mezza, anelli,
  cotta, stecche, piastre): nel dungeon la CD di Furtivita' sale di 5.

## Catalogo (statistiche dai manuali, prezzi adattati al gioco)
Corpo: imbottita 11, cuoio 11, cuoio borchiato 12, pelli 12 (media),
scaglie 14, corazza 14, mezza 15, anelli 14 (pesante), cotta 16,
stecche 17, piastre 18. Magiche: cuoio +1, cotta +1, piastre +1,
Egida del Crepuscolo = piastre +3 leggendaria.
Pezzi: scudo +2/+3/+4, elmo di ferro +1, guanti cuoio +0 / acciaio +1,
gambali maglia +1 / schinieri piastre +2, stivali rinforzati +1,
mantello lana +0 / protezione +1, amuleto protezione +1, anello
protezione +1. Nota onesta: nel D&D da tavolo elmo e guanti da soli non
danno CA; qui il bonus piccolo e' l'adattamento del gioco, dichiarato.
Ogni oggetto: rarita' D&D, prezzo/valore, peso in kg (solo informativo,
nessun limite di carico), nome IT/EN, tooltip con statistiche.

## Dove si trovano
- Fabbro: imbottita 12, cuoio 25, scudo 20, elmo 30, anelli 70,
  borchiato 90 (cuoio e scudo si comprano subito con i 35 iniziali).
- Locandiere: guanti di cuoio 10, mantello di lana 15.
- Torri/dungeon: pool loot allargati per rarita' (non comune, raro,
  molto raro, leggendario come prima).
- Encounter foresta: a volte monete, raramente un pezzo semplice.

## Aspetto
Niente modelli nuovi inventati: le armature senza modello vero riusano
l'outfit del tuo sesso tinto del colore dell'armatura (cuoio marrone,
cotta grigia, piastre chiare, Egida viola). Scudo in mano = placeholder
piatto a forma di scudo finche' non c'e' un modello vero; elmo/mantello/
anello hanno icone placeholder riconoscibili. Guanti/mantello/amuleto/
anelli non si vedono sul corpo per ora.

## Save
Versione 8: slot nuovi salvati. Save vecchi (anche .json) caricano con
slot nuovi vuoti ed equipaggiamento esistente intatto; .ws invariato.

## Costanti da tarare
Tutto in `src/core/Items.cpp` (una riga per oggetto: CA, classe, bonus,
rarita', prezzo, peso, tinta) e offerte in
`src/states/VillageInteractionState.cpp` (`kSmithOffers`, `kInnOffers`).
Formula CA in `include/core/Character.h` (`ArmorClass()`).

## Checklist prova
1. Compila in Visual Studio.
2. Nuova partita: fabbro, compra cuoio (25) o scudo (20), equipaggia con
   click destro, controlla CA in inventario e HUD.
3. Torcia in mano secondaria + equipaggia scudo: torcia torna nello zaino
   con messaggio. Spadone + scudo: bloccato con messaggio.
4. Armatura media/pesante: tooltip e CA con la tua Destrezza.
5. Salva, ricarica: equipaggiamento e nuovi slot restano. Carica un save
   vecchio: parte con slot nuovi vuoti.
6. Torre: loot con pezzi nuovi; dungeon con cotta/piastre: Furtivita'
   piu' difficile (+5 CD, messaggio nel log).

Limiti dichiarati: header raylib veri assenti sulla macchina di Muse,
niente compilazione completa qui; test logico CA/conflitti compilato ed
eseguito sul nucleo (Items/Character/Dice), lang IT/EN 581/581.
