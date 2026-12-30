#include "entities/Player.h"
#include "rendering/ItemVisuals.h"
#include "../physics/ClothPhysics.h"
#include <raymath.h>
#include <rlgl.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <core/Items.h>

Player::Player() {
    m_position.x = 0; m_position.y = 0; m_position.z = 0;
    m_target.x = 0; m_target.y = 0; m_target.z = 0;
    m_moving = false;
    m_pathIndex = 0;
}

void Player::Update(float dt) {
    const Vector3 posBefore = m_position; // visual animation only: measures the distance really covered
    if (!m_path.empty() && m_pathIndex < m_path.size()) {
        float remainingStep = m_speed * dt;

        while (remainingStep > 0.0f && m_pathIndex < m_path.size()) {
            const PathNode& node = m_path[m_pathIndex];
            float targetX = node.x * m_tileSize + m_tileSize * 0.5f;
            float targetZ = node.z * m_tileSize + m_tileSize * 0.5f;
            float targetY = node.y;

            float dx = targetX - m_position.x;
            float dy = targetY - m_position.y;
            float dz = targetZ - m_position.z;
            float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

            if (dist <= remainingStep || dist < 0.001f) {
                // Raggiunto il waypoint corrente: consuma lo spazio percorso e passa al successivo senza fermarsi o scattare
                m_position.x = targetX;
                m_position.y = targetY;
                m_position.z = targetZ;
                remainingStep -= dist;
                m_pathIndex++;

                if (m_pathIndex < m_path.size()) {
                    const PathNode& next = m_path[m_pathIndex];
                    m_target.x = next.x * m_tileSize + m_tileSize * 0.5f;
                    m_target.y = next.y;
                    m_target.z = next.z * m_tileSize + m_tileSize * 0.5f;
                } else {
                    m_path.clear();
                    m_pathIndex = 0;
                    m_moving = false;
                    break;
                }
            } else {
                // Spostamento fluido verso il waypoint corrente
                float ratio = remainingStep / dist;
                m_position.x += dx * ratio;
                m_position.y += dy * ratio;
                m_position.z += dz * ratio;
                remainingStep = 0.0f;
            }
        }
    } else if (m_moving) {
        // Fallback direct movement (MoveToTile)
        float dx = m_target.x - m_position.x;
        float dy = m_target.y - m_position.y;
        float dz = m_target.z - m_position.z;
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        float step = m_speed * dt;
        if (dist <= step || dist < 0.01f) {
            m_position = m_target;
            m_moving = false;
        } else {
            float ratio = step / dist;
            m_position.x += dx * ratio;
            m_position.y += dy * ratio;
            m_position.z += dz * ratio;
        }
    }

    // Visual only: reads the final position, never writes gameplay state.
    UpdateVisual(dt, posBefore);

    for (auto it = m_arrowProjectiles.begin(); it != m_arrowProjectiles.end();) {
        if (!it->Update(dt)) it = m_arrowProjectiles.erase(it);
        else ++it;
    }
}

void Player::MoveBy(Vector3 displacement, float deltaTime) {
    const Vector3 posBefore = m_position;
    m_path.clear();
    m_pathIndex = 0;
    const float distance = std::sqrt(displacement.x * displacement.x + displacement.z * displacement.z);
    if (distance > 0.0001f) {
        m_position.x += displacement.x;
        m_position.y += displacement.y;
        m_position.z += displacement.z;
        m_target = { m_position.x + displacement.x, m_position.y, m_position.z + displacement.z };
        m_moving = true;
    } else {
        m_target = m_position;
        m_moving = false;
    }
    UpdateVisual(deltaTime, posBefore);
}

void Player::SetModel(Model* model) {
    m_model = nullptr;
    m_handBoneR = -1;
    m_handBoneL = -1;
    m_chestBone = -1;
    m_forearmBoneR = -1;
    m_forearmBoneL = -1;
    m_armBoneR = -1;
    m_armBoneL = -1;
    // Animations must be (re)attached after the model.
    m_animsValid = false;
    m_animState = AnimState::Idle;
    m_animPhase = 0.0f;
    m_appliedClip = -1;
    m_appliedFrame = -1;
    m_appliedPhase = -1.0f;
    m_fadeFromClip = -1;
    m_fadeDuration = 0.0f;
    m_fadeTimer = 0.0f;
    m_appliedFadeAlpha = 1.0f;
    if (!model || model->meshCount == 0) return;

    // Calcola la bounding box direttamente dai vertici raw della mesh principale.
    // NON usare GetModelBoundingBox() perche' dopo la skinning (UpdateModelAnimation)
    // i vertici vengono spostati nelle pose delle ossa che sono in unita' diverse.
    // Usiamo la mesh con piu' vertici (il corpo principale) per misurare l'altezza.
    BoundingBox bb = { {0,0,0}, {0,0,0} };
    {
        int bestMesh = 0;
        int bestCount = 0;
        for (int mi = 0; mi < model->meshCount; ++mi) {
            if (model->meshes[mi].vertexCount > bestCount) {
                bestCount = model->meshes[mi].vertexCount;
                bestMesh = mi;
            }
        }
        const Mesh& mesh = model->meshes[bestMesh];
        if (mesh.vertexCount > 0 && mesh.vertices) {
            bb.min = { mesh.vertices[0], mesh.vertices[1], mesh.vertices[2] };
            bb.max = bb.min;
            for (int vi = 1; vi < mesh.vertexCount; ++vi) {
                float x = mesh.vertices[vi*3+0];
                float y = mesh.vertices[vi*3+1];
                float z = mesh.vertices[vi*3+2];
                if (x < bb.min.x) bb.min.x = x;
                if (y < bb.min.y) bb.min.y = y;
                if (z < bb.min.z) bb.min.z = z;
                if (x > bb.max.x) bb.max.x = x;
                if (y > bb.max.y) bb.max.y = y;
                if (z > bb.max.z) bb.max.z = z;
            }
        }
    }
    const float h = bb.max.y - bb.min.y;
    if (h <= 0.0001f) {
        TraceLog(LOG_WARNING, "[PLAYER MODEL] degenerate bounding box, keeping fallback visual");
        return;
    }
    m_model = model;
    m_modelBounds = bb;
    m_bodyFilter.Build(*m_model);

    // Hand bones: where the items held in the hands are attached.
    // Preferiamo RightHandMiddle1 / LeftHandMiddle1 (il palmo/centro della mano).
    // In Mixamo, 'RightHand'/'LeftHand' corrisponde esattamente all'articolazione del polso!
    for (int i = 0; i < model->boneCount; ++i) {
        if (std::strcmp(model->bones[i].name, "mixamorig:RightHandMiddle1") == 0) {
            m_handBoneR = i;
        } else if (std::strcmp(model->bones[i].name, "mixamorig:LeftHandMiddle1") == 0) {
            m_handBoneL = i;
        } else if (std::strcmp(model->bones[i].name, "Chest") == 0 ||
                   std::strcmp(model->bones[i].name, "mixamorig:Spine2") == 0) {
            m_chestBone = i;
        } else if (std::strcmp(model->bones[i].name, "mixamorig:RightForeArm") == 0) {
            m_forearmBoneR = i;
        } else if (std::strcmp(model->bones[i].name, "mixamorig:LeftForeArm") == 0) {
            m_forearmBoneL = i;
        } else if (std::strcmp(model->bones[i].name, "mixamorig:RightArm") == 0) {
            m_armBoneR = i;
        } else if (std::strcmp(model->bones[i].name, "mixamorig:LeftArm") == 0) {
            m_armBoneL = i;
        } else if (std::strcmp(model->bones[i].name, "mixamorig:LeftHand") == 0) {
            m_wristBoneL = i;
        }
    }
    // Fallback a RightHand/LeftHand se le ossa delle dita/palmo non esistono
    if (m_handBoneR < 0 || m_handBoneL < 0) {
        for (int i = 0; i < model->boneCount; ++i) {
            if (m_handBoneR < 0 && (std::strcmp(model->bones[i].name, "Hand.R") == 0 ||
                                    std::strcmp(model->bones[i].name, "mixamorig:RightHand") == 0)) {
                m_handBoneR = i;
            } else if (m_handBoneL < 0 && (std::strcmp(model->bones[i].name, "Hand.L") == 0 ||
                                           std::strcmp(model->bones[i].name, "mixamorig:LeftHand") == 0)) {
                m_handBoneL = i;
            }
        }
    }
    if (m_handBoneR < 0 || m_handBoneL < 0) {
        TraceLog(LOG_WARNING, "[PLAYER MODEL] bone Hand.R/Hand.L not found (R=%d L=%d): items will not be drawn in the hands",
                 m_handBoneR, m_handBoneL);
    }

    const float scale = (kVisualHeightMeters * m_tileSize) / h;
    const float w = (bb.max.x - bb.min.x) * scale;
    const float d = (bb.max.z - bb.min.z) * scale;
    TraceLog(LOG_INFO, "[PLAYER MODEL] bbox size=(%.3f, %.3f, %.3f) min.y=%.3f -> scale=%.4f, world size=(%.3f x %.3f x %.3f)",
             bb.max.x - bb.min.x, h, bb.max.z - bb.min.z, bb.min.y, scale, w, h * scale, d);
    if (w > kVisualFootprintMeters * m_tileSize + 0.01f || d > kVisualFootprintMeters * m_tileSize + 0.01f) {
        TraceLog(LOG_WARNING, "[PLAYER MODEL] footprint %.3f x %.3f exceeds %.2f m", w, d, kVisualFootprintMeters * m_tileSize);
    }
    if (std::fabs(bb.min.y) > 0.01f) {
        TraceLog(LOG_WARNING, "[PLAYER MODEL] model origin is %.3f above/below the feet; compensated using the bounding box", bb.min.y);
    }
}

