#include "server.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

namespace {
constexpr int kSecond = 20;
constexpr int kRespawn = 5 * kSecond, kSafe = 3 * kSecond, kEndPause = 10 * kSecond;
constexpr int kHelloTimeout = 5 * kSecond, kHurtPause = 10, kStewPause = 2 * kSecond, kRegen = 3 * kSecond;
constexpr int kBeaconsOut = 20 * 60 * kSecond, kDraw = 30 * 60 * kSecond;
constexpr size_t kMaxClients = 32, kMaxClientMessage = 256;
constexpr int kMaxMessagesPerTick = 60;
constexpr float kMaxHealth = 20;
constexpr float kArmor[3] = {0.80f, 0.60f, 0.42f};  // какая доля урона проходит

double eyeDistance(const double pos[3], double x, double y, double z) {
    return std::sqrt(std::pow(pos[0] - x, 2) + std::pow(pos[1] + Player::kEyeHeight - y, 2) + std::pow(pos[2] - z, 2));
}
double toSpot(const double pos[3], Spot s) {
    return std::sqrt(std::pow(pos[0] - s.x - 0.5, 2) + std::pow(pos[1] - s.y, 2) + std::pow(pos[2] - s.z - 0.5, 2));
}

// Имя видят все: убираем управляющие символы и режем по границе буквы.
std::string cleanName(const std::string& raw) {
    std::string out;
    for (const char ch : raw)
        if (uint8_t(ch) >= 32 && ch != 127) out += ch;
    if (out.size() > 24) {
        size_t n = 24;
        while (n > 0 && (uint8_t(out[n]) & 0xC0) == 0x80) --n;
        out.resize(n);
    }
    return out.find_first_not_of(' ') == std::string::npos ? "Игрок" : out;
}
}  // namespace

bool Server::start(std::string& error) {
    if (!listener_.start(config_.port, config_.localOnly, error)) return false;
    world_ = std::make_unique<World>(4, 2, WorldOptions{generateArenaChunk, true, false});
    do {
        world_->update(0, 0);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    } while (!world_->idle());
    toWaiting();
    return true;
}

Server::Client* Server::find(int id) {
    for (auto& c : clients_)
        if (c->joined && c->id == id) return c.get();
    return nullptr;
}

void Server::broadcast(const Writer& w) {
    for (auto& c : clients_)
        if (c->joined) c->conn->send(w);
}

void Server::notice(const std::string& text, Client* only) {
    Writer w(Msg::Notice);
    w.str(text);
    if (only) only->conn->send(w);
    else broadcast(w);
}

void Server::debugTeleport(int id, double x, double y, double z) {
    if (Client* c = find(id)) teleport(*c, x, y, z, c->yaw);
}
void Server::debugGive(int id, Resource r, int amount) {
    if (Client* c = find(id)) c->resources[r] += amount, c->selfDirty = true;
}

// --- такт сервера

void Server::tick() {
    ++now_;
    while (auto conn = listener_.accept()) {
        if (clients_.size() >= kMaxClients) continue;  // соединение закроется само
        auto c = std::make_unique<Client>();
        c->conn = std::move(conn);
        c->since = now_;
        clients_.push_back(std::move(c));
    }

    std::vector<uint8_t> message;
    for (size_t i = 0; i < clients_.size(); ++i) {
        Client& c = *clients_[i];
        c.moveBudget = std::min(c.moveBudget + 1, 20);
        c.conn->pump();
        for (int n = 0; n < kMaxMessagesPerTick && c.conn->next(message, kMaxClientMessage); ++n) handle(c, message);
        if (!c.joined && now_ - c.since > kHelloTimeout) c.conn->close();
    }

    const size_t before = clients_.size();
    std::vector<std::string> left;
    std::erase_if(clients_, [&](const auto& c) {
        if (c->conn->open()) return false;
        if (c->joined) left.push_back(c->name);
        return true;
    });
    if (clients_.size() != before) {
        for (const auto& name : left) notice(name + " вышел из игры");
        rosterDirty_ = true;
        if (phase_ == Phase::Playing) checkWinner();
    }

    const int joined = int(std::count_if(clients_.begin(), clients_.end(), [](auto& c) { return c->joined; }));
    switch (phase_) {
        case Phase::Waiting:
            if (joined >= config_.minPlayers) phase_ = Phase::Countdown, phaseStart_ = now_, stateDirty_ = true;
            break;
        case Phase::Countdown:
            if (joined < config_.minPlayers) phase_ = Phase::Waiting, stateDirty_ = true;
            else if (now_ - phaseStart_ >= config_.countdown) startMatch();
            break;
        case Phase::Playing: tickMatch(); break;
        case Phase::Ended:
            if (now_ - phaseStart_ >= kEndPause) toWaiting();
            break;
    }
    if (phase_ != Phase::Playing)  // до начала и после конца упавших просто возвращаем
        for (auto& c : clients_)
            if (c->joined && c->synced && c->pos[1] < 0) spawn(*c);

    if (rosterDirty_) sendRoster();
    if (stateDirty_ || now_ % kSecond == 0) sendState();
    if (stockDirty_) sendGenerators();
    sendPlayers();
    for (auto& c : clients_) {
        if (c->joined && c->selfDirty) sendSelf(*c);
        c->conn->pump();
    }
}

