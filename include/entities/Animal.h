#pragma once
#include "entities/Mob.h"

// Classe base dedicata agli animali (polli, lupi, cinghiali, ecc.).
class Animal : public Mob {
public:
    Animal(std::string name, Vector3 pos, int maxHP = 8, int armorClass = 10);
    ~Animal() override = default;
};
