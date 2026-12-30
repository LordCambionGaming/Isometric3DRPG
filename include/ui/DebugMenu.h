#pragma once
#include <raylib.h>

class Game;

// Menu di testing attivabile con F10.
// Permette di modificare statistiche del player, aggiungere oggetti e
// spawnare entita' davanti al personaggio senza doverle cercare nel mondo.
class DebugMenu {
public:
    void Toggle() { m_open = !m_open; }
    bool IsOpen() const { return m_open; }
    void Close() { m_open = false; }

    void Update(Game& game);
    void Render(Game& game);

private:
    enum class Tab { Stats, Items, Spawn };
    bool m_open = false;
    Tab m_tab = Tab::Stats;
    int m_itemPage = 0;
};
