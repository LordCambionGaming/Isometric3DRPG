#pragma once
#include <raylib.h>
#include <memory>

class CapeCloth;

// Mantello fazione simulato con la stessa fisica Verlet (CapeCloth)
// del Cavaliere Nero: appoggiato sopra le spalle, con due fermagli
// dorati sul petto e capsule di collisione su torso, braccia e gambe.
class FactionCape {
public:
    FactionCape();
    ~FactionCape();

    // faction: 0 = Alba Cremisi, 1 = Marea Lunare, 2 = Eclisse Dorata
    void SetFaction(int faction);
    int Faction() const { return m_faction; }
    Color PrimaryColor() const;

    // Aggiorna la simulazione e disegna il mantello + i fermagli sul petto.
    // body: modello umanoide con scheletro Mixamo 57 ossa gia' in posa.
    // pose: array di Transform della posa corrente (anim.framePoses[frame] o body.bindPose).
    void UpdateAndDraw(const Model& body, const Transform* pose,
                       Vector3 position, float facingDegrees, float scale,
                       const Shader* lightingShader = nullptr);

private:
    int FindBone(const Model& body, const char* name) const;

    std::unique_ptr<CapeCloth> m_cloth;
    int m_faction = 0;
    double m_lastTime = -1.0;
};
