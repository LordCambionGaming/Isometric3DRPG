#pragma once
#include <raylib.h>
#include <array>
#include <cstdint>
#include <memory>

class AssetManager;
class CapeCloth;

// Tipo di nemico umanoide: decide pelle, capelli, vesti e arma.
enum class MonsterKind { Skeleton, Cultist, Guard, Boss, Bandit, Villager, BlackKnight };

// Aspetto dei nemici umanoidi: personaggi medievali veri, costruiti
// solo con gli asset gia' nel gioco, come il player:
//   * base human maschio/femmina (characters/bases/),
//   * capelli veri (hair_male_*/hair_female_*),
//   * outfit riggati veri (tunica/abito, pantaloni/shorts, stivali);
//     i cultisti vestono la veste lunga con cappuccio modellata per
//     loro (equipment/cultist/cultist_robe_*_rigged.glb),
//   * arma vera in mano (items/dagger.glb o longsword.glb), agganciata
//     all'osso della mano come fa Player::RenderHeldItems.
// Niente accessori procedurali attaccati addosso: la differenza tra
// i tipi sta in tinta dei materiali veri dell'outfit, capelli, pelle
// e arma. Le clip Idle/Walk/Attack1H/Hurt sono quelle delle basi.
// Eccezione: il Custode (MonsterKind::Boss) usa il modello boss
// dedicato models/boss/custode_boss.glb, alto circa 3,2 m e
// fluttuante, con la sua sola clip Idle in loop; se il file manca
// ricade sul Custode umanoide.
//
// I modelli sono condivisi e in cache nell'AssetManager (anche col
// player): la posa skinnata vive nei buffer del modello, quindi qui
// si applica la posa del singolo nemico e lo si disegna subito, uno
// alla volta. I colori dei materiali si salvano e si ripristinano a
// ogni disegno, cosi' non si ritinteggia il player. Dopo aver
// disegnato i nemici, Game richiama Player::RefreshPose() per
// rimettere la posa del player sul modello condiviso.
class HumanoidVisual {
public:
    // Carica base, capelli, outfit e arma per il tipo dato.
    // seed rende deterministici sesso, capelli e piccole variazioni.
    void Setup(AssetManager& assets, const Shader* lightingShader,
               MonsterKind kind, std::uint32_t seed);
    // Abitante del villaggio: stesso modello del player, pelle e
    // colore del lavoro decisi dal villaggio, niente arma in mano.
    void SetupVillager(AssetManager& assets, const Shader* lightingShader,
                       std::uint32_t seed, Color skin, Color clothing);
    bool IsFemale() const { return m_female; }
    bool Ready() const { return m_body != nullptr; }

    // Avanza l'animazione: Walk se si sta muovendo (fase legata alla
    // distanza percorsa, niente piedi che slittano), Idle da fermo.
    // Attack e Hurt partono con PlayAttack/PlayHurt e poi tornano a
    // Idle/Walk da soli.
    void Update(float deltaTime, bool moving, float movedDistance);
    void PlayAttack();
    void PlayHurt();

    // Disegna a posizione e orientamento dati. scaleMul 1 = alto come
    // il player (1.8 m), il Custode sta sopra.
    void Render(Vector3 position, float facingDegrees, float scaleMul) const;

private:
    enum class AnimState { Idle, Walk, Attack, Hurt };
    void RenderBlackKnight(Vector3 position, float facingDegrees, float scale) const;
    // Mantello del cavaliere nero: uno stato per nemico.
    std::shared_ptr<CapeCloth> m_cape;
    mutable double m_capeTime = -1.0;

    Model* m_body = nullptr;
    Model* m_hair = nullptr;
    std::array<Model*, 3> m_equipment{}; // corpo, gambe, piedi
    Model* m_weapon = nullptr;           // pugnale o spada lunga veri
    ModelAnimation* m_anims = nullptr;
    int m_animCount = 0;
    int m_clipIdle = -1;
    int m_clipWalk = -1;
    int m_clipAttack = -1;
    int m_clipHurt = -1;
    float m_modelHeight = 1.8f; // altezza grezza del modello, per la scala
    float m_heightMul = 1.0f;   // piccola variazione di statura dal seed

    MonsterKind m_kind = MonsterKind::Skeleton;
    bool m_female = false;
    // Osso della mano destra (palmo), dove si aggancia l'arma:
    // stessa scelta del player (RightHandMiddle1, fallback RightHand).
    int m_boneHandR = -1;

    // Tinte dei materiali veri. Outfit maschile: MaleShirt_Fabric,
    // MaleShirt_Belt, MaleShirt_Metal, MaleTrousers_Fabric,
    // MaleShoes_Leather. Femminile: gothic_fabric, gothic_corset,
    // gothic_lace, gothic_silver, shorts, leather, sole.
    Color m_skin{ 222, 176, 138, 255 };
    Color m_hairColor{ 52, 40, 32, 255 };
    Color m_iris{ 84, 64, 44, 255 };
    Color m_cloth{ 110, 100, 88, 255 };     // tunica / abito
    Color m_clothDark{ 74, 56, 40, 255 };   // cintura / corsetto
    Color m_trim{ 140, 128, 110, 255 };     // pizzo (solo abito femminile)
    Color m_metal{ 158, 162, 168, 255 };    // metallo / argento outfit
    Color m_legs{ 88, 80, 70, 255 };        // pantaloni / shorts
    Color m_boots{ 76, 56, 40, 255 };       // stivali in cuoio

    AnimState m_state = AnimState::Idle;
    float m_phase = 0.0f; // 0..1 dentro la clip corrente
};
