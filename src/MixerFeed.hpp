#pragma once

/**
 * @file MixerFeed.hpp
 * @brief The desk, from the CrossPad to the computer that shows it.
 *
 * A computer replays the CrossPad's inputs, but which channels and outputs a
 * board has, how the desk stood when the computer came, a preset loaded over
 * MIDI and the meters are no input. The Mixer sends them while it is open
 * (crosspad-gui twin/app_feed.h): the whole desk once it has come to rest, the
 * meters every tick there is something on them. The LVGL thread's.
 */

#include "crosspad-mixer/AudioMixerEngine.hpp"

#include <cstdint>

namespace mixer_feed {

constexpr int kRows = kMixerMaxChannels + kMixerMaxOutputs;

/// What the strips on the page show this tick: a peak each, and which of them light LIM.
struct Levels {
    int      n = 0;
    float    peak[kRows] = {};
    uint32_t limited = 0;
};

/// The CrossPad's side, every tick; nothing while no computer follows.
void tick(const Levels& now);
void close();

#ifndef ESP_PLATFORM
/// The computer's side: @p changed is called when another desk came than the one here.
void open(void (*changed)());
/// True when this process shows another CrossPad: @p now is that one's then.
bool shown(Levels& now);
#endif

} // namespace mixer_feed
