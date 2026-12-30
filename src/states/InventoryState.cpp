#include "states/InventoryState.h"
#include "states/PlayingState.h"
#include "states/VillageInteriorState.h"
#include "states/ForestEncounterState.h"
#include "core/Game.h"
#include "core/KeyBindings.h"
#include "core/Localization.h"
#include "entities/Player.h"
#include "ui/GothicTheme.h"
#include "rendering/LightingSystem.h"
#include "rendering/ItemVisuals.h"
#include "world/Village.h"
#include <algorithm>
#include <raylib.h>
#include <raymath.h>
#include <memory>
#include <iostream>

using namespace ui::theme;

InventoryState::InventoryState(Game* game, InteriorChest* chest)
    : GameState(game), m_containerChest(chest) {
    m_type = GameStateType::Inventory;
    m_isDragging = false;
    m_draggedItemId = core::kNoItem;
    m_draggedItemCount = 0;
    m_dragSource = DRAG_NONE;
    m_dragSourceIndex = -1;
    m_scrollOffset = 0;
    m_maxScroll = 0;
}

InventoryState::~InventoryState() {
}

void InventoryState::Enter() {
    m_previewTexture = LoadRenderTexture(420, 620);
    SetTextureFilter(m_previewTexture.texture, TEXTURE_FILTER_BILINEAR);
    m_previewYaw = 15.0f;

    // Neutral studio-lit shader so the character preview always renders in full true color
    // (unaffected by the world LightingSystem's night/sky ambient uniforms).
    static const char* kPreviewVS = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matNormal;
out vec2 fragTexCoord;
out vec4 fragColor;
out vec3 fragNormal;
void main() {
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";
    static const char* kPreviewFS = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragNormal;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() {
    vec4 tex = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
    if (tex.a < 0.05) discard;
    vec3 n = normalize(fragNormal);
    float keyLight = max(dot(n, normalize(vec3(0.45, 0.70, 0.85))), 0.0);
    float fillLight = max(dot(n, normalize(vec3(-0.55, 0.30, 0.45))), 0.0);
    vec3 shade = vec3(0.56) + vec3(0.42) * keyLight + vec3(0.16) * fillLight;
    finalColor = vec4(tex.rgb * shade, tex.a);
}
)";
    m_previewShader = LoadShaderFromMemory(kPreviewVS, kPreviewFS);
    m_previewShaderOk = (m_previewShader.id > 0);

    static const char* kOutlineFS = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() {
    vec4 c = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
    if (c.a > 0.15) {
        finalColor = c;
        return;
    }
    vec2 px = vec2(1.0 / 128.0);
    float a = 0.0;
    a = max(a, texture(texture0, fragTexCoord + vec2( px.x,  0.0)).a);
    a = max(a, texture(texture0, fragTexCoord + vec2(-px.x,  0.0)).a);
    a = max(a, texture(texture0, fragTexCoord + vec2( 0.0,  px.y)).a);
    a = max(a, texture(texture0, fragTexCoord + vec2( 0.0, -px.y)).a);
    if (a > 0.25) {
        finalColor = vec4(0.95, 0.95, 0.95, 0.42);
    } else {
        discard;
    }
}
)";
    m_outlineShader = LoadShaderFromMemory(nullptr, kOutlineFS);
    m_outlineShaderOk = (m_outlineShader.id > 0);
}

void InventoryState::Exit() {
    UnloadRenderTexture(m_previewTexture);
    if (m_previewShaderOk) {
        UnloadShader(m_previewShader);
        m_previewShaderOk = false;
    }
    if (m_outlineShaderOk) {
        UnloadShader(m_outlineShader);
        m_outlineShaderOk = false;
    }
}

void InventoryState::HandleInput() {
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Back) ||
        core::KeyBindings::Pressed(core::KeyBindings::Action::Inventory)) {
        if (m_isDragging) {
            m_game->GetPlayer()->GetCharacterMutable().AddItem(m_draggedItemId, m_draggedItemCount);
            auto& inv = m_game->GetPlayer()->GetCharacterMutable().inventory;
        inv.erase(std::remove_if(inv.begin(), inv.end(),
                  [](const core::ItemStack& s) { return s.id == core::kNoItem || s.count <= 0; }), inv.end());
            m_isDragging = false;
        }
        if (m_game->HasSuspendedState()) {
            m_game->SetupPlayerVisuals();
            m_game->ResumeSuspendedState(); // dungeon/encounter: torna li', identico
        } else if (m_game->GetActiveBuilding() >= 0) {
            m_game->SetupPlayerVisuals();
            m_game->SetState(std::make_unique<VillageInteriorState>(m_game, m_game->GetActiveBuilding()));
        } else if (m_game->IsInForestEncounter()) {
            m_game->SetupPlayerVisuals();
            m_game->SetState(std::make_unique<ForestEncounterState>(m_game));
        } else {
            m_game->SetupPlayerVisuals();
            m_game->SetState(std::make_unique<PlayingState>(m_game));
        }
        return; 
    }

    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) {
        m_scrollOffset -= (int)wheel;
        if (m_scrollOffset < 0) m_scrollOffset = 0;
        if (m_scrollOffset > m_maxScroll) m_scrollOffset = m_maxScroll;
    }
}

