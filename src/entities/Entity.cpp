#include "entities/Entity.h"
#include <cmath>

Entity::Entity(std::string name, Vector3 pos)
    : m_name(std::move(name))
    , m_position(pos)
{}

void Entity::Update(float dt) {
    if (m_model && m_animations && m_animCount > 0) {
        m_animTime += dt;
        const ModelAnimation& anim = m_animations[0];
        if (anim.frameCount > 0) {
            constexpr float kClipDuration = 1.6f;
            const int frame = static_cast<int>(std::fmod(m_animTime, kClipDuration) / kClipDuration * anim.frameCount) % anim.frameCount;
            UpdateModelAnimation(*m_model, anim, frame);
        }
    }
}

void Entity::Render(const Camera3D& camera) {
    (void)camera;
    if (m_model && m_model->meshCount > 0) {
        DrawModelEx(*m_model, m_position, { 0.0f, 1.0f, 0.0f }, m_facing,
                    { m_scale, m_scale, m_scale }, WHITE);
    }
}

void Entity::RenderOutline() const {
    if (!ShouldShowOutline()) return;
    DrawBoundingBox(GetBounds(), GetOutlineColor());
}

ui::Interactable Entity::BuildInteractable(std::vector<ui::InteractionAction> overrideActions) const {
    ui::Interactable target;
    target.name = m_name;
    target.worldPosition = m_position;
    target.actions = overrideActions.empty() ? GetInteractionActions() : std::move(overrideActions);
    return target;
}
