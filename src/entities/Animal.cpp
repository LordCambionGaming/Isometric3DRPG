#include "entities/Animal.h"

Animal::Animal(std::string name, Vector3 pos, int maxHP, int armorClass)
    : Mob(std::move(name), MobType::Animal, pos, maxHP, armorClass) {
    m_color = ORANGE;
}
