#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "crosspad-mixer/AudioMixerEngine.hpp"
#include <crosspad/audio/IAudioNode.hpp>

#include <cmath>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kFrames = 64;
constexpr uint32_t kRate   = 44100;

/* A steady level on both sides while on: a bass that holds. */
class Hold : public crosspad::IAudioNode {
public:
    explicit Hold(float v) : v_(v) {}
    void mix(float* out, uint32_t frames) override {
        for (uint32_t i = 0; i < frames * 2; ++i) out[i] += v_;
    }
    bool isGenerator() const override { return true; }
    const char* name() const override { return "hold"; }
private:
    float v_;
};

/* A kick: @p level for @p hitFrames out of every @p period frames, silence between. */
class Kick : public crosspad::IAudioNode {
public:
    Kick(float level, uint32_t hitFrames, uint32_t period) : level_(level), hit_(hitFrames), period_(period) {}
    bool on = true;
    void mix(float* out, uint32_t frames) override {
        for (uint32_t i = 0; i < frames; ++i, ++n_) {
            const float v = (on && n_ % period_ < hit_) ? level_ : 0.0f;
            out[2 * i] += v;
            out[2 * i + 1] += v;
        }
    }
    bool isGenerator() const override { return true; }
    const char* name() const override { return "kick"; }
private:
    float level_;
    uint32_t hit_, period_, n_ = 0;
};

struct Rig {
    AudioMixerEngine eng;
    std::vector<float> bus[1];
    float* ptrs[1];
    Rig() {
        eng.setup(kFrames, kRate, 1);
        bus[0].assign(kFrames * 2, 0.0f);
        ptrs[0] = bus[0].data();
    }
    void render() { eng.render(ptrs, 1, kFrames); }
    /* The lowest |sample| of output 0 over @p blocks blocks. */
    float lowest(int blocks) {
        float lo = 1e9f;
        for (int b = 0; b < blocks; ++b) {
            render();
            for (float v : bus[0]) lo = std::min(lo, std::fabs(v));
        }
        return lo;
    }
};

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

} // namespace

TEST_CASE("Sidechain: a kick ducks the bass and lets it come back", "[mixer][sidechain]") {
    Rig r;
    Hold bass(0.5f);
    Kick kick(0.9f, 2000, 66150);   // a 45 ms hit every 1.5 s
    const auto b = r.eng.addChannel(&bass, "Bass");
    const auto k = r.eng.addChannel(&kick, "Kick");
    r.eng.setRouteEnabled(b, 0, true);           // only the bass is heard: what comes out is its gain
    r.eng.setSidechainKey(k, true);
    r.eng.setSidechainDuck(b, true);
    AudioMixerEngine::SidechainParams p;
    p.thresholdDb = -30.0f;
    p.depthDb = 12.0f;
    r.eng.setSidechain(p);
    REQUIRE(r.eng.isSidechainActive());

    /* The hit: a key 29 dB over the threshold, held to the 12 dB depth. */
    const float during = r.lowest(20);           // 29 ms, inside the hit
    CHECK_THAT(during, WithinRel(0.5f * std::pow(10.0f, -12.0f / 20.0f), 0.02f));
    CHECK(r.eng.takeSidechainGain() < 0.26f);

    /* Long after it, before the next one: back at the bass's own level. */
    for (int i = 0; i < 800; ++i) r.render();    // to ~1.2 s: six release times after the hit
    CHECK_THAT(r.bus[0][0], WithinRel(0.5f, 0.01f));
}

TEST_CASE("Sidechain: ducking follows the key dB for dB above the threshold", "[mixer][sidechain]") {
    Rig r;
    Hold bass(0.5f), key(std::pow(10.0f, -24.0f / 20.0f));   // a key 6 dB over a -30 dB threshold
    const auto b = r.eng.addChannel(&bass, "Bass");
    const auto k = r.eng.addChannel(&key, "Key");
    r.eng.setRouteEnabled(b, 0, true);
    r.eng.setSidechainKey(k, true);
    r.eng.setSidechainDuck(b, true);
    for (int i = 0; i < 100; ++i) r.render();    // detector settled
    CHECK_THAT(r.bus[0][0], WithinRel(0.5f * std::pow(10.0f, -6.0f / 20.0f), 0.01f));
}

TEST_CASE("Sidechain: the key is taken before its fader and mute", "[mixer][sidechain]") {
    Rig r;
    Hold bass(0.5f);
    Kick kick(0.9f, 100000, 100000);             // one long hit
    const auto b = r.eng.addChannel(&bass, "Bass");
    const auto k = r.eng.addChannel(&kick, "Kick");
    r.eng.setRouteEnabled(b, 0, true);
    r.eng.setRouteEnabled(k, 0, true);
    r.eng.setSidechainKey(k, true);
    r.eng.setSidechainDuck(b, true);
    r.eng.setChannelMute(k, true);               // a ghost key: not heard, still ducks
    for (int i = 0; i < 20; ++i) r.render();
    CHECK_THAT(r.bus[0][0], WithinRel(0.5f * std::pow(10.0f, -12.0f / 20.0f), 0.02f));
}

