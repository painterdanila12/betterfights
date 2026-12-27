#import "audio.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr double kRate = 44100;

struct Recipe {
    float length;           // секунды
    float from, to;         // высота тона в начале и в конце, Гц
    float tone, noise;      // сколько тона и шума
    float smooth;           // приглушение шума, от 0 до 1
    float decay;            // как быстро затихает
    int notes;              // сколько раз повторить с повышением
    float volume;
};

constexpr Recipe kRecipes[int(Sound::Count)] = {
    {0.16f, 190, 90, 0.4f, 0.8f, 0.80f, 24, 1, 0.45f},   // Break
    {0.09f, 260, 150, 0.6f, 0.4f, 0.85f, 40, 1, 0.45f},  // Place
    {0.14f, 320, 110, 0.6f, 0.7f, 0.60f, 28, 1, 0.55f},  // Hit
    {0.20f, 620, 240, 0.4f, 0.4f, 0.55f, 20, 1, 0.40f},  // Shoot
    {0.22f, 260, 420, 0.3f, 0.5f, 0.85f, 14, 1, 0.35f},  // Throw
    {0.90f, 95, 32, 0.9f, 1.6f, 0.95f, 5, 1, 0.95f},     // Boom
    {1.30f, 520, 130, 0.7f, 0.1f, 0.90f, 3, 1, 0.80f},   // BeaconOut
    {0.12f, 660, 660, 0.6f, 0, 0, 22, 2, 0.30f},         // Buy
    {0.07f, 880, 990, 0.5f, 0, 0, 34, 2, 0.22f},         // Pickup
    {0.18f, 740, 700, 0.7f, 0.05f, 0.5f, 10, 4, 0.55f},  // Trap
    {0.24f, 392, 392, 0.6f, 0, 0, 7, 4, 0.55f},          // Win
    {0.18f, 210, 120, 0.8f, 0.3f, 0.80f, 18, 1, 0.55f},  // Hurt
    {0.06f, 120, 80, 0.3f, 0.6f, 0.90f, 50, 1, 0.12f},   // Step
};

AVAudioPCMBuffer* synthesize(const Recipe& r, AVAudioFormat* format) {
    const int one = int(r.length * float(kRate)), total = one * r.notes;
    AVAudioPCMBuffer* buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:AVAudioFrameCount(total)];
    buffer.frameLength = AVAudioFrameCount(total);
    float* out = buffer.floatChannelData[0];
    uint32_t seed = 2166136261u;
    float low = 0;
    double phase = 0;
    for (int i = 0; i < total; ++i) {
        const int note = i / one;
        const float t = float(i % one) / float(kRate), k = t / r.length;
        const float pitch = r.from * std::pow(r.to / r.from, k) * std::pow(2.f, float(note) * 4 / 12);
        phase += 2 * M_PI * pitch / kRate;
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        const float white = float(seed) / 2147483648.f - 1;
        low = low * r.smooth + white * (1 - r.smooth);
        const float tone = float(std::sin(phase) + 0.25 * std::sin(2 * phase));
        const float edge = std::min({1.f, t * 400, (r.length - t) * 200});  // без щелчков по краям
        out[i] = std::tanh((tone * r.tone + low * r.noise * 2) * std::exp(-t * r.decay)) * edge * r.volume;
    }
    return buffer;
}
}  // namespace

Audio::Audio() {
    engine_ = [AVAudioEngine new];
    AVAudioFormat* format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:kRate channels:1];
    for (int i = 0; i < int(Sound::Count); ++i) buffers_[i] = synthesize(kRecipes[i], format);
    for (int i = 0; i < 16; ++i) {
        AVAudioPlayerNode* node = [AVAudioPlayerNode new];
        [engine_ attachNode:node];
        [engine_ connect:node to:engine_.mainMixerNode format:format];
        voices_.push_back(node);
    }
}

void Audio::play(Sound sound, const double at[3], const Player& listener) {
    if (muted) return;
    // Наушники могли отключить: движок при этом останавливается, запускаем снова.
    if (!engine_.running && ![engine_ startAndReturnError:nil]) return;
    const bool global = sound == Sound::Win || sound == Sound::BeaconOut;
    const double dx = at[0] - listener.pos[0], dy = at[1] - listener.pos[1] - 1.6, dz = at[2] - listener.pos[2];
    const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double range = sound == Sound::Boom ? 60 : 24;
    if (!global && distance > range) return;
    AVAudioPlayerNode* node = voices_[next_++ % voices_.size()];
    [node stop];
    node.volume = global ? 1 : float(std::pow(1 - distance / range, 1.5));
    const double side = (dx * std::cos(listener.yaw) + dz * std::sin(listener.yaw)) / std::max(distance, 2.0);
    node.pan = global ? 0 : float(std::clamp(side, -1.0, 1.0) * 0.8);
    [node scheduleBuffer:buffers_[int(sound)] completionHandler:nil];
    [node play];
}
