#include "rendering/HumanoidVisual.h"

#include "assets/AssetManager.h"
#include "../physics/ClothPhysics.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <raymath.h>
#include <rlgl.h>

namespace {

// Indici materiale raylib (offset +1 rispetto al GLTF: 0 = default).
// Corpo: 1 areola, 2 pelle, 3 sopracciglia, 4 sclera, 5 iride,
// 6 pupilla, 7 riflesso, 8 capezzolo. Capelli, outfit e arma:
// materiali in ordine di file a partire da 1 (nomi verificati nei
// GLB: MaleShirt_Fabric/Belt/Metal, gothic_fabric/corset/lace/
// silver, MaleTrousers_Fabric, shorts, MaleShoes_Leather, leather/
// sole).
constexpr int kMatSkin = 2;
constexpr int kMatBrows = 3;
constexpr int kMatSclera = 4;
constexpr int kMatIris = 5;
constexpr int kMatPupil = 6;
constexpr int kMatGlint = 7;

void ApplyLighting(Model* model, const Shader* shader) {
    if (!model || !shader) return;
    for (int i = 0; i < model->materialCount; ++i)
        model->materials[i].shader = *shader;
}

int FindClip(ModelAnimation* anims, int count, const Model& body,
             const char* exactName) {
    // Solo nomi puliti (Attack, Idle...): i duplicati _MixamoLibrary_*
    // e Layer0* del file maschile si ignorano.
    for (int i = 0; i < count; ++i) {
        if (anims[i].frameCount <= 0) continue;
        if (!anims[i].name || std::strcmp(anims[i].name, exactName) != 0)
            continue;
        if (IsModelAnimationValid(body, anims[i])) return i;
    }
    return -1;
}

// Altezza grezza del modello dalla mesh piu' grande, come fa Player.
float RawHeight(const Model& model) {
    int bestMesh = 0;
    int bestCount = 0;
    for (int i = 0; i < model.meshCount; ++i) {
        if (model.meshes[i].vertexCount > bestCount) {
            bestCount = model.meshes[i].vertexCount;
            bestMesh = i;
        }
    }
    const Mesh& mesh = model.meshes[bestMesh];
    if (mesh.vertexCount <= 0 || !mesh.vertices) return 1.8f;
    float minY = mesh.vertices[1];
    float maxY = mesh.vertices[1];
    for (int v = 0; v < mesh.vertexCount; ++v) {
        minY = std::fmin(minY, mesh.vertices[v * 3 + 1]);
        maxY = std::fmax(maxY, mesh.vertices[v * 3 + 1]);
    }
    const float h = maxY - minY;
    return h > 0.0001f ? h : 1.8f;
}

Color Shade(Color c, float factor) {
    auto ch = [factor](unsigned char v) {
        return static_cast<unsigned char>(
            std::fmin(255.0f, static_cast<float>(v) * factor));
    };
    return Color{ ch(c.r), ch(c.g), ch(c.b), 255 };
}

} // namespace

