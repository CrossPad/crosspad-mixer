/**
 * @file MixerState.cpp
 * @brief The desk as JSON: save, load, and the migration of older desks.
 *
 * Split out of AudioMixerEngine.cpp so a platform can build the render for
 * speed and this for size: none of it runs on the audio thread (the LVGL
 * thread saves and loads, boot loads), and ArduinoJson inlined at -O2 is most
 * of what the engine's object weighed (the board's image is PSRAM too).
 */

#include "crosspad-mixer/AudioMixerEngine.hpp"

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

// ── State persistence (filesystem JSON; PC; gated to non-embedded) ────────

/* Which live slot a saved channel goes to.
 *
 *  1. The saved slot, when the channel there has the saved name: a desk saved
 *     by this same build.
 *  2. Else the active channel with the saved name, wherever it is now. This
 *     is the migration: the native sampler's "Sampler2" went in after
 *     "Pitched" and moved USB, Click and the inputs one slot on, so by slot
 *     a desk from before it gave nothing to any of them (the name guard
 *     refused every one) -- and a build without the channel would shift them
 *     back the other way.
 *  3. A channel that was only renamed (kRenamed, either way round: IN1/IN2
 *     and Mic/Line are the same jacks): the channel with the
 *     other name, its saved slot first.
 *  4. A saved entry with no name (nothing written so far does that) or a
 *     saved slot nobody has registered yet: the saved slot, as before.
 * A slot an earlier entry of the same desk took is not given out twice. */
int AudioMixerEngine::slotForSaved(int id, const char* name, const bool* taken) const {
    static const char* const kRenamed[][2] = {
        {"IN1", "Mic"},     // the built-in mics
        {"IN2", "Line"},    // the line-in jacks
    };
    const bool idOk = id >= 0 && id < kMixerMaxChannels && !taken[id];
    if (!name || !name[0]) return idOk ? id : -1;

    auto liveNamed = [&](const char* want) -> int {
        if (idOk && channels_[id].active.load(std::memory_order_acquire) &&
            std::strcmp(channels_[id].name, want) == 0) {
            return id;
        }
        for (int ch = 0; ch < kMixerMaxChannels; ++ch) {
            if (taken[ch] || !channels_[ch].active.load(std::memory_order_acquire)) continue;
            if (std::strcmp(channels_[ch].name, want) == 0) return ch;
        }
        return -1;
    };

    int ch = liveNamed(name);
    if (ch >= 0) return ch;
    for (const auto& r : kRenamed) {
        for (int from = 0; from < 2; ++from) {
            if (std::strcmp(name, r[from]) != 0) continue;
            ch = liveNamed(r[1 - from]);
            if (ch >= 0) return ch;
        }
    }
    /* Not on this desk under any name: only a slot nothing has registered
     * keeps the saved settings (a desk applied before its channels exist). */
    if (idOk && !channels_[id].name[0]) return id;
    return -1;
}

