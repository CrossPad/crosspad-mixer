#include <catch2/catch_test_macros.hpp>

#include "crosspad-mixer/AudioMixerEngine.hpp"
#include <crosspad/audio/IAudioNode.hpp>

#include <random>
#include <string>
#include <vector>

/* The desk as one CrossPad gives it to a computer that shows it. */

namespace {

class SilentNode : public crosspad::IAudioNode {
public:
    void mix(float*, uint32_t) override {}
    bool isGenerator() const override { return true; }
    const char* name() const override { return "silent"; }
};

std::vector<uint8_t> bytes(const AudioMixerEngine& m)
{
    std::vector<uint8_t> b(AudioMixerEngine::kDeskBytes);
    b.resize(m.deskBytes(b.data()));
    return b;
}

struct Desk {
    AudioMixerEngine m;
    SilentNode node[3];
    Desk()
    {
        m.setup(64, 44100, 3);
        m.addChannel(&node[0], "Sampler");
        m.addChannel(&node[1], "Pitched");
        m.addChannel(&node[2], "Click");
        m.setChannelVolume(0, 0.31f);
        m.setChannelPan(1, -0.4f);
        m.setChannelMute(2, true);
        m.setChannelSolo(1, true);
        m.setOutputVolume(1, 0.62f);
        m.setOutputMute(0, true);
        crosspad::EqSettings eq;
        eq.on = true;
        eq.band[0].gainDb = 4.5f;
        m.setOutputEq(1, eq);
    }
};

}  // namespace

TEST_CASE("desk bytes: another engine takes the desk whole")
{
    Desk from;
    AudioMixerEngine to;
    const auto b = bytes(from.m);
    REQUIRE(b.size() <= AudioMixerEngine::kDeskBytes);
    REQUIRE(to.takeDesk(b.data(), b.size()));
    CHECK(bytes(to) == b);
    CHECK(std::string(to.getChannelName(1)) == "Pitched");
    CHECK(to.getChannelVolume(0) == 0.31f);
    CHECK(to.isChannelSoloed(1));
    CHECK(to.getOutputEq(1).band[0].gainDb == 4.5f);

    from.m.setChannelMute(2, false);           // and again, over the one it has
    const auto c = bytes(from.m);
    REQUIRE(to.takeDesk(c.data(), c.size()));
    CHECK(bytes(to) == c);
}

TEST_CASE("desk bytes: a cut or a spoiled one is not taken, or is a desk")
{
    Desk from;
    AudioMixerEngine to;
    const auto b = bytes(from.m);
    REQUIRE(to.takeDesk(b.data(), b.size()));
    for (size_t n = 0; n < b.size(); ++n) CHECK_FALSE(to.takeDesk(b.data(), n));
    CHECK(bytes(to) == b);

    std::mt19937 rnd(3);
    for (int i = 0; i < 20000; ++i) {
        auto x = b;
        for (int k = 0; k < 3; ++k) x[rnd() % x.size()] = (uint8_t)rnd();
        if (!to.takeDesk(x.data(), x.size())) continue;
        const auto y = bytes(to);              // what was taken can be said again
        CHECK(y.size() <= AudioMixerEngine::kDeskBytes);
    }
}