void InventoryState::Update(float deltaTime) {
    Player* player = m_game->GetPlayer();
    if (!player) return;
    
    core::Character& c = player->GetCharacterMutable();
    Vector2 mousePos = GetMousePosition();
    if (m_messageTimer > 0.0f) m_messageTimer = std::max(0.0f, m_messageTimer - deltaTime);
    
    const int sw = GetScreenWidth(), sh = GetScreenHeight();

    int totalItems = (int)c.inventory.size();
    int totalRows = (totalItems + GRID_COLS - 1) / GRID_COLS;
    m_maxScroll = std::max(0, totalRows - GRID_ROWS);
    if (m_scrollOffset > m_maxScroll) m_scrollOffset = m_maxScroll;

    // Layout coordinates (must match Render)
    // Chest mode: two panels side-by-side
    constexpr int CHEST_COLS = 4;
    constexpr int CHEST_ROWS = 4;

    const float panelH = 520.0f;
    const float topY   = (sh - panelH) / 2.0f;

    // Left panel (backpack)
    const float leftW  = 420.0f;
    const float leftX  = sw / 2.0f - leftW - 20.0f;
    const float bgridX = leftX + 120.0f;
    const float bgridY = topY + 60.0f;

    // Right panel (chest)
    const float rightX     = sw / 2.0f + 20.0f;
    const float chestGridX = rightX + 20.0f;
    const float chestGridY = topY + 90.0f;

    // Normal-mode panel
    const float normPanelW = 860.0f, normPanelH = 600.0f;
    const float px = (sw - normPanelW) / 2.0f;
    const float py = (sh - normPanelH) / 2.0f;
    const float gridX = px + 490.0f;
    const float gridY = py + 84.0f;

    // Take-All button & Gold Pickup
    if (m_containerChest && !m_isDragging && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
        Rectangle takeAllBtn = { rightX + 20.0f, topY + panelH - 70.0f, 200.0f, 40.0f };
        Rectangle goldTextRect = { rightX + 20.0f, topY + 52.0f, 200.0f, 24.0f }; // rough bounds for gold text
        
        if (CheckCollisionPointRec(mousePos, takeAllBtn)) {
            c.gold += m_containerChest->gold;
            m_containerChest->gold = 0;
            for (const auto& stack : m_containerChest->items) {
                if (stack.id != core::kNoItem && stack.count > 0) c.AddItem(stack.id, stack.count);
            }
            m_containerChest->items.clear();
            m_containerChest->looted = true;
        } else if (CheckCollisionPointRec(mousePos, goldTextRect) && m_containerChest->gold > 0) {
            c.gold += m_containerChest->gold;
            m_containerChest->gold = 0;
            if (m_containerChest->items.empty()) m_containerChest->looted = true;
        }
    }


    // Click destro: equipaggia subito dallo zaino (scambia con chi occupa
    // lo slot) o squipaggia dallo slot allo zaino. Il trascinamento resta.
    if (!m_containerChest && !m_isDragging && IsMouseButtonPressed(MOUSE_RIGHT_BUTTON)) {
        struct SlotDef { float x; float y; core::ItemId* idPtr; core::EquipSlot eSlot; };
        SlotDef slots[] = {
            { px+ 38, py+ 92, &c.equipment.head,      core::EquipSlot::Head },
            { px+ 38, py+176, &c.equipment.body,      core::EquipSlot::Body },
            { px+ 38, py+260, &c.equipment.legs,      core::EquipSlot::Legs },
            { px+ 38, py+344, &c.equipment.feet,      core::EquipSlot::Feet },
            { px+378, py+176, &c.equipment.rightHand, core::EquipSlot::RightHand },
            { px+378, py+260, &c.equipment.leftHand,  core::EquipSlot::LeftHand },
            { px+ 38, py+448, &c.equipment.gloves,    core::EquipSlot::Hands },
            { px+110, py+448, &c.equipment.cloak,     core::EquipSlot::Cloak },
            { px+182, py+448, &c.equipment.amulet,    core::EquipSlot::Amulet },
            { px+254, py+448, &c.equipment.ring1,     core::EquipSlot::Ring1 },
            { px+326, py+448, &c.equipment.ring2,     core::EquipSlot::Ring2 }
        };
        bool handled = false;
        for (auto& sl : slots) {
            Rectangle r = { sl.x, sl.y, SLOT_SIZE, SLOT_SIZE };
            if (CheckCollisionPointRec(mousePos, r) && *sl.idPtr != core::kNoItem) {
                c.AddItem(*sl.idPtr, 1);
                *sl.idPtr = core::kNoItem;
                m_game->SetupPlayerVisuals();
                handled = true;
                break;
            }
        }
        if (!handled) {
            for (int row = 0; row < GRID_ROWS && !handled; ++row) {
                for (int col = 0; col < GRID_COLS && !handled; ++col) {
                    int idx = (m_scrollOffset + row) * GRID_COLS + col;
                    if (idx >= totalItems || c.inventory[idx].id == core::kNoItem) continue;
                    Rectangle r = { gridX + col*(SLOT_SIZE+SLOT_PADDING),
                                    gridY + row*(SLOT_SIZE+SLOT_PADDING), SLOT_SIZE, SLOT_SIZE };
                    if (!CheckCollisionPointRec(mousePos, r)) continue;
                    handled = true;
                    const core::ItemId id = c.inventory[idx].id;
                    const core::ItemDef* def = core::GetItem(id);
                    if (!def || def->validSlot == core::EquipSlot::None) break;
                    // Slot di destinazione: anello libero, arco/torcia/scudo a
                    // sinistra, armi a destra (o sinistra se destra occupata
                    // da un'arma a due mani non si puo': CanEquip decide).
                    core::EquipSlot target = def->validSlot;
                    if (target == core::EquipSlot::Ring)
                        target = c.equipment.ring1 == core::kNoItem ? core::EquipSlot::Ring1
                                                                    : core::EquipSlot::Ring2;
                    if (target == core::EquipSlot::AnyHand)
                        target = (def->weapon.grip == core::WeaponGrip::Bow)
                                     ? core::EquipSlot::LeftHand : core::EquipSlot::RightHand;
                    core::ItemId* slotPtr = nullptr;
                    for (auto& sl : slots) if (sl.eSlot == target) slotPtr = sl.idPtr;
                    if (!slotPtr) break;
                    if (!c.CanEquip(id, target)) {
                        ShowMessage(lang::Get("inventory.conflict_hands"));
                        break;
                    }
                    const core::ItemId occupant = *slotPtr;
                    if (--c.inventory[idx].count <= 0) {
                        c.inventory[idx].id = core::kNoItem;
                        c.inventory[idx].count = 0;
                    }
                    *slotPtr = id;
                    if (occupant != core::kNoItem) c.AddItem(occupant, 1);
                    // Scudo e torcia si escludono: chi c'era torna nello zaino.
                    if (occupant != core::kNoItem &&
                        (core::IsShield(id) || id == core::items::Torch ||
                         core::IsShield(occupant) || occupant == core::items::Torch))
                        ShowMessage(lang::Get("inventory.shield_torch_swap"));
                    m_game->SetupPlayerVisuals();
                }
            }
            c.inventory.erase(std::remove_if(c.inventory.begin(), c.inventory.end(),
                [](const core::ItemStack& st) { return st.id == core::kNoItem || st.count <= 0; }),
                c.inventory.end());
        }
    }

    // Drag start
    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && !m_isDragging) {

        if (m_containerChest) {
            // CHEST MODE: equip slots on left panel
            struct SlotDef { DragSource src; float x; float y; core::ItemId* idPtr; core::EquipSlot eSlot; };
            SlotDef eqSlots[] = {
                { DRAG_EQUIP_HEAD,  leftX+20, topY+ 60, &c.equipment.head,      core::EquipSlot::Head },
                { DRAG_EQUIP_BODY,  leftX+20, topY+130, &c.equipment.body,      core::EquipSlot::Body },
                { DRAG_EQUIP_LEGS,  leftX+20, topY+200, &c.equipment.legs,      core::EquipSlot::Legs },
                { DRAG_EQUIP_FEET,  leftX+20, topY+270, &c.equipment.feet,      core::EquipSlot::Feet },
                { DRAG_EQUIP_RIGHT, leftX+20, topY+340, &c.equipment.rightHand, core::EquipSlot::RightHand },
                { DRAG_EQUIP_LEFT,  leftX+20, topY+410, &c.equipment.leftHand,  core::EquipSlot::LeftHand },
            };
            for (auto& s : eqSlots) {
                Rectangle r = { s.x, s.y, SLOT_SIZE, SLOT_SIZE };
                if (CheckCollisionPointRec(mousePos, r) && *s.idPtr != core::kNoItem) {
                    m_isDragging = true; m_draggedItemId = *s.idPtr; m_draggedItemCount = 1;
                    m_dragSource = s.src; *s.idPtr = core::kNoItem; break;
                }
            }
            // Backpack grid
            if (!m_isDragging) {
                for (int row = 0; row < GRID_ROWS && !m_isDragging; ++row) {
                    for (int col = 0; col < GRID_COLS; ++col) {
                        int idx = (m_scrollOffset + row) * GRID_COLS + col;
                        if (idx < totalItems && c.inventory[idx].id != core::kNoItem) {
                            Rectangle r = { bgridX + col*(SLOT_SIZE+SLOT_PADDING), bgridY + row*(SLOT_SIZE+SLOT_PADDING), SLOT_SIZE, SLOT_SIZE };
                            if (CheckCollisionPointRec(mousePos, r)) {
                                m_isDragging = true; m_draggedItemId = c.inventory[idx].id;
                                m_draggedItemCount = c.inventory[idx].count;
                                m_dragSource = DRAG_GRID; m_dragSourceIndex = idx;
                                c.inventory[idx].id = core::kNoItem; c.inventory[idx].count = 0;
                            }
                        }
                    }
                }
            }
            // Chest grid
            if (!m_isDragging) {
                int chestTotal = (int)m_containerChest->items.size();
                for (int row = 0; row < CHEST_ROWS && !m_isDragging; ++row) {
                    for (int col = 0; col < CHEST_COLS; ++col) {
                        int idx = row * CHEST_COLS + col;
                        if (idx < chestTotal) {
                            Rectangle r = { chestGridX + col*(SLOT_SIZE+SLOT_PADDING), chestGridY + row*(SLOT_SIZE+SLOT_PADDING), SLOT_SIZE, SLOT_SIZE };
                            if (CheckCollisionPointRec(mousePos, r)) {
                                m_isDragging = true; m_draggedItemId = m_containerChest->items[idx].id;
                                m_draggedItemCount = m_containerChest->items[idx].count;
                                m_dragSource = DRAG_CHEST_GRID; m_dragSourceIndex = idx;
                                m_containerChest->items.erase(m_containerChest->items.begin() + idx);
                            }
                        }
                    }
                }
            }
        } else {
            // NORMAL MODE
            struct SlotDef { DragSource src; float x; float y; core::ItemId* idPtr; core::EquipSlot eSlot; };
            SlotDef equipSlots[] = {
                { DRAG_EQUIP_HEAD,  px+ 38, py+ 92, &c.equipment.head,      core::EquipSlot::Head },
                { DRAG_EQUIP_BODY,  px+ 38, py+176, &c.equipment.body,      core::EquipSlot::Body },
                { DRAG_EQUIP_LEGS,  px+ 38, py+260, &c.equipment.legs,      core::EquipSlot::Legs },
                { DRAG_EQUIP_FEET,  px+ 38, py+344, &c.equipment.feet,      core::EquipSlot::Feet },
                { DRAG_EQUIP_RIGHT, px+378, py+176, &c.equipment.rightHand, core::EquipSlot::RightHand },
                { DRAG_EQUIP_LEFT,  px+378, py+260, &c.equipment.leftHand,  core::EquipSlot::LeftHand },
                { DRAG_EQUIP_GLOVES, px+ 38, py+448, &c.equipment.gloves,   core::EquipSlot::Hands },
                { DRAG_EQUIP_CLOAK,  px+110, py+448, &c.equipment.cloak,    core::EquipSlot::Cloak },
                { DRAG_EQUIP_AMULET, px+182, py+448, &c.equipment.amulet,   core::EquipSlot::Amulet },
                { DRAG_EQUIP_RING1,  px+254, py+448, &c.equipment.ring1,    core::EquipSlot::Ring1 },
                { DRAG_EQUIP_RING2,  px+326, py+448, &c.equipment.ring2,    core::EquipSlot::Ring2 }
            };
            for (auto& s : equipSlots) {
                Rectangle r = { s.x, s.y, SLOT_SIZE, SLOT_SIZE };
                if (CheckCollisionPointRec(mousePos, r) && *s.idPtr != core::kNoItem) {
                    m_isDragging = true; m_draggedItemId = *s.idPtr; m_draggedItemCount = 1;
                    m_dragSource = s.src; *s.idPtr = core::kNoItem;
                    m_game->SetupPlayerVisuals();
                    break;
                }
            }
            const Rectangle quiverRect = { px+378, py+344, SLOT_SIZE, SLOT_SIZE };
            if (!m_isDragging && CheckCollisionPointRec(mousePos, quiverRect) && c.equipment.quiver.id != core::kNoItem) {
                m_isDragging = true; m_draggedItemId = c.equipment.quiver.id;
                m_draggedItemCount = c.equipment.quiver.count;
                m_dragSource = DRAG_EQUIP_QUIVER; c.equipment.quiver = { core::kNoItem, 0 };
                m_game->SetupPlayerVisuals();
            }
            for (int row = 0; row < GRID_ROWS && !m_isDragging; ++row) {
                for (int col = 0; col < GRID_COLS; ++col) {
                    int idx = (m_scrollOffset + row) * GRID_COLS + col;
                    if (idx < totalItems) {
                        Rectangle r = { gridX + col*(SLOT_SIZE+SLOT_PADDING), gridY + row*(SLOT_SIZE+SLOT_PADDING), SLOT_SIZE, SLOT_SIZE };
                        if (CheckCollisionPointRec(mousePos, r)) {
                            m_isDragging = true; m_draggedItemId = c.inventory[idx].id;
                            m_draggedItemCount = c.inventory[idx].count;
                            m_dragSource = DRAG_GRID; m_dragSourceIndex = idx;
                            c.inventory[idx].id = core::kNoItem; c.inventory[idx].count = 0;
                        }
                    }
                }
            }
        }
    }
    // Drag release
    else if (IsMouseButtonReleased(MOUSE_LEFT_BUTTON) && m_isDragging) {
        bool dropped = false;

        if (m_containerChest) {
            // Drop on chest grid
            Rectangle chestArea = { chestGridX - 10, chestGridY - 10,
                CHEST_COLS*(SLOT_SIZE+SLOT_PADDING)+20, CHEST_ROWS*(SLOT_SIZE+SLOT_PADDING)+20 };
            if (!dropped && CheckCollisionPointRec(mousePos, chestArea)) {
                m_containerChest->items.push_back({ m_draggedItemId, m_draggedItemCount });
                dropped = true;
            }
            // Drop on backpack grid
            for (int row = 0; row < GRID_ROWS && !dropped; ++row) {
                for (int col = 0; col < GRID_COLS; ++col) {
                    Rectangle r = { bgridX + col*(SLOT_SIZE+SLOT_PADDING), bgridY + row*(SLOT_SIZE+SLOT_PADDING), SLOT_SIZE, SLOT_SIZE };
                    if (CheckCollisionPointRec(mousePos, r)) {
                        int idx = (m_scrollOffset + row) * GRID_COLS + col;
                        if (idx < totalItems && c.inventory[idx].id != core::kNoItem) {
                            c.AddItem(m_draggedItemId, m_draggedItemCount);
                        } else {
                            c.AddItem(m_draggedItemId, m_draggedItemCount);
                        }
                        dropped = true; break;
                    }
                }
            }
            // Drop on equip slots
            struct SlotDef { DragSource src; float x; float y; core::ItemId* idPtr; core::EquipSlot eSlot; };
            SlotDef eqSlots[] = {
                { DRAG_EQUIP_HEAD,  leftX+20, topY+ 60, &c.equipment.head,      core::EquipSlot::Head },
                { DRAG_EQUIP_BODY,  leftX+20, topY+130, &c.equipment.body,      core::EquipSlot::Body },
                { DRAG_EQUIP_LEGS,  leftX+20, topY+200, &c.equipment.legs,      core::EquipSlot::Legs },
                { DRAG_EQUIP_FEET,  leftX+20, topY+270, &c.equipment.feet,      core::EquipSlot::Feet },
                { DRAG_EQUIP_RIGHT, leftX+20, topY+340, &c.equipment.rightHand, core::EquipSlot::RightHand },
                { DRAG_EQUIP_LEFT,  leftX+20, topY+410, &c.equipment.leftHand,  core::EquipSlot::LeftHand },
            };
            if (!dropped) {
                for (auto& s : eqSlots) {
                    Rectangle r = { s.x, s.y, SLOT_SIZE, SLOT_SIZE };
                    if (CheckCollisionPointRec(mousePos, r)) {
                        if (c.CanEquip(m_draggedItemId, s.eSlot)) {
                            if (*s.idPtr != core::kNoItem) c.AddItem(*s.idPtr, 1);
                            *s.idPtr = m_draggedItemId; dropped = true;
                        }
                        break;
                    }
                }
            }
        } else {
            // NORMAL MODE drops
            struct SlotDef { DragSource src; float x; float y; core::ItemId* idPtr; core::EquipSlot eSlot; };
            SlotDef equipSlots[] = {
                { DRAG_EQUIP_HEAD,  px+ 38, py+ 92, &c.equipment.head,      core::EquipSlot::Head },
                { DRAG_EQUIP_BODY,  px+ 38, py+176, &c.equipment.body,      core::EquipSlot::Body },
                { DRAG_EQUIP_LEGS,  px+ 38, py+260, &c.equipment.legs,      core::EquipSlot::Legs },
                { DRAG_EQUIP_FEET,  px+ 38, py+344, &c.equipment.feet,      core::EquipSlot::Feet },
                { DRAG_EQUIP_RIGHT, px+378, py+176, &c.equipment.rightHand, core::EquipSlot::RightHand },
                { DRAG_EQUIP_LEFT,  px+378, py+260, &c.equipment.leftHand,  core::EquipSlot::LeftHand },
                { DRAG_EQUIP_GLOVES, px+ 38, py+448, &c.equipment.gloves,   core::EquipSlot::Hands },
                { DRAG_EQUIP_CLOAK,  px+110, py+448, &c.equipment.cloak,    core::EquipSlot::Cloak },
                { DRAG_EQUIP_AMULET, px+182, py+448, &c.equipment.amulet,   core::EquipSlot::Amulet },
                { DRAG_EQUIP_RING1,  px+254, py+448, &c.equipment.ring1,    core::EquipSlot::Ring1 },
                { DRAG_EQUIP_RING2,  px+326, py+448, &c.equipment.ring2,    core::EquipSlot::Ring2 }
            };
            if (!dropped) {
                for (auto& s : equipSlots) {
                    Rectangle r = { s.x, s.y, SLOT_SIZE, SLOT_SIZE };
                    if (CheckCollisionPointRec(mousePos, r)) {
                        if (c.CanEquip(m_draggedItemId, s.eSlot)) {
                            const core::ItemId occupant = *s.idPtr;
                            if (occupant != core::kNoItem) c.AddItem(occupant, 1);
                            *s.idPtr = m_draggedItemId; dropped = true;
                            if (occupant != core::kNoItem &&
                                (core::IsShield(m_draggedItemId) || m_draggedItemId == core::items::Torch ||
                                 core::IsShield(occupant) || occupant == core::items::Torch))
                                ShowMessage(lang::Get("inventory.shield_torch_swap"));
                            m_game->SetupPlayerVisuals();
                        } else if (s.eSlot == core::EquipSlot::LeftHand ||
                                   s.eSlot == core::EquipSlot::RightHand) {
                            ShowMessage(lang::Get("inventory.conflict_hands"));
                        }
                        break;
                    }
                }
            }
            const Rectangle quiverRect = { px+378, py+344, SLOT_SIZE, SLOT_SIZE };
            if (!dropped && CheckCollisionPointRec(mousePos, quiverRect)) {
                if (c.CanEquip(m_draggedItemId, core::EquipSlot::Quiver)) {
                    if (c.equipment.quiver.id != core::kNoItem) c.AddItem(c.equipment.quiver.id, c.equipment.quiver.count);
                    c.equipment.quiver = { m_draggedItemId, m_draggedItemCount }; dropped = true;
                    m_game->SetupPlayerVisuals();
                }
            }
            if (!dropped) {
                for (int row = 0; row < GRID_ROWS && !dropped; ++row) {
                    for (int col = 0; col < GRID_COLS; ++col) {
                        Rectangle r = { gridX + col*(SLOT_SIZE+SLOT_PADDING), gridY + row*(SLOT_SIZE+SLOT_PADDING), SLOT_SIZE, SLOT_SIZE };
                        if (CheckCollisionPointRec(mousePos, r)) {
                            int idx = (m_scrollOffset + row) * GRID_COLS + col;
                            if (idx < totalItems && c.inventory[idx].id != core::kNoItem) {
                                core::ItemId tmp = c.inventory[idx].id; int tmpC = c.inventory[idx].count;
                                c.inventory[idx].id = m_draggedItemId; c.inventory[idx].count = m_draggedItemCount;
                                c.AddItem(tmp, tmpC);
                            } else {
                                c.AddItem(m_draggedItemId, m_draggedItemCount);
                            }
                            dropped = true; break;
                        }
                    }
                }
            }
        }

        if (!dropped) {
            if (m_dragSource == DRAG_CHEST_GRID && m_containerChest)
                m_containerChest->items.push_back({ m_draggedItemId, m_draggedItemCount });
            else
                c.AddItem(m_draggedItemId, m_draggedItemCount);
        }

        c.inventory.erase(std::remove_if(c.inventory.begin(), c.inventory.end(),
            [](const core::ItemStack& s) { return s.id == core::kNoItem || s.count <= 0; }), c.inventory.end());
        m_isDragging = false;
    }
}