std::string AudioMixerEngine::stateJson() const {
    std::lock_guard<std::mutex> lock(registrationMutex_);

    JsonDocument doc;
    doc["version"] = kDeskVersion;
    doc["numOutputs"] = numOutputs_;

    JsonArray channelsArr = doc["channels"].to<JsonArray>();
    for (uint8_t ch = 0; ch < kMixerMaxChannels; ++ch) {
        const auto& slot = channels_[ch];
        if (!slot.active.load(std::memory_order_acquire)) continue;
        JsonObject c = channelsArr.add<JsonObject>();
        c["id"]     = ch;
        c["name"]   = slot.name;
        c["volume"] = slot.volume.load(std::memory_order_relaxed);
        c["muted"]  = slot.muted .load(std::memory_order_relaxed);
        c["soloed"] = slot.soloed.load(std::memory_order_relaxed);
        c["pan"]    = slot.pan   .load(std::memory_order_relaxed);
        /* Only when set: a desk without a sidechain keeps the size it was. */
        if (slot.scKey.load(std::memory_order_relaxed))  c["scKey"]  = true;
        if (slot.scDuck.load(std::memory_order_relaxed)) c["scDuck"] = true;
        JsonArray routes = c["routes"].to<JsonArray>();
        for (uint8_t o = 0; o < numOutputs_; ++o) {
            JsonObject r = routes.add<JsonObject>();
            r["out"]     = o;
            r["enabled"] = slot.routeEnabled[o].load(std::memory_order_relaxed);
            r["volume"]  = slot.routeVol[o].load(std::memory_order_relaxed);
        }
    }

    bool scUsed = false;
    for (const auto& slot : channels_) {
        scUsed = scUsed || (slot.active.load(std::memory_order_acquire) &&
                            (slot.scKey.load(std::memory_order_relaxed) || slot.scDuck.load(std::memory_order_relaxed)));
    }
    if (scUsed) {
        const SidechainParams p = getSidechain();
        JsonObject sc = doc["sidechain"].to<JsonObject>();
        sc["thresholdDb"] = p.thresholdDb;
        sc["depthDb"]     = p.depthDb;
        sc["attackMs"]    = p.attackMs;
        sc["releaseMs"]   = p.releaseMs;
    }

    JsonArray outArr = doc["outputs"].to<JsonArray>();
    for (uint8_t o = 0; o < numOutputs_; ++o) {
        JsonObject ob = outArr.add<JsonObject>();
        ob["volume"] = outputs_[o].volume.load(std::memory_order_relaxed);
        ob["muted"]  = outputs_[o].muted .load(std::memory_order_relaxed);
        const crosspad::EqSettings eq = o < kMixerEqOutputs ? outputEq_[o].settings()
                                                             : crosspad::EqSettings{};
        /* Only when there is something to say: a desk that has never had an
         * EQ set keeps the blob the size it was. */
        if (eq.on || eq.any()) {
            ob["eqOn"] = eq.on;
            JsonArray bands = ob["eq"].to<JsonArray>();
            for (const auto& b : eq.band) {
                JsonObject bo = bands.add<JsonObject>();
                bo["kind"] = (int)b.kind;
                bo["hz"]   = b.hz;
                bo["db"]   = b.gainDb;
                bo["q"]    = b.q;
            }
        }
    }

    std::string out;
    /* Out of memory the document leaves values out without a word: channels,
     * which would come back at their defaults. */
    if (!doc.overflowed()) serializeJson(doc, out);
    return out;
}

