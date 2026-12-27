#include "client.h"

#include <algorithm>
#include <cmath>

using Clock = std::chrono::steady_clock;

MatchClient::MatchClient(std::unique_ptr<Connection> connection, const std::string& name, int viewRadius,
                         const std::string& password)
    : connection_(std::move(connection)),
      world_(viewRadius, 0, WorldOptions{generateArenaChunk, true, true}),
      game_(world_) {
    game_.infinite = false;
    std::fill(game_.hotbar, game_.hotbar + kSlots, items::None);
    std::fill(game_.count, game_.count + kSlots, 0);
    game_.canBreak = arenaCanBreak;
    game_.canPlace = [this](int x, int y, int z) { return phase == Phase::Playing && arenaCanPlace(x, y, z); };
    game_.player.teleport(0.5, kArenaGround + 16, 0.5);
    connection_->send(Writer(Msg::Hello).put(kProtocolVersion).str(name).str(password));
}

double MatchClient::remoteAlpha() const {
    return std::min(1.0, std::chrono::duration<double>(Clock::now() - snapshotAt_).count() / kTick);
}

bool MatchClient::nearShop() const {
    const Spot s = teamShop(team);
    const double* p = game_.player.pos;
    return phase == Phase::Playing && life == Life::Alive &&
           std::hypot(p[0] - s.x - 0.5, p[1] - s.y, p[2] - s.z - 0.5) < 6;
}

void MatchClient::buy(Offer offer) { connection_->send(Writer(Msg::Buy).put(offer)); }

void MatchClient::say(const std::string& text) { connection_->send(Writer(Msg::Chat).str(text)); }

void MatchClient::update() {
    world_.update(game_.player.pos[0], game_.player.pos[2]);
    connection_->pump();
    std::vector<uint8_t> message;
    while (connection_->next(message)) handle(message);
    // Вся карта меньше дальности обзора, поэтому после первой загрузки она всегда в памяти.
    loaded_ |= world_.idle();
    if (loaded_ && !edits_.empty()) {
        world_.setBlocks(edits_);
        edits_.clear();
    }
}

void MatchClient::tick(const GameInput& in) {
    if (!ready()) return;
    game_.rivals.clear();
    for (const auto& [id, p] : players)
        if (id != id_ && p.seen && p.visible())
            game_.rivals.push_back({uint8_t(id), {p.to[0], p.to[1], p.to[2]},
                                    p.flags & kSneaking ? Player::kSneakHeight : Player::kHeight});
    game_.tick(in);

    // Действия сделаны с прежнего места, поэтому уходят раньше нового положения.
    const Player& p = game_.player;
    for (const Action& a : game_.actions) {
        const Msg type = a.kind == Action::StartBreak ? Msg::StartBreak
                         : a.kind == Action::Break    ? Msg::FinishBreak
                         : a.kind == Action::Place    ? Msg::Place
                         : a.kind == Action::Attack   ? Msg::Attack
                                                      : Msg::Use;
        Writer w(type);
        if (a.kind == Action::Attack) w.put(a.id);
        else if (a.kind == Action::Use || a.kind == Action::Shoot) w.put(uint8_t(a.slot)).put(uint8_t(a.charge)).put(p.yaw).put(p.pitch);
        else w.put(int16_t(a.x)).put(int16_t(a.y)).put(int16_t(a.z));
        if (a.kind == Action::Place) w.put(uint8_t(a.slot));
        connection_->send(w);
        // Свои блоки слышим сразу, не дожидаясь сервера.
        if (a.kind == Action::Break) hear(Sound::Break, a.x + 0.5, a.y + 0.5, a.z + 0.5);
        if (a.kind == Action::Place) hear(Sound::Place, a.x + 0.5, a.y + 0.5, a.z + 0.5);
    }
    game_.actions.clear();
    uint8_t flags = 0;
    if (p.onGround) flags |= kOnGround;
    if (p.sneaking) flags |= kSneaking;
    if (p.sprinting) flags |= kSprinting;
    connection_->send(Writer(Msg::Move).put(teleport_).put(float(p.pos[0])).put(float(p.pos[1]))
                          .put(float(p.pos[2])).put(p.yaw).put(p.pitch).put(flags).put(uint8_t(game_.slot)));
    connection_->pump();
}