void InventoryState::Render3DPreview(Rectangle bounds) {
    BeginTextureMode(m_previewTexture);
    ClearBackground(BLANK);

    Camera3D previewCamera = { 0 };
    previewCamera.position = Vector3{ 0.0f, 1.12f, 2.75f };
    previewCamera.target = Vector3{ 0.0f, 0.92f, 0.0f };
    previewCamera.up = Vector3{ 0.0f, 1.0f, 0.0f };
    previewCamera.fovy = 42.0f;
    previewCamera.projection = CAMERA_PERSPECTIVE;

    BeginMode3D(previewCamera);

    // Subtle stone pedestal under the character feet
    DrawCylinder(Vector3{ 0.0f, -0.05f, 0.0f }, 0.62f, 0.68f, 0.08f, 24, Color{ 52, 46, 38, 255 });
    DrawCylinderWires(Vector3{ 0.0f, -0.05f, 0.0f }, 0.62f, 0.68f, 0.08f, 24, kGoldDim);

    if (m_game->GetPlayer()) {
        Player* p = m_game->GetPlayer();
        p->RenderPreview(Vector3{ 0.0f, 0.0f, 0.0f }, m_previewYaw,
                         m_previewShaderOk ? &m_previewShader : nullptr);
    }

    EndMode3D();
    EndTextureMode();

    Rectangle source = { 0.0f, 0.0f, (float)m_previewTexture.texture.width, -(float)m_previewTexture.texture.height };
    DrawTexturePro(m_previewTexture.texture, source, bounds, Vector2{ 0.0f, 0.0f }, 0.0f, WHITE);
}

