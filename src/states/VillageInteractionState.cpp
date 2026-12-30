#include "states/VillageInteractionState.h"

#include "core/Game.h"
#include "core/Localization.h"
#include "core/KeyBindings.h"
#include "entities/Player.h"
#include "states/PlayingState.h"
#include "states/VillageInteriorState.h"
#include <array>
#include <cmath>
#include <memory>
#include <raylib.h>

namespace {

struct Offer {
    core::ItemId item;
    int count;
    int price;
};

// Il fabbro vende armi e le prime armature: cuoio e scudo si comprano
// subito con l'oro iniziale (35), il resto e' un obiettivo da risparmio.
// Le armature forti/magiche stanno nelle torri, non in negozio.
constexpr std::array<Offer, 10> kSmithOffers = {{
    { core::items::Dagger, 1, 8 },
    { core::items::Shortsword, 1, 18 },
    { core::items::Longsword, 1, 35 },
    { core::items::Bow, 1, 30 },
    { core::items::PaddedArmor, 1, 12 },
    { core::items::LeatherArmor, 1, 25 },
    { core::items::Shield, 1, 20 },
    { core::items::IronHelmet, 1, 30 },
    { core::items::RingMail, 1, 70 },
    { core::items::StuddedLeather, 1, 90 }
}};

constexpr std::array<Offer, 4> kInnOffers = {{
    { core::items::Arrow, 10, 3 },
    { core::items::Quiver, 1, 8 },
    { core::items::Dagger, 1, 12 },
    { core::items::WoolCloak, 1, 15 }
}};

bool IsMerchant(VillageNpcRole role) {
    return role == VillageNpcRole::Blacksmith || role == VillageNpcRole::Innkeeper;
}

bool IsQuestGiver(VillageNpcRole role) {
    return role == VillageNpcRole::Mayor || role == VillageNpcRole::Cleric;
}

}

VillageInteractionState::VillageInteractionState(Game* game, VillageNpc npc, int returnBuilding)
    : GameState(game), m_npc(std::move(npc)), m_returnBuilding(returnBuilding) {
    m_type = GameStateType::VillageDialogue;
}

void VillageInteractionState::Enter() {}
void VillageInteractionState::Exit() {}
void VillageInteractionState::Update(float deltaTime) {
    (void)deltaTime;
}

void VillageInteractionState::ReturnToOrigin() {
    if (m_returnBuilding >= 0)
        m_game->SetState(std::make_unique<VillageInteriorState>(m_game, m_returnBuilding));
    else
        m_game->SetState(std::make_unique<PlayingState>(m_game));
}

std::string VillageInteractionState::RoleKey() const {
    switch (m_npc.role) {
        case VillageNpcRole::Blacksmith: return "blacksmith";
        case VillageNpcRole::Mayor: return "mayor";
        case VillageNpcRole::Cleric: return "cleric";
        case VillageNpcRole::Farmer: return "farmer";
        case VillageNpcRole::Innkeeper: return "innkeeper";
    }
    return "villager";
}

std::vector<VillageInteractionState::Choice> VillageInteractionState::Choices() const {
    if (m_page == Page::Talk || m_page == Page::Quest) {
        return { { { lang::Get("settings.back"), "" }, Action::Back } };
    }

    if (m_page == Page::Trade) {
        std::vector<Choice> choices;
        const auto addOffer = [&](const Offer& offer) {
            const core::ItemDef* item = core::GetItem(offer.item);
            if (!item) return;
            std::string detail = std::to_string(offer.price) + " " + lang::Get("currency.gold");
            if (item->armorClass > 0)
                detail = lang::Get("inventory.ac_short") + " " +
                         std::to_string(item->armorClass + item->armorBonus) + "  ·  " + detail;
            else if (item->armorBonus != 0)
                detail = "+" + std::to_string(item->armorBonus) + " " +
                         lang::Get("inventory.ac_short") + "  ·  " + detail;
            choices.push_back({ { lang::ItemName(item->key) + " x" + std::to_string(offer.count), detail },
                                Action::Buy, static_cast<int>(&offer - (m_npc.role == VillageNpcRole::Blacksmith
                                    ? kSmithOffers.data() : kInnOffers.data())) });
        };
        if (m_npc.role == VillageNpcRole::Blacksmith) {
            for (const Offer& offer : kSmithOffers) addOffer(offer);
        } else {
            for (const Offer& offer : kInnOffers) addOffer(offer);
            // Il locandiere compra il bottino delle galline.
            if (const Player* player = m_game->GetPlayer()) {
                const core::Character& sheet = player->GetCharacter();
                const std::array<Offer, 3> sellOffers = {{
                    { core::items::Egg, 1, 2 },
                    { core::items::ChickenMeat, 1, 4 },
                    { core::items::Feather, 1, 1 }
                }};
                for (std::size_t i = 0; i < sellOffers.size(); ++i) {
                    const Offer& offer = sellOffers[i];
                    const int owned = sheet.CountItem(offer.item);
                    if (owned <= 0) continue;
                    const core::ItemDef* item = core::GetItem(offer.item);
                    if (!item) continue;
                    choices.push_back({
                        { lang::Get("trade.sell") + " " + lang::ItemName(item->key) +
                              " (" + std::to_string(owned) + ")",
                          std::to_string(offer.price) + " " + lang::Get("currency.gold") },
                        Action::Buy, 100 + static_cast<int>(i) });
                }
            }
        }
        choices.push_back({ { lang::Get("settings.back"), "" }, Action::Back });
        return choices;
    }

    std::vector<Choice> choices = {
        { { lang::Get("village.action.talk"), "" }, Action::Talk }
    };
    if (IsMerchant(m_npc.role)) choices.push_back({ { lang::Get("village.action.trade"), "" }, Action::Trade });
    if (IsQuestGiver(m_npc.role)) choices.push_back({ { lang::Get("village.action.quest"), "" }, Action::Quest });
    choices.push_back({ { lang::Get("settings.back"), "" }, Action::Back });
    return choices;
}