TEST_CASE("Sidechain: off, or with no key, nothing moves", "[mixer][sidechain]") {
    Rig r;
    Hold bass(0.5f);
    Kick kick(0.9f, 100000, 100000);
    const auto b = r.eng.addChannel(&bass, "Bass");
    const auto k = r.eng.addChannel(&kick, "Kick");
    r.eng.setRouteEnabled(b, 0, true);
    SECTION("no key") {
        r.eng.setSidechainDuck(b, true);
        CHECK_FALSE(r.eng.isSidechainActive());
        CHECK(r.lowest(10) == 0.5f);
    }
    SECTION("a channel that is key and duck is not ducked by itself") {
        r.eng.setSidechainKey(b, true);
        r.eng.setSidechainDuck(b, true);
        CHECK_FALSE(r.eng.isSidechainActive());
        CHECK(r.lowest(10) == 0.5f);
    }
    SECTION("a key that never passes the threshold") {
        kick.on = false;
        r.eng.setSidechainKey(k, true);
        r.eng.setSidechainDuck(b, true);
        CHECK(r.lowest(10) == 0.5f);
        CHECK(r.eng.takeSidechainGain() == 1.0f);
    }
}

TEST_CASE("Sidechain: the gain moves without steps inside a block", "[mixer][sidechain]") {
    Rig r;
    Hold bass(0.5f);
    Kick kick(0.9f, 1500, 6000);
    const auto b = r.eng.addChannel(&bass, "Bass");
    const auto k = r.eng.addChannel(&kick, "Kick");
    r.eng.setRouteEnabled(b, 0, true);
    r.eng.setSidechainKey(k, true);
    r.eng.setSidechainDuck(b, true);
    AudioMixerEngine::SidechainParams p;
    p.attackMs = 5.0f;
    r.eng.setSidechain(p);
    float prev = 0.5f, biggest = 0.0f;
    for (int blk = 0; blk < 300; ++blk) {
        r.render();
        for (uint32_t i = 0; i < kFrames; ++i) {
            biggest = std::max(biggest, std::fabs(r.bus[0][2 * i] - prev));
            prev = r.bus[0][2 * i];
        }
    }
    /* Attack 5 ms over a 0.38 drop: a step per sample well under 0.02. */
    CHECK(biggest < 0.02f);
}

TEST_CASE("Sidechain: saved and loaded with the desk", "[mixer][sidechain]") {
    Hold bass(0.5f), kick(0.0f);
    std::string json;
    {
        Rig r;
        const auto b = r.eng.addChannel(&bass, "Bass");
        const auto k = r.eng.addChannel(&kick, "Kick");
        r.eng.setSidechainKey(k, true);
        r.eng.setSidechainDuck(b, true);
        AudioMixerEngine::SidechainParams p;
        p.thresholdDb = -18.0f;
        p.depthDb = 20.0f;
        p.attackMs = 1.0f;
        p.releaseMs = 300.0f;
        r.eng.setSidechain(p);
        json = r.eng.stateJson();
    }
    Rig r2;
    const auto b2 = r2.eng.addChannel(&kick, "Kick");   // another order: matched by name
    const auto k2 = r2.eng.addChannel(&bass, "Bass");
    REQUIRE(r2.eng.applyStateJson(json));
    CHECK(r2.eng.isSidechainKey(b2));
    CHECK(r2.eng.isSidechainDuck(k2));
    CHECK_FALSE(r2.eng.isSidechainKey(k2));
    const auto p2 = r2.eng.getSidechain();
    CHECK(p2.thresholdDb == -18.0f);
    CHECK(p2.depthDb == 20.0f);
    CHECK(p2.attackMs == 1.0f);
    CHECK(p2.releaseMs == 300.0f);

    /* A desk without a sidechain writes none and loads none. */
    Rig r3;
    r3.eng.addChannel(&bass, "Bass");
    CHECK(r3.eng.stateJson().find("sidechain") == std::string::npos);
}

TEST_CASE("Sidechain: settings are kept in range", "[mixer][sidechain]") {
    AudioMixerEngine eng;
    AudioMixerEngine::SidechainParams p;
    p.thresholdDb = 12.0f;
    p.depthDb = -5.0f;
    p.attackMs = std::nanf("");
    p.releaseMs = 1e9f;
    eng.setSidechain(p);
    const auto q = eng.getSidechain();
    CHECK(q.thresholdDb == 0.0f);
    CHECK(q.depthDb == 0.0f);
    CHECK(q.attackMs == 0.1f);
    CHECK(q.releaseMs == 2000.0f);
}

TEST_CASE("Sidechain: after a hit the duck gets all the way home and the block is flat", "[mixer][sidechain]") {
    for (float relMs : {180.0f, 2000.0f}) {    // the default, and the longest the engine takes
        Rig r;
        Hold bass(0.5f);
        Kick kick(0.9f, 2000, 1u << 30);        // one hit, then silence
        const auto b = r.eng.addChannel(&bass, "Bass");
        const auto k = r.eng.addChannel(&kick, "Kick");
        r.eng.setRouteEnabled(b, 0, true);
        r.eng.setSidechainKey(k, true);
        r.eng.setSidechainDuck(b, true);
        AudioMixerEngine::SidechainParams p;
        p.releaseMs = relMs;
        r.eng.setSidechain(p);
        r.lowest(20);
        REQUIRE(r.eng.takeSidechainGain() < 0.9f);
        const int blocks = (int)(relMs * 30.0f * kRate / 1000.0f / kFrames);   // 30 release times
        for (int i = 0; i < blocks; ++i) r.render();
        r.eng.takeSidechainGain();
        r.render();
        CHECK(r.eng.takeSidechainGain() == 1.0f);   // exactly 1: the duck pass is off again
        CHECK(r.bus[0][0] == 0.5f);
    }
}
