#include "ui/DebugMenu.h"
#include "core/Game.h"
#include "core/Character.h"
#include "core/Items.h"
#include "entities/Player.h"
#include <algorithm>
#include <string>

namespace {

bool DrawButton(Rectangle r, const char* label, Color bg, Color hoverBg, Color textCol) {
    const Vector2 mp = GetMousePosition();
    const bool hover = CheckCollisionPointRec(mp, r);
    DrawRectangleRec(r, hover ? hoverBg : bg);
    DrawRectangleLinesEx(r, 1.0f, Color{ 210, 178, 108, 220 });
    const int tw = MeasureText(label, 14);
    DrawText(label, static_cast<int>(r.x + (r.width - tw) * 0.5f),
             static_cast<int>(r.y + (r.height - 14) * 0.5f), 14, textCol);
    return hover && IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
}

bool IsHiddenUselessItem(core::ItemId id) {
    return id == core::items::LeatherGloves || id == core::items::SteelGauntlets;
}

} // namespace

void DebugMenu::Update(Game& /*game*/) {
    if (IsKeyPressed(KEY_F10)) {
        Toggle();
    }
}

void DebugMenu::Render(Game& game) {
    if (!m_open) return;

    Player* player = game.GetPlayer();
    const float w = 440.0f;
    const float h = 470.0f;
    const float x = GetScreenWidth() - w - 18.0f;
    const float y = 18.0f;

    // Pannello principale scuro semi-trasparente
    DrawRectangle(static_cast<int>(x), static_cast<int>(y),
                  static_cast<int>(w), static_cast<int>(h), Color{ 18, 16, 22, 235 });
    DrawRectangleLinesEx({ x, y, w, h }, 2.0f, Color{ 210, 178, 108, 240 });

    DrawText("MENU TESTING (F10)", static_cast<int>(x + 14), static_cast<int>(y + 10), 18,
             Color{ 240, 210, 130, 255 });
    if (DrawButton({ x + w - 36, y + 8, 26, 24 }, "X",
                   Color{ 90, 30, 30, 255 }, Color{ 140, 45, 45, 255 }, WHITE)) {
        m_open = false;
        return;
    }

    // Schede superiori
    const Color tabBg = Color{ 38, 34, 46, 255 };
    const Color tabActive = Color{ 82, 64, 40, 255 };
    const Color tabHover = Color{ 62, 54, 72, 255 };
    if (DrawButton({ x + 12, y + 40, 132, 28 }, "Statistiche",
                   m_tab == Tab::Stats ? tabActive : tabBg, tabHover, WHITE)) {
        m_tab = Tab::Stats;
    }
    if (DrawButton({ x + 154, y + 40, 132, 28 }, "Oggetti",
                   m_tab == Tab::Items ? tabActive : tabBg, tabHover, WHITE)) {
        m_tab = Tab::Items;
    }
    if (DrawButton({ x + 296, y + 40, 132, 28 }, "Spawna Entita'",
                   m_tab == Tab::Spawn ? tabActive : tabBg, tabHover, WHITE)) {
        m_tab = Tab::Spawn;
    }

    const float cy = y + 82.0f;
    const Color btnBg = Color{ 44, 40, 56, 255 };
    const Color btnHover = Color{ 74, 66, 92, 255 };

    if (!player) {
        DrawText("Player non pronto.", static_cast<int>(x + 20), static_cast<int>(cy + 10), 16, LIGHTGRAY);
        return;
    }
    core::Character& ch = player->GetCharacterMutable();

    if (m_tab == Tab::Stats) {
        const char* names[6] = { "STR", "DEX", "CON", "INT", "WIS", "CHA" };
        for (int i = 0; i < 6; ++i) {
            const float rowY = cy + i * 36.0f;
            DrawText(names[i], static_cast<int>(x + 20), static_cast<int>(rowY + 6), 16, RAYWHITE);
            const std::string val = std::to_string(ch.abilities[static_cast<std::size_t>(i)]);
            DrawText(val.c_str(), static_cast<int>(x + 95), static_cast<int>(rowY + 6), 16,
                     Color{ 240, 210, 130, 255 });
            if (DrawButton({ x + 150, rowY, 38, 26 }, "-", btnBg, btnHover, WHITE)) {
                ch.abilities[static_cast<std::size_t>(i)] =
                    std::max(1, ch.abilities[static_cast<std::size_t>(i)] - 1);
            }
            if (DrawButton({ x + 196, rowY, 38, 26 }, "+", btnBg, btnHover, WHITE)) {
                ch.abilities[static_cast<std::size_t>(i)] =
                    std::min(30, ch.abilities[static_cast<std::size_t>(i)] + 1);
            }
        }

        const float lvlY = cy + 6 * 36.0f + 12.0f;
        DrawText(TextFormat("Livello: %d", ch.level),
                 static_cast<int>(x + 20), static_cast<int>(lvlY + 5), 16, RAYWHITE);
        if (DrawButton({ x + 150, lvlY, 38, 26 }, "-", btnBg, btnHover, WHITE)) {
            ch.level = std::max(1, ch.level - 1);
        }
        if (DrawButton({ x + 196, lvlY, 38, 26 }, "+", btnBg, btnHover, WHITE)) {
            ch.level = std::min(20, ch.level + 1);
        }

        DrawText(TextFormat("HP: %d / %d", ch.vitals.currentHP, ch.MaxHP()),
                 static_cast<int>(x + 20), static_cast<int>(lvlY + 42), 16, RAYWHITE);
        if (DrawButton({ x + 20, lvlY + 70, 130, 30 }, "Cura HP Max",
                       Color{ 36, 78, 44, 255 }, Color{ 50, 110, 62, 255 }, WHITE)) {
            ch.vitals.currentHP = ch.MaxHP();
        }
        if (DrawButton({ x + 160, lvlY + 70, 120, 30 }, "+100 Oro",
                       Color{ 86, 68, 26, 255 }, Color{ 120, 96, 36, 255 }, WHITE)) {
            ch.gold += 100;
        }
        if (DrawButton({ x + 290, lvlY + 70, 130, 30 }, "+1000 Oro",
                       Color{ 86, 68, 26, 255 }, Color{ 120, 96, 36, 255 }, WHITE)) {
            ch.gold += 1000;
        }
        DrawText(TextFormat("Oro: %d  |  CA: %d", ch.gold, ch.ArmorClass()),
                 static_cast<int>(x + 20), static_cast<int>(lvlY + 112), 16,
                 Color{ 240, 210, 130, 255 });
    } else if (m_tab == Tab::Items) {
        // Pulsanti rapidi armatura e visibilita' corpo
        if (DrawButton({ x + 14, cy, 132, 28 }, "Rimuovi Armatura",
                       Color{ 90, 38, 38, 255 }, Color{ 130, 54, 54, 255 }, WHITE)) {
            ch.equipment.head = core::kNoItem;
            ch.equipment.body = core::kNoItem;
            ch.equipment.legs = core::kNoItem;
            ch.equipment.feet = core::kNoItem;
            ch.equipment.gloves = core::kNoItem;
            game.SetupPlayerVisuals();
        }
        if (DrawButton({ x + 154, cy, 132, 28 }, "Kit Armatura", btnBg, btnHover, WHITE)) {
            ch.AddItem(core::items::LeatherArmor, 1);
            ch.AddItem(core::items::Chainmail, 1);
            ch.AddItem(core::items::PlateArmor, 1);
            ch.AddItem(core::items::ReinforcedBoots, 1);
            ch.AddItem(core::items::MedievalShorts, 1);
            ch.AddItem(core::items::MedievalDress, 1);
        }
        if (DrawButton({ x + 294, cy, 132, 28 }, "Kit Armi", btnBg, btnHover, WHITE)) {
            ch.AddItem(core::items::Longsword, 1);
            ch.AddItem(core::items::Greatsword, 1);
            ch.AddItem(core::items::Bow, 1);
            ch.AddItem(core::items::Arrow, 20);
            ch.AddItem(core::items::Shield, 1);
        }

        const auto& all = core::AllItems();
        std::vector<const core::ItemDef*> list;
        list.reserve(all.size());
        for (const auto& def : all) {
            if (IsHiddenUselessItem(def.id)) continue;
            list.push_back(&def);
        }

        constexpr int kPerPage = 9;
        const int totalPages = std::max(1, static_cast<int>((list.size() + kPerPage - 1) / kPerPage));
        m_itemPage = std::clamp(m_itemPage, 0, totalPages - 1);

        const int start = m_itemPage * kPerPage;
        for (int i = 0; i < kPerPage && (start + i) < static_cast<int>(list.size()); ++i) {
            const core::ItemDef* def = list[static_cast<std::size_t>(start + i)];
            const float rowY = cy + 38.0f + i * 32.0f;
            if (DrawButton({ x + 14, rowY, w - 28.0f, 26 }, def->name, btnBg, btnHover, RAYWHITE)) {
                const int qty = (def->id == core::items::Arrow) ? 10 : 1;
                ch.AddItem(def->id, qty);
            }
        }

        const float pageY = y + h - 42.0f;
        if (DrawButton({ x + 14, pageY, 70, 26 }, "< Prec", btnBg, btnHover, WHITE)) {
            m_itemPage = (m_itemPage - 1 + totalPages) % totalPages;
        }
        DrawText(TextFormat("Pag %d / %d", m_itemPage + 1, totalPages),
                 static_cast<int>(x + w * 0.5f - 36), static_cast<int>(pageY + 6), 14, LIGHTGRAY);
        if (DrawButton({ x + w - 84, pageY, 70, 26 }, "Succ >", btnBg, btnHover, WHITE)) {
            m_itemPage = (m_itemPage + 1) % totalPages;
        }
    } else if (m_tab == Tab::Spawn) {
        struct SpawnBtn { const char* label; int kind; };
        static constexpr SpawnBtn kSpawns[] = {
            { "Spawna Bandito", 0 },
            { "Spawna Scheletro", 1 },
            { "Spawna Cultista", 2 },
            { "Spawna Guardia", 3 },
            { "Spawna Cavaliere Nero", 4 },
            { "Spawna Gallina", 5 },
        };
        for (int i = 0; i < 6; ++i) {
            const float rowY = cy + 6.0f + i * 42.0f;
            if (DrawButton({ x + 20, rowY, w - 40.0f, 34 }, kSpawns[i].label,
                           btnBg, btnHover, WHITE)) {
                game.SpawnDebugEntity(kSpawns[i].kind);
            }
        }
        if (DrawButton({ x + 20, cy + 6.0f + 6 * 42.0f + 16.0f, w - 40.0f, 34 },
                       "Rimuovi Tutte le Entita' Test",
                       Color{ 96, 36, 36, 255 }, Color{ 140, 52, 52, 255 }, WHITE)) {
            game.ClearDebugEntities();
        }
    }
}
