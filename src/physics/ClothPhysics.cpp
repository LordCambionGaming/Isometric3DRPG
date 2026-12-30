#include "ClothPhysics.h"
#include <raymath.h>
#include <rlgl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <string>

static std::unordered_map<std::string, std::vector<GarmentCollider>> s_colliderCache;

struct SkirtClothState {
    float swayX = 0.0f;
    float swayZ = 0.0f;
    float velX  = 0.0f;
    float velZ  = 0.0f;
    float time  = 0.0f;
    std::vector<std::vector<Vector3>> prevOffsets;
};

static std::unordered_map<Model*, SkirtClothState> s_clothStates;

std::vector<GarmentCollider> ClothPhysics::LoadColliders(const char* glbPath) {
    if (!glbPath) return {};
    auto it = s_colliderCache.find(glbPath);
    if (it != s_colliderCache.end()) return it->second;
    s_colliderCache[glbPath] = {};
    return {};
}

void ClothPhysics::AttachColliders(Model* model, const std::vector<GarmentCollider>& colliders) {
    (void)model;
    (void)colliders;
}

bool ClothPhysics::TestCollision(const GarmentCollider& col, const BoundingBox& worldBox) {
    if (col.aabb.max.x < worldBox.min.x || col.aabb.min.x > worldBox.max.x) return false;
    if (col.aabb.max.y < worldBox.min.y || col.aabb.min.y > worldBox.max.y) return false;
    if (col.aabb.max.z < worldBox.min.z || col.aabb.min.z > worldBox.max.z) return false;
    return true;
}

void ClothPhysics::UpdateCloth(Model* garment, float dt) {
    UpdateSkirtCloth(garment, nullptr, dt, Vector3{ 0.0f, 0.0f, 0.0f }, 0.0f, false,
                     Vector3{ 0,0,0 }, Vector3{ 0,0,0 }, false);
}