float Player::ModelScale() const {
    const float h = m_modelBounds.max.y - m_modelBounds.min.y;
    return (m_model && h > 0.0001f) ? (kVisualHeightMeters * m_tileSize) / h : 1.0f;
}

void Player::SetAnimations(ModelAnimation* anims, int count) {
    m_anims = anims;
    m_animCount = count;
    m_animsValid = false;
    m_clipOk.fill(false);
    m_hurtClipIndex = -1;
    m_animState = AnimState::Idle;
    m_animPhase = 0.0f;
    m_appliedClip = -1;
    m_appliedFrame = -1;
    m_appliedPhase = -1.0f;
    m_fadeFromClip = -1;
    m_fadeDuration = 0.0f;
    m_fadeTimer = 0.0f;
    m_appliedFadeAlpha = 1.0f;

    if (!m_model || !anims || count <= 0) {
        TraceLog(LOG_WARNING, "[PLAYER ANIM] need a model and at least 1 clip, got %d: static pose", count);
        return;
    }

    m_clipOk.fill(false);

    // Trova le clip per nome all'interno dell'array anims
    auto findClipIndex = [&](const std::string& pattern, const std::string& exclude = "") -> int {
        // Prima cerca una corrispondenza esatta (es. "Idle" prima di "_MixamoLibrary_Idle").
        for (int i = 0; i < count; ++i) {
            if (anims[i].frameCount <= 0 || !IsModelAnimationValid(*m_model, anims[i])) continue;
            const std::string name = anims[i].name ? anims[i].name : "";
            if (name == pattern) return i;
        }
        // Poi cerca suffissi "_<pattern>" (es. "male_armature_Attack" senza confondere "Attack1H").
        const std::string suffix = "_" + pattern;
        for (int i = 0; i < count; ++i) {
            if (anims[i].frameCount <= 0 || !IsModelAnimationValid(*m_model, anims[i])) continue;
            const std::string name = anims[i].name ? anims[i].name : "";
            if (!exclude.empty() && name.find(exclude) != std::string::npos) continue;
            if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
                return i;
            }
        }
        for (int i = 0; i < count; ++i) {
            if (anims[i].frameCount <= 0 || !IsModelAnimationValid(*m_model, anims[i])) continue;
            const std::string name = anims[i].name ? anims[i].name : "";
            if (!exclude.empty() && name.find(exclude) != std::string::npos) continue;
            if (name.find(pattern) != std::string::npos) return i;
        }
        return -1;
    };

    int idleIdx = findClipIndex("Idle");
    int walkIdx = findClipIndex("Walk");
    int hurtIdx = findClipIndex("Hurt");
    int attack1HIdx = findClipIndex("Attack1H");
    int attack2HIdx = findClipIndex("Attack2H");
    int bowIdx = findClipIndex("Bow");
    int torchIdleIdx = findClipIndex("TorchIdle");
    int torchWalkIdx = findClipIndex("TorchWalk");
    int bowDrawIdx = findClipIndex("BowDraw");
    int bowShootIdx = findClipIndex("BowShoot");
    int attackIdx = findClipIndex("Attack", "1H");

    // Se il modello ha clip nominate (es. Idle/Walk/Hurt da Blender/Mixamo), non fare fallback per indice
    // su slot come l'indice 2 ("Armature|mixamo.com|Layer0") che altrimenti verrebbe scambiato per Attack.
    const bool hasNamedClips = (idleIdx >= 0 || walkIdx >= 0 || hurtIdx >= 0 || attackIdx >= 0 ||
                                attack1HIdx >= 0 || attack2HIdx >= 0 || bowIdx >= 0);
    if (!hasNamedClips) {
        if (idleIdx < 0 && count > kAnimIdle && anims[kAnimIdle].frameCount > 0 && IsModelAnimationValid(*m_model, anims[kAnimIdle])) idleIdx = kAnimIdle;
        if (walkIdx < 0 && count > kAnimWalk && walkIdx != hurtIdx && anims[kAnimWalk].frameCount > 0 && IsModelAnimationValid(*m_model, anims[kAnimWalk])) walkIdx = kAnimWalk;
        if (hurtIdx < 0 && count > kAnimHurt && anims[kAnimHurt].frameCount > 0 && IsModelAnimationValid(*m_model, anims[kAnimHurt])) hurtIdx = kAnimHurt;
        if (attackIdx < 0 && count > kAnimAttack && kAnimAttack != hurtIdx && kAnimAttack != walkIdx && kAnimAttack != idleIdx &&
            anims[kAnimAttack].frameCount > 0 && IsModelAnimationValid(*m_model, anims[kAnimAttack])) {
            attackIdx = kAnimAttack;
        }
    }

    // Riordina l'array anims in modo che kAnimIdle=0, kAnimWalk=1, kAnimAttack=2, kAnimHurt=3, Attack1H=4, Attack2H=5, Bow=6
    // senza mai confondere Hurt con Attack quando il file ha solo 3 clip (Idle, Walk, Hurt).
    std::vector<ModelAnimation> reordered(kAnimClipCount);
    std::vector<bool> slotFilled(kAnimClipCount, false);

    if (idleIdx >= 0 && kAnimIdle < count) { reordered[kAnimIdle] = anims[idleIdx]; slotFilled[kAnimIdle] = true; }
    if (walkIdx >= 0 && kAnimWalk < count) { reordered[kAnimWalk] = anims[walkIdx]; slotFilled[kAnimWalk] = true; }
    if (attackIdx >= 0 && kAnimAttack < count) { reordered[kAnimAttack] = anims[attackIdx]; slotFilled[kAnimAttack] = true; }
    if (hurtIdx >= 0) {
        if (kAnimHurt < count) {
            reordered[kAnimHurt] = anims[hurtIdx];
            slotFilled[kAnimHurt] = true;
            m_hurtClipIndex = kAnimHurt;
        } else if (hurtIdx < count && !slotFilled[hurtIdx]) {
            m_hurtClipIndex = hurtIdx;
        }
    }
    if (attack1HIdx >= 0 && kAnimAttack1H < count) { reordered[kAnimAttack1H] = anims[attack1HIdx]; slotFilled[kAnimAttack1H] = true; }
    if (attack2HIdx >= 0 && kAnimAttack2H < count) { reordered[kAnimAttack2H] = anims[attack2HIdx]; slotFilled[kAnimAttack2H] = true; }
    if (bowIdx >= 0 && kAnimBow < count) { reordered[kAnimBow] = anims[bowIdx]; slotFilled[kAnimBow] = true; }
    if (torchIdleIdx >= 0 && kAnimTorchIdle < count) { reordered[kAnimTorchIdle] = anims[torchIdleIdx]; slotFilled[kAnimTorchIdle] = true; }
    if (torchWalkIdx >= 0 && kAnimTorchWalk < count) { reordered[kAnimTorchWalk] = anims[torchWalkIdx]; slotFilled[kAnimTorchWalk] = true; }
    if (bowDrawIdx >= 0 && kAnimBowDraw < count) { reordered[kAnimBowDraw] = anims[bowDrawIdx]; slotFilled[kAnimBowDraw] = true; }
    if (bowShootIdx >= 0 && kAnimBowShoot < count) { reordered[kAnimBowShoot] = anims[bowShootIdx]; slotFilled[kAnimBowShoot] = true; }

    // Copia in un buffer privato del Player invece di modificare anims[] condiviso
    // con AssetManager/NPC/mob (prima riordinare in-place corrompeva le clip degli NPC).
    m_reorderedAnims.assign(anims, anims + count);
    for (int i = 0; i < kAnimClipCount && i < count; ++i) {
        if (slotFilled[i]) {
            m_reorderedAnims[static_cast<size_t>(i)] = reordered[static_cast<size_t>(i)];
            m_clipOk[static_cast<size_t>(i)] = true;
        }
    }
    m_anims = m_reorderedAnims.data();

    // Idle is the only strictly required clip to enable animations
    if (!m_clipOk[static_cast<size_t>(kAnimIdle)]) {
        TraceLog(LOG_WARNING, "[PLAYER ANIM] Idle clip does not match player model: static pose");
        return;
    }
    m_animsValid = true;
    TraceLog(LOG_INFO, "[PLAYER ANIM] %d clips in file (Idle=%d Walk=%d Attack=%d frames); Hurt %s, Attack1H %s, Attack2H %s, Bow %s",
             count, m_anims[kAnimIdle].frameCount,
             HasClip(kAnimWalk) ? m_anims[kAnimWalk].frameCount : 0,
             HasClip(kAnimAttack) ? m_anims[kAnimAttack].frameCount : 0,
             HasClip(kAnimHurt) ? "ok" : "missing", HasClip(kAnimAttack1H) ? "ok" : "missing",
             HasClip(kAnimAttack2H) ? "ok" : "missing", HasClip(kAnimBow) ? "ok" : "missing");
    ApplyClipPose(kAnimIdle, 0.0f);
}

