// SPDX-License-Identifier: GPL-3.0-or-later
//
// The preset files: what a save may and may not write over.
#include <catch2/catch_test_macros.hpp>

#include "crosspad-mixer/AudioMixerEngine.hpp"
#include "crosspad-mixer/MixerPresets.hpp"

#include "crosspad/audio/IAudioNode.hpp"
#include "crosspad/platform/PlatformServices.hpp"
#include "crosspad/platform/PosixFileSystem.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

AudioMixerEngine& shownMixerEngine()
{
    static AudioMixerEngine engine;
    return engine;
}

namespace {

using crosspad::MixerPresets;

/// A stat() of `failing` answers Failed: a card error.
struct Card final : crosspad::PosixFileSystem {
    fs::path dir = fs::temp_directory_path() / ("mixer_presets_" + std::to_string(std::random_device{}()));
    std::string failing;
    Card()
    {
        fs::create_directories(dir);
        crosspad::getPlatformServices().setFileSystem(this);
    }
    ~Card()
    {
        crosspad::getPlatformServices().setFileSystem(nullptr);
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    crosspad::FsStat stat(const char* path, crosspad::FileStat* out) override
    {
        return failing == path ? crosspad::FsStat::Failed : PosixFileSystem::stat(path, out);
    }
    std::string file(int slot) const { return (dir / ("preset_" + std::to_string(slot + 1) + ".json")).string(); }
    static std::string text(const std::string& p)
    {
        std::ifstream in(p);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
};

} // namespace

TEST_CASE("presets: a saved one is listed by its name, and saved again", "[presets]")
{
    Card card;
    MixerPresets p;
    p.setDir(card.dir.string());
    p.refresh();
    CHECK(p.info(3).kind == MixerPresets::Kind::Empty);
    REQUIRE(p.save(3, "LIVE"));
    REQUIRE(p.save(3, "LIVE 2"));
    MixerPresets again;
    again.setDir(card.dir.string());
    again.refresh();
    CHECK(again.info(3).name == "LIVE 2");
    CHECK(again.info(3).kind == MixerPresets::Kind::Saved);
    CHECK_FALSE(fs::exists(card.file(3) + ".bak"));
}

TEST_CASE("presets: a slot that only looks free is not saved over", "[presets]")
{
    Card card;
    MixerPresets p;
    p.setDir(card.dir.string());
    REQUIRE(p.save(3, "LIVE"));
    const std::string mine = card.text(card.file(3));

    /* The file is there and does not open while the slots are read. */
    fs::rename(card.file(3), card.file(3) + ".away");
    fs::create_symlink(fs::path(card.file(3)).filename(), card.file(3));
    p.refresh();
    fs::remove(card.file(3));
    fs::rename(card.file(3) + ".away", card.file(3));

    CHECK_FALSE(p.save(3, "NEW"));
    CHECK(card.text(card.file(3)) == mine);
    CHECK(p.info(3).name == "LIVE");            // read again, it is what it is
    CHECK(p.save(3, "NEW"));                    // now the player saw whose slot it is
}

TEST_CASE("presets: a save cut between its two renames is not lost", "[presets]")
{
    Card card;
    MixerPresets p;
    p.setDir(card.dir.string());
    REQUIRE(p.save(3, "LIVE"));
    fs::rename(card.file(3), card.file(3) + ".bak");
    p.refresh();
    CHECK(p.info(3).name == "LIVE");
    CHECK(p.info(3).kind == MixerPresets::Kind::Saved);
    CHECK(p.load(3));
}

TEST_CASE("presets: a card that does not answer for the file keeps it", "[presets]")
{
    Card card;
    MixerPresets p;
    p.setDir(card.dir.string());
    REQUIRE(p.save(3, "LIVE"));
    const std::string mine = card.text(card.file(3));
    card.failing = card.file(3);
    CHECK_FALSE(p.save(3, "NEW"));
    CHECK(card.text(card.file(3)) == mine);
    CHECK_FALSE(fs::exists(card.file(3) + ".tmp"));
}

TEST_CASE("presets: slots read while the card was out are not free slots", "[presets]")
{
    Card card;
    MixerPresets p;
    p.setDir(card.dir.string());
    REQUIRE(p.save(3, "LIVE"));
    const std::string before = Card::text(card.file(3));
    bool cut = false;                                    // only the .bak of a cut save is there
    SECTION("the preset") {}
    SECTION("its .bak") { cut = true; fs::rename(card.file(3), card.file(3) + ".bak"); }

    const fs::path out = card.dir.string() + ".out";
    fs::rename(card.dir, out);
    MixerPresets page;
    page.setDir(card.dir.string());
    page.refresh();
    CHECK(page.info(3).kind == MixerPresets::Kind::Empty);
    fs::rename(out, card.dir);

    CHECK_FALSE(page.save(3, "PRESET 4"));
    CHECK(Card::text(card.file(3) + (cut ? ".bak" : "")) == before);
    CHECK(page.info(3).name == "LIVE");                  // the page shows whose slot it is
    CHECK(page.save(3, "PRESET 4"));                     // agreed to now
}

TEST_CASE("presets: a file that is no preset is a free slot", "[presets]")
{
    Card card;
    std::ofstream(card.file(3)) << "not a desk";
    MixerPresets p;
    p.setDir(card.dir.string());
    p.refresh();
    CHECK(p.info(3).kind == MixerPresets::Kind::Empty);
    CHECK(p.save(3, "LIVE"));
}

#ifdef MIXER_TEST_WRAPS_MALLOC
/// How many more malloc()/realloc() calls are given memory; below 0, all.
static int s_grants = -1;
static bool granted() { return s_grants < 0 || (s_grants > 0 && s_grants--); }

extern "C" {
void* __real_malloc(size_t n);
void* __real_realloc(void* p, size_t n);
void* __wrap_malloc(size_t n) { return granted() ? __real_malloc(n) : nullptr; }
void* __wrap_realloc(void* p, size_t n) { return granted() ? __real_realloc(p, n) : nullptr; }
}

TEST_CASE("a desk there is no memory for is not stored without some of its channels", "[presets]")
{
    struct Silent final : crosspad::IAudioNode {
        void mix(float*, uint32_t) override {}
        bool isGenerator() const override { return true; }
        const char* name() const override { return "silent"; }
    } node;
    struct Desk {
        std::vector<AudioMixerEngine::ChannelId> ids;
        ~Desk() { for (auto id : ids) shownMixerEngine().removeChannel(id); }
    } desk;
    for (const char* name : {"Sampler", "Pitched", "USB", "Click", "IN1", "IN2", "IN3"})
        desk.ids.push_back(shownMixerEngine().addChannel(&node, name));
    Card card;
    const std::string whole = shownMixerEngine().stateJson();
    const std::string state = (card.dir / "mixer_state.json").string();
    shownMixerEngine().saveState(state);
    MixerPresets p;
    p.setDir(card.dir.string());
    REQUIRE(p.save(3, "LIVE"));
    const std::string preset = Card::text(card.file(3));
    REQUIRE(Card::text(state) == whole);

    int short_ = 0, grants = 0;
    for (bool all = false; !all; ++grants) {
        REQUIRE(grants < 100);
        s_grants = grants;
        const std::string json = shownMixerEngine().stateJson();
        s_grants = grants;
        shownMixerEngine().saveState(state);
        s_grants = grants;
        const bool saved = p.save(3, "LIVE");
        s_grants = -1;
        all = json == whole && saved;
        if (!json.empty() && json != whole) ++short_;
        CHECK(Card::text(state) == whole);
        CHECK(Card::text(card.file(3)) == preset);
    }
    CHECK(short_ == 0);
    CHECK(grants > 1);
}
#endif