void ClothPhysics::UpdateSkirtCloth(Model* garment, const Model* bodyModel, float dt, Vector3 worldVel,
                                    float visualYaw, bool animUpdatedThisFrame,
                                    Vector3 leftHandModel, Vector3 rightHandModel, bool hasHands,
                                    Vector3 leftForearmModel, Vector3 rightForearmModel, bool hasForearms) {
    if (!garment || garment->meshCount <= 0 || dt <= 0.0f) return;
    dt = std::min(dt, 0.05f);

    SkirtClothState& st = s_clothStates[garment];
    st.time += dt;

    // Convert world velocity into model-local horizontal coordinates
    // Model faces +Z when visualYaw == 0.
    const float c = std::cos(visualYaw);
    const float s = std::sin(visualYaw);
    const float localVelX =  worldVel.x * c - worldVel.z * s;
    const float localVelZ =  worldVel.x * s + worldVel.z * c;
    const float speed = std::sqrt(localVelX * localVelX + localVelZ * localVelZ);
    const float speedRatio = std::min(speed / 4.5f, 1.0f);

    // Damped spring-mass pendulum: trails opposite to movement, bounces & settles on stop
    const float targetX = std::clamp(-localVelX * 0.045f, -0.16f, 0.16f);
    const float targetZ = std::clamp(-localVelZ * 0.045f, -0.16f, 0.16f);
    constexpr float kStiffness = 42.0f;
    constexpr float kDamping   = 6.8f;

    const float accX = (targetX - st.swayX) * kStiffness - st.velX * kDamping;
    const float accZ = (targetZ - st.swayZ) * kStiffness - st.velZ * kDamping;
    st.velX  += accX * dt;
    st.velZ  += accZ * dt;
    st.swayX += st.velX * dt;
    st.swayZ += st.velZ * dt;

    if (static_cast<int>(st.prevOffsets.size()) != garment->meshCount) {
        st.prevOffsets.assign(static_cast<size_t>(garment->meshCount), {});
    }

    // Only run cloth physics on garments that span from waist (Y > 0.85) down to a long skirt (Y < 0.50).
    // Boots (maxY < 0.45) and shorts (minY > 0.65) will NEVER trigger cloth physics.
    bool hasLowSkirt = false;
    bool hasWaist    = false;
    for (int m = 0; m < garment->meshCount; ++m) {
        const Mesh& mesh = garment->meshes[m];
        if (!mesh.vertices) continue;
        for (int vi = 0; vi < mesh.vertexCount; ++vi) {
            const float vy = mesh.vertices[vi * 3 + 1];
            if (vy < 0.50f && vy > 0.12f) hasLowSkirt = true;
            if (vy > 0.85f) hasWaist = true;
            if (hasLowSkirt && hasWaist) break;
        }
        if (hasLowSkirt && hasWaist) break;
    }
    if (!hasLowSkirt || !hasWaist) return;

    const float swayMag = std::sqrt(st.swayX * st.swayX + st.swayZ * st.swayZ);

    // Build a smooth height x angle envelope of the animated body/legs so the skirt
    // is mathematically guaranteed to stay outside swinging thighs, knees, and calves
    // regardless of how far forward or backward the leg moves during a stride.
    constexpr int kYBands = 18;
    constexpr int kAngBins = 24;
    constexpr float kEnvMinY = 0.08f;
    constexpr float kEnvMaxY = 0.98f;
    float legMaxRad[kYBands][kAngBins] = {};
    bool hasLegEnvelope = false;
    if (bodyModel && bodyModel->meshCount > 0) {
        int bestMesh = 0;
        int bestCount = 0;
        for (int bmIdx = 0; bmIdx < bodyModel->meshCount; ++bmIdx) {
            if (bodyModel->meshes[bmIdx].vertexCount > bestCount) {
                bestCount = bodyModel->meshes[bmIdx].vertexCount;
                bestMesh = bmIdx;
            }
        }
        const Mesh& bMesh = bodyModel->meshes[bestMesh];
        const float* bv = bMesh.animVertices ? bMesh.animVertices : bMesh.vertices;
        // Classify bones by name so the skirt envelope ONLY reacts to legs/hips,
        // never to arms, forearms, or hands (regardless of pose or X position).
        std::vector<bool> isLegBone(static_cast<size_t>(bodyModel->boneCount), false);
        std::vector<bool> isArmBone(static_cast<size_t>(bodyModel->boneCount), false);
        const bool hasBoneData = (bodyModel->bones != nullptr && bodyModel->boneCount > 0 &&
                                  bMesh.boneIds != nullptr && bMesh.boneWeights != nullptr);
        if (hasBoneData) {
            for (int bi = 0; bi < bodyModel->boneCount; ++bi) {
                const char* nm = bodyModel->bones[bi].name;
                if (!nm) continue;
                if (std::strstr(nm, "Leg") || std::strstr(nm, "Foot") ||
                    std::strstr(nm, "Toe") || std::strstr(nm, "Hips")) {
                    isLegBone[static_cast<size_t>(bi)] = true;
                }
                if (std::strstr(nm, "Arm") || std::strstr(nm, "Hand") ||
                    std::strstr(nm, "Thumb") || std::strstr(nm, "Index") ||
                    std::strstr(nm, "Middle") || std::strstr(nm, "Ring")) {
                    isArmBone[static_cast<size_t>(bi)] = true;
                }
            }
        }
        if (bv) {
            for (int bi = 0; bi < bMesh.vertexCount; ++bi) {
                const float bx = bv[bi * 3 + 0];
                const float by = bv[bi * 3 + 1];
                const float bz = bv[bi * 3 + 2];
                if (by < kEnvMinY || by > kEnvMaxY) continue;
                if (hasBoneData) {
                    float legW = 0.0f;
                    float armW = 0.0f;
                    for (int j = 0; j < 4; ++j) {
                        const float bw = bMesh.boneWeights[bi * 4 + j];
                        if (bw <= 0.0f) continue;
                        const int bid = bMesh.boneIds[bi * 4 + j];
                        if (bid < 0 || bid >= bodyModel->boneCount) continue;
                        if (isLegBone[static_cast<size_t>(bid)]) legW += bw;
                        if (isArmBone[static_cast<size_t>(bid)]) armW += bw;
                    }
                    // Solo vertici appartenenti alle gambe/bacino; ignora braccia e mani.
                    if (armW >= 0.10f || legW < 0.35f) continue;
                } else {
                    if (std::fabs(bx) > 0.30f) continue;
                }
                const float r = std::sqrt(bx * bx + bz * bz);
                if (r < 1e-4f) continue;
                const int yBin = std::clamp(
                    static_cast<int>((by - kEnvMinY) / (kEnvMaxY - kEnvMinY) * (kYBands - 1)),
                    0, kYBands - 1);
                float a = std::atan2(bz, bx);
                if (a < 0.0f) a += 2.0f * PI;
                const int aBin = std::clamp(
                    static_cast<int>(a / (2.0f * PI) * kAngBins) % kAngBins,
                    0, kAngBins - 1);
                if (r > legMaxRad[yBin][aBin]) {
                    legMaxRad[yBin][aBin] = r;
                    hasLegEnvelope = true;
                }
            }
            // Spread each peak slightly into neighboring angle & height bins so the
            // skirt drapes smoothly over the knee instead of forming sharp spikes.
            if (hasLegEnvelope) {
                float smoothed[kYBands][kAngBins] = {};
                for (int yb = 0; yb < kYBands; ++yb) {
                    for (int ab = 0; ab < kAngBins; ++ab) {
                        float m = legMaxRad[yb][ab];
                        for (int dy = -1; dy <= 1; ++dy) {
                            const int ny = yb + dy;
                            if (ny < 0 || ny >= kYBands) continue;
                            for (int da = -1; da <= 1; ++da) {
                                const int na = (ab + da + kAngBins) % kAngBins;
                                const float w = (dy == 0 && da == 0) ? 1.0f : ((dy == 0 || da == 0) ? 0.94f : 0.86f);
                                m = std::max(m, legMaxRad[ny][na] * w);
                            }
                        }
                        smoothed[yb][ab] = m;
                    }
                }
                for (int yb = 0; yb < kYBands; ++yb)
                    for (int ab = 0; ab < kAngBins; ++ab)
                        legMaxRad[yb][ab] = smoothed[yb][ab];
            }
        }
    }

    for (int m = 0; m < garment->meshCount; ++m) {
        Mesh& mesh = garment->meshes[m];
        if (!mesh.vertices || mesh.vertexCount <= 0) continue;

        // Only simulate cloth on the skirt primitive (the mesh that reaches down below Y = 0.50).
        // Bodice (Y >= 0.90) and sleeves/bracers (Y >= 0.81) are left 100% untouched.
        float meshMinY = 1e30f;
        for (int vi = 0; vi < mesh.vertexCount; ++vi) {
            if (mesh.vertices[vi * 3 + 1] < meshMinY) meshMinY = mesh.vertices[vi * 3 + 1];
        }
        if (meshMinY >= 0.50f) continue;

        // Skinned models write posed vertices into animVertices; static models use vertices.
        float* targetVerts = mesh.animVertices ? mesh.animVertices : mesh.vertices;
        auto& prev = st.prevOffsets[static_cast<size_t>(m)];
        if (static_cast<int>(prev.size()) != mesh.vertexCount) {
            prev.assign(static_cast<size_t>(mesh.vertexCount), Vector3{ 0.0f, 0.0f, 0.0f });
        }

        bool anyChanged = false;
        for (int vi = 0; vi < mesh.vertexCount; ++vi) {
            const float restX = mesh.vertices[vi * 3 + 0];
            const float restY = mesh.vertices[vi * 3 + 1];
            const float restZ = mesh.vertices[vi * 3 + 2];

            // Undo previous frame's cloth offset if Raylib didn't re-run skinning this frame
            if (!animUpdatedThisFrame) {
                targetVerts[vi * 3 + 0] -= prev[vi].x;
                targetVerts[vi * 3 + 1] -= prev[vi].y;
                targetVerts[vi * 3 + 2] -= prev[vi].z;
            }

            // Only simulate cloth on skirt vertices below the waist (restY < 0.96)
            // and exclude arm bracers/sleeves (|restX| > 0.22 above Y = 0.78) and boots (restY < 0.12).
            if (restY >= 0.96f || restY < 0.12f || (restY > 0.78f && std::fabs(restX) > 0.22f)) {
                prev[vi] = Vector3{ 0.0f, 0.0f, 0.0f };
                continue;
            }

            const float flex = std::clamp((0.96f - restY) / 0.81f, 0.0f, 1.0f);
            const float w = flex * flex;

            const float radLen = std::sqrt(restX * restX + restZ * restZ);
            const float rx = (radLen > 1e-4f) ? (restX / radLen) : 0.0f;
            const float rz = (radLen > 1e-4f) ? (restZ / radLen) : 0.0f;
            const float ang = std::atan2(restZ, restX);

            // Fabric breeze & walk-cycle ripple
            const float ripple = std::sin(st.time * 3.8f + ang * 3.0f + restY * 4.5f)
                               * (0.006f + 0.014f * speedRatio) * w;
            const float flare = speedRatio * 0.028f * w;

            float ox = st.swayX * w + rx * (flare + ripple);
            float oz = st.swayZ * w + rz * (flare + ripple);
            float oy = swayMag * 0.06f * w; // hem lifts slightly as it swings

            // Leg collision guard: prevent cloth from being pushed inward past min radius
            const float minR = 0.155f + 0.12f * flex;
            float curX = targetVerts[vi * 3 + 0] + ox;
            float curY = targetVerts[vi * 3 + 1] + oy;
            float curZ = targetVerts[vi * 3 + 2] + oz;
            const float newR = std::sqrt(curX * curX + curZ * curZ);
            if (newR < minR && newR > 1e-4f) {
                const float push = (minR - newR) / newR;
                ox += curX * push;
                oz += curZ * push;
                curX = targetVerts[vi * 3 + 0] + ox;
                curZ = targetVerts[vi * 3 + 2] + oz;
            }

            // Hand & forearm capsule collision: gently indent skirt fabric inward around the player's arms
            // without ever flipping vertices across the center axis or tearing the waistband.
            if (hasHands) {
                const Vector3 hands[2]    = { leftHandModel, rightHandModel };
                const Vector3 forearms[2] = { leftForearmModel, rightForearmModel };
                constexpr float kArmRadius = 0.085f;
                const float waistRamp = std::clamp((0.95f - restY) / 0.12f, 0.0f, 1.0f);
                for (int hi = 0; hi < 2; ++hi) {
                    Vector3 closest = hands[hi];
                    if (hasForearms) {
                        const Vector3 seg = Vector3Subtract(hands[hi], forearms[hi]);
                        const float segLenSq = seg.x * seg.x + seg.y * seg.y + seg.z * seg.z;
                        if (segLenSq > 1e-6f) {
                            const Vector3 toPt = { curX - forearms[hi].x, curY - forearms[hi].y, curZ - forearms[hi].z };
                            const float proj = std::clamp((toPt.x * seg.x + toPt.y * seg.y + toPt.z * seg.z) / segLenSq, 0.0f, 1.0f);
                            closest = Vector3Add(forearms[hi], Vector3Scale(seg, proj));
                        }
                    }
                    const float dxH = curX - closest.x;
                    const float dyH = curY - closest.y;
                    const float dzH = curZ - closest.z;
                    const float distSq = dxH * dxH + dyH * dyH + dzH * dzH;
                    if (distSq < kArmRadius * kArmRadius) {
                        const float dist = std::sqrt(distSq);
                        const float rLen = std::sqrt(curX * curX + curZ * curZ);
                        if (rLen > 0.06f) {
                            const float pen = std::min((kArmRadius - dist) * waistRamp, rLen - 0.06f);
                            if (pen > 0.0f) {
                                ox -= (curX / rLen) * pen;
                                oz -= (curZ / rLen) * pen;
                                curX = targetVerts[vi * 3 + 0] + ox;
                                curZ = targetVerts[vi * 3 + 2] + oz;
                            }
                        }
                    }
                }
            }

            // Angular-envelope leg collision: push every skirt vertex strictly outside
            // the body/leg silhouette at its own height and angle, so walking legs always
            // carry the dress forward with zero clipping.
            if (hasLegEnvelope && curY >= kEnvMinY && curY <= kEnvMaxY) {
                const float kClothClearance = 0.036f + 0.032f * flex;
                const float yf = (curY - kEnvMinY) / (kEnvMaxY - kEnvMinY) * (kYBands - 1);
                const int y0 = std::clamp(static_cast<int>(std::floor(yf)), 0, kYBands - 1);
                const int y1 = std::min(y0 + 1, kYBands - 1);
                const float yt = yf - static_cast<float>(y0);

                float a = std::atan2(curZ, curX);
                if (a < 0.0f) a += 2.0f * PI;
                const float af = a / (2.0f * PI) * kAngBins;
                const int a0 = std::clamp(static_cast<int>(std::floor(af)) % kAngBins, 0, kAngBins - 1);
                const int a1 = (a0 + 1) % kAngBins;
                const float at = af - std::floor(af);

                const float r00 = legMaxRad[y0][a0];
                const float r01 = legMaxRad[y0][a1];
                const float r10 = legMaxRad[y1][a0];
                const float r11 = legMaxRad[y1][a1];
                const float envR = (r00 * (1.0f - at) + r01 * at) * (1.0f - yt)
                                 + (r10 * (1.0f - at) + r11 * at) * yt;

                const float cRad = std::sqrt(curX * curX + curZ * curZ);
                if (envR > 1e-4f && cRad > 1e-4f) {
                    const float requiredRad = envR + kClothClearance;
                    if (cRad < requiredRad) {
                        const float stretch = requiredRad - cRad;
                        ox += (curX / cRad) * stretch;
                        oz += (curZ / cRad) * stretch;
                    }
                }
            }

            targetVerts[vi * 3 + 0] += ox;
            targetVerts[vi * 3 + 1] += oy;
            targetVerts[vi * 3 + 2] += oz;
            prev[vi] = Vector3{ ox, oy, oz };
            anyChanged = true;
        }

        if (anyChanged && mesh.vboId && mesh.vboId[0] != 0) {
            rlUpdateVertexBuffer(mesh.vboId[0], targetVerts,
                                 mesh.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
        }
    }
}

void ClothPhysics::UpdateHairCloth(Model* hairModel, const Model* bodyModel, float dt, Vector3 worldVel,
                                   float visualYaw, bool animUpdatedThisFrame) {
    if (!hairModel || hairModel->meshCount <= 0 || dt <= 0.0f) return;
    dt = std::min(dt, 0.05f);

    // Find top of hair (crown) in rest space so scalp stays pinned while hanging strands sway
    float maxRestY = -1e30f;
    float minRestY =  1e30f;
    for (int m = 0; m < hairModel->meshCount; ++m) {
        const Mesh& mesh = hairModel->meshes[m];
        if (!mesh.vertices) continue;
        for (int vi = 0; vi < mesh.vertexCount; ++vi) {
            const float vy = mesh.vertices[vi * 3 + 1];
            if (vy > maxRestY) maxRestY = vy;
            if (vy < minRestY) minRestY = vy;
        }
    }
    // Ancoraggio allo scalpo vero, non alla cima dei capelli: con tagli
    // alti (Goku, Pompadour) misurare dalla cima faceva flettere anche i
    // lati attaccati alla testa e i capelli sembravano volare/staccarsi.
    // La cima della testa si ricava dal corpo (maschio ~1.87, femmina ~1.74).
    float headTopY = maxRestY;
    if (bodyModel) {
        float bodyMaxY = -1e30f;
        for (int m = 0; m < bodyModel->meshCount; ++m) {
            const Mesh& mesh = bodyModel->meshes[m];
            if (!mesh.vertices) continue;
            for (int vi = 0; vi < mesh.vertexCount; ++vi)
                bodyMaxY = std::max(bodyMaxY, mesh.vertices[vi * 3 + 1]);
        }
        if (bodyMaxY > 0.5f) headTopY = bodyMaxY;
    }
    const float pinnedY = headTopY - 0.19f; // sopra questa quota: attaccato allo scalpo
    if (minRestY > headTopY - 0.28f) {
        return; // taglio corto: niente che pende sotto il mento, niente fisica
    }

    SkirtClothState& st = s_clothStates[hairModel];
    st.time += dt;

    const float c = std::cos(visualYaw);
    const float s = std::sin(visualYaw);
    const float localVelX =  worldVel.x * c - worldVel.z * s;
    const float localVelZ =  worldVel.x * s + worldVel.z * c;
    const float speed = std::sqrt(localVelX * localVelX + localVelZ * localVelZ);
    const float speedRatio = std::min(speed / 4.5f, 1.0f);

    // Hair is lighter and slightly bouncier than a heavy skirt
    const float targetX = std::clamp(-localVelX * 0.032f, -0.13f, 0.13f);
    const float targetZ = std::clamp(-localVelZ * 0.032f, -0.13f, 0.13f);
    constexpr float kStiffness = 58.0f;
    constexpr float kDamping   = 6.2f;

    const float accX = (targetX - st.swayX) * kStiffness - st.velX * kDamping;
    const float accZ = (targetZ - st.swayZ) * kStiffness - st.velZ * kDamping;
    st.velX  += accX * dt;
    st.velZ  += accZ * dt;
    st.swayX += st.velX * dt;
    st.swayZ += st.velZ * dt;

    if (static_cast<int>(st.prevOffsets.size()) != hairModel->meshCount) {
        st.prevOffsets.assign(static_cast<size_t>(hairModel->meshCount), {});
    }

    // Collect animated upper-body vertices (back, shoulders, neck, head) so hair never clips into body
    std::vector<Vector3> upperBodyVerts;
    if (bodyModel && bodyModel->meshCount > 0) {
        int bestMesh = 0;
        int bestCount = 0;
        for (int bmIdx = 0; bmIdx < bodyModel->meshCount; ++bmIdx) {
            if (bodyModel->meshes[bmIdx].vertexCount > bestCount) {
                bestCount = bodyModel->meshes[bmIdx].vertexCount;
                bestMesh = bmIdx;
            }
        }
        const Mesh& bMesh = bodyModel->meshes[bestMesh];
        const float* bv = bMesh.animVertices ? bMesh.animVertices : bMesh.vertices;
        if (bv) {
            upperBodyVerts.reserve(512);
            for (int bi = 0; bi < bMesh.vertexCount; ++bi) {
                const float bx = bv[bi * 3 + 0];
                const float by = bv[bi * 3 + 1];
                const float bz = bv[bi * 3 + 2];
                if (by >= headTopY - 0.62f && by <= headTopY - 0.30f && std::fabs(bx) < 0.30f) {
                    upperBodyVerts.push_back(Vector3{ bx, by, bz });
                }
            }
        }
    }

    const float swayMag = std::sqrt(st.swayX * st.swayX + st.swayZ * st.swayZ);

    for (int m = 0; m < hairModel->meshCount; ++m) {
        Mesh& mesh = hairModel->meshes[m];
        if (!mesh.vertices || mesh.vertexCount <= 0) continue;

        float* targetVerts = mesh.animVertices ? mesh.animVertices : mesh.vertices;
        auto& prev = st.prevOffsets[static_cast<size_t>(m)];
        if (static_cast<int>(prev.size()) != mesh.vertexCount) {
            prev.assign(static_cast<size_t>(mesh.vertexCount), Vector3{ 0.0f, 0.0f, 0.0f });
        }

        bool anyChanged = false;
        for (int vi = 0; vi < mesh.vertexCount; ++vi) {
            const float restX = mesh.vertices[vi * 3 + 0];
            const float restY = mesh.vertices[vi * 3 + 1];
            const float restZ = mesh.vertices[vi * 3 + 2];

            if (!animUpdatedThisFrame) {
                targetVerts[vi * 3 + 0] -= prev[vi].x;
                targetVerts[vi * 3 + 1] -= prev[vi].y;
                targetVerts[vi * 3 + 2] -= prev[vi].z;
            }

            if (restY >= pinnedY) {
                prev[vi] = Vector3{ 0.0f, 0.0f, 0.0f };
                continue;
            }

            const float flex = std::clamp((pinnedY - restY) / 0.30f, 0.0f, 1.0f);
            const float w = flex * flex;

            const float ang = std::atan2(restZ, restX);
            const float ripple = std::sin(st.time * 4.5f + ang * 2.0f + restY * 6.0f)
                               * (0.002f + 0.008f * speedRatio) * w;

            float ox = st.swayX * w + std::cos(ang) * ripple;
            float oz = st.swayZ * w + std::sin(ang) * ripple;
            // Gravita': le punte pendono verso il basso (prima oy era solo
            // positivo e le sollevava: effetto capelli che volano). In
            // movimento il vento le solleva appena, mai sopra il riposo.
            float oy = (-0.014f + swayMag * 0.05f) * w;
            if (oy > 0.0f) oy = 0.0f;

            // Body/neck/shoulder collision: push hair outward if it gets too close to skin
            if (!upperBodyVerts.empty() && restY < headTopY - 0.32f) {
                float curX = targetVerts[vi * 3 + 0] + ox;
                float curY = targetVerts[vi * 3 + 1] + oy;
                float curZ = targetVerts[vi * 3 + 2] + oz;
                constexpr float kHairClearance = 0.012f;
                constexpr float kInfluence     = 0.070f;
                float bestPushX = 0.0f, bestPushY = 0.0f, bestPushZ = 0.0f;
                float maxPush = 0.0f;
                for (const Vector3& bp : upperBodyVerts) {
                    const float dy = curY - bp.y;
                    if (std::fabs(dy) > 0.075f) continue;
                    const float dx = curX - bp.x;
                    const float dz = curZ - bp.z;
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 > kInfluence * kInfluence) continue;

                    // Compare radial distance from torso/neck spine axis (0, curY, 0.02)
                    const float bRad = std::sqrt(bp.x * bp.x + (bp.z - 0.02f) * (bp.z - 0.02f));
                    const float cRad = std::sqrt(curX * curX + (curZ - 0.02f) * (curZ - 0.02f));
                    const float reqRad = bRad + kHairClearance;
                    if (cRad < reqRad && cRad > 1e-4f) {
                        const float push = reqRad - cRad;
                        if (push > maxPush) {
                            maxPush = push;
                            bestPushX = (curX / cRad) * push;
                            bestPushZ = ((curZ - 0.02f) / cRad) * push;
                            bestPushY = 0.0f; // mai spingere in alto
                        }
                    }
                }
                ox += bestPushX;
                oy += bestPushY;
                oz += bestPushZ;
            }

            targetVerts[vi * 3 + 0] += ox;
            targetVerts[vi * 3 + 1] += oy;
            targetVerts[vi * 3 + 2] += oz;
            prev[vi] = Vector3{ ox, oy, oz };
            anyChanged = true;
        }

        if (anyChanged && mesh.vboId && mesh.vboId[0] != 0) {
            rlUpdateVertexBuffer(mesh.vboId[0], targetVerts,
                                 mesh.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
        }
    }
}

// ---------------------------------------------------------------------------
// Mantello
// ---------------------------------------------------------------------------
namespace {
constexpr int kCapeVerts = CapeCloth::kCols * CapeCloth::kRows;
constexpr int kCapeQuads = (CapeCloth::kCols - 1) * (CapeCloth::kRows - 1);
constexpr float kCapeStep = 1.0f / 120.0f;
}

CapeCloth::~CapeCloth() {
    if (m_mesh.vaoId != 0 && IsWindowReady()) UnloadMesh(m_mesh);
}

void CapeCloth::Reset(const Vector3* restPose) {
    m_pos.assign(restPose, restPose + kCapeVerts);
    m_prev = m_pos;
    m_links.clear();
    auto link = [this, restPose](int a, int b, float stiffness) {
        m_links.push_back({ a, b, Vector3Distance(restPose[a], restPose[b]), stiffness });
    };
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            const int i = r * kCols + c;
            if (c + 1 < kCols) link(i, i + 1, 0.9f);              // trama
            if (r + 1 < kRows) link(i, i + kCols, 1.0f);          // ordito
            if (c + 1 < kCols && r + 1 < kRows) {                 // diagonali
                link(i, i + kCols + 1, 0.35f);
                link(i + 1, i + kCols, 0.35f);
            }
            if (c + 2 < kCols) link(i, i + 2, 0.12f);             // piega
            if (r + 2 < kRows) link(i, i + 2 * kCols, 0.12f);
        }
    }
}