void Server::tickMatch() {
    const int64_t time = now_ - phaseStart_;
    if (time == kBeaconsOut) {
        for (int t = 0; t < kTeams; ++t)
            if (teams_[t].beacon) putOut(t, "");
        notice("Все маяки погасли. Возрождений больше нет!");
    }
    if (time >= kDraw) return endMatch(-1);

    const auto& gens = arenaGenerators();
    for (size_t i = 0; i < gens.size(); ++i) {
        const GeneratorSpot& g = gens[i];
        if (g.team >= 0 && !teams_[g.team].playing) continue;
        progress_[i] += g.team >= 0 && teams_[g.team].forge ? 3 : 2;
        if (progress_[i] >= g.period * 2) {
            progress_[i] = 0;
            if (stock_[i] < g.limit) ++stock_[i], stockDirty_ = true;
        }
        if (!stock_[i]) continue;
        for (auto& c : clients_) {
            if (!c->joined || c->life != Life::Alive || toSpot(c->pos, g.at) > 1.6) continue;
            c->resources[g.resource] += stock_[i];
            c->selfDirty = stockDirty_ = true;
            stock_[i] = 0;
            break;
        }
    }

    for (auto& c : clients_) {
        if (!c->joined || !c->inMatch) continue;
        if (c->life == Life::Dead && now_ >= c->respawnAt) spawn(*c);
        if (c->life != Life::Alive) continue;
        if (c->synced && c->pos[1] < 0) {
            kill(*c, "упал в пустоту");
            if (phase_ != Phase::Playing) return;
        } else if (c->health < kMaxHealth && now_ >= c->regenAt) {
            c->health = std::min(kMaxHealth, c->health + 1);
            c->regenAt = now_ + kRegen;
            c->selfDirty = true;
        }
    }
}

// --- ход матча

void Server::toWaiting() {
    std::vector<Key> keys;
    for (const auto& [k, b] : changed_) keys.push_back(k);
    Writer w(Msg::Blocks);
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto [x, y, z] = keys[i];
        const Block b = arenaBlock(x, y, z);
        world_->setBlock(x, y, z, b);
        w.put(int16_t(x)).put(int16_t(y)).put(int16_t(z)).put(b);
        if (w.data.size() > 60000 || i + 1 == keys.size()) broadcast(w), w = Writer(Msg::Blocks);
    }
    changed_.clear();
    stock_.assign(arenaGenerators().size(), 0);
    progress_.assign(arenaGenerators().size(), 0);
    for (Team& t : teams_) t = {};
    phase_ = Phase::Waiting;
    winner_ = -1;
    stockDirty_ = stateDirty_ = rosterDirty_ = true;
    for (auto& c : clients_)
        if (c->joined) c->inMatch = false, spawn(*c);
}

