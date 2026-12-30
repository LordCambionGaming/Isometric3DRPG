# Rovi del Vespro procedurali — specifica

Idea di lordcambion: la base resta attorcigliata al braccio e ruota sempre
sullo stesso asse; il rovo non ha lunghezza fissa, cresce pezzo per pezzo
finché la punta arriva al player, a qualunque distanza (entro la portata).

## Il pezzo — mesh esatta di lordcambion

`rovo-segmento.glb` — **porzione tagliata dal modello `hermit_purple.glb`
di lordcambion, non ricreata e non ispessita**: è il fusto dritto spinoso
del suo modello (nella sorgente, tratto x da −0,05 a +0,05), tagliato con
due piani, con la sua texture originale. Uniche trasformazioni: scala
**uniforme ×3** (forma invariata), rotazione e traslazione.

- Origine a un capo del segmento (la base), non al centro.
- **Asse lungo: +Z nel GLB** (da z=0 a z=0,30): per puntarlo si ruota
  +Z verso la direzione voluta.
- Lunghezza **0,30 m**, spessore fusto circa 0,02 m, spine fino a circa
  0,09 m di ingombro trasversale.
- 48 triangoli, materiale e texture originali del modello. Si carica una
  volta sola e si disegna N volte con matrici diverse (`DrawModel` con
  transform, o `DrawMesh` instanziato): nessun costo di caricamento per
  segmento. Ruotando ogni pezzo intorno al proprio asse le spine non si
  ripetono tutte uguali.
- La base attorcigliata in gif è l'altro capo esatto del suo modello
  (il ciuffo aggrovigliato, stessa scala ×3), appoggiato sull'avambraccio
  e fatto ruotare intorno all'asse del braccio.

## Parametri regolabili

```cpp
constexpr float kSegmentLength   = 0.30f;  // metri per pezzo
constexpr float kGrowSpeed       = 9.0f;   // metri al secondo di crescita
constexpr float kRetractSpeed    = 12.0f;  // metri al secondo di ritiro
constexpr float kWaveAmplitude   = 0.12f;  // metri, alla punta
constexpr float kWaveSpeed       = 7.0f;   // radianti al secondo
constexpr float kWaveCascade     = 0.85f;  // sfasamento tra segmenti
constexpr int   kMaxRangeTiles   = 6;      // portata massima in caselle
constexpr float kTileSize        = 1.0f;   // metri per casella (adattare)
constexpr float kBaseSpin        = 2.2f;   // rotazione base, rad/s
```

## Come si genera, ogni frame

Stato dell'arma: `grown` (metri attualmente fuori), bersaglio (posizione
del player al momento del colpo), fase `Idle / Crescita / Trattenuta / Ritiro`.

1. **Base attorcigliata (sempre, anche a riposo).** Il ciuffo esatto del
   modello sta avvolto sull'avambraccio e ruota sempre sullo stesso asse
   del braccio (`kBaseSpin`), come chiesto: si prende la matrice
   dell'osso avambraccio/mano del nemico e si ruota il pezzo intorno a
   quell'asse.
2. **Crescita pezzo per pezzo.** All'attacco si fissa il punto di arrivo
   (petto del player). La distanza mano→player decide quanti pezzi servono:
   `N = ceil(distanza / kSegmentLength)`, mai oltre `kMaxRangeTiles`
   caselle: se il player è più lontano, l'arma non parte (o arriva corta,
   a scelta di design). `grown` avanza a `kGrowSpeed`; ogni frame si
   disegnano `floor(grown / kSegmentLength) + 1` pezzi: quelli interi a
   scala piena, l'ultimo scalato in lunghezza per la frazione rimanente,
   così la punta avanza fluida e un nuovo pezzo "nasce" ogni 0,30 m.
3. **Onda in cascata.** La posizione del pezzo `i` lungo la linea
   mano→bersaglio è spostata di lato:
   `offset = sin(tempo*kWaveSpeed - i*kWaveCascade) * ampiezza(i)` su un
   asse perpendicolare e `cos(...) * ampiezza(i) * 0,7` sull'altro, con
   `ampiezza(i) = kWaveAmplitude * (i/(N-1))^1.5`: zero alla mano,
   massima alla punta. Ogni pezzo è orientato verso la posizione del
   pezzo successivo (quaternion da +Z alla direzione) e ruotato intorno
   al proprio asse (`i * 0,9 + tempo * 1,5`) così le spine girano.
   Stesso principio onda dei banner, niente particelle.
4. **Arrivo e trattenuta.** Quando `grown` raggiunge la distanza, punta
   al player: tiro per colpire del nemico contro CA; se colpisce, danno
   1d8 perforante + 1d4 veleno e il giocatore lancia lui il salvezza
   Forza CD 13 sulla board: fallisce = trattenuto (niente passi il turno
   dopo, si libera con azione e nuovo tiro suo), riesce = solo danno.
   Mentre trattiene, i pezzi restano tesi e continuano a ondulare piano;
   se il player si sposta, il punto di arrivo segue il player e N si
   ricalcola: il rovo si allunga o si accorcia da solo.
5. **Ritiro.** `grown` scende a `kRetractSpeed`, i pezzi spariscono uno
   alla volta dalla punta e la base attorcigliata resta sul braccio.
   Cooldown arma 2 turni; in mischia il nemico usa gli artigli 1d6.

## Note

- Un solo modello caricato, N disegni: a portata piena (6 caselle) sono
  circa 20 pezzi da 48 triangoli, costo trascurabile.
- La punta può usare lo stesso pezzo scalato più sottile, o un pezzo
  terminale dedicato se si vuole la punta appuntita.
- In dungeon e incontri valgono le regole solite: caselle, outline gialla,
  pulsante Attacca, dadi lanciati dal giocatore.
