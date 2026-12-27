#include "states/PauseState.h"
#include <memory>
#include <iostream>
#include <algorithm>
#include "states/SettingsState.h"
#include "states/MainMenuState.h"
#include "core/KeyBindings.h"
#include "core/Localization.h"
#include "core/Game.h"
#include "ui/MedievalMenu.h"
#include <raylib.h>
#include <states/PlayingState.h>

PauseState::PauseState(class Game* game) : GameState(game), m_selectedOption(0) { m_type = GameStateType::Paused; }
void PauseState::Enter() {}
void PauseState::Exit() {}
void PauseState::Update(float dt) {
    if (m_saveMessageTimer > 0.0f) {
        m_saveMessageTimer = std::max(0.0f, m_saveMessageTimer - dt);
        if (m_saveMessageTimer == 0.0f) m_saveMessageKey.clear();
    }
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Down)) m_selectedOption = (m_selectedOption + 1) % 5;
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Up)) m_selectedOption = (m_selectedOption + 4) % 5;
}

void PauseState::Render() {
    const std::string saveMessage = m_saveMessageKey.empty() ? std::string{} : lang::Get(m_saveMessageKey);
    const std::vector<ui::menu::MenuItem> items = {
        { lang::Get("pause.resume"), "" },
        { lang::Get("pause.save"), saveMessage },
        { lang::Get("menu.settings"), "" },
        { lang::Get("pause.return_menu"), "" },
        { lang::Get("menu.quit"), "" }
    };
    // Sotto il titolo, il seed di questo mondo: cosi' puoi condividerlo.
    const std::string seedText = m_game ? m_game->GetWorldSeedText() : std::string{};
    const std::string subtitle = lang::Get("pause.subtitle") + "  |  " +
        lang::Get("character.world_seed") + ": " + seedText;
    m_menuSubtitle = subtitle;
    ui::menu::Draw(lang::Get("pause.title").c_str(), m_menuSubtitle.c_str(), items, m_selectedOption);
}

void PauseState::HandleInput() {
    // Minecraft-style: first click selects (highlights), second click on same option activates.
    const int clickedOption = IsMouseButtonPressed(MOUSE_LEFT_BUTTON)
        ? ui::menu::OptionAt(GetMousePosition(), 5, m_menuSubtitle.c_str()) : -1;

    bool shouldActivate = false;
    if (clickedOption >= 0) {
        if (clickedOption == m_lastClickedOption) {
            // Second click on same option → activate
            m_lastClickedOption = -1;
            shouldActivate = true;
        } else {
            // First click → just highlight
            m_selectedOption = clickedOption;
            m_lastClickedOption = clickedOption;
            return;
        }
    } else {
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) m_lastClickedOption = -1;
    }

    // ESC/Indietro in pausa = riprendi subito, dov'eri.
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Back) ||
        IsKeyPressed(KEY_ESCAPE)) m_selectedOption = 0;
    else if (!core::KeyBindings::Pressed(core::KeyBindings::Action::Confirm) && !shouldActivate) return;

    if (m_selectedOption == 0) {
        // Torna allo stato sospeso sotto la pausa (mondo, dungeon,
        // interno, encounter): stesso piano, stesso turno.
        if (m_game && !m_game->ResumeSuspendedState())
            m_game->SetState(std::make_unique<PlayingState>(m_game));
    }
    else if (m_selectedOption == 1) {
        const bool saved = m_game && m_game->SaveGame();
        m_saveMessageKey = saved ? "pause.saved" : "pause.save_failed";
        m_saveMessageTimer = 3.0f;
    }
    else if (m_selectedOption == 2) { if (m_game) m_game->SetState(std::make_unique<SettingsState>(m_game, SettingsState::FromPause)); }
    else if (m_selectedOption == 3) {
        if (m_game) {
            m_game->ResetGameSession();
            m_game->SetState(std::make_unique<MainMenuState>(m_game));
        }
    }
    else if (m_selectedOption == 4) { if (m_game) m_game->RequestExit(); }
}