void CapeCloth::Update(float dt, const Vector3* pins, const Vector3* restPose,
                       Vector3 back, const std::vector<CapeCapsule>& body, float groundY) {
    // Primo frame o teletrasporto (cambio piano, snap): riparte da fermo.
    if (m_pos.empty() || Vector3Distance(m_pos[kCols / 2], pins[kCols / 2]) > 0.8f) {
        Reset(restPose);
        m_accumulator = kCapeStep;
    }
    m_accumulator += std::min(dt, 0.05f);

    const Vector3 side = { back.z, 0.0f, -back.x };
    const Vector3 top = Vector3Scale(Vector3Add(pins[0], pins[kCols - 1]), 0.5f);

    while (m_accumulator >= kCapeStep) {
        m_accumulator -= kCapeStep;
        m_time += kCapeStep;

        for (int i = kCols; i < kCapeVerts; ++i) {
            const Vector3 p = m_pos[i];
            Vector3 vel = Vector3Scale(Vector3Subtract(p, m_prev[i]), 0.975f);
            // Peso + brezza leggera verso dietro.
            const float wind = 0.5f + 0.5f * std::sin(m_time * 2.3f + (i % kCols) * 0.55f + (i / kCols) * 0.35f);
            Vector3 acc = Vector3Scale(back, 0.6f * wind);
            acc.y -= 9.81f;
            // Richiamo morbido alla forma a campana, per non accartocciarsi.
            acc = Vector3Add(acc, Vector3Scale(Vector3Subtract(restPose[i], p), 7.0f));
            m_prev[i] = p;
            m_pos[i] = Vector3Add(Vector3Add(p, vel), Vector3Scale(acc, kCapeStep * kCapeStep));
        }

        for (int iter = 0; iter < 5; ++iter) {
            for (int c = 0; c < kCols; ++c) m_pos[c] = pins[c];
            for (const Link& l : m_links) {
                const Vector3 d = Vector3Subtract(m_pos[l.b], m_pos[l.a]);
                const float len = Vector3Length(d);
                if (len < 1e-5f) continue;
                const float wa = l.a < kCols ? 0.0f : 1.0f;
                const float wb = l.b < kCols ? 0.0f : 1.0f;
                if (wa + wb == 0.0f) continue;
                const Vector3 corr = Vector3Scale(d, (len - l.rest) / len * l.stiffness / (wa + wb));
                m_pos[l.a] = Vector3Add(m_pos[l.a], Vector3Scale(corr, wa));
                m_pos[l.b] = Vector3Subtract(m_pos[l.b], Vector3Scale(corr, wb));
            }
            for (int i = kCols; i < kCapeVerts; ++i) {
                Vector3& p = m_pos[i];
                for (const CapeCapsule& cap : body) {
                    const Vector3 ab = Vector3Subtract(cap.b, cap.a);
                    const float len2 = Vector3LengthSqr(ab);
                    const float t = len2 > 1e-6f
                        ? Clamp(Vector3DotProduct(Vector3Subtract(p, cap.a), ab) / len2, 0.0f, 1.0f) : 0.0f;
                    const Vector3 q = Vector3Add(cap.a, Vector3Scale(ab, t));
                    const Vector3 d = Vector3Subtract(p, q);
                    const float dist = Vector3Length(d);
                    if (dist < cap.radius && dist > 1e-5f)
                        p = Vector3Add(q, Vector3Scale(d, cap.radius / dist));
                }
                // Il mantello non passa mai davanti alla schiena.
                const Vector3 rel = Vector3Subtract(p, top);
                const float depth = Vector3DotProduct(rel, back);
                if (std::fabs(Vector3DotProduct(rel, side)) < 0.55f && depth < -0.02f)
                    p = Vector3Add(p, Vector3Scale(back, -0.02f - depth));
                p.y = std::max(p.y, groundY + 0.015f);
            }
        }
        for (int c = 0; c < kCols; ++c) m_pos[c] = m_prev[c] = pins[c];
    }
    UpdateMesh();
}