void InventoryState::DrawSlot(Rectangle rect, core::ItemId id, int count, bool isHovered, const char* label, bool isInvalidDrop) {
    Color bg = isInvalidDrop ? Fade(RED, 0.45f) : (isHovered ? Color{ 102, 94, 78, 235 } : Color{ 72, 70, 66, 225 });
    Color border = isInvalidDrop ? RED : (isHovered ? kGoldBright : kGoldDim);
    DrawRectangleRec(rect, bg);
    DrawRectangleLinesEx(rect, isHovered ? 2.5f : 1.5f, border);
    if (isHovered && !isInvalidDrop) {
        DrawRectangleLinesEx({ rect.x + 2, rect.y + 2, rect.width - 4, rect.height - 4 }, 1.0f, Fade(kGoldBright, 0.45f));
    }

    if (label) {
        const std::string localizedLabel = lang::Get(label);
        DrawText(localizedLabel.c_str(), (int)rect.x, (int)(rect.y - 15), 11, isHovered ? kGoldBright : kGoldDim);
    }

    if (id != core::kNoItem) {
        ItemVisuals* visuals = m_game ? m_game->GetItemVisuals() : nullptr;
        if (visuals) {
            visuals->DrawIcon(id, { rect.x + 2, rect.y + 2, rect.width - 4, rect.height - 4 });
        } else if (const core::ItemDef* def = core::GetItem(id)) {
            const std::string name = lang::ItemName(def->key);
            DrawText(TextSubtext(name.c_str(), 0, 5), (int)rect.x + 4, (int)rect.y + 18, 11, kBone);
        }
        if (count > 1) {
            const char* cntTxt = TextFormat("x%d", count);
            const int tw = MeasureText(cntTxt, 11);
            DrawText(cntTxt, (int)(rect.x + rect.width - tw - 4) + 1, (int)(rect.y + rect.height - 14) + 1, 11, BLACK);
            DrawText(cntTxt, (int)(rect.x + rect.width - tw - 4), (int)(rect.y + rect.height - 14), 11, kGoldBright);
        }
    }
}