bool AudioMixerEngine::applyStateJson(const std::string& json) {
    std::lock_guard<std::mutex> lock(registrationMutex_);

    JsonDocument doc;
    if (deserializeJson(doc, json)) return false;

    const int version = doc["version"] | 0;
    deskMigrated_ = version < kDeskVersion;

    /* Every version so far (2..5) saved each channel with its slot and its
     * name, so one rule loads them all: the name decides (slotForSaved()). A
     * desk saved by firmware without "Sampler2" puts USB, Click and the
     * inputs back on USB, Click and the inputs, not one slot early; a desk
     * that names a channel this build does not have is left out for that
     * channel, which keeps its defaults. */
    bool taken[kMixerMaxChannels] = {};
    JsonArray channelsArr = doc["channels"];

    /* A desk of a two-engine build (the prebuilt streamer on "Sampler", the
     * native engine on "Sampler2") onto a build with only the native one,
     * which is called "Sampler". What was heard there was Sampler2 -- those
     * builds played it -- so its settings are the ones this build's Sampler
     * gets, and the streamer's (often muted, being unused) are dropped. By
     * name alone it went the other way: the streamer's mute on the only
     * engine, and Sampler2's settings nowhere. */
    auto liveSlot = [&](const char* want) -> int {
        for (int ch = 0; ch < kMixerMaxChannels; ++ch) {
            if (channels_[ch].active.load(std::memory_order_acquire) &&
                std::strcmp(channels_[ch].name, want) == 0) {
                return ch;
            }
        }
        return -1;
    };
    bool deskHasSampler2 = false;
    for (JsonObject c : channelsArr) {
        if (std::strcmp(c["name"] | "", "Sampler2") == 0) deskHasSampler2 = true;
    }
    /* This build's only sample engine: "Sampler" with no "Sampler2" beside it. */
    const int soleEngine = liveSlot("Sampler2") < 0 ? liveSlot("Sampler") : -1;
    /* Sampler2's settings go onto it (above). */
    const bool foldEngines = deskHasSampler2 && soleEngine >= 0;
    /* And it is rescued if it would load silent -- on that fold, and on any
     * desk older than v5, which is how a desk the fold should have healed but
     * v4 had already loaded wrongly (and saved again) gets healed too. */
    const bool rescueEngine = soleEngine >= 0 && (foldEngines || deskMigrated_);
    /* What this build gave its engine at boot, for the rescue below. */
    bool  bootRoute[kMixerMaxOutputs] = {};
    float bootRouteVol[kMixerMaxOutputs] = {};
    if (rescueEngine) {
        for (uint8_t o = 0; o < kMixerMaxOutputs; ++o) {
            bootRoute[o] = channels_[soleEngine].routeEnabled[o].load(std::memory_order_relaxed);
            bootRouteVol[o] = channels_[soleEngine].routeVol[o].load(std::memory_order_relaxed);
        }
    }

    for (JsonObject c : channelsArr) {
        const char* savedName = c["name"] | "";
        if (foldEngines) {
            if (std::strcmp(savedName, "Sampler") == 0) continue;     // the streamer's
            if (std::strcmp(savedName, "Sampler2") == 0) savedName = "Sampler";
        }
        const int id = slotForSaved(c["id"] | -1, savedName, taken);
        if (id < 0) continue;
        taken[id] = true;
        auto& slot = channels_[id];
        slot.volume.store(c["volume"] | 1.0f, std::memory_order_relaxed);
        slot.muted .store(c["muted"]  | false, std::memory_order_relaxed);
        slot.soloed.store(c["soloed"] | false, std::memory_order_relaxed);
        slot.pan   .store(c["pan"]    | 0.0f, std::memory_order_relaxed);
        slot.scKey .store(c["scKey"]  | false, std::memory_order_relaxed);
        slot.scDuck.store(c["scDuck"] | false, std::memory_order_relaxed);
        JsonArray routes = c["routes"];
        for (JsonObject r : routes) {
            int o = r["out"] | -1;
            if (o < 0 || o >= kMixerMaxOutputs) continue;
            slot.routeEnabled[o].store(r["enabled"] | false, std::memory_order_relaxed);
            slot.routeVol[o]    .store(r["volume"]  | 1.0f,  std::memory_order_relaxed);
        }
    }

    /* The one sample engine of this build must not come out of a migration
     * silent: a desk where Sampler2 was muted (the streamer was in use), or
     * one v4 had already given the streamer's settings and saved, would leave
     * the pads dead with nothing on the Mixer saying why. Silent is muted, at
     * zero, or with no route it is heard on -- none enabled, every one at
     * zero, or only to an output nobody hears (the USB rec bus). It is
     * unmuted, brought to unity if it was at zero, and given the routes it
     * booted with; its pan and any level above zero stay the desk's. Only on
     * a migration -- a silent Sampler on a v5 desk is the player's choice --
     * and once: the platform saves the desk back (deskMigrated()). */
    if (rescueEngine) {
        auto& eng = channels_[soleEngine];
        if (eng.muted.load(std::memory_order_relaxed)) {
            eng.muted.store(false, std::memory_order_relaxed);
            printf("[Mixer] desk v%d: the sample engine loaded muted, unmuted\n", version);
        }
        if (!(eng.volume.load(std::memory_order_relaxed) > 0.0f)) {
            eng.volume.store(1.0f, std::memory_order_relaxed);
            printf("[Mixer] desk v%d: the sample engine loaded at zero, set to unity\n", version);
        }
        bool heard = false;
        for (uint8_t o = 0; o < numOutputs_; ++o) {
            heard = heard || (outputs_[o].heard.load(std::memory_order_relaxed) &&
                              eng.routeEnabled[o].load(std::memory_order_relaxed) &&
                              eng.routeVol[o].load(std::memory_order_relaxed) > 0.0f);
        }
        if (!heard) {
            for (uint8_t o = 0; o < kMixerMaxOutputs; ++o) {
                if (!bootRoute[o]) continue;
                eng.routeEnabled[o].store(true, std::memory_order_relaxed);
                if (!(eng.routeVol[o].load(std::memory_order_relaxed) > 0.0f)) {
                    eng.routeVol[o].store(bootRouteVol[o] > 0.0f ? bootRouteVol[o] : 1.0f,
                                          std::memory_order_relaxed);
                }
            }
            printf("[Mixer] desk v%d: the sample engine had no heard route, boot routes restored\n",
                   version);
        }
    }

    /* Said, not changed: an input that loads sent to an output is a live
     * microphone or line on the speakers from boot, which is how a noise
     * floor nobody asked for reaches a recording. */
    static const char* const kInputs[] = {"IN1", "IN2", "IN3", "Mic", "Line", "Input 1", "Input 2"};
    for (int ch = 0; ch < kMixerMaxChannels; ++ch) {
        const auto& in = channels_[ch];
        if (!in.active.load(std::memory_order_acquire)) continue;
        bool isInput = false;
        for (const char* n : kInputs) isInput = isInput || std::strcmp(in.name, n) == 0;
        if (!isInput || in.muted.load(std::memory_order_relaxed)) continue;
        for (uint8_t o = 0; o < numOutputs_; ++o) {
            if (in.routeEnabled[o].load(std::memory_order_relaxed) &&
                in.routeVol[o].load(std::memory_order_relaxed) > 0.0f) {
                printf("[Mixer] desk: input %s loads routed to output %u\n", in.name, (unsigned)o);
            }
        }
    }

    /* A desk from before the sidechain has none: the defaults stand. */
    if (doc["sidechain"].is<JsonObject>()) {
        JsonObject sc = doc["sidechain"];
        const SidechainParams d;
        SidechainParams p;
        p.thresholdDb = sc["thresholdDb"] | d.thresholdDb;
        p.depthDb     = sc["depthDb"]     | d.depthDb;
        p.attackMs    = sc["attackMs"]    | d.attackMs;
        p.releaseMs   = sc["releaseMs"]   | d.releaseMs;
        setSidechain(p);
    }

    int idx = 0;
    JsonArray outArr = doc["outputs"];
    for (JsonObject ob : outArr) {
        if (idx >= kMixerMaxOutputs) break;
        if (!outputs_[idx].unity.load(std::memory_order_relaxed)) {
            outputs_[idx].volume.store(ob["volume"] | 1.0f, std::memory_order_relaxed);
            outputs_[idx].muted .store(ob["muted"]  | false, std::memory_order_relaxed);
        }
        /* Only a desk that has an EQ in it asks for one: an EQ's state is
         * taken on first use, and a board that has never set one should not
         * pay for it at boot. */
        if (!ob["eq"].is<JsonArrayConst>() && !(ob["eqOn"] | false)) { ++idx; continue; }
        crosspad::EqSettings eq;
        eq.on = ob["eqOn"] | false;
        int bi = 0;
        /* Named, not iterated off the subscript: the range expression would
         * be a temporary and the view into it a dangling reference. */
        JsonArrayConst bands = ob["eq"];
        for (JsonObjectConst bo : bands) {
            if (bi >= crosspad::kEqBands) break;
            crosspad::EqBand& b = eq.band[bi++];
            const int kind = bo["kind"] | 0;
            b.kind   = kind >= 0 && kind <= (int)crosspad::EqKind::LowPass
                           ? (crosspad::EqKind)kind : crosspad::EqKind::Off;
            b.hz     = bo["hz"] | 1000.0f;
            b.gainDb = bo["db"] | 0.0f;
            b.q      = bo["q"]  | 0.7f;
        }
        if (idx < kMixerEqOutputs) outputEq_[idx].set(eq);
        ++idx;
    }
    return true;
}