float Player::ClipDuration(int clip) {
    switch (clip) {
        case kAnimIdle:     return kIdleDurationSec;
        case kAnimHurt:     return kHurtDurationSec;
        case kAnimAttack1H: return kAttack1HDurationSec;
        case kAnimAttack2H: return kAttack2HDurationSec;
        case kAnimBow:      return kBowDurationSec;
        case kAnimTorchIdle: return kTorchIdleDurationSec;
        case kAnimTorchWalk: return kTorchWalkDurationSec;
        case kAnimBowDraw:   return kBowDrawDurationSec;
        case kAnimBowShoot:  return kBowShootDurationSec;
        default:            return kAttackDurationSec;
    }
}

int Player::LocomotionClip(bool moving) const {
    if (HasTorchEquipped()) {
        if (moving && HasClip(kAnimTorchWalk)) return kAnimTorchWalk;
        if (!moving && HasClip(kAnimTorchIdle)) return kAnimTorchIdle;
    }
    return moving ? kAnimWalk : kAnimIdle;
}

// The grip of the equipped weapon picks the clip. A missing TwoHanded clip falls back to Attack1H (sword slash) before unarmed Attack.
int Player::AttackClipFor(core::WeaponGrip grip) const {
    int clip = kAnimAttack;
    switch (grip) {
        case core::WeaponGrip::OneHanded: clip = kAnimAttack1H; break;
        case core::WeaponGrip::TwoHanded:
            clip = HasClip(kAnimAttack2H) ? kAnimAttack2H : kAnimAttack1H;
            break;
        case core::WeaponGrip::Bow:
            clip = HasClip(kAnimBowDraw) ? kAnimBowDraw : kAnimBow;
            break;
        case core::WeaponGrip::Unarmed:   clip = kAnimAttack;   break;
    }
    return HasClip(clip) ? clip : kAnimAttack;
}

bool Player::StartAttack(Vector3 targetWorld, std::function<void()> onImpact) {
    if (!m_model || !m_animsValid || m_animState == AnimState::Attack || m_animState == AnimState::Hurt) return false;
    if (m_character.ActiveWeapon().grip == core::WeaponGrip::Bow &&
        m_character.QuiverArrowCount() == 0) return false;
    const float dx = targetWorld.x - m_position.x;
    const float dz = targetWorld.z - m_position.z;
    // Target on top of the player: keep the current facing.
    m_attackYaw = (dx * dx + dz * dz > 1e-6f) ? std::atan2(dx, dz) : m_visualYaw;
    m_attackTarget = targetWorld;
    m_pendingAttackImpact = std::move(onImpact);
    m_bowReleaseFired = false;
    m_playClip = AttackClipFor(m_character.ActiveWeapon().grip);
    m_animState = AnimState::Attack;
    m_animPhase = 0.0f;
    return true;
}

void Player::PlayHurt() {
    if (!m_model || !m_animsValid || m_hurtClipIndex < 0 || m_hurtClipIndex >= m_animCount) return;
    m_playClip = m_hurtClipIndex;
    m_animState = AnimState::Hurt;   // interrupts an attack in progress
    m_animPhase = 0.0f;
}

void Player::SampleClipBone(int cIdx, float p, bool isLoop, int boneId,
                            Vector3& outT, Quaternion& outR, Vector3& outS) const {
    const ModelAnimation& a = m_anims[cIdx];
    const float ef = p * static_cast<float>(a.frameCount);
    int f0 = std::max(0, std::min(static_cast<int>(ef), a.frameCount - 1));
    int f1 = (f0 + 1 < a.frameCount) ? (f0 + 1) : (isLoop ? 0 : f0);
    const float t = ef - static_cast<float>(f0);

    outT = Vector3Lerp(a.framePoses[f0][boneId].translation, a.framePoses[f1][boneId].translation, t);
    outR = QuaternionSlerp(a.framePoses[f0][boneId].rotation, a.framePoses[f1][boneId].rotation, t);
    outS = Vector3Lerp(a.framePoses[f0][boneId].scale, a.framePoses[f1][boneId].scale, t);

    // Add a clean, pure forward/backward shoulder swing to RightArm during Walk
    // (since the Walk clip leaves RightArm stiff), without twisting the elbow.
    // Uses X-axis (pitch) in bone-local space for a natural pendulum-like swing.
    if (cIdx == kAnimWalk && boneId == m_armBoneR) {
        const float swingRad = 0.15f * std::sin(p * 2.0f * PI);
        const Quaternion qSwing = QuaternionFromAxisAngle(Vector3{ 1.0f, 0.0f, 0.0f }, swingRad);
        outR = QuaternionNormalize(QuaternionMultiply(qSwing, outR));
    }
    // Slight forearm counter-bend to look natural during the right arm swing
    if (cIdx == kAnimWalk && boneId == m_forearmBoneR && m_forearmBoneR >= 0) {
        const float bendRad = 0.08f * std::sin(p * 2.0f * PI);
        const Quaternion qBend = QuaternionFromAxisAngle(Vector3{ 1.0f, 0.0f, 0.0f }, -bendRad);
        outR = QuaternionNormalize(QuaternionMultiply(qBend, outR));
    }

    // Procedural attack animation around the shoulder pivot in model space:
    // - Unarmed: punch (windup + forward jab)
    // - Armed (sword/melee): overhead/diagonal slash
    if (m_animState == AnimState::Attack && !HasClip(m_playClip) && m_armBoneR >= 0 &&
        (boneId == m_armBoneR || boneId == m_forearmBoneR || boneId == m_handBoneR)) {
        const Vector3 shoulderPos = Vector3Lerp(
            a.framePoses[f0][m_armBoneR].translation,
            a.framePoses[f1][m_armBoneR].translation,
            t);

        const bool unarmed = (m_character.ActiveWeapon().grip == core::WeaponGrip::Unarmed);
        Quaternion qSwing = QuaternionIdentity();
        Vector3 extraOffset{ 0.0f, 0.0f, 0.0f };

        if (unarmed) {
            // Punch: quick windup (0..0.3) -> forward jab (0.3..0.65) -> recover (0.65..1.0)
            float pitch = 0.0f;
            float thrust = 0.0f;
            if (m_animPhase < 0.30f) {
                const float k = m_animPhase / 0.30f;
                pitch = 0.45f * std::sin(k * PI * 0.5f);
            } else if (m_animPhase < 0.65f) {
                const float k = (m_animPhase - 0.30f) / 0.35f;
                const float s = std::sin(k * PI);
                pitch = -1.45f * s;
                thrust = 0.22f * s;
            }
            qSwing = QuaternionFromAxisAngle(Vector3{ 1.0f, 0.0f, 0.0f }, pitch);
            extraOffset = { 0.0f, 0.0f, thrust };
        } else {
            // Sword slash: raise arm (0..0.35) -> diagonal sweep across body (0.35..0.75) -> recover
            float pitch = 0.0f;
            float yaw = 0.0f;
            if (m_animPhase < 0.35f) {
                const float k = m_animPhase / 0.35f;
                const float s = std::sin(k * PI * 0.5f);
                pitch = -1.55f * s;
                yaw = 0.45f * s;
            } else if (m_animPhase < 0.75f) {
                const float k = (m_animPhase - 0.35f) / 0.40f;
                pitch = -1.55f + 2.05f * k;
                yaw = 0.45f - 1.15f * k;
            } else {
                const float k = (m_animPhase - 0.75f) / 0.25f;
                pitch = 0.50f * (1.0f - k);
                yaw = -0.70f * (1.0f - k);
            }
            const Quaternion qPitch = QuaternionFromAxisAngle(Vector3{ 1.0f, 0.0f, 0.0f }, pitch);
            const Quaternion qYaw = QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, yaw);
            qSwing = QuaternionNormalize(QuaternionMultiply(qYaw, qPitch));
        }

        outT = Vector3Add(
            shoulderPos,
            Vector3Add(Vector3RotateByQuaternion(Vector3Subtract(outT, shoulderPos), qSwing), extraOffset));
        outR = QuaternionNormalize(QuaternionMultiply(qSwing, outR));
    }
}

