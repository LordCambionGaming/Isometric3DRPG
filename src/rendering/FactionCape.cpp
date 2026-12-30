#include "rendering/FactionCape.h"
#include "../physics/ClothPhysics.h"
#include <raymath.h>
#include <cmath>
#include <cstring>
#include <vector>

FactionCape::FactionCape()
    : m_cloth(std::make_unique<CapeCloth>()) {}

FactionCape::~FactionCape() = default;

void FactionCape::SetFaction(int faction) {
    if (faction < 0 || faction > 2) faction = 0;
    m_faction = faction;
}

Color FactionCape::PrimaryColor() const {
    switch (m_faction) {
        case 0: return { 176, 36, 34, 255 };   // Alba Cremisi
        case 1: return { 20, 128, 130, 255 };  // Marea Lunare
        case 2: return { 108, 52, 148, 255 };  // Eclisse Dorata
        default: return { 176, 36, 34, 255 };
    }
}

int FactionCape::FindBone(const Model& body, const char* name) const {
    if (!body.bones || !name) return 0;
    for (int i = 0; i < body.boneCount; ++i) {
        if (std::strcmp(body.bones[i].name, name) == 0) return i;
    }
    return 0;
}

void FactionCape::UpdateAndDraw(const Model& body, const Transform* pose,
                                Vector3 position, float facingDegrees, float scale,
                                const Shader* lightingShader) {
    if (!m_cloth || !body.bindPose || !pose || body.boneCount <= 0) return;

    const Matrix toWorld = MatrixMultiply(
        MatrixMultiply(MatrixScale(scale, scale, scale),
                       MatrixRotateY(facingDegrees * DEG2RAD)),
        MatrixTranslate(position.x, position.y, position.z));

    auto joint = [&](const char* name) {
        return Vector3Transform(pose[FindBone(body, name)].translation, toWorld);
    };
    auto boneDelta = [&](int i) {
        return QuaternionNormalize(QuaternionMultiply(
            pose[i].rotation, QuaternionInvert(body.bindPose[i].rotation)));
    };

    const int chest = FindBone(body, "mixamorig:Spine2");
    const Quaternion chestRot = boneDelta(chest);
    const Vector3 chestBind = body.bindPose[chest].translation;
    const Matrix yaw = MatrixRotateY(facingDegrees * DEG2RAD);

    // Ancoraggio sopra le spalle (leggermente piu' alto e indietro rispetto
    // al corpo per evitare compenetrazioni durante Idle/Walk/Attack).
    Vector3 pins[CapeCloth::kCols];
    Vector3 rest[CapeCloth::kCols * CapeCloth::kRows];
    for (int r = 0; r < CapeCloth::kRows; ++r) {
        const float t = r / float(CapeCloth::kRows - 1);
        for (int c = 0; c < CapeCloth::kCols; ++c) {
            const float u = c / float(CapeCloth::kCols - 1);
            const float arch = std::sin(u * PI);
            const Vector3 top = { -0.25f + 0.50f * u, 1.65f + 0.03f * arch, -0.14f - 0.07f * arch };
            const Vector3 hem = { -0.66f + 1.32f * u, 0.14f, -0.28f - 0.34f * arch };
            const Vector3 anchored = Vector3Add(
                chestBind, Vector3RotateByQuaternion(Vector3Subtract(top, chestBind), chestRot));
            const Vector3 pin = Vector3Add(
                pose[chest].translation, Vector3Subtract(anchored, chestBind));
            if (r == 0) pins[c] = Vector3Transform(pin, toWorld);
            const float out = std::sin(t * PI * 0.5f);
            const Vector3 shape = {
                Lerp(pin.x, hem.x, t),
                Lerp(pin.y, hem.y, t),
                Lerp(pin.z, hem.z, out)
            };
            rest[r * CapeCloth::kCols + c] = Vector3Transform(shape, toWorld);
        }
    }

    // Capsule di collisione per evitare che braccia e gambe buchino il mantello.
    const std::vector<CapeCapsule> capsules = {
        { joint("mixamorig:Hips"), joint("mixamorig:Neck"), 0.21f * scale },
        { joint("mixamorig:LeftArm"), joint("mixamorig:LeftForeArm"), 0.10f * scale },
        { joint("mixamorig:LeftForeArm"), joint("mixamorig:LeftHand"), 0.09f * scale },
        { joint("mixamorig:RightArm"), joint("mixamorig:RightForeArm"), 0.10f * scale },
        { joint("mixamorig:RightForeArm"), joint("mixamorig:RightHand"), 0.09f * scale },
        { joint("mixamorig:LeftUpLeg"), joint("mixamorig:LeftLeg"), 0.14f * scale },
        { joint("mixamorig:RightUpLeg"), joint("mixamorig:RightLeg"), 0.14f * scale },
        { joint("mixamorig:LeftLeg"), joint("mixamorig:LeftFoot"), 0.12f * scale },
        { joint("mixamorig:RightLeg"), joint("mixamorig:RightFoot"), 0.12f * scale },
    };

    const double now = GetTime();
    const float dt = m_lastTime < 0.0 ? 0.0f : static_cast<float>(now - m_lastTime);
    m_lastTime = now;

    const Vector3 back = Vector3Transform({ 0.0f, 0.0f, -1.0f }, yaw);
    m_cloth->Update(dt, pins, rest, back, capsules, position.y);

    // Materiale del mantello con il colore primario della fazione.
    Material mat = LoadMaterialDefault();
    if (lightingShader && lightingShader->id > 0) {
        mat.shader = *lightingShader;
    }
    mat.maps[MATERIAL_MAP_DIFFUSE].color = PrimaryColor();
    m_cloth->Draw(mat);

    // Due fermagli dorati sul petto davanti alle spalle.
    const Color claspGold = { 218, 178, 66, 255 };
    const Vector3 leftClaspLocal = { -0.14f, 1.48f, 0.13f };
    const Vector3 rightClaspLocal = { 0.14f, 1.48f, 0.13f };
    auto drawClasp = [&](Vector3 localPos) {
        const Vector3 anchored = Vector3Add(
            chestBind, Vector3RotateByQuaternion(Vector3Subtract(localPos, chestBind), chestRot));
        const Vector3 worldPos = Vector3Transform(
            Vector3Add(pose[chest].translation, Vector3Subtract(anchored, chestBind)), toWorld);
        DrawCube(worldPos, 0.06f * scale, 0.06f * scale, 0.03f * scale, claspGold);
    };
    drawClasp(leftClaspLocal);
    drawClasp(rightClaspLocal);
}
