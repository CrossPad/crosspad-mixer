// SPDX-License-Identifier: GPL-3.0-or-later
//
// The preset files: what a save may and may not write over.
#include <catch2/catch_test_macros.hpp>

#include "crosspad-mixer/AudioMixerEngine.hpp"
#include "crosspad-mixer/MixerPresets.hpp"

#include "crosspad/platform/PlatformServices.hpp"
#include "crosspad/platform/PosixFileSystem.hpp"

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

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
