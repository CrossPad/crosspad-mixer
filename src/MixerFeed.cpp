/**
 * @file MixerFeed.cpp
 * @brief The desk, from the CrossPad to the computer that shows it.
 *
 *   'D' + AudioMixerEngine::deskBytes()
 *   'L' + rows, a peak each (u16, 4096 is full scale), the LIM bits (u32)
 */

#include "MixerFeed.hpp"

#include "crosspad-gui/twin/app_feed.h"
#include "lvgl.h"

#include <cstring>
#include <memory>
#include <vector>

namespace app_feed = crosspad_gui::app_feed;

namespace {

constexpr const char* kApp = "Mixer";
/* A fader under a finger is replayed there anyway: the desk goes when it rests. */
constexpr uint32_t kRestMs = 150;
/* Said again now and then: whatever set the two apart is over then. */
constexpr uint32_t kAgainMs = 2000;
constexpr size_t   kMostLevels = 2 + mixer_feed::kRows * 2 + 4;
constexpr float    kFull = 4096.0f;

struct Sender {
    uint8_t  now[1 + AudioMixerEngine::kDeskBytes];
    uint8_t  last[1 + AudioMixerEngine::kDeskBytes];
    size_t   size = 0;
    uint32_t movedAt = 0, sentAt = 0, session = 0;
    bool     owed = true;             // not said yet since it moved
    bool     moving = false;          // the meters were not at zero
};
std::unique_ptr<Sender> s_send;       // while a computer follows: PSRAM on the board, by its size

#ifndef ESP_PLATFORM
AudioMixerEngine* s_shown = nullptr;
mixer_feed::Levels s_levels;
void (*s_changed)() = nullptr;

void take(const uint8_t* d, size_t n, uint32_t)
{
    if (n > 1 && d[0] == 'D') {
        if (!s_shown) s_shown = new AudioMixerEngine;       // for good: the app comes back to it
        std::vector<uint8_t> own(AudioMixerEngine::kDeskBytes);
        own.resize(s_shown->deskBytes(own.data()));
        if (own.size() == n - 1 && !std::memcmp(own.data(), d + 1, n - 1)) return;
        if (s_shown->takeDesk(d + 1, n - 1) && s_changed) s_changed();
    } else if (n > 1 && d[0] == 'L') {
        const int rows = d[1];
        if (rows > mixer_feed::kRows || n != 2 + (size_t)rows * 2 + 4) return;
        s_levels.n = rows;
        for (int i = 0; i < rows; ++i) s_levels.peak[i] = (float)(d[2 + i * 2] | (d[3 + i * 2] << 8)) / kFull;
        std::memcpy(&s_levels.limited, d + n - 4, 4);
    }
}
#endif

} // namespace

AudioMixerEngine& shownMixerEngine()
{
#ifndef ESP_PLATFORM
    if (s_shown && app_feed::following()) return *s_shown;
#endif
    return getMixerEngine();
}

namespace mixer_feed {

void tick(const Levels& levels)
{
    if (!app_feed::wanted()) { s_send.reset(); return; }
    if (!s_send) s_send.reset(new (std::nothrow) Sender);
    if (!s_send) return;
    Sender& s = *s_send;
    const uint32_t now = lv_tick_get();

    s.now[0] = 'D';
    const size_t n = 1 + getMixerEngine().deskBytes(s.now + 1);
    if (n != s.size || std::memcmp(s.now, s.last, n) != 0) {
        const bool first = s.size == 0;
        std::memcpy(s.last, s.now, n);
        s.size = n;
        s.movedAt = first ? now - kRestMs : now;
        s.owed = true;
    }
    if (s.session != app_feed::session() || now - s.sentAt >= kAgainMs) s.owed = true;
    if (s.owed && now - s.movedAt >= kRestMs && app_feed::send(kApp, s.last, s.size)) {
        s.owed = false;
        s.sentAt = now;
        s.session = app_feed::session();
    }

    uint8_t m[kMostLevels] = {'L', (uint8_t)levels.n};
    bool moving = levels.limited != 0;
    for (int i = 0; i < levels.n; ++i) {
        const float v = levels.peak[i] * kFull;
        const uint16_t p = v >= 65535.0f ? 65535 : v > 0.0f ? (uint16_t)v : 0;
        m[2 + i * 2] = (uint8_t)p;
        m[3 + i * 2] = (uint8_t)(p >> 8);
        moving = moving || p;
    }
    std::memcpy(m + 2 + levels.n * 2, &levels.limited, 4);
    if (moving || s.moving) app_feed::send(kApp, m, 2 + (size_t)levels.n * 2 + 4);
    s.moving = moving;
}

void close()
{
    s_send.reset();
#ifndef ESP_PLATFORM
    if (s_changed) app_feed::setReceiver(nullptr);
    s_changed = nullptr;
    s_levels = {};
#endif
}

#ifndef ESP_PLATFORM
void open(void (*changed)())
{
    s_changed = changed;
    app_feed::setReceiver(take);
}

bool shown(Levels& now)
{
    if (!app_feed::following()) return false;
    now = s_levels;
    return true;
}
#endif

} // namespace mixer_feed
