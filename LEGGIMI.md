# LEGGIMI - Consegna Isometric3DRPG

## Cosa e' incluso

1. **Sistema di mascheramento regioni del corpo (Compito 1)**
   - [BodyRegionMask.h](include/rendering/BodyRegionMask.h)
   - [BodyRegionMask.cpp](src/rendering/BodyRegionMask.cpp)
   - Classifica ogni triangolo della mesh del corpo umanoide in base all'osso Mixamo (57 ossa) dominante nei vertici (`Head`, `Torso`, `UpperArmL/R`, `ForearmL/R`, `HandL/R`, `ThighL/R`, `ShinL/R`, `FootL/R`).
   - Calcola la maschera da nascondere con `ComputeHiddenBodyMask(...)` in base agli slot equipaggiati (`Head`, `Body`, `Legs`, `Feet`, `Hands`, `Cloak`). Il mantello non nasconde nessuna parte del corpo.
   - Aggiorna l'index buffer GPU (`mesh.vboId[6]`) solo quando cambia la maschera, senza richiedere modifiche agli shader `lighting.fs`, outline o ombre.
   - Un triangolo viene scartato solo se *tutte* le regioni che tocca sono coperte, cosi' si evitano buchi ai bordi tra pezzi.

2. **Mantelli fazione con fisica Verlet (Compito 3)**
   - [FactionCape.h](include/rendering/FactionCape.h)
   - [FactionCape.cpp](src/rendering/FactionCape.cpp)
   - Usa la stessa simulazione `CapeCloth` del Cavaliere Nero (`src/physics/ClothPhysics.h`).
   - Colori fazione allineati a `CharacterCreationState.cpp` e `Village.cpp`:
     - `0` Alba Cremisi: `(176, 36, 34)`
     - `1` Marea Lunare: `(20, 128, 130)`
     - `2` Eclisse Dorata: `(108, 52, 148)`
   - Ancoraggio rialzato sopra le spalle (`mixamorig:Spine2`), due fermagli dorati sul petto e capsule di collisione su torso, braccia e gambe.

3. **Verifica asset armature (Compito 2)**
   - `NON_APPROVATI/armature/platearmor-maschio.glb`: 10 mesh, 6 materiali, scheletro Mixamo 57 ossa.
   - `NON_APPROVATI/armature/armatura-femminile.glb`: 21 mesh, 2 materiali, scheletro Mixamo 57 ossa.

## Cosa manca e difetti onesti

- **Blender non disponibile in questo ambiente**: non e' stato possibile ripesare o riesportare direttamente i file `.glb` delle armature uomo/donna in `NON_APPROVATI/`.
- **Compilazione CMake/Visual Studio e anteprime/GIF**: `cmake` non e' nel `PATH` di questa sessione e non sono state generate GIF animate di anteprima. I file sorgente nuovi sono aggiunti in `src/rendering/` e vengono inclusi automaticamente dal `file(GLOB_RECURSE ...)` in `CMakeLists.txt`.
- **Collegamento finale in `Player.cpp`**: `BodyRegionFilter` e `FactionCape` sono pronti e autocontenuti; vanno richiamati in `Player` al cambio equipaggiamento (`Apply`) e nel `Render` (`UpdateAndDraw`).

## Note di progetto

- Non sono stati toccati scale dungeon, dice del player, outline gialla o sistema encounter.
- Nessun commit o push effettuato.