void Server::startMatch() {
    phase_ = Phase::Playing;
    phaseStart_ = now_;
    for (Team& t : teams_) t = {};
    // Делим заново: пока ждали, кто-то мог выйти, и команды перекосило.
    int n = 0;
    const int joined = int(std::count_if(clients_.begin(), clients_.end(), [](auto& c) { return c->joined; }));
    for (auto& c : clients_) {
        if (!c->joined) continue;
        c->team = joined == 2 ? n * 2 : n % kTeams;  // двоих ставим друг напротив друга
        ++n;
        teams_[c->team].playing = true;
        c->inMatch = true;
        c->armor = 0;
        c->lastHitBy = -1;
        std::fill(c->items, c->items + kSlots, items::None);
        std::fill(c->count, c->count + kSlots, 0);
        std::fill(c->resources, c->resources + kResources, 0);
        spawn(*c);
    }
    int playing = 0;
    for (int t = 0; t < kTeams; ++t) {
        if (teams_[t].playing) ++playing;
        else teams_[t].beacon = false, setBlock(teamBeacon(t).x, teamBeacon(t).y, teamBeacon(t).z, blocks::Air);
    }
    contest_ = playing > 1;
    rosterDirty_ = stateDirty_ = true;
    notice("Матч начался. Берегите свой маяк!");
}

void Server::checkWinner() {
    if (phase_ != Phase::Playing || !contest_) return;
    std::set<int> alive;
    for (auto& c : clients_)
        if (c->joined && c->inMatch && c->life != Life::Spectator) alive.insert(c->team);
    if (alive.size() <= 1) endMatch(alive.empty() ? -1 : *alive.begin());
}

void Server::endMatch(int winner) {
    phase_ = Phase::Ended;
    phaseStart_ = now_;
    winner_ = winner;
    stateDirty_ = true;
    notice(winner < 0 ? "Ничья!" : std::string("Победа ") + kTeamPlural[winner] + "!");
}

void Server::putOut(int t, const std::string& text) {
    teams_[t].beacon = false;
    stateDirty_ = true;
    const Spot s = teamBeacon(t);
    setBlock(s.x, s.y, s.z, blocks::Air);
    if (!text.empty()) notice(text);
}

void Server::spawn(Client& c) {
    c.life = Life::Alive;
    c.health = kMaxHealth;
    c.safeUntil = now_ + kSafe;
    c.fall = 0;
    c.selfDirty = true;
    if (phase_ == Phase::Playing && c.items[0] == items::None) give(c, items::Sword1, 1);
    if (phase_ == Phase::Waiting) {
        std::fill(c.items, c.items + kSlots, items::None);
        std::fill(c.count, c.count + kSlots, 0);
        std::fill(c.resources, c.resources + kResources, 0);
        c.armor = 0;
    }
    const Spot s = teamSpawn(c.team);
    // Дно места возрождения могли застроить сверху: ищем свободное место.
    double y = s.y;
    while (y < kArenaMaxY && !Player::fits(s.x + 0.5, y, s.z + 0.5, Player::kHeight, *world_)) ++y;
    teleport(c, s.x + 0.5, y, s.z + 0.5, teamYaw(c.team));
}

void Server::teleport(Client& c, double x, double y, double z, float yaw) {
    c.pos[0] = x;
    c.pos[1] = y;
    c.pos[2] = z;
    c.yaw = yaw;
    c.fall = 0;
    c.synced = false;
    ++c.teleport;
    c.conn->send(Writer(Msg::Teleport).put(c.teleport).put(float(x)).put(float(y)).put(float(z)).put(yaw));
}

void Server::hurt(Client& c, float damage, const char* reason) {
    c.health -= damage;
    c.hurtUntil = now_ + kHurtPause;
    c.regenAt = now_ + kRegen;
    c.selfDirty = true;
    if (c.health <= 0.01f) kill(c, reason);
}

void Server::kill(Client& c, const char* reason) {
    Client* killer = now_ - c.lastHitAt < 10 * kSecond ? find(c.lastHitBy) : nullptr;
    if (killer == &c) killer = nullptr;
    const bool last = !teams_[c.team].beacon;
    std::string text = killer ? killer->name + " побеждает " + c.name : c.name + " " + reason;
    notice(text + (last ? ". Выбывает насовсем!" : ""));
    for (int r = 0; r < kResources; ++r) {
        if (killer && killer->life == Life::Alive) killer->resources[r] += c.resources[r], killer->selfDirty = true;
        c.resources[r] = 0;
    }
    // Инструменты и броня остаются, меч и блоки теряются.
    for (int i = 0; i < kSlots; ++i)
        if (isBlockItem(c.items[i]) || c.items[i] == items::Stew || c.items[i] == items::Sword2 || c.items[i] == items::Sword3)
            c.items[i] = items::None, c.count[i] = 0;
    c.lastHitBy = -1;
    c.health = 0;
    c.life = last ? Life::Spectator : Life::Dead;
    c.respawnAt = now_ + kRespawn;
    c.selfDirty = true;
    stateDirty_ = true;
    teleport(c, 0.5, kArenaGround + 16, 0.5, c.yaw);  // смотрит бой сверху
    checkWinner();
}

