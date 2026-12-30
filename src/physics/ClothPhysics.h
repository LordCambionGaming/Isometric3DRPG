// ClothPhysics.h – real-time skirt cloth physics & collision guard for Raylib
#pragma once
#include <raylib.h>
#include <vector>

// Capsula di collisione (in coordinate mondo) per il mantello.
struct CapeCapsule { Vector3 a, b; float radius; };

// Mantello simulato (Verlet + vincoli di distanza) in coordinate mondo.
// Ogni istanza ha il proprio stato e la propria mesh a due facce.
class CapeCloth {
public:
    static constexpr int kCols = 11;
    static constexpr int kRows = 14;

    CapeCloth() = default;
    ~CapeCloth();
    CapeCloth(const CapeCloth&) = delete;
    CapeCloth& operator=(const CapeCloth&) = delete;

    // pins: kCols punti della riga superiore, gia' in mondo.
    // restPose: kCols*kRows punti della forma a riposo, in mondo.
    // back: direzione (unitaria) dietro la schiena del personaggio.
    void Update(float dt, const Vector3* pins, const Vector3* restPose,
                Vector3 back, const std::vector<CapeCapsule>& body, float groundY);
    void Draw(const Material& material);

private:
    struct Link { int a, b; float rest, stiffness; };
    void Reset(const Vector3* restPose);
    void UpdateMesh();

    std::vector<Vector3> m_pos, m_prev;
    std::vector<Link> m_links;
    Mesh m_mesh{};
    float m_accumulator = 0.0f;
    float m_time = 0.0f;
};

struct GarmentCollider {
    std::vector<Vector3> points;
    Matrix transform;
    BoundingBox aabb;
};

class ClothPhysics {
public:
    static std::vector<GarmentCollider> LoadColliders(const char* glbPath);
    static void AttachColliders(Model* model, const std::vector<GarmentCollider>& colliders);
    static bool TestCollision(const GarmentCollider& col, const BoundingBox& worldBox);

    // Real-time spring-damper cloth simulation + elastic body/leg & hand/arm collision.
    static void UpdateSkirtCloth(Model* garment, const Model* bodyModel, float dt, Vector3 worldVel,
                                 float visualYaw, bool animUpdatedThisFrame,
                                 Vector3 leftHandModel, Vector3 rightHandModel, bool hasHands,
                                 Vector3 leftForearmModel = {0,0,0}, Vector3 rightForearmModel = {0,0,0},
                                 bool hasForearms = false);

    // Real-time spring-damper hair physics + body/neck/shoulder collision
    // so hanging hair (ponytail, braid, long, bob) sways with movement and never clips into the body.
    static void UpdateHairCloth(Model* hairModel, const Model* bodyModel, float dt, Vector3 worldVel,
                                float visualYaw, bool animUpdatedThisFrame);

    static void UpdateCloth(Model* garment, float dt);
};

static inline BoundingBox ComputeAABB(const std::vector<Vector3>& pts) {
    BoundingBox bb = { { 1e30f, 1e30f, 1e30f }, { -1e30f, -1e30f, -1e30f } };
    for (const auto& p : pts) {
        if (p.x < bb.min.x) bb.min.x = p.x; if (p.x > bb.max.x) bb.max.x = p.x;
        if (p.y < bb.min.y) bb.min.y = p.y; if (p.y > bb.max.y) bb.max.y = p.y;
        if (p.z < bb.min.z) bb.min.z = p.z; if (p.z > bb.max.z) bb.max.z = p.z;
    }
    return bb;
}