void HumanoidVisual::Setup(AssetManager& assets, const Shader* lightingShader,
                           MonsterKind kind, std::uint32_t seed) {
    m_kind = kind;
    if (kind == MonsterKind::BlackKnight) {
        // Modello dedicato: corpo riggato, spada separata, mantello fisico.
        const std::string path = "models/enemies/black_knight.glb";
        m_body = assets.LoadModel(path);
        if (m_body && m_body->meshCount > 0 && m_body->boneCount > 0) {
            ApplyLighting(m_body, lightingShader);
            m_modelHeight = 1.8f; // scala 1: circa 2,1 m fino alle corna
            m_heightMul = 1.0f;
            for (int i = 0; i < m_body->boneCount; ++i)
                if (std::strcmp(m_body->bones[i].name, "mixamorig:RightHand") == 0)
                    m_boneHandR = i;
            m_anims = assets.LoadAnimations(path, m_animCount);
            if (m_anims) {
                m_clipIdle = FindClip(m_anims, m_animCount, *m_body, "Idle");
                m_clipWalk = FindClip(m_anims, m_animCount, *m_body, "Walk");
                m_clipAttack = FindClip(m_anims, m_animCount, *m_body, "Attack1H");
                m_clipHurt = FindClip(m_anims, m_animCount, *m_body, "Hurt");
            }
            m_weapon = assets.LoadModel("models/enemies/black_knight_sword.glb");
            ApplyLighting(m_weapon, lightingShader);
            m_cape = std::make_shared<CapeCloth>();
            m_state = AnimState::Idle;
            m_phase = static_cast<float>(seed % 100u) / 100.0f;
            return;
        }
        // File mancante: ricade su una guardia.
        m_body = nullptr;
        m_kind = kind = MonsterKind::Guard;
    }
    if (kind == MonsterKind::Boss) {
        // Custode: modello boss vero (figura fluttuante con corna,
        // spada d'osso e nastri, texture originali), non l'human
        // base. Ha una sola clip, l'Idle "Action" da 5 secondi:
        // in combattimento resta in Idle, statistiche invariate.
        // Se il file manca si ricade sul Custode umanoide sotto.
        const std::string bossPath = "models/boss/custode_boss.glb";
        m_body = assets.LoadModel(bossPath);
        if (m_body && m_body->meshCount > 0) {
            ApplyLighting(m_body, lightingShader);
            // Altezza grezza vera del modello: 63 unita' (i vertici
            // sono nello spazio dell'armatura, RawHeight non vale).
            m_modelHeight = 63.0f;
            m_heightMul = 1.0f;
            m_female = false;
            m_anims = assets.LoadAnimations(bossPath, m_animCount);
            if (m_anims && m_animCount > 0) {
                m_clipIdle = FindClip(m_anims, m_animCount, *m_body,
                                      "Action");
                if (m_clipIdle < 0 && IsModelAnimationValid(*m_body, m_anims[0]))
                    m_clipIdle = 0;
            }
            m_state = AnimState::Idle;
            m_phase = static_cast<float>(seed % 100u) / 100.0f;
            return;
        }
        m_body = nullptr;
    }
    // Sesso deterministico dal seed; il Custode resta maschile, alto.
    const bool female = kind != MonsterKind::Boss && ((seed >> 3) & 1u) != 0;
    const std::string basePath = female
        ? "models/characters/bases/human_female_base.glb"
        : "models/characters/bases/human_male_base.glb";
    m_body = assets.LoadModel(basePath);
    if (!m_body || m_body->meshCount == 0) {
        m_body = nullptr;
        return;
    }
    ApplyLighting(m_body, lightingShader);
    m_modelHeight = RawHeight(*m_body);
    m_female = female;
    // Statura leggermente diversa da personaggio a personaggio.
    m_heightMul = 0.97f + static_cast<float>((seed >> 11) % 5u) * 0.015f;

    // Osso della mano destra per l'arma, stessa scelta del player:
    // RightHandMiddle1 (palmo), fallback RightHand (polso).
    m_boneHandR = -1;
    for (int i = 0; i < m_body->boneCount; ++i) {
        if (m_body->bones[i].name &&
            std::strcmp(m_body->bones[i].name,
                        "mixamorig:RightHandMiddle1") == 0)
            m_boneHandR = i;
    }
    if (m_boneHandR < 0) {
        for (int i = 0; i < m_body->boneCount; ++i) {
            if (m_body->bones[i].name &&
                std::strcmp(m_body->bones[i].name,
                            "mixamorig:RightHand") == 0)
                m_boneHandR = i;
        }
    }

    m_anims = assets.LoadAnimations(basePath, m_animCount);
    if (m_anims && m_animCount > 0) {
        m_clipIdle = FindClip(m_anims, m_animCount, *m_body, "Idle");
        m_clipWalk = FindClip(m_anims, m_animCount, *m_body, "Walk");
        m_clipHurt = FindClip(m_anims, m_animCount, *m_body, "Hurt");
        // Tutti armati: colpo a una mano, come il player con l'arma.
        m_clipAttack = FindClip(m_anims, m_animCount, *m_body, "Attack1H");
        if (m_clipAttack < 0)
            m_clipAttack = FindClip(m_anims, m_animCount, *m_body, "Attack");
    }

    // Capelli veri delle basi, stile per tipo di personaggio.
    const char* hairStyle = "medium";
    const bool cultist = kind == MonsterKind::Cultist;
    if (female) {
        hairStyle = (kind == MonsterKind::Cultist ||
                     kind == MonsterKind::Skeleton)
            ? "long"
            : ((seed >> 5) & 1u) ? "ponytail" : "bob";
    } else {
        hairStyle = (kind == MonsterKind::Cultist ||
                     kind == MonsterKind::Boss)
            ? "tied_back"
            : (kind == MonsterKind::Skeleton)
                ? (((seed >> 5) & 1u) ? "medium" : "tied_back")
                : (((seed >> 5) & 1u) ? "crop" : "side_part");
    }
    if (kind == MonsterKind::Villager) {
        // Abitanti: tutti i tagli intercambiabili del player, vecchi
        // e nuovi, scelti dal seed.
        static const char* kMaleHair[] = { "crop", "medium", "side_part",
            "tied_back", "basic", "mid_part", "mullet", "wolf_cut" };
        static const char* kFemaleHair[] = { "bob", "braid", "long",
            "ponytail", "basic", "mid_part", "mullet", "wolf_cut" };
        hairStyle = female ? kFemaleHair[(seed >> 5) % 8u]
                           : kMaleHair[(seed >> 5) % 8u];
    }
    // Ogni tanto un taglio nuovo (basic, mid part, mullet, wolf cut),
    // scelto dal seed: la maggior parte resta com'era.
    if (!cultist && kind != MonsterKind::Villager && ((seed >> 9) & 3u) == 0u) {
        static const char* kNewMale[] = { "basic", "mid_part", "mullet", "wolf_cut" };
        static const char* kNewFemale[] = { "basic", "mid_part", "mullet", "wolf_cut" };
        hairStyle = female ? kNewFemale[(seed >> 11) & 3u]
                           : kNewMale[(seed >> 11) & 3u];
        if (kind == MonsterKind::Boss) hairStyle = "mid_part";
    }
    if (!cultist) {
        // Il cultista porta il cappuccio della veste: niente capelli
        // sotto, intersecerebbero il cappuccio.
        const std::string hairPath = "models/characters/bases/hair_" +
            std::string(female ? "female_" : "male_") + hairStyle + ".glb";
        m_hair = assets.LoadModel(hairPath);
        ApplyLighting(m_hair, lightingShader);
    }

    // Outfit riggati veri, gli stessi del player: corpo, gambe, piedi.
    // Il cultista invece veste la veste lunga con cappuccio modellata
    // per lui (equipment/cultist/), che copre anche le gambe: sotto
    // restano pantaloni/shorts scuri e stivali.
    if (cultist) {
        m_equipment[0] = assets.LoadModel(female
            ? "models/equipment/cultist/cultist_robe_female_rigged.glb"
            : "models/equipment/cultist/cultist_robe_male_rigged.glb");
        m_equipment[1] = assets.LoadModel(female
            ? "models/equipment/female/medieval_outfit_02/female_shorts_under_skirt_detailed_rigged.glb"
            : "models/equipment/male/medieval_outfit_01/male_trousers_legs_rigged.glb");
        m_equipment[2] = assets.LoadModel(female
            ? "models/equipment/female/medieval_outfit_02/female_leather_boots_detailed_rigged.glb"
            : "models/equipment/male/medieval_outfit_01/male_leather_boots_rigged.glb");
    } else if (female) {
        m_equipment[0] = assets.LoadModel(
            "models/equipment/female/medieval_outfit_02/female_dress_body_detailed_rigged.glb");
        m_equipment[1] = assets.LoadModel(
            "models/equipment/female/medieval_outfit_02/female_shorts_under_skirt_detailed_rigged.glb");
        m_equipment[2] = assets.LoadModel(
            "models/equipment/female/medieval_outfit_02/female_leather_boots_detailed_rigged.glb");
    } else {
        m_equipment[0] = assets.LoadModel(
            "models/equipment/male/medieval_outfit_01/male_tunic_body_rigged.glb");
        m_equipment[1] = assets.LoadModel(
            "models/equipment/male/medieval_outfit_01/male_trousers_legs_rigged.glb");
        m_equipment[2] = assets.LoadModel(
            "models/equipment/male/medieval_outfit_01/male_leather_boots_rigged.glb");
    }
    for (Model* equip : m_equipment) ApplyLighting(equip, lightingShader);

    // Arma vera in mano, solo file presenti in assets/models/items/:
    // pugnale per scheletri, cultisti e bandito, spada lunga per
    // guardie e Custode.
    const bool longsword = kind == MonsterKind::Guard ||
                           kind == MonsterKind::Boss;
    m_weapon = kind == MonsterKind::Villager
        ? nullptr
        : assets.LoadModel(longsword ? "models/items/longsword.glb"
                                     : "models/items/dagger.glb");
    if (m_weapon && m_weapon->meshCount == 0) m_weapon = nullptr;
    ApplyLighting(m_weapon, lightingShader);

    // Personaggi medievali veri: tinte spente e credibili sui
    // materiali veri dell'outfit, pelle dalle palette del player,
    // occhi normali. Niente colori da supereroe.
    static const Color kSkinTones[4] = {
        { 240, 206, 172, 255 }, { 222, 176, 138, 255 },
        { 196, 144, 106, 255 }, { 164, 112, 82, 255 },
    };
    const Color skinTone = kSkinTones[(seed >> 4) % 4u];
    switch (kind) {
        case MonsterKind::Skeleton:
            // Guardia della torre pallida: capelli bianchi/argento,
            // outfit grigio-crema spento, pugnale.
            m_skin = Color{ 234, 208, 182, 255 };
            m_hairColor = ((seed >> 7) & 1u) ? Color{ 224, 222, 214, 255 }
                                             : Color{ 196, 196, 192, 255 };
            m_iris = Color{ 96, 84, 70, 255 };
            m_cloth = Color{ 164, 154, 134, 255 };   // grigio-crema
            m_clothDark = Color{ 96, 78, 58, 255 };  // cintura cuoio
            m_trim = Color{ 140, 130, 112, 255 };    // pizzo spento
            m_metal = Color{ 150, 152, 156, 255 };   // metallo opaco
            m_legs = Color{ 104, 96, 84, 255 };
            m_boots = Color{ 84, 64, 46, 255 };
            break;
        case MonsterKind::Cultist:
            // Cultista: veste lunga viola scuro con cappuccio,
            // bordo chiaro, cintura a corda, pugnale.
            m_skin = skinTone;
            m_hairColor = Color{ 34, 28, 30, 255 };
            m_iris = Color{ 70, 52, 84, 255 };
            m_cloth = Color{ 70, 46, 98, 255 };     // tessuto viola scuro
            m_clothDark = Color{ 150, 112, 72, 255 };// cintura a corda
            m_trim = Color{ 150, 118, 178, 255 };    // bordo cappuccio/orlo
            m_metal = Color{ 156, 158, 164, 255 };   // argento (non usato)
            m_legs = Color{ 62, 50, 80, 255 };
            m_boots = Color{ 66, 50, 40, 255 };
            break;
        case MonsterKind::Guard:
            // Guardia: outfit grigio ferro e cuoio marrone, capelli
            // scuri corti, spada lunga.
            m_skin = skinTone;
            m_hairColor = ((seed >> 7) & 1u) ? Color{ 84, 58, 38, 255 }
                                             : Color{ 44, 36, 30, 255 };
            m_iris = Color{ 76, 70, 58, 255 };
            m_cloth = Color{ 106, 110, 114, 255 };   // grigio ferro
            m_clothDark = Color{ 94, 66, 44, 255 };  // cuoio marrone
            m_trim = Color{ 126, 128, 130, 255 };
            m_metal = Color{ 168, 172, 178, 255 };   // acciaio
            m_legs = Color{ 84, 76, 68, 255 };
            m_boots = Color{ 74, 54, 38, 255 };
            break;
        case MonsterKind::Boss:
            // Custode: alto, outfit nero-viola, capelli bianchi
            // lunghi, spada lunga. Niente corona.
            m_skin = Color{ 228, 198, 170, 255 };
            m_hairColor = Color{ 232, 230, 224, 255 };
            m_iris = Color{ 80, 64, 88, 255 };
            m_cloth = Color{ 54, 44, 72, 255 };      // nero-viola
            m_clothDark = Color{ 38, 32, 52, 255 };
            m_trim = Color{ 88, 74, 106, 255 };
            m_metal = Color{ 160, 162, 170, 255 };   // argento
            m_legs = Color{ 48, 42, 62, 255 };
            m_boots = Color{ 56, 42, 34, 255 };
            break;
        case MonsterKind::Villager: {
            // Abitante: pelle decisa dal villaggio (vedi
            // SetupVillager), capelli naturali dal seed, vesti del
            // suo lavoro. Qui valori di partenza, poi sovrascritti.
            static const Color kHairTones[6] = {
                { 44, 34, 28, 255 }, { 84, 58, 38, 255 },
                { 128, 92, 54, 255 }, { 178, 140, 84, 255 },
                { 96, 44, 32, 255 }, { 190, 188, 180, 255 },
            };
            m_skin = skinTone;
            m_hairColor = kHairTones[(seed >> 7) % 6u];
            m_iris = Color{ 84, 64, 44, 255 };
            m_cloth = Color{ 116, 100, 80, 255 };
            m_clothDark = Color{ 84, 64, 44, 255 };
            m_trim = Color{ 150, 134, 108, 255 };
            m_metal = Color{ 150, 152, 156, 255 };
            m_legs = Color{ 92, 80, 66, 255 };
            m_boots = Color{ 78, 58, 42, 255 };
            break;
        }
        case MonsterKind::Bandit:
            // Bandito del bosco: outfit marrone e verde spento,
            // pugnale.
            m_skin = skinTone;
            m_hairColor = ((seed >> 7) & 1u) ? Color{ 96, 64, 40, 255 }
                                             : Color{ 50, 40, 32, 255 };
            m_iris = Color{ 88, 66, 44, 255 };
            m_cloth = Color{ 104, 94, 66, 255 };     // verde-marrone
            m_clothDark = Color{ 80, 58, 38, 255 };  // cintura cuoio
            m_trim = Color{ 124, 112, 82, 255 };
            m_metal = Color{ 148, 150, 154, 255 };
            m_legs = Color{ 92, 80, 62, 255 };
            m_boots = Color{ 80, 60, 42, 255 };
            break;
    }
    // Piccola variazione di tinta dal seed, cosi' non sono cloni.
    const float vary = 0.94f + static_cast<float>((seed >> 9) % 4u) * 0.04f;
    m_cloth = Shade(m_cloth, vary);
    m_legs = Shade(m_legs, 2.0f - vary);
    m_state = AnimState::Idle;
    m_phase = static_cast<float>(seed % 100u) / 100.0f; // idle sfasati
}