void CapeCloth::UpdateMesh() {
    const bool first = m_mesh.vertices == nullptr;
    if (first) {
        m_mesh.vertexCount = kCapeVerts * 2;          // fodera + esterno
        m_mesh.triangleCount = kCapeQuads * 4;
        m_mesh.vertices = static_cast<float*>(MemAlloc(m_mesh.vertexCount * 3 * sizeof(float)));
        m_mesh.normals = static_cast<float*>(MemAlloc(m_mesh.vertexCount * 3 * sizeof(float)));
        m_mesh.texcoords = static_cast<float*>(MemAlloc(m_mesh.vertexCount * 2 * sizeof(float)));
        m_mesh.indices = static_cast<unsigned short*>(MemAlloc(m_mesh.triangleCount * 3 * sizeof(unsigned short)));
        // Zone a tinta unita dell'atlante del cavaliere (1024x1024).
        for (int side = 0; side < 2; ++side) {
            const float u0 = side == 0 ? 40.0f : 250.0f, u1 = side == 0 ? 180.0f : 330.0f;
            const float v0 = side == 0 ? 660.0f : 710.0f, v1 = side == 0 ? 860.0f : 870.0f;
            for (int i = 0; i < kCapeVerts; ++i) {
                const int o = (side * kCapeVerts + i) * 2;
                m_mesh.texcoords[o] = (u0 + (u1 - u0) * (i % kCols) / float(kCols - 1)) / 1024.0f;
                m_mesh.texcoords[o + 1] = (v0 + (v1 - v0) * (i / kCols) / float(kRows - 1)) / 1024.0f;
            }
        }
        int k = 0;
        for (int side = 0; side < 2; ++side) {
            const int base = side * kCapeVerts;
            for (int r = 0; r + 1 < kRows; ++r) {
                for (int c = 0; c + 1 < kCols; ++c) {
                    const int a = base + r * kCols + c, b = a + 1, d = a + kCols, e = d + 1;
                    // side 0 = esterno (guarda dietro), side 1 = fodera rossa
                    const int tri[6] = { a, d, b,  b, d, e };
                    for (int t = 0; t < 6; t += 3) {
                        m_mesh.indices[k++] = static_cast<unsigned short>(tri[t]);
                        m_mesh.indices[k++] = static_cast<unsigned short>(tri[t + (side == 0 ? 2 : 1)]);
                        m_mesh.indices[k++] = static_cast<unsigned short>(tri[t + (side == 0 ? 1 : 2)]);
                    }
                }
            }
        }
    }
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            const int i = r * kCols + c;
            const Vector3 dx = Vector3Subtract(m_pos[r * kCols + std::min(c + 1, kCols - 1)],
                                               m_pos[r * kCols + std::max(c - 1, 0)]);
            const Vector3 dy = Vector3Subtract(m_pos[std::min(r + 1, kRows - 1) * kCols + c],
                                               m_pos[std::max(r - 1, 0) * kCols + c]);
            // c va dalla destra alla sinistra del personaggio:
            // dx x dy punta fuori dalla schiena.
            const Vector3 n = Vector3Normalize(Vector3CrossProduct(dx, dy));
            for (int side = 0; side < 2; ++side) {
                const float s = side == 0 ? 1.0f : -1.0f;
                const int o = (side * kCapeVerts + i) * 3;
                const Vector3 p = Vector3Add(m_pos[i], Vector3Scale(n, 0.004f * s));
                m_mesh.vertices[o] = p.x; m_mesh.vertices[o + 1] = p.y; m_mesh.vertices[o + 2] = p.z;
                m_mesh.normals[o] = n.x * s; m_mesh.normals[o + 1] = n.y * s; m_mesh.normals[o + 2] = n.z * s;
            }
        }
    }
    if (first) {
        UploadMesh(&m_mesh, true);
    } else {
        UpdateMeshBuffer(m_mesh, 0, m_mesh.vertices, m_mesh.vertexCount * 3 * sizeof(float), 0);
        UpdateMeshBuffer(m_mesh, 2, m_mesh.normals, m_mesh.vertexCount * 3 * sizeof(float), 0);
    }
}

void CapeCloth::Draw(const Material& material) {
    if (m_mesh.vaoId != 0) DrawMesh(m_mesh, material, MatrixIdentity());
}