void AudioMixerEngine::saveState(const std::string& path) const {
    const std::string json = stateJson();
    if (json.empty()) {
        printf("[Mixer] No memory to save the state; %s stays\n", path.c_str());
        return;
    }

    /* Written beside the real file and swapped in. rename() will not replace
     * a file on FatFs, so the old one steps aside as .bak -- not removed, so
     * there is never a moment with neither -- and loadState() falls back to
     * .tmp, then .bak: a kill at any point costs at most this save. */
    const std::string tmpPath = path + ".tmp";
    const std::string bakPath = path + ".bak";
    {
        FILE* f = std::fopen(tmpPath.c_str(), "w");
        if (!f) {
            printf("[Mixer] Failed to save state to %s\n", tmpPath.c_str());
            return;
        }
        const bool wrote = std::fwrite(json.data(), 1, json.size(), f) == json.size();
        const bool closed = std::fclose(f) == 0;    // a full disk shows up on the flush
        if (!wrote || !closed) {
            printf("[Mixer] Failed to write %s\n", tmpPath.c_str());
            std::remove(tmpPath.c_str());
            return;
        }
    }
    std::remove(bakPath.c_str());
    const bool hadOld = std::rename(path.c_str(), bakPath.c_str()) == 0;
    if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
        printf("[Mixer] Failed to commit %s → %s\n", tmpPath.c_str(), path.c_str());
        if (hadOld) std::rename(bakPath.c_str(), path.c_str());
        std::remove(tmpPath.c_str());
        return;
    }
    std::remove(bakPath.c_str());
    printf("[Mixer] State saved to %s\n", path.c_str());
}

