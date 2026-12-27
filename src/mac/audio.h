#pragma once
#import <AVFAudio/AVFAudio.h>

#include <vector>

#include "../core/player.h"
#include "../core/protocol.h"

// Звуки не лежат в файлах: они считаются при запуске из шума и синусов.
class Audio {
public:
    Audio();
    // Громкость и сторона зависят от того, где звук относительно игрока.
    void play(Sound sound, const double at[3], const Player& listener);
    bool muted = false;

private:
    AVAudioEngine* engine_;
    std::vector<AVAudioPlayerNode*> voices_;
    AVAudioPCMBuffer* buffers_[int(Sound::Count)];
    size_t next_ = 0;
};