bool Server::give(Client& c, Item item, int amount) {
    int items[kSlots], count[kSlots];
    std::copy(c.items, c.items + kSlots, items);
    std::copy(c.count, c.count + kSlots, count);
    const int stack = isBlockItem(item) ? 64 : item == items::Stew ? 8 : 1;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < kSlots && amount > 0; ++i) {
            const bool fits = pass == 0 ? items[i] == item && stack > 1 : items[i] == items::None;
            if (!fits) continue;
            const int n = std::min(amount, stack - (pass == 0 ? count[i] : 0));
            items[i] = item;
            count[i] = (pass == 0 ? count[i] : 0) + n;
            amount -= n;
        }
    if (amount > 0) return false;
    for (int i = 0; i < kSlots; ++i) c.items[i] = Item(items[i]), c.count[i] = count[i];
    c.selfDirty = true;
    return true;
}

// --- сообщения игроков

void Server::handle(Client& c, const std::vector<uint8_t>& message) {
    Reader r(message);
    const Msg type = r.get<Msg>();
    if (!c.joined) {
        if (type == Msg::Hello) onHello(c, r);
        else c.conn->close();
        return;
    }
    switch (type) {
        case Msg::Move: onMove(c, r); break;
        case Msg::StartBreak: onBreak(c, r, false); break;
        case Msg::FinishBreak: onBreak(c, r, true); break;
        case Msg::Place: onPlace(c, r); break;
        case Msg::Attack: onAttack(c, r); break;
        case Msg::Buy: onBuy(c, r); break;
        case Msg::Use: onUse(c, r); break;
        default: c.conn->close(); break;
    }
}

void Server::onHello(Client& c, Reader& r) {
    const auto version = r.get<uint16_t>();
    const std::string name = r.str();
    auto refuse = [&](const char* why) {
        c.conn->send(Writer(Msg::Refused).str(why));
        c.conn->pump();
        c.conn->close();
    };
    if (version != kProtocolVersion) return refuse("Версии игры и сервера не совпадают");
    if (!r.ok) return c.conn->close();
    int size[kTeams] = {}, id = 0, total = 0;
    for (auto& o : clients_)
        if (o->joined) ++size[o->team], ++total;
    if (total >= kMaxPlayers) return refuse("На сервере нет мест");
    while (find(id)) ++id;
    c.joined = true;
    c.id = uint8_t(id);
    c.name = cleanName(name);
    c.team = int(std::min_element(size, size + kTeams) - size);
    c.conn->send(Writer(Msg::Welcome).put(c.id));
    sendAllChanges(c);
    if (phase_ == Phase::Playing || phase_ == Phase::Ended) {
        c.life = Life::Spectator;
        teleport(c, 0.5, kArenaGround + 16, 0.5, 0);
        notice("Матч уже идёт. Вы сыграете в следующем", &c);
    } else {
        spawn(c);
    }
    notice(c.name + " в игре");
    rosterDirty_ = stateDirty_ = stockDirty_ = true;
}