void HumanoidVisual::PlayAttack() {
    // Il Custode ha solo l'Idle: niente clip di attacco.
    if (m_kind == MonsterKind::Boss && m_clipAttack < 0) return;
    if (m_state == AnimState::Hurt) return;
    m_state = AnimState::Attack;
    m_phase = 0.0f;
}

void HumanoidVisual::PlayHurt() {
    if (m_kind == MonsterKind::Boss && m_clipHurt < 0) return;
    m_state = AnimState::Hurt; // interrompe anche un attacco
    m_phase = 0.0f;
}

void HumanoidVisual::Update(float deltaTime, bool moving, float movedDistance) {
    if (m_kind == MonsterKind::Boss && m_clipWalk < 0) {
        // Custode: Idle in loop (5 secondi) anche mentre si sposta
        // fluttuando da una casella all'altra.
        m_state = AnimState::Idle;
        m_phase += deltaTime / 5.0f;
        m_phase -= std::floor(m_phase);
        return;
    }
    switch (m_state) {
        case AnimState::Attack:
            m_phase += deltaTime / (m_kind == MonsterKind::BlackKnight ? 1.4f : 0.8f);
            if (m_phase >= 1.0f) {
                m_state = moving ? AnimState::Walk : AnimState::Idle;
                m_phase = 0.0f;
            }
            break;
        case AnimState::Hurt:
            m_phase += deltaTime / 0.5f;
            if (m_phase >= 1.0f) {
                m_state = moving ? AnimState::Walk : AnimState::Idle;
                m_phase = 0.0f;
            }
            break;
        case AnimState::Walk:
            if (!moving) {
                m_state = AnimState::Idle;
                m_phase = 0.0f;
            } else {
                // Un ciclo di camminata ogni ~1.4 m, come il player.
                m_phase += movedDistance / 1.4f;
                m_phase -= std::floor(m_phase);
            }
            break;
        case AnimState::Idle:
            if (moving) {
                m_state = AnimState::Walk;
                m_phase = 0.0f;
            } else {
                m_phase += deltaTime / 2.4f;
                m_phase -= std::floor(m_phase);
            }
            break;
    }
}