void MatchClient::handle(const std::vector<uint8_t>& message) {
    Reader r(message);
    Player& me = game_.player;
    switch (r.get<Msg>()) {
        case Msg::Welcome: id_ = r.get<uint8_t>(); break;
        case Msg::Refused: refusal_ = r.str(); break;
        case Msg::Blocks:
            for (size_t n = (message.size() - 1) / 7; n > 0; --n) {
                const int x = r.get<int16_t>(), y = r.get<int16_t>(), z = r.get<int16_t>();
                const Block b = r.get<Block>();
                if (b < blocks::Count) edits_.push_back({x, y, z, b});
            }
            break;
        case Msg::Roster: {
            std::map<int, RemotePlayer> next;
            for (int n = r.get<uint8_t>(); n > 0 && r.ok; --n) {
                const int id = r.get<uint8_t>(), t = r.get<uint8_t>();
                RemotePlayer p;
                if (const auto it = players.find(id); it != players.end()) p = it->second;
                p.team = std::min(t, kTeams - 1);
                p.name = r.str();
                next[id] = p;
            }
            players = std::move(next);
            break;
        }
        case Msg::Players:
            snapshotAt_ = Clock::now();
            for (size_t n = (message.size() - 1) / 23; n > 0; --n) {
                const int id = r.get<uint8_t>();
                double to[3];
                for (double& v : to) v = r.get<float>();
                const float yaw = r.get<float>(), pitch = r.get<float>();
                const auto flags = r.get<uint8_t>();
                const Item held = r.get<Item>();
                const auto it = players.find(id);
                if (it == players.end()) continue;
                RemotePlayer& p = it->second;
                // Далёкий перенос показываем сразу, без пролёта через карту.
                const double moved = std::hypot(to[0] - p.to[0], to[1] - p.to[1], to[2] - p.to[2]);
                std::copy(p.seen && moved < 5 ? p.to : to, (p.seen && moved < 5 ? p.to : to) + 3, p.from);
                std::copy(to, to + 3, p.to);
                p.yawFrom = p.seen ? p.yawTo : yaw;
                p.yawTo = yaw;
                p.pitch = pitch;
                p.flags = flags;
                p.held = held;
                p.walked += std::hypot(p.to[0] - p.from[0], p.to[2] - p.from[2]);
                p.seen = true;
            }
            break;
        case Msg::Self: {
            team = std::min<int>(r.get<uint8_t>(), kTeams - 1);
            const Life next = r.get<Life>();
            if (next != Life::Alive && life == Life::Alive) diedAt = Clock::now();
            life = next;
            const int hp = r.get<uint8_t>();
            if (hp < health) hurtAt = Clock::now(), hear(Sound::Hurt, me.pos[0], me.pos[1] + 1, me.pos[2]);
            health = hp;
            armor = r.get<uint8_t>();
            for (int i = 0; i < kSlots; ++i) {
                game_.hotbar[i] = r.get<Item>();
                game_.count[i] = r.get<uint8_t>();
            }
            for (int& n : resources) n = r.get<uint16_t>();
            me.slowed = r.get<uint8_t>();
            const bool alive = life == Life::Alive;
            game_.canAct = alive;
            if (!alive && !me.canFly) me.flying = true;
            me.canFly = !alive;
            break;
        }
        case Msg::State:
            phase = r.get<Phase>();
            secondsLeft = r.get<uint16_t>();
            winner = std::min<int>(r.get<int8_t>(), kTeams - 1);
            minPlayers = r.get<uint8_t>();
            for (TeamState& t : teams) t.beacon = r.get<uint8_t>(), t.alive = r.get<uint8_t>();
            break;
        case Msg::Teleport: {
            teleport_ = r.get<uint8_t>();
            const float x = r.get<float>(), y = r.get<float>(), z = r.get<float>();
            me.teleport(x, y, z);
            me.yaw = r.get<float>();
            break;
        }
        case Msg::Knock: {
            const double dx = r.get<float>(), dz = r.get<float>();
            me.knock(dx, dz, r.get<uint8_t>());
            break;
        }
        case Msg::Generators:
            stock.resize(message.size() - 1);
            for (int& n : stock) n = r.get<uint8_t>();
            break;
        case Msg::Notice:
            notices.push_back({r.str(), Clock::now()});
            if (notices.size() > 6) notices.pop_front();
            break;
        case Msg::Entities:
            entities.resize((message.size() - 1) / 25);
            for (Entity& e : entities) {
                e.kind = r.get<EntityKind>();
                for (float& v : e.pos) v = r.get<float>();
                for (float& v : e.vel) v = r.get<float>();
            }
            break;
        case Msg::Sound: {
            const Sound s = r.get<Sound>();
            const int who = r.get<uint8_t>();
            const float x = r.get<float>(), y = r.get<float>(), z = r.get<float>();
            if (s >= Sound::Count) break;
            if (s == Sound::Boom || s == Sound::BeaconOut) blasts.push_back({{x, y, z}, Clock::now(), s == Sound::BeaconOut});
            if (blasts.size() > 16) blasts.pop_front();
            if (who != id_ || (s != Sound::Break && s != Sound::Place)) hear(s, x, y, z);
            break;
        }
        case Msg::Push:
            for (double& v : me.vel) v += r.get<float>();
            me.onGround = false;
            break;
        default: break;
    }
}
