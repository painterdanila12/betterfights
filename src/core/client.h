#pragma once
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <string>

#include "arena.h"
#include "game.h"
#include "net.h"

struct RemotePlayer {
    std::string name;
    int team = 0;
    double from[3] = {0, 0, 0}, to[3] = {0, 0, 0};
    float yawFrom = 0, yawTo = 0, pitch = 0;
    uint8_t flags = 0;
    Item held = 0;
    double walked = 0;  // пройденный путь, для шага ног
    bool seen = false;
    bool visible() const { return flags & kVisible; }
};

// Сторона игрока в матче: принимает состояние с сервера и отправляет действия.
class MatchClient {
public:
    MatchClient(std::unique_ptr<Connection> connection, const std::string& name, int viewRadius,
                const std::string& password = "");

    void update();                    // каждый кадр: сеть и загрузка мира
    void tick(const GameInput& in);   // 20 раз в секунду
    void buy(Offer offer);
    void say(const std::string& text);
    bool nearShop() const;
    bool connected() const { return connection_->open(); }
    bool ready() const { return id_ >= 0 && loaded_; }
    const std::string& refusal() const { return refusal_; }

    World& world() { return world_; }
    Game& game() { return game_; }
    const Game& game() const { return game_; }

    // Доля пути между двумя последними положениями других игроков.
    double remoteAlpha() const;

    struct TeamState {
        bool beacon = true;
        int alive = 0;
    };
    struct Line {
        std::string text;
        std::chrono::steady_clock::time_point at;
    };
    struct Entity {
        EntityKind kind;
        float pos[3], vel[3];
    };
    struct Heard {
        Sound sound;
        double pos[3];
    };
    struct Blast {
        double pos[3];
        std::chrono::steady_clock::time_point at;
        bool beacon;
    };
    std::vector<Entity> entities;
    std::vector<Heard> heard;  // звуки с прошлого кадра, забирает тот, кто их играет
    std::deque<Blast> blasts;
    std::string hint;          // подсказка, пока ждём игроков

    int id() const { return id_; }
    int team = 0, health = 20, armor = 0;
    Life life = Life::Alive;
    int resources[kResources] = {};
    Phase phase = Phase::Waiting;
    int secondsLeft = 0, winner = -1, minPlayers = 2;
    TeamState teams[kTeams];
    std::vector<int> stock;
    std::map<int, RemotePlayer> players;
    std::deque<Line> notices;
    std::chrono::steady_clock::time_point diedAt, hurtAt;

private:
    void handle(const std::vector<uint8_t>& message);
    void hear(Sound s, double x, double y, double z) { heard.push_back({s, {x, y, z}}); }

    std::unique_ptr<Connection> connection_;
    World world_;
    Game game_;
    int id_ = -1;
    uint8_t teleport_ = 0;
    bool loaded_ = false;
    std::vector<BlockEdit> edits_;
    std::string refusal_;
    std::chrono::steady_clock::time_point snapshotAt_;
};