void HumanoidVisual::Render(Vector3 position, float facingDegrees,
                             float scaleMul) const {
    if (!m_body) return;
    if (m_kind == MonsterKind::BlackKnight) {
        RenderBlackKnight(position, facingDegrees, (1.8f * scaleMul) / m_modelHeight);
        return;
    }
    if (m_kind == MonsterKind::Boss && !m_hair && !m_equipment[0]) {
        // Custode boss: un solo modello texturizzato, alto circa
        // 3,2 m (scaleMul 1.78 dal dungeon), fluttua sopra il
        // pavimento con un leggero saliscendi. Niente tinte: i
        // colori sono quelli veri delle sue texture.
        const float bossScale = (1.8f * scaleMul) / m_modelHeight;
        if (m_anims && m_clipIdle >= 0 && m_clipIdle < m_animCount) {
            const ModelAnimation& anim = m_anims[m_clipIdle];
            if (anim.frameCount > 0 &&
                IsModelAnimationValid(*m_body, anim)) {
                const int frame = std::min(
                    anim.frameCount - 1,
                    static_cast<int>(m_phase *
                                     static_cast<float>(anim.frameCount)));
                UpdateModelAnimation(*m_body, anim, frame);
            }
        }
        const float hover = 0.30f +
            0.06f * std::sin(m_phase * 6.2831853f);
        const Vector3 pos{ position.x, position.y + hover, position.z };
        // Veste e nastri sono superfici aperte: due facce.
        rlDisableBackfaceCulling();
        DrawModelEx(*m_body, pos, { 0.0f, 1.0f, 0.0f }, facingDegrees,
                    { bossScale, bossScale, bossScale }, WHITE);
        rlEnableBackfaceCulling();
        return;
    }
    const float scale = (1.8f * scaleMul * m_heightMul) / m_modelHeight;

    int clip = m_clipIdle;
    if (m_state == AnimState::Walk) clip = m_clipWalk;
    else if (m_state == AnimState::Attack) clip = m_clipAttack;
    else if (m_state == AnimState::Hurt) clip = m_clipHurt;
    if (clip < 0) clip = m_clipIdle;

    // Pezzi riggati da posare e disegnare: corpo, capelli, outfit.
    std::array<Model*, 5> models = { m_body, m_hair, m_equipment[0],
                                     m_equipment[1], m_equipment[2] };

    // Salva i colori correnti (i modelli sono condivisi col player),
    // applica i nostri, disegna, ripristina.
    struct SavedColors { Model* model; std::vector<Color> colors; };
    std::vector<SavedColors> saved;
    for (Model* model : models) {
        if (!model) continue;
        SavedColors entry{ model, {} };
        entry.colors.reserve(static_cast<std::size_t>(model->materialCount));
        for (int i = 0; i < model->materialCount; ++i)
            entry.colors.push_back(model->materials[i].maps[MATERIAL_MAP_DIFFUSE].color);
        saved.push_back(std::move(entry));
    }
    auto tint = [](Model* model, int index, Color color) {
        if (model && index >= 0 && index < model->materialCount)
            model->materials[index].maps[MATERIAL_MAP_DIFFUSE].color = color;
    };
    tint(m_body, kMatSkin, m_skin);
    tint(m_body, 1, Shade(m_skin, 0.82f)); // areola
    tint(m_body, 8, Shade(m_skin, 0.78f)); // capezzolo
    tint(m_body, kMatBrows, Shade(m_hairColor, 0.8f));
    tint(m_body, kMatSclera, Color{ 248, 246, 240, 255 }); // occhio vero
    tint(m_body, kMatIris, m_iris);
    tint(m_body, kMatPupil, Color{ 28, 22, 20, 255 });
    tint(m_body, kMatGlint, Color{ 255, 255, 255, 255 });
    tint(m_hair, 1, m_hairColor);
    // Outfit corpo. Maschile: 1 MaleShirt_Fabric, 2 MaleShirt_Belt,
    // 3 MaleShirt_Metal. Femminile: 1 gothic_fabric, 2 gothic_corset,
    // 3 gothic_lace, 4 gothic_silver.
    tint(m_equipment[0], 1, m_cloth);
    tint(m_equipment[0], 2, m_clothDark);
    if (m_kind == MonsterKind::Cultist) {
        // Veste cultista: 1 tessuto, 2 bordo, 3 corda.
        tint(m_equipment[0], 2, m_trim);
        tint(m_equipment[0], 3, m_clothDark);
    } else if (m_female) {
        tint(m_equipment[0], 3, m_trim);
        tint(m_equipment[0], 4, m_metal);
    } else {
        tint(m_equipment[0], 3, m_metal);
    }
    // Gambe: 1 MaleTrousers_Fabric / shorts. Piedi: 1 cuoio, 2 suola.
    tint(m_equipment[1], 1, m_legs);
    tint(m_equipment[2], 1, m_boots);
    tint(m_equipment[2], 2, Shade(m_boots, 0.65f));

    // Posa di questo nemico su tutti i pezzi, poi disegno immediato.
    int frame = -1;
    if (m_anims && clip >= 0 && clip < m_animCount) {
        const ModelAnimation& anim = m_anims[clip];
        if (anim.frameCount > 0) {
            frame = std::min(
                anim.frameCount - 1,
                static_cast<int>(m_phase * static_cast<float>(anim.frameCount)));
            for (Model* model : models) {
                if (model && IsModelAnimationValid(*model, anim))
                    UpdateModelAnimation(*model, anim, frame);
            }
            if (m_female && m_equipment[0]) {
                ClothPhysics::UpdateSkirtCloth(m_equipment[0], m_body, 0.0001f,
                                               Vector3{ 0, 0, 0 }, facingDegrees * DEG2RAD, true,
                                               Vector3{ 0, 0, 0 }, Vector3{ 0, 0, 0 }, false,
                                               Vector3{ 0, 0, 0 }, Vector3{ 0, 0, 0 }, false);
            }
        }
    }
    const Vector3 scaleVec{ scale, scale, scale };
    auto drawPiece = [&](Model* model) {
        if (!model) return;
        DrawModelEx(*model, position, { 0.0f, 1.0f, 0.0f },
                    facingDegrees, scaleVec, WHITE);
    };
    drawPiece(m_body);
    if (m_hair) {
        rlDisableBackfaceCulling();
        drawPiece(m_hair);
        rlEnableBackfaceCulling();
    }
    for (Model* equip : m_equipment) {
        // La veste del cultista e' una superficie aperta (cappuccio,
        // orlo, maniche a campana): si disegna a due facce.
        const bool robe = m_kind == MonsterKind::Cultist &&
                          equip == m_equipment[0];
        if (robe) rlDisableBackfaceCulling();
        drawPiece(equip);
        if (robe) rlEnableBackfaceCulling();
    }

    // Arma vera nella mano destra, stesso aggancio del player
    // (Player::HandToWorld + RenderHeldItems): posa dell'osso mano
    // nella clip corrente, composizione scala/yaw/posizione come
    // DrawModelEx, rotazione lama identica a quella del player.
    // I vertici delle armi sono gia' nello spazio dell'osso mano
    // (impugnatura nel pugno), quindi niente offset inventati.
    if (m_weapon && m_boneHandR >= 0) {
        Transform pose{};
        bool havePose = false;
        if (frame >= 0 && m_anims && clip >= 0 && clip < m_animCount) {
            const ModelAnimation& anim = m_anims[clip];
            if (anim.framePoses && anim.framePoses[frame] &&
                m_boneHandR < anim.boneCount) {
                pose = anim.framePoses[frame][m_boneHandR];
                havePose = true;
            }
        }
        if (!havePose && m_body->bindPose &&
            m_boneHandR < m_body->boneCount) {
            pose = m_body->bindPose[m_boneHandR];
            havePose = true;
        }
        if (havePose) {
            const Matrix bone2model = MatrixMultiply(
                MatrixMultiply(
                    MatrixScale(pose.scale.x, pose.scale.y, pose.scale.z),
                    QuaternionToMatrix(pose.rotation)),
                MatrixTranslate(pose.translation.x, pose.translation.y,
                                pose.translation.z));
            const Matrix model2world = MatrixMultiply(
                MatrixMultiply(
                    MatrixScale(scale, scale, scale),
                    MatrixRotate(Vector3{ 0.0f, 1.0f, 0.0f },
                                 facingDegrees * DEG2RAD)),
                MatrixTranslate(position.x, position.y, position.z));
            Matrix hand = MatrixMultiply(bone2model, model2world);
            // Stessa rotazione armi da mischia del player.
            const Matrix swordRotation = MatrixMultiply(
                MatrixRotateZ(-90.0f * DEG2RAD),
                MatrixRotateY(90.0f * DEG2RAD));
            hand = MatrixMultiply(swordRotation, hand);
            const Matrix savedTransform = m_weapon->transform;
            m_weapon->transform = hand;
            DrawModel(*m_weapon, Vector3{ 0.0f, 0.0f, 0.0f }, 1.0f, WHITE);
            m_weapon->transform = savedTransform;
        }
    }

    for (const SavedColors& entry : saved) {
        for (int i = 0; i < entry.model->materialCount &&
                        i < static_cast<int>(entry.colors.size()); ++i)
            entry.model->materials[i].maps[MATERIAL_MAP_DIFFUSE].color =
                entry.colors[static_cast<std::size_t>(i)];
    }
}