namespace {

struct FileCloser {
    void operator()(FILE* f) const { std::fclose(f); }
};

/// The whole file, or false if it would not open. The handle is owned while
/// the string grows, so a bad_alloc cannot leak it.
bool readFile(const std::string& path, std::string& out) {
    std::unique_ptr<FILE, FileCloser> f(std::fopen(path.c_str(), "r"));
    if (!f) return false;
    out.clear();
    constexpr size_t kChunk = 512;
    for (;;) {
        const size_t had = out.size();
        out.resize(had + kChunk);
        const size_t n = std::fread(&out[had], 1, kChunk, f.get());
        out.resize(had + n);
        if (n < kChunk) break;
    }
    return true;
}

} // namespace

void AudioMixerEngine::loadState(const std::string& path) {
    std::string json;
    for (const char* suffix : {"", ".tmp", ".bak"}) {
        const std::string p = path + suffix;
        if (!readFile(p, json)) continue;
        if (!applyStateJson(json)) {
            printf("[Mixer] State parse error in %s\n", p.c_str());
            continue;
        }
        printf("[Mixer] State loaded from %s\n", p.c_str());
        return;
    }
    printf("[Mixer] No saved state at %s, leaving defaults\n", path.c_str());
}

// ── The desk as bytes, for a computer that shows it ───────────────────────

namespace {

constexpr uint8_t kDeskLayout = 1;
enum : uint8_t { kOutHeard = 1, kOutUnity = 2, kOutMuted = 4, kOutEq = 8, kOutEqOn = 16 };
enum : uint8_t { kChMuted = 1, kChSoloed = 2, kChKey = 4, kChDuck = 8 };

struct Out {
    uint8_t* at;
    void u8(uint8_t v) { *at++ = v; }
    void f32(float v) { std::memcpy(at, &v, 4); at += 4; }     // little endian on every platform there is
    void name(const char* s)
    {
        const size_t n = strnlen(s, kMixerNameLen - 1);
        u8((uint8_t)n);
        std::memcpy(at, s, n);
        at += n;
    }
};

} // namespace

