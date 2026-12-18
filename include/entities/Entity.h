#pragma once
#include <raylib.h>
#include <string>

// Classe base per tutte le entita' 3D nel mondo (mob, animali, NPC, ecc.).
class Entity {
public:
    Entity(std::string name, Vector3 pos);
    virtual ~Entity() = default;

    virtual void Update(float dt);
    virtual void Render(const Camera3D& camera);
    virtual void RenderOverlay(const Camera3D& camera) { (void)camera; }

    const std::string& GetName() const { return m_name; }
    Vector3 GetPosition() const { return m_position; }
    void SetPosition(Vector3 pos) { m_position = pos; }

    float GetFacing() const { return m_facing; }
    void SetFacing(float yawDegrees) { m_facing = yawDegrees; }

    float GetScale() const { return m_scale; }
    void SetScale(float scale) { m_scale = scale; }

    void SetModel(Model* model, ModelAnimation* animations = nullptr, int animCount = 0) {
        m_model = model;
        m_animations = animations;
        m_animCount = animCount;
    }

    virtual BoundingBox GetBounds() const {
        return { { m_position.x - 0.4f, m_position.y,        m_position.z - 0.4f },
                 { m_position.x + 0.4f, m_position.y + 1.2f, m_position.z + 0.4f } };
    }

protected:
    std::string m_name;
    Vector3 m_position{};
    float m_facing = 0.0f;
    float m_scale = 1.0f;
    Model* m_model = nullptr;
    ModelAnimation* m_animations = nullptr;
    int m_animCount = 0;
    float m_animTime = 0.0f;
};
