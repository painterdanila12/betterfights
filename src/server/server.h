#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "../core/arena.h"
#include "../core/net.h"
#include "../core/player.h"
#include "../core/world.h"

struct ServerConfig {
    uint16_t port = kDefaultPort;
    bool localOnly = false;
    int minPlayers = 2;
    int countdown = 10 * 20;  // тиков
};

// Сервер режима «Маяки». Все решения о блоках, уроне и покупках принимает он.
class Server {
public:
    explicit Server(ServerConfig config) : config_(config) {}
    bool start(std::string& error);
    void tick();  // 20 раз в секунду
    uint16_t port() const { return listener_.port(); }
    Phase phase() const { return phase_; }

    // Для проверок.
    void debugTeleport(int id, double x, double y, double z);
    void debugGive(int id, Resource r, int amount);

private:
    struct Client {
        std::unique_ptr<Connection> conn;
        int64_t since = 0;
        bool joined = false, inMatch = false;
        uint8_t id = 0;
        std::string name;
        int team = 0;
        Life life = Life::Spectator;

        double pos[3] = {0, 0, 0};
        float yaw = 0, pitch = 0;
        uint8_t flags = 0, teleport = 0;
        bool synced = true;  // игрок подтвердил последний перенос
        double fall = 0;
        int moveBudget = 0;

        float health = 20;
        int slot = 0;
        Item items[kSlots] = {};
        int count[kSlots] = {};
        int resources[kResources] = {};
        int armor = 0;
        int64_t respawnAt = 0, safeUntil = 0, hurtUntil = 0, stewAt = 0, regenAt = 0;
        int lastHitBy = -1;
        int64_t lastHitAt = 0;
        int breaking[3] = {0, -1, 0};
        int64_t breakingSince = 0;
        bool selfDirty = true;
    };
    struct Team {
        bool playing = false, beacon = true;
        bool sharp = false, guard = false, forge = false;
    };
    using Key = std::tuple<int, int, int>;

    void handle(Client& c, const std::vector<uint8_t>& message);
    void onHello(Client& c, Reader& r);
    void onMove(Client& c, Reader& r);
    void onBreak(Client& c, Reader& r, bool finish);
    void onPlace(Client& c, Reader& r);
    void onAttack(Client& c, Reader& r);
    void onBuy(Client& c, Reader& r);
    void onUse(Client& c, Reader& r);

    void toWaiting();
    void startMatch();
    void endMatch(int winner);
    void checkWinner();
    void tickMatch();
    void spawn(Client& c);
    void kill(Client& c, const char* reason);
    void hurt(Client& c, float damage, const char* reason);
    void putOut(int team, const std::string& text);
    bool give(Client& c, Item item, int amount);
    void teleport(Client& c, double x, double y, double z, float yaw);

    void setBlock(int x, int y, int z, Block b);
    void sendBlock(Client& c, int x, int y, int z);
    void sendAllChanges(Client& c);
    void sendRoster();
    void sendState();
    void sendGenerators();
    void sendSelf(Client& c);
    void sendPlayers();
    void notice(const std::string& text, Client* only = nullptr);
    void broadcast(const Writer& w);
    Client* find(int id);
    bool active(const Client& c) const { return phase_ == Phase::Playing && c.life == Life::Alive; }

    ServerConfig config_;
    Listener listener_;
    std::unique_ptr<World> world_;
    std::vector<std::unique_ptr<Client>> clients_;
    std::map<Key, Block> changed_;  // чем мир отличается от исходной карты
    Team teams_[kTeams];
    std::vector<int> stock_, progress_;  // по генераторам
    Phase phase_ = Phase::Waiting;
    int64_t now_ = 0, phaseStart_ = 0;
    int winner_ = -1;
    bool contest_ = false;  // на старте было хотя бы две команды
    bool stockDirty_ = true, rosterDirty_ = false, stateDirty_ = true;
};