void HumanoidVisual::SetupVillager(AssetManager& assets,
                                   const Shader* lightingShader,
                                   std::uint32_t seed, Color skin,
                                   Color clothing) {
    Setup(assets, lightingShader, MonsterKind::Villager, seed);
    // Pelle del villaggio e colore del lavoro: la stessa persona
    // resta uguale ogni volta che il villaggio si ricarica.
    m_skin = skin;
    m_cloth = clothing;
    m_clothDark = Shade(clothing, 0.72f);
    m_trim = Shade(clothing, 1.25f);
}

void HumanoidVisual::RenderBlackKnight(Vector3 position, float facingDegrees,
                                       float scale) const {
    int clip = m_clipIdle;
    if (m_state == AnimState::Walk) clip = m_clipWalk;
    else if (m_state == AnimState::Attack) clip = m_clipAttack;
    else if (m_state == AnimState::Hurt) clip = m_clipHurt;
    if (clip < 0) clip = m_clipIdle;

    const Transform* pose = m_body->bindPose;
    if (m_anims && clip >= 0 && m_anims[clip].frameCount > 0) {
        const ModelAnimation& anim = m_anims[clip];
        const int frame = std::min(anim.frameCount - 1,
                                   static_cast<int>(m_phase * anim.frameCount));
        UpdateModelAnimation(*m_body, anim, frame);
        pose = anim.framePoses[frame];
    }
    DrawModelEx(*m_body, position, { 0.0f, 1.0f, 0.0f }, facingDegrees,
                { scale, scale, scale }, WHITE);

    const Matrix toWorld = MatrixMultiply(
        MatrixMultiply(MatrixScale(scale, scale, scale),
                       MatrixRotateY(facingDegrees * DEG2RAD)),
        MatrixTranslate(position.x, position.y, position.z));
    auto bone = [this](const char* name) {
        for (int i = 0; i < m_body->boneCount; ++i)
            if (std::strcmp(m_body->bones[i].name, name) == 0) return i;
        return 0;
    };
    auto joint = [&](const char* name) {
        return Vector3Transform(pose[bone(name)].translation, toWorld);
    };
    auto boneDelta = [&](int i) {
        return QuaternionNormalize(QuaternionMultiply(
            pose[i].rotation, QuaternionInvert(m_body->bindPose[i].rotation)));
    };

    // Spada: i vertici sono relativi al polso destro nella bind pose.
    if (m_weapon && m_boneHandR >= 0) {
        const Vector3 t = pose[m_boneHandR].translation;
        const Matrix hand = MatrixMultiply(
            MatrixMultiply(QuaternionToMatrix(boneDelta(m_boneHandR)),
                           MatrixTranslate(t.x, t.y, t.z)),
            toWorld);
        const Matrix saved = m_weapon->transform;
        m_weapon->transform = hand;
        DrawModel(*m_weapon, Vector3{ 0, 0, 0 }, 1.0f, WHITE);
        m_weapon->transform = saved;
    }

    if (!m_cape) return;
    // La riga alta segue il torace (Spine2).
    const int chest = bone("mixamorig:Spine2");
    const Quaternion chestRot = boneDelta(chest);
    const Vector3 chestBind = m_body->bindPose[chest].translation;
    const Matrix yaw = MatrixRotateY(facingDegrees * DEG2RAD);
    Vector3 pins[CapeCloth::kCols];
    Vector3 rest[CapeCloth::kCols * CapeCloth::kRows];
    for (int r = 0; r < CapeCloth::kRows; ++r) {
        const float t = r / float(CapeCloth::kRows - 1);
        for (int c = 0; c < CapeCloth::kCols; ++c) {
            const float u = c / float(CapeCloth::kCols - 1);
            const float arch = std::sin(u * PI);
            // Spazio modello (+Z avanti): spalle strette, orlo largo.
            const Vector3 top = { -0.26f + 0.52f * u, 1.63f + 0.03f * arch, -0.13f - 0.07f * arch };
            const Vector3 hem = { -0.70f + 1.40f * u, 0.06f, -0.25f - 0.34f * arch };
            const Vector3 anchored = Vector3Add(chestBind,
                Vector3RotateByQuaternion(Vector3Subtract(top, chestBind), chestRot));
            const Vector3 pin = Vector3Add(pose[chest].translation,
                                           Vector3Subtract(anchored, chestBind));
            if (r == 0) pins[c] = Vector3Transform(pin, toWorld);
            const float out = std::sin(t * PI * 0.5f); // si apre sotto le spalle
            const Vector3 shape = { Lerp(pin.x, hem.x, t), Lerp(pin.y, hem.y, t),
                                    Lerp(pin.z, hem.z, out) };
            rest[r * CapeCloth::kCols + c] = Vector3Transform(shape, toWorld);
        }
    }

    // Lama: punti in bind pose relativi al polso, portati nella posa.
    const Quaternion handRot = boneDelta(m_boneHandR >= 0 ? m_boneHandR : 0);
    auto blade = [&](float y) {
        return Vector3Transform(Vector3Add(pose[m_boneHandR >= 0 ? m_boneHandR : 0].translation,
            Vector3RotateByQuaternion({ -0.085f, -0.028f - 0.5f * y, 0.866f * y }, handRot)), toWorld);
    };
    const std::vector<CapeCapsule> body = {
        { blade(0.20f), blade(1.55f), 0.11f * scale },
        { joint("mixamorig:RightArm"), joint("mixamorig:RightForeArm"), 0.10f * scale },
        { joint("mixamorig:RightForeArm"), joint("mixamorig:RightHand"), 0.09f * scale },
        { joint("mixamorig:Hips"), joint("mixamorig:Neck"), 0.20f * scale },
        { joint("mixamorig:LeftUpLeg"), joint("mixamorig:LeftLeg"), 0.14f * scale },
        { joint("mixamorig:RightUpLeg"), joint("mixamorig:RightLeg"), 0.14f * scale },
        { joint("mixamorig:LeftLeg"), joint("mixamorig:LeftFoot"), 0.12f * scale },
        { joint("mixamorig:RightLeg"), joint("mixamorig:RightFoot"), 0.12f * scale },
    };
    const double now = GetTime();
    const float dt = m_capeTime < 0.0 ? 0.0f : static_cast<float>(now - m_capeTime);
    m_capeTime = now;
    const Vector3 back = Vector3Transform({ 0.0f, 0.0f, -1.0f }, yaw);
    m_cape->Update(dt, pins, rest, back, body, position.y);
    m_cape->Draw(m_body->materials[m_body->meshMaterial[0]]);
}