void InventoryState::DrawTooltip(Vector2 mousePos, core::ItemId id, int count) const {
    if (id == core::kNoItem) return;
    const core::ItemDef* def = core::GetItem(id);
    if (!def) return;

    auto localizedCategory = [](core::ItemCategory cat) -> std::string {
        switch (cat) {
            case core::ItemCategory::Weapon:     return lang::Get("inventory.cat_weapon");
            case core::ItemCategory::Armor:      return lang::Get("inventory.cat_armor");
            case core::ItemCategory::Consumable: return lang::Get("inventory.cat_consumable");
            case core::ItemCategory::Misc:       return lang::Get("inventory.cat_misc");
        }
        return "?";
    };
    auto localizedGrip = [](core::WeaponGrip grip) -> std::string {
        switch (grip) {
            case core::WeaponGrip::Unarmed:   return lang::Get("inventory.unarmed");
            case core::WeaponGrip::OneHanded: return lang::Get("inventory.one_hand");
            case core::WeaponGrip::TwoHanded: return lang::Get("inventory.two_hand");
            case core::WeaponGrip::Bow:       return lang::Get("inventory.bow");
        }
        return "?";
    };

    const Font& font = UIFont();
    const std::string title = lang::ItemName(def->key);
    std::string sub;
    switch (def->validSlot) {
        case core::EquipSlot::Head:      sub = lang::Get("inventory.head"); break;
        case core::EquipSlot::Body:      sub = lang::Get("inventory.body"); break;
        case core::EquipSlot::Legs:      sub = lang::Get("inventory.legs"); break;
        case core::EquipSlot::Feet:      sub = lang::Get("inventory.feet"); break;
        case core::EquipSlot::RightHand: sub = lang::Get("inventory.right_hand"); break;
        case core::EquipSlot::LeftHand:  sub = lang::Get("inventory.left_hand"); break;
        case core::EquipSlot::Quiver:    sub = lang::Get("inventory.quiver"); break;
        case core::EquipSlot::AnyHand:   sub = lang::Get("inventory.one_hand"); break;
        case core::EquipSlot::Hands:     sub = lang::Get("inventory.gloves"); break;
        case core::EquipSlot::Cloak:     sub = lang::Get("inventory.cloak"); break;
        case core::EquipSlot::Amulet:    sub = lang::Get("inventory.amulet"); break;
        case core::EquipSlot::Ring:
        case core::EquipSlot::Ring1:
        case core::EquipSlot::Ring2:     sub = lang::Get("inventory.ring"); break;
        default:                         sub = localizedCategory(def->category); break;
    }

    std::vector<std::pair<std::string, Color>> lines;
    lines.push_back({ sub, Fade(kBone, 0.78f) });
    if (def->category == core::ItemCategory::Weapon) {
        lines.push_back({
            lang::Get("inventory.damage") + ": " + std::to_string(def->weapon.damage.count) + "d" + std::to_string(def->weapon.damage.sides) +
                "  (" + localizedGrip(def->weapon.grip) + ")",
            kGold
        });
    }
    if (def->armorClass > 0) {
        // Armatura del corpo: CA base + regola Destrezza della classe.
        std::string kindKey = "inventory.armor_light";
        if (def->armorKind == core::ArmorKind::Medium) kindKey = "inventory.armor_medium";
        if (def->armorKind == core::ArmorKind::Heavy) kindKey = "inventory.armor_heavy";
        std::string line = lang::Get("inventory.ac_short") + " " +
                           std::to_string(def->armorClass + def->armorBonus) +
                           " (" + lang::Get(kindKey) + ")";
        lines.push_back({ line, kGold });
    } else if (def->armorBonus != 0) {
        lines.push_back({ "+" + std::to_string(def->armorBonus) + " " +
                          lang::Get("inventory.ac_short"), kGold });
    }
    if (def->stealthDisadvantage)
        lines.push_back({ lang::Get("inventory.stealth_disadvantage"), Fade(kBone, 0.85f) });
    if (def->rarity != core::Rarity::Common) {
        std::string rarityKey = "inventory.rarity_uncommon";
        if (def->rarity == core::Rarity::Rare) rarityKey = "inventory.rarity_rare";
        if (def->rarity == core::Rarity::VeryRare) rarityKey = "inventory.rarity_very_rare";
        if (def->rarity == core::Rarity::Legendary) rarityKey = "inventory.rarity_legendary";
        lines.push_back({ lang::Get(rarityKey), kGoldBright });
    }
    if (def->price > 0)
        lines.push_back({ lang::Get("inventory.value") + ": " + std::to_string(def->price) +
                          " " + lang::Get("currency.gold"), kBone });
    if (def->weightKg > 0.0f)
        lines.push_back({ lang::Get("inventory.weight") + ": " +
                          TextFormat("%.1f", def->weightKg) + " kg", Fade(kBone, 0.85f) });
    if (count > 1) {
        lines.push_back({ lang::Get("inventory.quantity") + ": " + std::to_string(count), kBone });
    }

    const float titleSize = 18.0f;
    const float bodySize = 14.0f;
    float maxW = MeasureTextEx(font, title.c_str(), titleSize, 1.0f).x;
    for (const auto& ln : lines) {
        maxW = std::max(maxW, MeasureTextEx(font, ln.first.c_str(), bodySize, 0.8f).x);
    }

    const float padX = 12.0f, padY = 10.0f;
    const float tipW = std::max(150.0f, maxW + padX * 2.0f);
    const float tipH = padY * 2.0f + titleSize + 6.0f + static_cast<float>(lines.size()) * (bodySize + 4.0f);

    float tx = mousePos.x + 18.0f;
    float ty = mousePos.y + 18.0f;
    const int sw = GetScreenWidth(), sh = GetScreenHeight();
    if (tx + tipW > sw - 10) tx = mousePos.x - tipW - 14.0f;
    if (ty + tipH > sh - 10) ty = sh - tipH - 10.0f;

    Rectangle box = { tx, ty, tipW, tipH };
    DrawRectangleRec(box, Color{ 16, 13, 10, 245 });
    DrawRectangleLinesEx(box, 2.0f, kGold);
    DrawTextEx(font, title.c_str(), { tx + padX, ty + padY }, titleSize, 1.0f, kGoldBright);

    float ly = ty + padY + titleSize + 6.0f;
    DrawLine((int)(tx + padX), (int)(ly - 3), (int)(tx + tipW - padX), (int)(ly - 3), Fade(kGoldDim, 0.6f));
    for (const auto& ln : lines) {
        DrawTextEx(font, ln.first.c_str(), { tx + padX, ly }, bodySize, 0.8f, ln.second);
        ly += bodySize + 4.0f;
    }
}