void Server::onMove(Client& c, Reader& r) {
    const auto ack = r.get<uint8_t>();
    double p[3];
    for (double& v : p) v = r.get<float>();
    const float yaw = r.get<float>(), pitch = r.get<float>();
    const auto flags = r.get<uint8_t>(), slot = r.get<uint8_t>();
    if (!r.ok || slot >= kSlots || !std::isfinite(yaw) || !std::isfinite(pitch)) return c.conn->close();
    for (const double v : p)
        if (!std::isfinite(v) || std::abs(v) > 1000) return c.conn->close();
    if (ack != c.teleport) return;  // отправлено ещё до переноса
    if (c.moveBudget <= 0) return;  // шлёт чаще, чем идут тики
    --c.moveBudget;
    c.synced = true;
    c.slot = slot;
    c.yaw = yaw;
    c.pitch = std::clamp(pitch, -1.6f, 1.6f);

    const double dy = p[1] - c.pos[1];
    if (c.life == Life::Alive) {
        const bool tooFast = std::hypot(p[0] - c.pos[0], p[2] - c.pos[2]) > 1.5 || dy > 1.2 || dy < -4.5;
        const double h = Player::kSneakHeight - 0.05;
        const bool inWall = !Player::fits(p[0], p[1] + 0.02, p[2], h, *world_) &&
                            Player::fits(c.pos[0], c.pos[1] + 0.02, c.pos[2], h, *world_);
        if (tooFast || inWall) return teleport(c, c.pos[0], c.pos[1], c.pos[2], yaw);
    }
    std::copy(p, p + 3, c.pos);
    c.flags = flags & (kOnGround | kSneaking | kSprinting);
    if (dy > 0) c.fall = 0;
    else c.fall -= dy;
    if (flags & kOnGround) {
        const double damage = std::ceil(c.fall - 3 - 1e-3);
        c.fall = 0;
        if (damage > 0 && active(c) && now_ >= c.safeUntil) hurt(c, float(damage), "разбился");
    }
}

void Server::onBreak(Client& c, Reader& r, bool finish) {
    const int x = r.get<int16_t>(), y = r.get<int16_t>(), z = r.get<int16_t>();
    if (!r.ok) return c.conn->close();
    if (!finish) {
        c.breaking[0] = x, c.breaking[1] = y, c.breaking[2] = z;
        c.breakingSince = now_;
        return;
    }
    const Block b = world_->blockAt(x, y, z);
    const bool started = c.breaking[0] == x && c.breaking[1] == y && c.breaking[2] == z;
    const double speed = breakPerTick(b, c.items[c.slot], true);
    // Запас на неровную сеть: сервер мог узнать о начале позже.
    const bool waited = speed > 0 && double(now_ - c.breakingSince) >= 0.7 / speed - 3;
    const bool ok = active(c) && isSolid(b) && started && waited && arenaCanBreak(x, y, z) &&
                    eyeDistance(c.pos, x + 0.5, y + 0.5, z + 0.5) < 6.5;
    const int beacon = isBeacon(b) ? b - blocks::Beacon : -1;
    if (!ok || beacon == c.team) {
        if (beacon == c.team) notice("Это ваш маяк", &c);
        return sendBlock(c, x, y, z);
    }
    c.breaking[1] = -1;
    if (beacon >= 0) putOut(beacon, c.name + " гасит маяк " + kTeamPlural[beacon] + "!");
    else setBlock(x, y, z, blocks::Air);
}

void Server::onPlace(Client& c, Reader& r) {
    const int x = r.get<int16_t>(), y = r.get<int16_t>(), z = r.get<int16_t>();
    const int slot = r.get<uint8_t>();
    if (!r.ok || slot >= kSlots) return c.conn->close();
    bool ok = active(c) && isBlockItem(c.items[slot]) && c.count[slot] > 0 && arenaCanPlace(x, y, z) &&
              !isSolid(world_->blockAt(x, y, z)) && eyeDistance(c.pos, x + 0.5, y + 0.5, z + 0.5) < 6.5;
    ok = ok && (isSolid(world_->blockAt(x - 1, y, z)) || isSolid(world_->blockAt(x + 1, y, z)) ||
                isSolid(world_->blockAt(x, y - 1, z)) || isSolid(world_->blockAt(x, y + 1, z)) ||
                isSolid(world_->blockAt(x, y, z - 1)) || isSolid(world_->blockAt(x, y, z + 1)));
    for (auto& o : clients_)
        if (ok && o.get() != &c && o->joined && o->life == Life::Alive &&
            Player::boxOverlapsBlock(o->pos, Player::kSneakHeight, x, y, z))
            ok = false;
    c.selfDirty = true;
    if (!ok) return sendBlock(c, x, y, z);
    setBlock(x, y, z, c.items[slot]);
    if (--c.count[slot] == 0) c.items[slot] = items::None;
}

