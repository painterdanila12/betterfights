#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

// Сообщение: длина (2 байта), тип (1 байт), поля подряд. Порядок байт little-endian,
// он совпадает на всех процессорах, для которых мы собираем игру.
constexpr uint16_t kProtocolVersion = 2;
constexpr uint16_t kDefaultPort = 4517;
constexpr int kMaxPlayers = 16;

enum class Msg : uint8_t {
    // игрок -> сервер
    Hello, Move, StartBreak, FinishBreak, Place, Attack, Buy, Use,
    // сервер -> игрок
    Welcome, Blocks, Roster, Players, Self, State, Teleport, Knock, Generators, Notice, Refused,
    // добавлено во второй версии
    Chat, Entities, Sound, Push,
};

enum class Phase : uint8_t { Waiting, Countdown, Playing, Ended };
enum class Life : uint8_t { Alive, Dead, Spectator };

enum class EntityKind : uint8_t { Arrow, Bomb };
enum class Sound : uint8_t { Break, Place, Hit, Shoot, Throw, Boom, BeaconOut, Buy, Pickup, Trap, Win, Hurt, Step, Count };
constexpr uint8_t kNobody = 255;
constexpr int kFullDraw = 20;  // тиков до полного натяжения лука

enum PlayerFlags : uint8_t { kOnGround = 1, kSneaking = 2, kSprinting = 4, kVisible = 8, kHurt = 16 };

class Writer {
public:
    explicit Writer(Msg type) { put(type); }
    template <class T>
    Writer& put(T v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const size_t at = data.size();
        data.resize(at + sizeof(T));
        std::memcpy(data.data() + at, &v, sizeof(T));
        return *this;
    }
    Writer& str(const std::string& s) {
        const size_t n = std::min<size_t>(s.size(), 255);
        put(uint8_t(n));
        data.insert(data.end(), s.begin(), s.begin() + long(n));
        return *this;
    }
    std::vector<uint8_t> data;
};

// Читает только в пределах сообщения; при нехватке данных ok становится false.
class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& d) : p_(d.data()), end_(d.data() + d.size()) {}
    template <class T>
    T get() {
        static_assert(std::is_trivially_copyable_v<T>);
        T v{};
        if (size_t(end_ - p_) < sizeof(T)) {
            ok = false;
            p_ = end_;
            return v;
        }
        std::memcpy(&v, p_, sizeof(T));
        p_ += sizeof(T);
        return v;
    }
    std::string str() {
        const size_t n = get<uint8_t>();
        if (size_t(end_ - p_) < n) {
            ok = false;
            p_ = end_;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return s;
    }
    bool ok = true;

private:
    const uint8_t *p_, *end_;
};