size_t AudioMixerEngine::deskBytes(uint8_t* out) const
{
    static_assert(2 + kMixerMaxOutputs * (kMixerNameLen + 5) + kMixerEqOutputs * crosspad::kEqBands * 13 + 16 + 1 +
                  kMixerMaxChannels * (kMixerNameLen + 11 + 4 * kMixerMaxOutputs) <= kDeskBytes, "a desk does not fit");
    std::lock_guard<std::mutex> lock(registrationMutex_);
    Out w{out};
    w.u8(kDeskLayout);
    w.u8(numOutputs_);
    for (uint8_t o = 0; o < numOutputs_; ++o) {
        const auto& s = outputs_[o];
        const crosspad::EqSettings eq = o < kMixerEqOutputs ? outputEq_[o].settings() : crosspad::EqSettings{};
        const bool any = eq.on || eq.any();
        w.name(s.name);
        w.u8((uint8_t)((s.heard.load(std::memory_order_relaxed) ? kOutHeard : 0) | (s.unity.load(std::memory_order_relaxed) ? kOutUnity : 0) |
                       (s.muted.load(std::memory_order_relaxed) ? kOutMuted : 0) | (any ? kOutEq : 0) | (eq.on ? kOutEqOn : 0)));
        w.f32(s.volume.load(std::memory_order_relaxed));
        if (any) for (const auto& b : eq.band) { w.u8((uint8_t)b.kind); w.f32(b.hz); w.f32(b.gainDb); w.f32(b.q); }
    }
    const SidechainParams sc = getSidechain();
    w.f32(sc.thresholdDb); w.f32(sc.depthDb); w.f32(sc.attackMs); w.f32(sc.releaseMs);
    uint8_t* count = w.at;
    w.u8(0);
    for (uint8_t ch = 0; ch < kMixerMaxChannels; ++ch) {
        const auto& s = channels_[ch];
        if (!s.active.load(std::memory_order_acquire)) continue;
        ++*count;
        w.u8(ch);
        w.name(s.name);
        w.u8((uint8_t)((s.muted.load(std::memory_order_relaxed) ? kChMuted : 0) | (s.soloed.load(std::memory_order_relaxed) ? kChSoloed : 0) |
                       (s.scKey.load(std::memory_order_relaxed) ? kChKey : 0) | (s.scDuck.load(std::memory_order_relaxed) ? kChDuck : 0)));
        w.f32(s.volume.load(std::memory_order_relaxed));
        w.f32(s.pan.load(std::memory_order_relaxed));
        uint8_t on = 0;
        for (uint8_t o = 0; o < numOutputs_; ++o) if (s.routeEnabled[o].load(std::memory_order_relaxed)) on |= (uint8_t)(1u << o);
        w.u8(on);
        for (uint8_t o = 0; o < numOutputs_; ++o) w.f32(s.routeVol[o].load(std::memory_order_relaxed));
    }
    return (size_t)(w.at - out);
}