void Server::onAttack(Client& c, Reader& r) {
    Client* v = find(r.get<uint8_t>());
    if (!r.ok) return c.conn->close();
    if (!v || v == &c || !active(c) || !active(*v) || v->team == c.team) return;
    if (now_ < v->hurtUntil || now_ < v->safeUntil) return;
    // До ближайшей точки тела, с запасом на задержку сети.
    const double y = std::clamp(c.pos[1] + Player::kEyeHeight, v->pos[1], v->pos[1] + Player::kHeight);
    if (eyeDistance(c.pos, v->pos[0], y, v->pos[2]) > 4.3) return;
    c.safeUntil = 0;  // напал - защита после возрождения снята

    float damage = attackDamage(c.items[c.slot]) + (teams_[c.team].sharp ? 1 : 0);
    damage *= kArmor[v->armor] * (teams_[v->team].guard ? 0.88f : 1);
    v->lastHitBy = c.id;
    v->lastHitAt = now_;
    double dx = v->pos[0] - c.pos[0], dz = v->pos[2] - c.pos[2];
    const double len = std::hypot(dx, dz);
    if (len > 1e-3) dx /= len, dz /= len;
    else dx = std::sin(c.yaw), dz = -std::cos(c.yaw);
    v->conn->send(Writer(Msg::Knock).put(float(dx)).put(float(dz)).put(uint8_t((c.flags & kSprinting) != 0)));
    v->fall = 0;
    hurt(*v, damage, "погибает");
}

void Server::onUse(Client& c, Reader& r) {
    const int slot = r.get<uint8_t>();
    if (!r.ok || slot >= kSlots) return c.conn->close();
    if (!active(c) || c.items[slot] != items::Stew || c.health >= kMaxHealth || now_ < c.stewAt) return;
    c.stewAt = now_ + kStewPause;
    c.health = std::min(kMaxHealth, c.health + 6);
    if (--c.count[slot] == 0) c.items[slot] = items::None;
    c.selfDirty = true;
}

void Server::onBuy(Client& c, Reader& r) {
    const auto offer = r.get<Offer>();
    if (!r.ok || offer >= Offer::Count) return c.conn->close();
    if (!active(c) || toSpot(c.pos, teamShop(c.team)) > 7) return;
    const OfferInfo& info = kOffers[int(offer)];
    if (c.resources[info.resource] < info.price)
        return notice(std::string("Не хватает: ") + kResourceNames[info.resource], &c);

    Team& team = teams_[c.team];
    auto has = [&](Item item) { return std::find(c.items, c.items + kSlots, item) != c.items + kSlots; };
    // Лучший предмет встаёт на место прежнего.
    auto upgrade = [&](std::initializer_list<Item> worse, std::initializer_list<Item> same, Item item) {
        for (const Item i : same)
            if (has(i)) return notice("Это у вас уже есть", &c), false;
        for (const Item i : worse)
            for (Item& own : c.items)
                if (own == i) return own = item, true;
        return give(c, item, 1) || (notice("Нет места в панели", &c), false);
    };
    auto stack = [&](Item item, int n) { return give(c, item, n) || (notice("Нет места в панели", &c), false); };
    auto once = [&](bool& flag, const char* what) {
        if (flag) return notice("Это у команды уже есть", &c), false;
        flag = true;
        for (auto& o : clients_)
            if (o->joined && o->inMatch && o->team == c.team) notice(c.name + " покупает: " + what, o.get());
        return true;
    };
    auto armor = [&](int level) {
        if (c.armor >= level) return notice("Это у вас уже есть", &c), false;
        c.armor = level;
        return true;
    };

    using namespace items;
    bool ok = false;
    switch (offer) {
        case Offer::Felt: ok = stack(Item(blocks::TeamFelt + c.team), 16); break;
        case Offer::Amber: ok = stack(blocks::Amber, 12); break;
        case Offer::Slate: ok = stack(blocks::Slate, 8); break;
        case Offer::Brick: ok = stack(blocks::Brick, 4); break;
        case Offer::Sword2: ok = upgrade({Sword1}, {Sword2, Sword3}, Sword2); break;
        case Offer::Sword3: ok = upgrade({Sword1, Sword2}, {Sword3}, Sword3); break;
        case Offer::Shears: ok = upgrade({}, {Shears}, Shears); break;
        case Offer::Pick1: ok = upgrade({}, {Pick1, Pick2}, Pick1); break;
        case Offer::Pick2: ok = upgrade({Pick1}, {Pick2}, Pick2); break;
        case Offer::Axe1: ok = upgrade({}, {Axe1, Axe2}, Axe1); break;
        case Offer::Axe2: ok = upgrade({Axe1}, {Axe2}, Axe2); break;
        case Offer::Armor1: ok = armor(1); break;
        case Offer::Armor2: ok = armor(2); break;
        case Offer::Stew: ok = stack(Stew, 1); break;
        case Offer::TeamSharp: ok = once(team.sharp, "острые мечи"); break;
        case Offer::TeamGuard: ok = once(team.guard, "прочная броня"); break;
        case Offer::TeamForge: ok = once(team.forge, "быстрый горн"); break;
        case Offer::Count: break;
    }
    if (ok) c.resources[info.resource] -= info.price;
    c.selfDirty = true;
}