void InventoryState::Render() {
    const int sw = GetScreenWidth(), sh = GetScreenHeight();
    const Font& font = UIFont();
    Vector2 mousePos = GetMousePosition();

    Player* p = m_game->GetPlayer();
    if (!p) return;
    const core::Character& c = p->GetCharacter();

    // Chest mode
    if (m_containerChest) {
        // Solid background — world completely hidden
        DrawRectangle(0, 0, sw, sh, Color{ 18, 14, 10, 255 });

        constexpr int CHEST_COLS = 4;
        constexpr int CHEST_ROWS = 4;

        // Left panel: backpack
        const float leftW = 420.0f, panelH = 520.0f;
        const float leftX = sw / 2.0f - leftW - 20.0f;
        const float topY  = (sh - panelH) / 2.0f;

        Rectangle leftPanel = { leftX, topY, leftW, panelH };
        DrawRectangleRec(leftPanel, kIron);
        DrawRectangleLinesEx(leftPanel, 4.0f, kGoldDim);
        DrawRectangleLinesEx({ leftX+6, topY+6, leftW-12, panelH-12 }, 1.0f, kGold);

        DrawTextEx(font, lang::Get("inventory.backpack").c_str(), { leftX + 20, topY + 16 }, 24.0f, 1.5f, kGoldBright);

        // Equipment slots (compact column on the left side of the panel)
        struct SlotDef { float x; float y; core::ItemId id; const char* label; core::EquipSlot eSlot; };
        SlotDef equipSlots[] = {
            { leftX + 20, topY + 60,  c.equipment.head,      "inventory.head",       core::EquipSlot::Head },
            { leftX + 20, topY + 130, c.equipment.body,      "inventory.body",       core::EquipSlot::Body },
            { leftX + 20, topY + 200, c.equipment.legs,      "inventory.legs",       core::EquipSlot::Legs },
            { leftX + 20, topY + 270, c.equipment.feet,      "inventory.feet",       core::EquipSlot::Feet },
            { leftX + 20, topY + 340, c.equipment.rightHand, "inventory.right_hand", core::EquipSlot::RightHand },
            { leftX + 20, topY + 410, c.equipment.leftHand,  "inventory.left_hand",  core::EquipSlot::LeftHand },
        };
        for (const auto& s : equipSlots) {
            Rectangle r = { s.x, s.y, SLOT_SIZE, SLOT_SIZE };
            bool hovered    = !m_isDragging && CheckCollisionPointRec(mousePos, r);
            bool invalid    = m_isDragging  && CheckCollisionPointRec(mousePos, r) && !c.CanEquip(m_draggedItemId, s.eSlot);
            DrawSlot(r, s.id, 1, hovered, s.label, invalid);
        }

        // Backpack grid
        const float bgridX = leftX + 120.0f;
        const float bgridY = topY + 60.0f;
        int totalItems = (int)c.inventory.size();
        for (int row = 0; row < GRID_ROWS; ++row) {
            for (int col = 0; col < GRID_COLS; ++col) {
                float x = bgridX + col * (SLOT_SIZE + SLOT_PADDING);
                float y = bgridY + row * (SLOT_SIZE + SLOT_PADDING);
                Rectangle r = { x, y, SLOT_SIZE, SLOT_SIZE };
                int itemIndex = (m_scrollOffset + row) * GRID_COLS + col;
                bool hovered = !m_isDragging && CheckCollisionPointRec(mousePos, r);
                if (itemIndex < totalItems)
                    DrawSlot(r, c.inventory[itemIndex].id, c.inventory[itemIndex].count, hovered);
                else
                    DrawSlot(r, core::kNoItem, 0, hovered);
            }
        }

        // Right panel: chest
        const float rightW = 320.0f;
        const float rightX = sw / 2.0f + 20.0f;

        Rectangle rightPanel = { rightX, topY, rightW, panelH };
        DrawRectangleRec(rightPanel, kIron);
        DrawRectangleLinesEx(rightPanel, 4.0f, kGoldDim);
        DrawRectangleLinesEx({ rightX+6, topY+6, rightW-12, panelH-12 }, 1.0f, kGold);

        DrawTextEx(font, lang::Get("inventory.chest").c_str(), { rightX + 20, topY + 16 }, 24.0f, 1.5f, kGoldBright);
        if (m_containerChest->gold > 0)
            DrawTextEx(font, TextFormat("%d %s", m_containerChest->gold, lang::Get("inventory.gold_coins").c_str()), { rightX + 20, topY + 52 }, 16.0f, 1.0f, kBone);

        const float chestGridX = rightX + 20.0f;
        const float chestGridY = topY + 90.0f;
        int chestTotalItems = (int)m_containerChest->items.size();
        for (int row = 0; row < CHEST_ROWS; ++row) {
            for (int col = 0; col < CHEST_COLS; ++col) {
                float x = chestGridX + col * (SLOT_SIZE + SLOT_PADDING);
                float y = chestGridY + row * (SLOT_SIZE + SLOT_PADDING);
                Rectangle r = { x, y, SLOT_SIZE, SLOT_SIZE };
                int itemIndex = row * CHEST_COLS + col;
                bool hovered = !m_isDragging && CheckCollisionPointRec(mousePos, r);
                if (itemIndex < chestTotalItems)
                    DrawSlot(r, m_containerChest->items[itemIndex].id, m_containerChest->items[itemIndex].count, hovered);
                else
                    DrawSlot(r, core::kNoItem, 0, hovered);
            }
        }

        // "Prendi Tutto" button
        Rectangle takeAllBtn = { rightX + 20.0f, topY + panelH - 70.0f, 200.0f, 40.0f };
        bool btnHovered = CheckCollisionPointRec(mousePos, takeAllBtn);
        DrawRectangleRec(takeAllBtn, btnHovered ? Fade(kGold, 0.4f) : Fade(BLACK, 0.6f));
        DrawRectangleLinesEx(takeAllBtn, 2.0f, btnHovered ? kGoldBright : kGoldDim);
        DrawTextEx(font, lang::Get("inventory.take_all").c_str(), { takeAllBtn.x + 20.0f, takeAllBtn.y + 10.0f }, 18.0f, 1.0f, kGoldBright);

        // Close hint
        DrawTextEx(font, lang::Get("inventory.close_hint").c_str(), { (float)sw/2 - 60, topY + panelH + 12 }, 16.0f, 1.0f, Fade(kBone, 0.7f));

        // Dragged item on cursor
        if (m_isDragging) {
            Rectangle dragRect = { mousePos.x - SLOT_SIZE/2, mousePos.y - SLOT_SIZE/2, SLOT_SIZE, SLOT_SIZE };
            DrawSlot(dragRect, m_draggedItemId, m_draggedItemCount, false);
        }
        return;
    }

    // Normal inventory mode
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.72f));

    const float panelW = 860.0f, panelH = 600.0f;
    const float px = (sw - panelW) / 2.0f;
    const float py = (sh - panelH) / 2.0f;
    const Rectangle panelBounds = { px, py, panelW, panelH };

    DrawRectangleRec(panelBounds, kIron);
    DrawRectangleLinesEx(panelBounds, 4.0f, kGoldDim);
    DrawRectangleLinesEx({ px + 6, py + 6, panelW - 12, panelH - 12 }, 1.0f, kGold);

    DrawTextEx(font, lang::Get("inventory.title").c_str(), { px + 28, py + 18 }, 28.0f, 2.0f, kGoldBright);
    DrawTextEx(font, TextFormat("%s: %d", lang::Get("inventory.gold").c_str(), c.gold), { px + panelW - 150, py + 24 }, 20.0f, 1.0f, kGold);
    DrawLine((int)(px + 24), (int)(py + 56), (int)(px + panelW - 24), (int)(py + 56), Fade(kGoldDim, 0.55f));

    Rectangle previewBounds = { px + 114, py + 84, 240, 340 };
    DrawRectangleRec(previewBounds, Color{ 18, 16, 15, 220 });
    Render3DPreview(previewBounds);
    DrawRectangleLinesEx(previewBounds, 2.0f, kGoldDim);

    core::ItemId hoveredId = core::kNoItem;
    int hoveredCount = 0;

    struct SlotDef { float x; float y; core::ItemId id; const char* label; core::EquipSlot eSlot; };
    SlotDef equipSlots[] = {
        { px + 38,  py + 92,  c.equipment.head,      "inventory.head",       core::EquipSlot::Head },
        { px + 38,  py + 176, c.equipment.body,      "inventory.body",       core::EquipSlot::Body },
        { px + 38,  py + 260, c.equipment.legs,      "inventory.legs",       core::EquipSlot::Legs },
        { px + 38,  py + 344, c.equipment.feet,      "inventory.feet",       core::EquipSlot::Feet },
        { px + 378, py + 176, c.equipment.rightHand, "inventory.right_hand", core::EquipSlot::RightHand },
        { px + 378, py + 260, c.equipment.leftHand,  "inventory.left_hand",  core::EquipSlot::LeftHand }
    };

    for (const auto& s : equipSlots) {
        Rectangle r = { s.x, s.y, SLOT_SIZE, SLOT_SIZE };
        bool hovered = !m_isDragging && CheckCollisionPointRec(mousePos, r);
        bool dropHovered = m_isDragging && CheckCollisionPointRec(mousePos, r);
        bool isInvalidDrop = dropHovered && !c.CanEquip(m_draggedItemId, s.eSlot);
        DrawSlot(r, s.id, 1, hovered, s.label, isInvalidDrop);
        if (hovered && s.id != core::kNoItem) { hoveredId = s.id; hoveredCount = 1; }
    }

    const Rectangle quiverRect = { px + 378, py + 344, SLOT_SIZE, SLOT_SIZE };
    const bool quiverHovered = !m_isDragging && CheckCollisionPointRec(mousePos, quiverRect);
    const bool quiverInvalidDrop = m_isDragging && CheckCollisionPointRec(mousePos, quiverRect) &&
                                   !c.CanEquip(m_draggedItemId, core::EquipSlot::Quiver);
    DrawSlot(quiverRect, c.equipment.quiver.id, c.equipment.quiver.count, quiverHovered,
             "inventory.quiver", quiverInvalidDrop);
    if (quiverHovered && c.equipment.quiver.id != core::kNoItem) {
        hoveredId = c.equipment.quiver.id;
        hoveredCount = c.equipment.quiver.count;
    }

    const float gridX = px + 490.0f;
    const float gridY = py + 84.0f;
    int totalItems = (int)c.inventory.size();

    DrawTextEx(font, lang::Get("inventory.backpack").c_str(), { gridX, gridY - 24 }, 20.0f, 1.0f, kBone);

    for (int row = 0; row < GRID_ROWS; ++row) {
        for (int col = 0; col < GRID_COLS; ++col) {
            float x = gridX + col * (SLOT_SIZE + SLOT_PADDING);
            float y = gridY + row * (SLOT_SIZE + SLOT_PADDING);
            Rectangle r = { x, y, SLOT_SIZE, SLOT_SIZE };

            int itemIndex = (m_scrollOffset + row) * GRID_COLS + col;
            bool hovered = !m_isDragging && CheckCollisionPointRec(mousePos, r);

            if (itemIndex < totalItems) {
                DrawSlot(r, c.inventory[itemIndex].id, c.inventory[itemIndex].count, hovered);
                if (hovered && c.inventory[itemIndex].id != core::kNoItem) {
                    hoveredId = c.inventory[itemIndex].id;
                    hoveredCount = c.inventory[itemIndex].count;
                }
            } else {
                DrawSlot(r, core::kNoItem, 0, hovered);
            }
        }
    }

    float scrollBarX = gridX + GRID_COLS * (SLOT_SIZE + SLOT_PADDING) + 10;
    float scrollBarH = GRID_ROWS * (SLOT_SIZE + SLOT_PADDING);
    DrawRectangle((int)scrollBarX, (int)gridY, 10, (int)scrollBarH, Fade(BLACK, 0.5f));

    if (m_maxScroll > 0) {
        float thumbH = scrollBarH * ((float)GRID_ROWS / (m_maxScroll + GRID_ROWS));
        float thumbY = gridY + (scrollBarH - thumbH) * ((float)m_scrollOffset / m_maxScroll);
        DrawRectangle((int)scrollBarX, (int)thumbY, 10, (int)thumbH, kGoldDim);
    }

    // CA totale e peso: sempre visibili, si aggiornano equipaggiando.
    DrawTextEx(font, TextFormat("%s %d   ·   %.1f kg", lang::Get("inventory.ac_short").c_str(),
                                c.ArmorClass(), c.TotalWeightKg()),
               { px + 490, py + panelH - 72 }, 18.0f, 1.0f, kGoldBright);
    if (m_messageTimer > 0.0f && !m_message.empty())
        DrawTextEx(font, m_message.c_str(), { px + 28, py + panelH - 72 },
                   16.0f, 0.8f, kGoldBright);

    // Footer hint
    DrawTextEx(font, lang::Get("inventory.footer_hint").c_str(),
               { px + 28, py + panelH - 36 }, 15.0f, 0.8f, Fade(kBone, 0.72f));

    if (m_isDragging) {
        Rectangle dragRect = { mousePos.x - SLOT_SIZE/2, mousePos.y - SLOT_SIZE/2, SLOT_SIZE, SLOT_SIZE };
        DrawSlot(dragRect, m_draggedItemId, m_draggedItemCount, false);
    } else if (hoveredId != core::kNoItem) {
        DrawTooltip(mousePos, hoveredId, hoveredCount);
    }
}