void Player::SampleBlendedBone(int boneId, Vector3& outT, Quaternion& outR, Vector3& outS) const {
    SampleClipBone(m_appliedClip, m_appliedPhase, m_appliedLoop, boneId, outT, outR, outS);
    const bool hasFade = (m_fadeDuration > 0.0f && m_fadeTimer < m_fadeDuration &&
                          m_fadeFromClip >= 0 && m_fadeFromClip < m_animCount &&
                          m_clipOk[static_cast<size_t>(m_fadeFromClip)]);
    if (hasFade) {
        Vector3 fromT, fromS;
        Quaternion fromR;
        SampleClipBone(m_fadeFromClip, m_fadeFromPhase, m_fadeFromLoop, boneId, fromT, fromR, fromS);
        outT = Vector3Lerp(fromT, outT, m_appliedFadeAlpha);
        outR = QuaternionSlerp(fromR, outR, m_appliedFadeAlpha);
        outS = Vector3Lerp(fromS, outS, m_appliedFadeAlpha);
    }
}

bool Player::ApplyClipPose(int clip, float phase, bool loop) {
    if (!m_animsValid || !m_model) return false;
    if (clip < 0 || clip >= m_animCount ||
        (m_animState == AnimState::Hurt ? (clip != m_hurtClipIndex) : !m_clipOk[static_cast<size_t>(clip)])) {
        // Fallback to Idle if current clip is not available
        if (m_clipOk[static_cast<size_t>(kAnimIdle)]) clip = kAnimIdle;
        else return false;
    }
    const ModelAnimation& anim = m_anims[clip];
    if (anim.frameCount <= 0) return false;

    const bool hasFade = (m_fadeDuration > 0.0f && m_fadeTimer < m_fadeDuration &&
                          m_fadeFromClip >= 0 && m_fadeFromClip < m_animCount &&
                          m_clipOk[static_cast<size_t>(m_fadeFromClip)]);
    const float rawFade = hasFade ? std::clamp(m_fadeTimer / m_fadeDuration, 0.0f, 1.0f) : 1.0f;
    const float fadeAlpha = rawFade * rawFade * (3.0f - 2.0f * rawFade); // smoothstep

    // Skip only if exact same clip, phase, and fade state were already applied
    if (m_animState != AnimState::Attack &&
        clip == m_appliedClip && std::fabs(phase - m_appliedPhase) < 1e-4f &&
        std::fabs(fadeAlpha - m_appliedFadeAlpha) < 1e-4f) {
        return false;
    }

    const float exactFrame = phase * static_cast<float>(anim.frameCount);
    int frame0 = static_cast<int>(exactFrame);
    frame0 = std::max(0, std::min(frame0, anim.frameCount - 1));

    auto applyInterpolated = [&](Model& mdl) {
        if (!IsModelAnimationValid(mdl, anim)) return;
        for (int mi = 0; mi < mdl.meshCount; ++mi) {
            if (!mdl.meshes[mi].boneMatrices) continue;
            for (int boneId = 0; boneId < mdl.meshes[mi].boneCount; ++boneId) {
                const Vector3 inTranslation = mdl.bindPose[boneId].translation;
                const Quaternion inRotation = mdl.bindPose[boneId].rotation;
                const Vector3 inScale = mdl.bindPose[boneId].scale;

                Vector3 outTranslation, outScale;
                Quaternion outRotation;
                SampleClipBone(clip, phase, loop, boneId, outTranslation, outRotation, outScale);

                if (hasFade) {
                    Vector3 fromT, fromS;
                    Quaternion fromR;
                    SampleClipBone(m_fadeFromClip, m_fadeFromPhase, m_fadeFromLoop, boneId, fromT, fromR, fromS);
                    outTranslation = Vector3Lerp(fromT, outTranslation, fadeAlpha);
                    outRotation = QuaternionSlerp(fromR, outRotation, fadeAlpha);
                    outScale = Vector3Lerp(fromS, outScale, fadeAlpha);
                }

                const Vector3 invTranslation = Vector3RotateByQuaternion(
                    Vector3Negate(inTranslation), QuaternionInvert(inRotation));
                const Quaternion invRotation = QuaternionInvert(inRotation);
                const Vector3 invScale = { 1.0f / inScale.x, 1.0f / inScale.y, 1.0f / inScale.z };

                const Vector3 boneTranslation = Vector3Add(
                    Vector3RotateByQuaternion(
                        Vector3Multiply(outScale, invTranslation), outRotation),
                    outTranslation);
                const Quaternion boneRotation = QuaternionMultiply(outRotation, invRotation);
                const Vector3 boneScale = Vector3Multiply(outScale, invScale);

                mdl.meshes[mi].boneMatrices[boneId] = MatrixMultiply(
                    MatrixMultiply(
                        QuaternionToMatrix(boneRotation),
                        MatrixTranslate(boneTranslation.x, boneTranslation.y, boneTranslation.z)),
                    MatrixScale(boneScale.x, boneScale.y, boneScale.z));
            }
        }
        // Skin the mesh vertices from the interpolated bone matrices
        for (int mi = 0; mi < mdl.meshCount; ++mi) {
            Mesh& mesh = mdl.meshes[mi];
            if (!mesh.animVertices || !mesh.vertices || !mesh.boneIds || !mesh.boneWeights) continue;
            const int vValues = mesh.vertexCount * 3;
            bool updated = false;
            int boneCounter = 0;
            for (int vc = 0; vc < vValues; vc += 3) {
                mesh.animVertices[vc] = 0;
                mesh.animVertices[vc + 1] = 0;
                mesh.animVertices[vc + 2] = 0;
                if (mesh.animNormals) {
                    mesh.animNormals[vc] = 0;
                    mesh.animNormals[vc + 1] = 0;
                    mesh.animNormals[vc + 2] = 0;
                }
                for (int j = 0; j < 4; ++j, ++boneCounter) {
                    const float bw = mesh.boneWeights[boneCounter];
                    if (bw == 0.0f) continue;
                    const int bid = mesh.boneIds[boneCounter];
                    Vector3 v = { mesh.vertices[vc], mesh.vertices[vc + 1], mesh.vertices[vc + 2] };
                    v = Vector3Transform(v, mesh.boneMatrices[bid]);
                    mesh.animVertices[vc]     += v.x * bw;
                    mesh.animVertices[vc + 1] += v.y * bw;
                    mesh.animVertices[vc + 2] += v.z * bw;
                    updated = true;
                    if (mesh.normals && mesh.animNormals) {
                        Vector3 n = { mesh.normals[vc], mesh.normals[vc + 1], mesh.normals[vc + 2] };
                        n = Vector3Transform(n, mesh.boneMatrices[bid]);
                        mesh.animNormals[vc]     += n.x * bw;
                        mesh.animNormals[vc + 1] += n.y * bw;
                        mesh.animNormals[vc + 2] += n.z * bw;
                    }
                }
            }
            if (updated && mesh.vboId && mesh.vboId[0] != 0) {
                rlUpdateVertexBuffer(mesh.vboId[0], mesh.animVertices,
                                     mesh.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
                if (mesh.animNormals && mesh.vboId[2] != 0) {
                    rlUpdateVertexBuffer(mesh.vboId[2], mesh.animNormals,
                                         mesh.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
                }
            }
        }
    };

    applyInterpolated(*m_model);
    if (m_hairModel && m_hairModel->meshCount > 0) {
        applyInterpolated(*m_hairModel);
    }
    for (Model* equipModel : m_equipmentModels) {
        if (equipModel && equipModel->meshCount > 0) {
            applyInterpolated(*equipModel);
        }
    }
    m_appliedClip = clip;
    m_appliedFrame = frame0;
    m_appliedPhase = phase;
    m_appliedLoop = loop;
    m_appliedFadeAlpha = fadeAlpha;
    return true;
}

void Player::RotateToward(float targetYaw, float maxStep) {
    float diff = std::fmod(targetYaw - m_visualYaw, 2.0f * PI);
    if (diff > PI) diff -= 2.0f * PI;
    else if (diff < -PI) diff += 2.0f * PI;

    if (std::fabs(diff) <= maxStep) m_visualYaw = targetYaw;
    else m_visualYaw += (diff > 0.0f) ? maxStep : -maxStep;

    m_visualYaw = std::fmod(m_visualYaw, 2.0f * PI);
    if (m_visualYaw > PI) m_visualYaw -= 2.0f * PI;
    else if (m_visualYaw < -PI) m_visualYaw += 2.0f * PI;
}

void Player::UpdateVisual(float dt, const Vector3& posBefore) {
    if (!m_model) return;

    const float dx = m_position.x - posBefore.x;
    const float dz = m_position.z - posBefore.z;
    const float movedXZ = std::sqrt(dx * dx + dz * dz);
    const bool moving = m_moving || !m_path.empty(); // read-only view of the existing movement state

    // --- Facing (visual yaw only; m_position / m_target are never written here)
    if (m_animState == AnimState::Attack) {
        RotateToward(m_attackYaw, kAttackTurnSpeedDeg * DEG2RAD * dt);
    } else if (moving && m_animState != AnimState::Hurt) {
        const float tx = m_target.x - m_position.x;
        const float tz = m_target.z - m_position.z;
        if (tx * tx + tz * tz > 1e-6f) {
            RotateToward(std::atan2(tx, tz), kWalkTurnSpeedDeg * DEG2RAD * dt);
        }
    }

    if (!m_animsValid) return; // no clips: static pose, but it still turns

    // --- Animation state machine: Idle <-> Walk (with smooth cross-fade); Attack and Hurt play once, then fall back to Walk/Idle
    auto startFade = [&](int fromClip, float fromPhase, bool fromLoop, float duration) {
        if (fromClip >= 0 && fromClip < m_animCount && m_clipOk[static_cast<size_t>(fromClip)]) {
            m_fadeFromClip = fromClip;
            m_fadeFromPhase = fromPhase;
            m_fadeFromLoop = fromLoop;
            m_fadeTimer = 0.0f;
            m_fadeDuration = duration;
        }
    };
    if (m_fadeDuration > 0.0f) {
        m_fadeTimer += dt;
        if (m_fadeTimer >= m_fadeDuration) {
            m_fadeDuration = 0.0f;
            m_fadeFromClip = -1;
        }
    }

    bool bowRelease = false;
    if (m_animState == AnimState::Attack || m_animState == AnimState::Hurt) {
        const float previousPhase = m_animPhase;
        m_animPhase += dt / ClipDuration(m_playClip);
        const bool oldBow = (m_playClip == kAnimBow);
        const bool newBowShoot = (m_playClip == kAnimBowShoot);
        const float releasePhase = oldBow ? (1.02f / kBowDurationSec) : 0.12f;
        if (m_animState == AnimState::Attack && (oldBow || newBowShoot) && !m_bowReleaseFired &&
            previousPhase < releasePhase && m_animPhase >= releasePhase) {
            bowRelease = true;
            m_bowReleaseFired = true;
        }
        if (m_animPhase >= 1.0f) {
            if (m_animState == AnimState::Attack && m_playClip == kAnimBowDraw && HasClip(kAnimBowShoot)) {
                // Draw Arrow -> Aim Recoil: sequenza continua, niente fade tra le due clip.
                m_playClip = kAnimBowShoot;
                m_animPhase = 0.0f;
            } else {
                if (m_animState == AnimState::Attack && m_pendingAttackImpact) {
                    auto impact = std::move(m_pendingAttackImpact);
                    m_pendingAttackImpact = nullptr;
                    impact();
                }
                startFade(m_playClip, 1.0f, false, 0.18f);
                m_animState = moving ? AnimState::Walk : AnimState::Idle;
                m_locoClip = LocomotionClip(moving);
                m_animPhase = 0.0f;
            }
        }
    }
    if (m_animState != AnimState::Attack && m_animState != AnimState::Hurt) {
        const AnimState wanted = moving ? AnimState::Walk : AnimState::Idle;
        const int wantedClip = LocomotionClip(moving);
        if (wanted != m_animState || wantedClip != m_locoClip) {
            startFade(m_locoClip, m_animPhase, true, moving ? 0.16f : 0.28f);
            if (wanted != m_animState) m_animPhase = 0.0f;
            m_animState = wanted;
            m_locoClip = wantedClip;
        }
        if (m_animState == AnimState::Walk) {
            const float cycle = (m_locoClip == kAnimTorchWalk) ? kTorchWalkCycleMeters : kWalkCycleMeters;
            m_animPhase += movedXZ / (cycle * ModelScale()); // distance-driven: no foot sliding
        } else {
            m_animPhase += dt / ClipDuration(m_locoClip);
        }
        m_animPhase -= std::floor(m_animPhase); // loop
    }

    bool animUpdated = false;
    switch (m_animState) {
        case AnimState::Attack:
        case AnimState::Hurt:   animUpdated = ApplyClipPose(m_playClip, m_animPhase, false); break;
        case AnimState::Walk:
        default:                animUpdated = ApplyClipPose(m_locoClip, m_animPhase, true); break;
    }
    const Vector3 worldVel = (dt > 0.0001f)
        ? Vector3{ (m_position.x - posBefore.x) / dt, 0.0f, (m_position.z - posBefore.z) / dt }
        : Vector3{ 0.0f, 0.0f, 0.0f };
    Vector3 leftHandModel{ 0, 0, 0 }, rightHandModel{ 0, 0, 0 };
    Vector3 leftForearmModel{ 0, 0, 0 }, rightForearmModel{ 0, 0, 0 };
    bool hasHands = false;
    bool hasForearms = false;
    if (m_model && m_model->meshCount > 0 && m_model->meshes[0].boneMatrices && m_model->bindPose) {
        const Matrix* bm = m_model->meshes[0].boneMatrices;
        if (m_handBoneL >= 0 && m_handBoneR >= 0) {
            leftHandModel  = Vector3Transform(m_model->bindPose[m_handBoneL].translation, bm[m_handBoneL]);
            rightHandModel = Vector3Transform(m_model->bindPose[m_handBoneR].translation, bm[m_handBoneR]);
            hasHands = true;
        }
        if (m_forearmBoneL >= 0 && m_forearmBoneR >= 0) {
            leftForearmModel  = Vector3Transform(m_model->bindPose[m_forearmBoneL].translation, bm[m_forearmBoneL]);
            rightForearmModel = Vector3Transform(m_model->bindPose[m_forearmBoneR].translation, bm[m_forearmBoneR]);
            hasForearms = true;
        }
    }
    // Only apply cloth physics to Body slot (index 0); never deform Legs (1) or Feet/Boots (2).
    // Fisica stoffa solo per il vestito medievale lungo: mai su armature rigide.
    if (!m_equipmentModels.empty() && m_equipmentModels[0] &&
        m_character.equipment.body == core::items::MedievalDress) {
        ClothPhysics::UpdateSkirtCloth(m_equipmentModels[0], m_model, dt, worldVel, m_visualYaw, animUpdated,
                                       leftHandModel, rightHandModel, hasHands,
                                       leftForearmModel, rightForearmModel, hasForearms);
    }
    if (m_hairModel) {
        ClothPhysics::UpdateHairCloth(m_hairModel, m_model, dt, worldVel, m_visualYaw, animUpdated);
    }

    if (bowRelease) {
        const float scale = ModelScale();
        const Vector3 drawPos = { m_position.x, m_position.y, m_position.z };
        Matrix hand;
        if (HandToWorld(m_handBoneL, drawPos, scale, hand) && m_character.RemoveQuiverArrow()) {
            Vector3 target = m_attackTarget;
            target.y += 0.65f;
            const Vector3 handPosition = { hand.m12, hand.m13, hand.m14 };
            const Vector3 direction = Vector3Normalize(Vector3Subtract(target, handPosition));
            const Vector3 arrowCenter = Vector3Add(handPosition, Vector3Scale(direction, 0.40f));
            auto onHit = std::move(m_pendingAttackImpact);
            m_pendingAttackImpact = nullptr;
            m_arrowProjectiles.emplace_back(arrowCenter, target, std::move(onHit));
        }
    }
}

bool Player::HandToWorld(int bone, const Vector3& drawPos, float scale, Matrix& out) const {
    if (!m_model || bone < 0 || bone >= m_model->boneCount) return false;

    // Raylib exposes animation and bind-pose transforms in MODEL space after composing parent joints.
    // Sample with sub-frame interpolation, cross-fade blending, and synthetic arm swing so held items
    // and quiver match the rendered character pose without snapping or teleporting.
    Transform pose;
    if (m_animsValid && m_anims && m_appliedClip >= 0 && m_appliedPhase >= 0.0f) {
        SampleBlendedBone(bone, pose.translation, pose.rotation, pose.scale);
    } else if (m_model->bindPose) {
        pose = m_model->bindPose[bone];
    } else {
        return false;
    }

    const Matrix bone2model = MatrixMultiply(
        MatrixMultiply(MatrixScale(pose.scale.x, pose.scale.y, pose.scale.z), QuaternionToMatrix(pose.rotation)),
        MatrixTranslate(pose.translation.x, pose.translation.y, pose.translation.z));

    // Same composition DrawModelEx uses in Render(): scale, then yaw around +Y, then translation.
    const Matrix model2world = MatrixMultiply(
        MatrixMultiply(MatrixScale(scale, scale, scale), MatrixRotate(Vector3{ 0.0f, 1.0f, 0.0f }, m_visualYaw)),
        MatrixTranslate(drawPos.x, drawPos.y, drawPos.z));
    out = MatrixMultiply(bone2model, model2world);
    return true;
}

bool Player::TorchToWorld(const Vector3& drawPos, float scale, Matrix& out) const {
    Matrix finger;
    if (!HandToWorld(m_handBoneL, drawPos, scale, finger)) return false;
    // Centro anatomico del palmo chiuso: ~55% tra polso (LeftHand) e nocca del medio
    // (LeftHandMiddle1), cosi' il manico sta dentro il palmo invece che sulla punta delle dita.
    Vector3 palm{ finger.m12, finger.m13, finger.m14 };
    Matrix wrist;
    if (m_wristBoneL >= 0 && HandToWorld(m_wristBoneL, drawPos, scale, wrist)) {
        const Vector3 wristPos{ wrist.m12, wrist.m13, wrist.m14 };
        palm = Vector3Lerp(wristPos, palm, 0.55f);
    }
    const Vector3 innerOffset = Vector3Transform(Vector3{ -0.032f * scale, 0.0f, 0.0f },
                                                 MatrixRotateY(m_visualYaw));
    palm = Vector3Add(palm, innerOffset);
    // Asse torcia (+Z del modello, impugnatura all'origine, testa a +0.42):
    // verticale (+Y) cosi' il manico esce dritto dal pugno chiuso da ogni angolazione.
    Vector3 axis{ 0.0f, 1.0f, 0.0f };
    axis = Vector3Transform(axis, MatrixRotateY(m_visualYaw));
    const Vector3 ref = (std::fabs(axis.y) < 0.9f) ? Vector3{ 0, 1, 0 } : Vector3{ 1, 0, 0 };
    const Vector3 side = Vector3Normalize(Vector3CrossProduct(ref, axis));
    const Vector3 up = Vector3CrossProduct(axis, side);
    // Impugnatura centrata sul manico nel mezzo del palmo chiuso.
    const Vector3 origin = Vector3Subtract(palm, Vector3Scale(axis, 0.04f * scale));
    out = MatrixIdentity();
    out.m0 = side.x * scale; out.m1 = side.y * scale; out.m2 = side.z * scale;
    out.m4 = up.x * scale;   out.m5 = up.y * scale;   out.m6 = up.z * scale;
    out.m8 = axis.x * scale; out.m9 = axis.y * scale; out.m10 = axis.z * scale;
    out.m12 = origin.x; out.m13 = origin.y; out.m14 = origin.z;
    return true;
}

bool Player::LeftHandTorchFlamePosition(Vector3& out) const {
    Matrix torch;
    if (!TorchToWorld(m_position, ModelScale(), torch)) return false;
    out = Vector3Transform(Vector3{ 0.0f, 0.0f, 0.42f }, torch);
    return true;
}

void Player::RenderHeldItems(const Vector3& drawPos, float scale, const Shader* overrideShader) const {
    if (!m_itemVisuals) return;

    // The bow clip of the player drives the bow's own animation (string, limbs, nocked arrow).
    float bowPhase = -1.0f;
    if (m_animState == AnimState::Attack && m_playClip == kAnimBow) bowPhase = m_animPhase;
    else if (m_animState == AnimState::Attack && m_playClip == kAnimBowDraw)
        bowPhase = (m_animPhase * kBowDrawDurationSec) / (kBowDrawDurationSec + kBowShootDurationSec);
    else if (m_animState == AnimState::Attack && m_playClip == kAnimBowShoot)
        bowPhase = (kBowDrawDurationSec + m_animPhase * kBowShootDurationSec) /
                   (kBowDrawDurationSec + kBowShootDurationSec);

    struct Slot { core::ItemId id; int bone; };
    const Slot slots[2] = { { m_character.equipment.rightHand, m_handBoneR },
                            { m_character.equipment.leftHand,  m_handBoneL } };
    bool bowDrawn = false;
    for (const Slot& s : slots) {
        if (s.id == core::kNoItem) continue;
        int bone = s.bone;
        if (ItemVisuals::UsesLeftHand(s.id)) {      // a bow is always held in the left hand
            if (bowDrawn) continue;
            bowDrawn = true;
            bone = m_handBoneL;
        }
        Matrix hand;
        if (HandToWorld(bone, drawPos, scale, hand)) {
            if (ItemVisuals::UsesLeftHand(s.id)) {
                // Flip di 180 gradi attorno all'asse lungo dell'arco (X locale):
                // ventre in avanti, corda dal lato del player. Prima era al contrario.
                const Matrix bowRotation = MatrixMultiply(
                    MatrixRotateX(180.0f * DEG2RAD),
                    MatrixMultiply(
                        MatrixMultiply(
                            MatrixRotateX(90.0f * DEG2RAD),
                            MatrixRotateZ(90.0f * DEG2RAD)),
                        MatrixRotateY(180.0f * DEG2RAD)));
                hand = MatrixMultiply(bowRotation, hand);
            } else if (s.id == core::items::Torch) {
                // Torcia: verticale dal palmo, non rotazione da spada.
                TorchToWorld(drawPos, scale, hand);
            } else {
                // Rotazione per spade e armi da mischia:
                // Ruotata di 180° rispetto a prima per orientare la punta della lama in avanti
                const Matrix swordRotation = MatrixMultiply(
                    MatrixRotateZ(-90.0f * DEG2RAD),
                    MatrixRotateY(90.0f * DEG2RAD));
                hand = MatrixMultiply(swordRotation, hand);
            }
            m_itemVisuals->DrawInHand(s.id, hand, bowPhase, overrideShader);

            // Corda dinamica (quella baked e' stata tolta dal GLB): due segmenti
            // dalle estremita' dei flettenti al punto di aggancio. A riposo e'
            // dritta; durante BowDraw il punto viene tirato fino alla mano destra;
            // al rilascio scatta dritta con una breve vibrazione smorzata.
            if (ItemVisuals::UsesLeftHand(s.id) &&
                (s.id == core::items::Bow || s.id == core::items::StarfallBow)) {
                float drawAmount = 0.0f;
                float vibration = 0.0f;
                bool nockedArrow = false;
                if (m_animState == AnimState::Attack && m_playClip == kAnimBowDraw) {
                    const float t = std::clamp((m_animPhase - 0.55f) / 0.45f, 0.0f, 1.0f);
                    drawAmount = t * t * (3.0f - 2.0f * t);
                    nockedArrow = t > 0.0f;
                } else if (m_animState == AnimState::Attack && m_playClip == kAnimBowShoot) {
                    if (m_animPhase < 0.12f) { drawAmount = 1.0f; nockedArrow = true; }
                    else {
                        const float t = m_animPhase - 0.12f;
                        vibration = std::sin(t * 90.0f) * 0.035f * std::exp(-t * 14.0f);
                    }
                } else if (m_animState == AnimState::Attack && m_playClip == kAnimBow) {
                    if (m_animPhase < 0.60f) {
                        const float t = std::clamp((m_animPhase - 0.35f) / 0.25f, 0.0f, 1.0f);
                        drawAmount = t * t * (3.0f - 2.0f * t);
                        nockedArrow = t > 0.0f;
                    } else {
                        const float t = m_animPhase - 0.60f;
                        vibration = std::sin(t * 90.0f) * 0.035f * std::exp(-t * 14.0f);
                    }
                }

                // Estremita' locali dell'arco: a piena tensione i flettenti si
                // piegano verso il player (come nella clip baked dell'arco).
                const float tipX = 0.585f - 0.046f * drawAmount;
                const float tipY = 0.090f + 0.110f * drawAmount;
                const Vector3 tipTop = Vector3Transform(Vector3{ tipX, tipY, 0.0f }, hand);
                const Vector3 tipBottom = Vector3Transform(Vector3{ -tipX, tipY, 0.0f }, hand);
                Vector3 nock = Vector3Transform(Vector3{ 0.0f, 0.16f, 0.0f }, hand);

                if (drawAmount > 0.0f) {
                    Matrix rightHand;
                    if (HandToWorld(m_handBoneR, drawPos, scale, rightHand)) {
                        const Vector3 palm{ rightHand.m12, rightHand.m13, rightHand.m14 };
                        nock = Vector3Lerp(nock, palm, drawAmount);
                    }
                }
                if (vibration != 0.0f) {
                    const Vector3 origin{ hand.m12, hand.m13, hand.m14 };
                    const Vector3 stringSide = Vector3Normalize(Vector3Subtract(
                        Vector3Transform(Vector3{ 0.0f, 1.0f, 0.0f }, hand), origin));
                    nock = Vector3Add(nock, Vector3Scale(stringSide, vibration * scale));
                }

                const Color stringColor{ 232, 222, 190, 255 };
                DrawCylinderEx(tipTop, nock, 0.006f * scale, 0.006f * scale, 5, stringColor);
                DrawCylinderEx(nock, tipBottom, 0.006f * scale, 0.006f * scale, 5, stringColor);

                // Freccia agganciata alla corda, punta verso il bersaglio.
                if (nockedArrow && m_character.QuiverArrowCount() > 0) {
                    Vector3 target = m_attackTarget;
                    target.y += 0.65f;
                    const Vector3 aim = Vector3Normalize(Vector3Subtract(target, nock));
                    const Vector3 center = Vector3Add(nock, Vector3Scale(aim, 0.38f * scale));
                    const Quaternion rotation = QuaternionFromVector3ToVector3(Vector3{ 0.0f, 0.0f, 1.0f }, aim);
                    const Matrix arrowToWorld = MatrixMultiply(
                        QuaternionToMatrix(rotation),
                        MatrixTranslate(center.x, center.y, center.z));
                    m_itemVisuals->DrawInHand(core::items::Arrow, arrowToWorld, -1.0f, overrideShader);
                }
            }
        }
    }

    Matrix quiverToWorld = MatrixIdentity();
    bool quiverVisible = false;
    if (m_character.QuiverArrowCount() > 0) {
        Matrix chest;
        if (HandToWorld(m_chestBone, drawPos, scale, chest)) {
            constexpr float kQuiverScale = 0.72f;
            const Matrix quiverLocal = MatrixMultiply(
                MatrixMultiply(MatrixScale(kQuiverScale, kQuiverScale, kQuiverScale),
                               MatrixRotateX(-90.0f * DEG2RAD)),
                MatrixTranslate(-0.04f, -0.34f, -0.14f));
            quiverToWorld = MatrixMultiply(quiverLocal, chest);
            quiverVisible = true;
            m_itemVisuals->DrawInHand(core::items::Quiver, quiverToWorld, -1.0f, overrideShader);
        }
    }

    const float pickupStart = 0.20f;
    const float nockTime = 0.65f;
    const float bowTime = bowPhase * kBowDurationSec;
    if (quiverVisible && bowTime >= pickupStart && bowTime < nockTime) {
        Matrix hand;
        if (HandToWorld(m_handBoneR, drawPos, scale, hand)) {
            Vector3 target = m_attackTarget;
            target.y += 0.65f;
            const Vector3 handPosition = { hand.m12, hand.m13, hand.m14 };
            const Vector3 aimDirection = Vector3Normalize(Vector3Subtract(target, handPosition));
            const Vector3 quiverBottom = Vector3Transform(Vector3{ 0.0f, 0.0f, 0.0f }, quiverToWorld);
            const Vector3 quiverAxis = Vector3Normalize(Vector3Subtract(
                Vector3Transform(Vector3{ 0.0f, 0.0f, 1.0f }, quiverToWorld), quiverBottom));
            const Vector3 pickupPosition = Vector3Transform(Vector3{ 0.0f, 0.0f, 0.735f }, quiverToWorld);
            const Vector3 arrowInHand = Vector3Add(handPosition, Vector3Scale(aimDirection, 0.40f));
            const float amount = std::clamp((bowTime - pickupStart) / (nockTime - pickupStart), 0.0f, 1.0f);
            const float eased = amount * amount * (3.0f - 2.0f * amount);
            const Vector3 arrowCenter = Vector3Lerp(pickupPosition, arrowInHand, eased);
            const Vector3 arrowDirection = Vector3Normalize(Vector3Lerp(quiverAxis, aimDirection, eased));
            const Quaternion rotation = QuaternionFromVector3ToVector3(Vector3{ 0.0f, 0.0f, 1.0f }, arrowDirection);
            const Matrix arrowToWorld = MatrixMultiply(
                QuaternionToMatrix(rotation),
                MatrixTranslate(arrowCenter.x, arrowCenter.y, arrowCenter.z));
            m_itemVisuals->DrawInHand(core::items::Arrow, arrowToWorld, -1.0f, overrideShader);
        }
    }

    for (const ArrowProjectile& arrow : m_arrowProjectiles) arrow.Render(m_itemVisuals);
}

void Player::RenderPreview(Vector3 drawPos, float yawDegrees, const Shader* overrideShader) const {
    if (!m_model) return;
    const float scale = (kVisualHeightMeters * m_tileSize) / (m_modelBounds.max.y - m_modelBounds.min.y);

    auto swapShaders = [&](Model* model, std::vector<Shader>& saved) {
        if (!model || !overrideShader) return;
        saved.resize(static_cast<size_t>(model->materialCount));
        for (int i = 0; i < model->materialCount; ++i) {
            saved[static_cast<size_t>(i)] = model->materials[i].shader;
            model->materials[i].shader = *overrideShader;
        }
    };
    auto restoreShaders = [&](Model* model, const std::vector<Shader>& saved) {
        if (!model || !overrideShader) return;
        for (int i = 0; i < model->materialCount && i < static_cast<int>(saved.size()); ++i) {
            model->materials[i].shader = saved[static_cast<size_t>(i)];
        }
    };

    std::vector<Shader> savedBody, savedHair;
    std::vector<std::vector<Shader>> savedEquip(m_equipmentModels.size());
    swapShaders(m_model, savedBody);
    swapShaders(m_hairModel, savedHair);
    for (size_t i = 0; i < m_equipmentModels.size(); ++i) {
        swapShaders(m_equipmentModels[i], savedEquip[i]);
    }

    auto isBasicOutfit = [](core::ItemId id) {
        return id == core::items::MedievalDress ||
               id == core::items::MedievalShorts ||
               id == core::items::MedievalBoots ||
               id == core::items::MedievalTunic ||
               id == core::items::MedievalTrousers ||
               id == core::items::MaleLeatherBoots;
    };
    const core::ItemId slotIds[4] = {
        m_character.equipment.body,
        m_character.equipment.legs,
        m_character.equipment.feet,
        m_character.equipment.head
    };
    std::array<const Model*, 4> armorOnly = { nullptr, nullptr, nullptr, nullptr };
    for (std::size_t i = 0; i < 4; ++i) {
        if (m_equipmentModels[i] && slotIds[i] != core::kNoItem && !isBasicOutfit(slotIds[i])) {
            armorOnly[i] = m_equipmentModels[i];
        }
    }
    m_bodyFilter.ApplyForEquipment(*m_model, armorOnly.data(), armorOnly.size());

    DrawModelEx(*m_model, drawPos, Vector3{ 0.0f, 1.0f, 0.0f }, yawDegrees,
                Vector3{ scale, scale, scale }, WHITE);
    // Ripristina subito il modello condiviso cosi' gli NPC non ereditano il taglio.
    m_bodyFilter.Restore(*m_model);
    if (m_hairModel && m_equipmentModels[3] == nullptr) {
        rlDisableBackfaceCulling();
        DrawModelEx(*m_hairModel, drawPos, Vector3{ 0.0f, 1.0f, 0.0f }, yawDegrees,
                    Vector3{ scale, scale, scale }, WHITE);
        rlEnableBackfaceCulling();
    }
    auto setArmorUniform = [](const Model* mdl, float val) {
        if (!mdl || mdl->materialCount <= 0) return;
        const Shader& sh = mdl->materials[0].shader;
        if (sh.id == 0) return;
        const int loc = GetShaderLocation(sh, "isArmor");
        if (loc >= 0) SetShaderValue(sh, loc, &val, SHADER_UNIFORM_FLOAT);
    };
    rlDisableBackfaceCulling();
    for (std::size_t i = 0; i < m_equipmentModels.size(); ++i) {
        if (m_equipmentModels[i]) {
            const bool isArm = (m_character.equipment.body != core::kNoItem && i == 0 && !isBasicOutfit(m_character.equipment.body))
                            || (m_character.equipment.legs != core::kNoItem && i == 1 && !isBasicOutfit(m_character.equipment.legs))
                            || (m_character.equipment.feet != core::kNoItem && i == 2 && !isBasicOutfit(m_character.equipment.feet))
                            || (i == 3);
            if (isArm) setArmorUniform(m_equipmentModels[i], 1.0f);
            DrawModelEx(*m_equipmentModels[i], drawPos, Vector3{ 0.0f, 1.0f, 0.0f }, yawDegrees,
                        Vector3{ scale, scale, scale }, m_equipmentTints[i]);
            if (isArm) setArmorUniform(m_equipmentModels[i], 0.0f);
        }
    }
    rlEnableBackfaceCulling();

    const float savedYaw = m_visualYaw;
    const_cast<Player*>(this)->m_visualYaw = yawDegrees * DEG2RAD;
    RenderHeldItems(drawPos, scale, overrideShader);
    const_cast<Player*>(this)->m_visualYaw = savedYaw;

    for (size_t i = 0; i < m_equipmentModels.size(); ++i) {
        restoreShaders(m_equipmentModels[i], savedEquip[i]);
    }
    restoreShaders(m_hairModel, savedHair);
    restoreShaders(m_model, savedBody);
}

void Player::RefreshPose() {
    if (!m_model || !m_animsValid || m_appliedClip < 0) return;
    const int clip = m_appliedClip;
    const float phase = m_appliedPhase;
    const bool loop = m_appliedLoop;
    m_appliedPhase = -999.0f; // forza la riapplicazione
    const bool animUpdated = ApplyClipPose(clip, phase, loop);
    if (animUpdated) {
        // Riapplica subito la fisica della gonna/capelli: gli NPC/mob condividono
        // lo stesso modello e ApplyClipPose sopra avrebbe cancellato gli offset cloth.
        if (!m_equipmentModels.empty() && m_equipmentModels[0] &&
            m_character.equipment.body == core::items::MedievalDress) {
            ClothPhysics::UpdateSkirtCloth(m_equipmentModels[0], m_model, 0.0001f,
                                           Vector3{ 0, 0, 0 }, m_visualYaw, true,
                                           Vector3{ 0, 0, 0 }, Vector3{ 0, 0, 0 }, false,
                                           Vector3{ 0, 0, 0 }, Vector3{ 0, 0, 0 }, false);
        }
        if (m_hairModel) {
            ClothPhysics::UpdateHairCloth(m_hairModel, m_model, 0.0001f,
                                          Vector3{ 0, 0, 0 }, m_visualYaw, true);
        }
    }
}

void Player::Render() const {
    Vector3 p = m_position; // UNICA fonte autorevole

    if (m_model) {
        // Uniform scale so the model's real bounding-box height equals 1.8 m (x tile size).
        const float scale = (kVisualHeightMeters * m_tileSize) / (m_modelBounds.max.y - m_modelBounds.min.y);
        // XZ: model pivot (feet centre) sits on the player position.
        // Y : lowest vertex of the model sits exactly on the player's surface height.
        const Vector3 drawPos = { p.x, p.y, p.z };
        // Visual yaw only (smoothed in UpdateVisual); the gameplay position is untouched.
        auto isBasicOutfit = [](core::ItemId id) {
            return id == core::items::MedievalDress ||
                   id == core::items::MedievalShorts ||
                   id == core::items::MedievalBoots ||
                   id == core::items::MedievalTunic ||
                   id == core::items::MedievalTrousers ||
                   id == core::items::MaleLeatherBoots;
        };
        const core::ItemId slotIds[4] = {
            m_character.equipment.body,
            m_character.equipment.legs,
            m_character.equipment.feet,
            m_character.equipment.head
        };
        std::array<const Model*, 4> armorOnly = { nullptr, nullptr, nullptr, nullptr };
        for (std::size_t i = 0; i < 4; ++i) {
            if (m_equipmentModels[i] && slotIds[i] != core::kNoItem && !isBasicOutfit(slotIds[i])) {
                armorOnly[i] = m_equipmentModels[i];
            }
        }
        m_bodyFilter.ApplyForEquipment(*m_model, armorOnly.data(), armorOnly.size());

        DrawModelEx(*m_model, drawPos, Vector3{ 0.0f, 1.0f, 0.0f }, m_visualYaw * RAD2DEG,
                    Vector3{ scale, scale, scale }, WHITE);
        // Ripristina subito il modello condiviso cosi' gli NPC non ereditano il taglio.
        m_bodyFilter.Restore(*m_model);
        if (m_hairModel && m_equipmentModels[3] == nullptr) {
            rlDisableBackfaceCulling();
            DrawModelEx(*m_hairModel, drawPos, Vector3{ 0.0f, 1.0f, 0.0f }, m_visualYaw * RAD2DEG,
                        Vector3{ scale, scale, scale }, WHITE);
            rlEnableBackfaceCulling();
        }
        auto setArmorUniform = [](const Model* mdl, float val) {
            if (!mdl || mdl->materialCount <= 0) return;
            const Shader& sh = mdl->materials[0].shader;
            if (sh.id == 0) return;
            const int loc = GetShaderLocation(sh, "isArmor");
            if (loc >= 0) SetShaderValue(sh, loc, &val, SHADER_UNIFORM_FLOAT);
        };
        rlDisableBackfaceCulling();
        for (std::size_t i = 0; i < m_equipmentModels.size(); ++i) {
            if (m_equipmentModels[i]) {
                const bool isArm = (m_character.equipment.body != core::kNoItem && i == 0 && !isBasicOutfit(m_character.equipment.body))
                                || (m_character.equipment.legs != core::kNoItem && i == 1 && !isBasicOutfit(m_character.equipment.legs))
                                || (m_character.equipment.feet != core::kNoItem && i == 2 && !isBasicOutfit(m_character.equipment.feet))
                                || (i == 3);
                if (isArm) setArmorUniform(m_equipmentModels[i], 1.0f);
                DrawModelEx(*m_equipmentModels[i], drawPos, Vector3{ 0.0f, 1.0f, 0.0f },
                            m_visualYaw * RAD2DEG, Vector3{ scale, scale, scale },
                            m_equipmentTints[i]);
                if (isArm) setArmorUniform(m_equipmentModels[i], 0.0f);
            }
        }
        rlEnableBackfaceCulling();
        RenderHeldItems(drawPos, scale);
        return;
    }

    // Debug: solo il cubo RED e il cubo BLUE (hover), nessun marker giallo sopra il player
    DrawCube(p, 0.5f, 1.0f, 0.5f, RED);
    Vector3 h;
    h.x = p.x; h.y = p.y + 1.0f; h.z = p.z;
    DrawCube(h, 0.3f, 0.4f, 0.3f, BLUE);
}

int Player::GetChunkX() const { return (int)(m_position.x / 16); }
int Player::GetChunkZ() const { return (int)(m_position.z / 16); }

int Player::GetTileX() const {
    return (int)std::floor(m_position.x / m_tileSize);
}

int Player::GetTileZ() const {
    return (int)std::floor(m_position.z / m_tileSize);
}

Vector3 Player::GetIndicatorAnchor() const {
    // Same height SetModel() scales the model to, so the anchor follows the real head top.
    return { m_position.x,
             m_position.y + (kVisualHeightMeters + kIndicatorGapMeters) * m_tileSize,
             m_position.z };
}

void Player::MoveToTile(int tx, int tz, float surfaceY) {
    // Tile center: tx*tileSize + tileSize/2
    m_target.x = tx * m_tileSize + m_tileSize * 0.5f;
    m_target.z = tz * m_tileSize + m_tileSize * 0.5f;
    m_target.y = surfaceY;
    m_moving = true;
}

void Player::SetPath(const std::vector<PathNode>& path) {
    m_path = path;
    m_pathIndex = 0;
    if (!m_path.empty()) {
        // Skip start tile if it matches current position (avoid 0-distance move)
        int curTileX = GetTileX();
        int curTileZ = GetTileZ();
        if (m_path[0].x == curTileX && m_path[0].z == curTileZ) {
            m_pathIndex = 1; // jump to first real waypoint
        }
        if (m_pathIndex < m_path.size()) {
            const PathNode& node = m_path[m_pathIndex];
            m_target.x = node.x * m_tileSize + m_tileSize * 0.5f;
            m_target.y = node.y;
            m_target.z = node.z * m_tileSize + m_tileSize * 0.5f;
            m_moving = true;
        } else {
            m_path.clear();
            m_pathIndex = 0;
            m_moving = false;
        }
    }
}