void VillageInteractionState::HandleQuest() {
    // Quest solo nella propria fazione: gli altri ti credono stregone.
    if (m_game->VillageFaction(m_npc.villageCenter) != m_game->PlayerFaction()) {
        m_messageKey = "quest.enemy_faction";
        return;
    }
    core::QuestLog& quests = m_game->GetQuestLog();
    // Consegna riuscita: sei nel villaggio di arrivo e parli con chi
    // comanda o col chierico. Oro e XP arrivano subito.
    if (quests.current.active && m_game->CompleteQuestAt(m_npc.villageCenter)) {
        m_messageKey = "quest.delivery_done";
        return;
    }
    if (quests.current.active) {
        // Missione gia' in corso: ti ricorda carico e ricompensa.
        // La meta la segna l'ago dorato sulla bussola.
        m_messageKey = "quest.delivery_active";
        return;
    }
    // Nuova consegna random verso un altro villaggio della fazione.
    if (m_game->StartDeliveryQuest(m_npc.villageCenter)) {
        m_messageKey = "quest.delivery_accepted";
    } else {
        m_messageKey = "quest.delivery_none";
    }
}

void VillageInteractionState::SelectChoice(int index) {
    const std::vector<Choice> choices = Choices();
    if (index < 0 || index >= static_cast<int>(choices.size())) return;
    const Choice choice = choices[static_cast<std::size_t>(index)];
    switch (choice.action) {
        case Action::Talk: {
            m_page = Page::Talk;
            m_selected = 0;
            m_lastClicked = -1;
            m_messageKey = "village.talk." + RoleKey();
            // Ogni fazione accusa le altre due di aver rubato il sole.
            const int mine = m_game->VillageFaction(m_npc.villageCenter);
            const int accusedA = (mine + 1) % core::kFactionCount;
            const int accusedB = (mine + 2) % core::kFactionCount;
            m_messageText = lang::Get(m_messageKey) + " " +
                TextFormat(lang::Get("faction.accusation").c_str(),
                           m_game->FactionName(mine).c_str(),
                           m_game->FactionName(accusedA).c_str(),
                           m_game->FactionName(accusedB).c_str());
            break;
        }
        case Action::Trade:
            m_page = Page::Trade;
            m_messageKey.clear();
            m_messageText.clear();
            m_selected = 0;
            m_lastClicked = -1;
            break;
        case Action::Quest:
            m_page = Page::Quest;
            m_messageText.clear();
            m_selected = 0;
            m_lastClicked = -1;
            HandleQuest();
            break;
        case Action::Back:
            if (m_page == Page::Main) {
                ReturnToOrigin();
            } else {
                m_page = Page::Main;
                m_selected = 0;
                m_lastClicked = -1;
            }
            break;
        case Action::Buy: {
            // Vendita bottino alla locanda (payload 100+).
            if (choice.payload >= 100 && m_npc.role == VillageNpcRole::Innkeeper) {
                const std::array<Offer, 3> sellOffers = {{
                    { core::items::Egg, 1, 2 },
                    { core::items::ChickenMeat, 1, 4 },
                    { core::items::Feather, 1, 1 }
                }};
                Player* seller = m_game->GetPlayer();
                const int index = choice.payload - 100;
                if (seller && index >= 0 &&
                    index < static_cast<int>(sellOffers.size())) {
                    core::Character& sheet = seller->GetCharacterMutable();
                    if (sheet.RemoveItem(sellOffers[static_cast<std::size_t>(index)].item, 1)) {
                        sheet.gold += sellOffers[static_cast<std::size_t>(index)].price;
                        m_messageKey = "trade.sold";
                    }
                }
                break;
            }
            const Offer* offer = nullptr;
            if (m_npc.role == VillageNpcRole::Blacksmith && choice.payload >= 0 &&
                choice.payload < static_cast<int>(kSmithOffers.size())) {
                offer = &kSmithOffers[static_cast<std::size_t>(choice.payload)];
            } else if (m_npc.role == VillageNpcRole::Innkeeper && choice.payload >= 0 &&
                       choice.payload < static_cast<int>(kInnOffers.size())) {
                offer = &kInnOffers[static_cast<std::size_t>(choice.payload)];
            }
            Player* player = m_game->GetPlayer();
            if (!offer || !player) break;
            core::Character& character = player->GetCharacterMutable();
            if (character.gold < offer->price) {
                m_messageKey = "trade.not_enough_gold";
            } else {
                character.gold -= offer->price;
                character.AddItem(offer->item, offer->count);
                m_messageKey = "trade.purchase_complete";
            }
            break;
        }
    }
}

