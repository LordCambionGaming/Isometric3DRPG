#pragma once
#include <raylib.h>
#include <string>
#include <vector>
#include "ui/InteractionMenu.h"

// Classe base per tutte le entita' 3D nel mondo (mob, animali, NPC, ecc.).
// Gestisce outline (hover/selezione) e costruzione del menu contestuale:
// ogni sottoclasse definisce le proprie azioni tramite GetInteractionActions().
class Entity {
public:
    Entity(std::string name, Vector3 pos);
    virtual ~Entity() = default;

    virtual void Update(float dt);
    virtual void Render(const Camera3D& camera);
    virtual void RenderOverlay(const Camera3D& camera) { (void)camera; }

    // Outline integrata in Entity: hover / selezione e colore per tipologia.
    void SetHovered(bool hovered) { m_hovered = hovered; }
    bool IsHovered() const { return m_hovered; }
    void SetSelected(bool selected) { m_selected = selected; }
    bool IsSelected() const { return m_selected; }
    virtual Color GetOutlineColor() const { return YELLOW; }
    virtual bool ShouldShowOutline() const { return m_hovered || m_selected; }
    virtual void RenderOutline() const;

    // Menu contestuale integrato in Entity: ogni tipologia fornisce le proprie opzioni.
    virtual bool IsInteractable() const { return true; }
    virtual std::vector<ui::InteractionAction> GetInteractionActions() const { return {}; }
    virtual ui::Interactable BuildInteractable(std::vector<ui::InteractionAction> overrideActions = {}) const;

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
    bool m_hovered = false;
    bool m_selected = false;
    Model* m_model = nullptr;
    ModelAnimation* m_animations = nullptr;
    int m_animCount = 0;
    float m_animTime = 0.0f;
};