#ifndef ESP_PLATFORM
namespace {

/// Comes over a port: every length, number and name is looked at.
struct In {
    const uint8_t* at;
    const uint8_t* end;
    bool ok = true;
    uint8_t u8() { if (at >= end) { ok = false; return 0; } return *at++; }
    float f32(float min, float max)
    {
        float v = 0.0f;
        if (end - at < 4) { ok = false; return min; }
        std::memcpy(&v, at, 4);
        at += 4;
        if (!(v >= min && v <= max)) { ok = false; return min; }    // a NaN is neither
        return v;
    }
    void name(char (&to)[kMixerNameLen])
    {
        const size_t n = u8();
        to[0] = 0;
        if (n >= kMixerNameLen || (size_t)(end - at) < n) { ok = false; return; }
        for (size_t i = 0; i < n; ++i) if (at[i] < 0x20 || at[i] > 0x7E) ok = false;
        std::memcpy(to, at, n);
        to[n] = 0;
        at += n;
    }
};

struct Desk {
    struct Output { char name[kMixerNameLen]; uint8_t flags; float volume; crosspad::EqSettings eq; } out[kMixerMaxOutputs] = {};
    struct Channel { bool active; char name[kMixerNameLen]; uint8_t flags, on; float volume, pan, send[kMixerMaxOutputs]; } ch[kMixerMaxChannels] = {};
    AudioMixerEngine::SidechainParams sc;
    uint8_t outputs = 0;
};

constexpr float kMaxGain = 16.0f;

bool read(In r, Desk& d)
{
    if (r.u8() != kDeskLayout) return false;
    d.outputs = r.u8();
    if (d.outputs < 1 || d.outputs > kMixerMaxOutputs) return false;
    for (uint8_t o = 0; r.ok && o < d.outputs; ++o) {
        auto& t = d.out[o];
        r.name(t.name);
        t.flags = r.u8();
        t.volume = r.f32(0.0f, kMaxGain);
        t.eq.on = (t.flags & kOutEqOn) != 0;
        if (!(t.flags & kOutEq)) continue;
        for (auto& b : t.eq.band) {
            const uint8_t kind = r.u8();
            if (kind > (uint8_t)crosspad::EqKind::LowPass) return false;
            b.kind = (crosspad::EqKind)kind;
            b.hz = r.f32(1.0f, 96000.0f); b.gainDb = r.f32(-60.0f, 60.0f); b.q = r.f32(0.01f, 100.0f);
        }
    }
    d.sc.thresholdDb = r.f32(-120.0f, 24.0f); d.sc.depthDb = r.f32(0.0f, 120.0f);
    d.sc.attackMs = r.f32(0.0f, 60000.0f); d.sc.releaseMs = r.f32(0.0f, 60000.0f);
    const uint8_t n = r.u8();
    for (uint8_t i = 0; r.ok && i < n; ++i) {
        const uint8_t id = r.u8();
        if (id >= kMixerMaxChannels || d.ch[id].active) return false;
        auto& c = d.ch[id];
        c.active = true;
        r.name(c.name);
        c.flags = r.u8();
        c.volume = r.f32(0.0f, kMaxGain); c.pan = r.f32(-1.0f, 1.0f);
        c.on = r.u8();
        for (uint8_t o = 0; o < d.outputs; ++o) c.send[o] = r.f32(0.0f, kMaxGain);
    }
    return r.ok;                                       // what a newer CrossPad puts after it is its own
}

} // namespace

bool AudioMixerEngine::takeDesk(const uint8_t* bytes, size_t n)
{
    auto d = std::make_unique<Desk>();
    if (!read({bytes, bytes + n}, *d)) return false;
    {
        std::lock_guard<std::mutex> lock(registrationMutex_);
        numOutputs_ = d->outputs;
        for (uint8_t o = 0; o < d->outputs; ++o) {
            const auto& from = d->out[o];
            auto& to = outputs_[o];
            std::memcpy(to.name, from.name, sizeof(to.name));
            to.heard.store((from.flags & kOutHeard) != 0, std::memory_order_relaxed);
            to.unity.store((from.flags & kOutUnity) != 0, std::memory_order_relaxed);
            to.muted.store((from.flags & kOutMuted) != 0, std::memory_order_relaxed);
            to.volume.store(from.volume, std::memory_order_relaxed);
        }
        for (uint8_t i = 0; i < kMixerMaxChannels; ++i) {
            const auto& from = d->ch[i];
            auto& to = channels_[i];
            std::memcpy(to.name, from.name, sizeof(to.name));
            to.muted.store((from.flags & kChMuted) != 0, std::memory_order_relaxed);
            to.soloed.store((from.flags & kChSoloed) != 0, std::memory_order_relaxed);
            to.scKey.store((from.flags & kChKey) != 0, std::memory_order_relaxed);
            to.scDuck.store((from.flags & kChDuck) != 0, std::memory_order_relaxed);
            to.volume.store(from.volume, std::memory_order_relaxed);
            to.pan.store(from.pan, std::memory_order_relaxed);
            for (uint8_t o = 0; o < d->outputs; ++o) {
                to.routeEnabled[o].store((from.on >> o) & 1, std::memory_order_relaxed);
                to.routeVol[o].store(from.send[o], std::memory_order_relaxed);
            }
            to.active.store(from.active, std::memory_order_release);
        }
    }
    for (uint8_t o = 0; o < kMixerEqOutputs && o < d->outputs; ++o) setOutputEq(o, d->out[o].eq);
    setSidechain(d->sc);
    return true;
}
#endif // !ESP_PLATFORM