void VillageInteractionState::Render() {
    const std::vector<Choice> choices = Choices();
    std::vector<ui::menu::MenuItem> items;
    items.reserve(choices.size());
    for (const Choice& choice : choices) items.push_back(choice.item);

    std::string subtitle = lang::Get("village.role." + RoleKey());
    if (m_page == Page::Talk || m_page == Page::Quest) {
        subtitle = m_messageText.empty() ? lang::Get(m_messageKey) : m_messageText;
        const core::ActiveQuest& quest = m_game->GetQuestLog().current;
        if (m_page == Page::Quest && quest.active) {
            const std::string cargo =
                lang::Get("quest.cargo." + std::to_string(quest.cargoKind));
            const float dx = quest.destX - m_npc.villageCenter.x;
            const float dz = quest.destZ - m_npc.villageCenter.z;
            const int dist = static_cast<int>(std::sqrt(dx * dx + dz * dz) + 0.5f);
            subtitle += std::string(" ") + TextFormat(lang::Get("quest.delivery_detail").c_str(),
                                         cargo.c_str(), dist,
                                         quest.rewardGold, quest.rewardXp);
        }
    } else if (m_page == Page::Trade) {
        if (const Player* player = m_game->GetPlayer()) {
            subtitle = TextFormat(lang::Get("currency.balance").c_str(), player->GetCharacter().gold);
            if (!m_messageKey.empty()) subtitle += "  |  " + lang::Get(m_messageKey);
        }
    }

    m_menuSubtitle = subtitle;
    ui::menu::Draw(m_npc.name.empty() ? lang::Get(m_npc.id).c_str() : m_npc.name.c_str(),
                   m_menuSubtitle.c_str(), items, m_selected);
}

void VillageInteractionState::HandleInput() {
    const std::vector<Choice> choices = Choices();
    const int count = static_cast<int>(choices.size());
    if (count == 0) return;

    // Minecraft-style: first click selects (highlights), second click on same option activates.
    const int clickedOption = IsMouseButtonPressed(MOUSE_LEFT_BUTTON)
        ? ui::menu::OptionAt(GetMousePosition(), count, m_menuSubtitle.c_str()) : -1;

    if (clickedOption >= 0) {
        if (clickedOption == m_lastClicked) {
            // Second click → activate
            m_selected = clickedOption;
            m_lastClicked = -1;
            SelectChoice(m_selected);
            return;
        } else {
            // First click → just highlight
            m_selected = clickedOption;
            m_lastClicked = clickedOption;
            return;
        }
    } else {
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) m_lastClicked = -1;
    }

    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Back)) {
        m_lastClicked = -1;
        if (m_page == Page::Main) ReturnToOrigin();
        else { m_page = Page::Main; m_selected = 0; }
        return;
    }
    if (core::KeyBindings::Pressed(core::KeyBindings::Action::Up)) {
        m_selected = (m_selected + count - 1) % count;
    } else if (core::KeyBindings::Pressed(core::KeyBindings::Action::Down)) {
        m_selected = (m_selected + 1) % count;
    } else if (core::KeyBindings::Pressed(core::KeyBindings::Action::Confirm)) {
        m_lastClicked = -1;
        SelectChoice(m_selected);
    }
}
