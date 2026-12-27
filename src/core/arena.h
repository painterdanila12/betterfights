#pragma once
#include <vector>

#include "chunk.h"
#include "items.h"

// Карта режима «Маяки»: четыре острова команд, четыре острова с опалами и центр
// с рубинами. Считается одинаково на сервере и у игроков, по сети не передаётся.
constexpr int kTeams = 4;
constexpr const char* kTeamNames[kTeams] = {"Янтарь", "Море", "Лес", "Малина"};
constexpr const char* kTeamPlural[kTeams] = {"янтарных", "морских", "лесных", "малиновых"};
constexpr int kArenaGround = 31;  // первый слой воздуха над островами
constexpr int kArenaMaxY = 56, kArenaLimit = 90;

struct Spot {
    int x, y, z;
};

struct GeneratorSpot {
    Spot at;
    Resource resource;
    int team;    // -1: общий
    int period;  // тиков на одну штуку
    int limit;
};

// Точка острова команды: along от центра карты, side вбок.
Spot teamPoint(int team, int along, int side);
Spot teamBeacon(int team);
Spot teamSpawn(int team);
Spot teamShop(int team);
float teamYaw(int team);  // лицом к центру
const std::vector<GeneratorSpot>& arenaGenerators();

Block arenaBlock(int x, int y, int z);
ChunkRef generateArenaChunk(ChunkPos pos);

// Сломать можно маяк и то, что поставили игроки, но не саму карту.
bool arenaCanBreak(int x, int y, int z);
bool arenaCanPlace(int x, int y, int z);