// --- отправка

void Server::setBlock(int x, int y, int z, Block b) {
    world_->setBlock(x, y, z, b);
    if (b == arenaBlock(x, y, z)) changed_.erase({x, y, z});
    else changed_[{x, y, z}] = b;
    broadcast(Writer(Msg::Blocks).put(int16_t(x)).put(int16_t(y)).put(int16_t(z)).put(b));
}

void Server::sendBlock(Client& c, int x, int y, int z) {
    c.conn->send(Writer(Msg::Blocks).put(int16_t(x)).put(int16_t(y)).put(int16_t(z)).put(world_->blockAt(x, y, z)));
}

void Server::sendAllChanges(Client& c) {
    Writer w(Msg::Blocks);
    for (const auto& [k, b] : changed_) {
        w.put(int16_t(std::get<0>(k))).put(int16_t(std::get<1>(k))).put(int16_t(std::get<2>(k))).put(b);
        if (w.data.size() > 60000) c.conn->send(w), w = Writer(Msg::Blocks);
    }
    c.conn->send(w);
}

void Server::sendRoster() {
    rosterDirty_ = false;
    Writer w(Msg::Roster);
    w.put(uint8_t(std::count_if(clients_.begin(), clients_.end(), [](auto& c) { return c->joined; })));
    for (auto& c : clients_)
        if (c->joined) w.put(c->id).put(uint8_t(c->team)).str(c->name);
    broadcast(w);
}

void Server::sendState() {
    stateDirty_ = false;
    const int64_t passed = now_ - phaseStart_;
    int64_t left = 0;
    if (phase_ == Phase::Countdown) left = config_.countdown - passed;
    if (phase_ == Phase::Playing) left = passed < kBeaconsOut ? kBeaconsOut - passed : kDraw - passed;
    if (phase_ == Phase::Ended) left = kEndPause - passed;
    Writer w(Msg::State);
    w.put(phase_).put(uint16_t((std::max<int64_t>(left, 0) + kSecond - 1) / kSecond)).put(int8_t(winner_));
    w.put(uint8_t(config_.minPlayers));
    for (int t = 0; t < kTeams; ++t) {
        int alive = 0;
        for (auto& c : clients_)
            if (c->joined && c->team == t && c->life != Life::Spectator) ++alive;
        w.put(uint8_t(teams_[t].beacon)).put(uint8_t(alive));
    }
    broadcast(w);
}

void Server::sendGenerators() {
    stockDirty_ = false;
    Writer w(Msg::Generators);
    for (const int n : stock_) w.put(uint8_t(n));
    broadcast(w);
}

void Server::sendSelf(Client& c) {
    c.selfDirty = false;
    Writer w(Msg::Self);
    w.put(uint8_t(c.team)).put(c.life).put(uint8_t(std::ceil(std::max(c.health, 0.f)))).put(uint8_t(c.armor));
    for (int i = 0; i < kSlots; ++i) w.put(c.items[i]).put(uint8_t(c.count[i]));
    for (const int n : c.resources) w.put(uint16_t(std::min(n, 65535)));
    c.conn->send(w);
}

void Server::sendPlayers() {
    Writer w(Msg::Players);
    for (auto& c : clients_) {
        if (!c->joined) continue;
        uint8_t flags = c->flags;
        if (c->life == Life::Alive) flags |= kVisible;
        if (now_ < c->hurtUntil) flags |= kHurt;
        w.put(c->id).put(float(c->pos[0])).put(float(c->pos[1])).put(float(c->pos[2]));
        w.put(c->yaw).put(c->pitch).put(flags).put(c->items[c->slot]);
    }
    broadcast(w);
}
