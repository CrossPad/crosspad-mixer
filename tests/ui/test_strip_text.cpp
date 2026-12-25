// SPDX-License-Identifier: GPL-3.0-or-later
// The line under a strip's name is clipped to the strip, centred: a text that
// is too wide loses letters at both ends. Each one in src/StripText.hpp is
// measured here in the line's font.

#include <catch2/catch_test_macros.hpp>

#include "StripText.hpp"

#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace strip = mixer_strip;

namespace {

std::string gain(float db)
{
    char b[24];
    strip::gain_text(b, sizeof(b), db);
    return b;
}

std::string pan(float p)
{
    char b[24];
    strip::pan_text(b, sizeof(b), p);
    return b;
}

}  // namespace

TEST_CASE("the measure is the board's", "[strip]")
{
    lv_init();   // once is enough; again is harmless
    /* v1.2.2 on a board (56 px): "gain +24 dB" read "jain +24 dE". */
    CHECK_FALSE(strip::fits("gain +24 dB"));
    CHECK(strip::fits("not in pair"));
}

TEST_CASE("every fixed text fits the strip", "[strip]")
{
    lv_init();
#define MEASURE(name, text) { INFO(#name << ": " << text); CHECK(strip::fits(text)); }
    MIXER_STRIP_SUB_FIXED(MEASURE)
#undef MEASURE
}

TEST_CASE("the preamp's gain fits at every step", "[strip]")
{
    lv_init();
    /* The board's inputs: the mics 0..+48, the lines -24..+24, in 3 dB steps.
     * Measured wider, one dB at a time. */
    for (int db = -60; db <= 60; ++db) {
        const std::string t = gain((float)db);
        INFO(t);
        CHECK(strip::fits(t.c_str()));
    }
    CHECK(gain(24.0f) == "gain +24");
    CHECK(gain(-6.0f) == "gain -6");
    CHECK(gain(0.0f) == "gain 0");
    CHECK(gain(-0.2f) == "gain 0");
}

TEST_CASE("the pan fits from end to end", "[strip]")
{
    lv_init();
    for (int p = -50; p <= 50; ++p) {
        const std::string t = pan((float)p / 50.0f);
        INFO(t);
        CHECK(strip::fits(t.c_str()));
    }
    CHECK(pan(0.0f) == "pan C");
    CHECK(pan(-1.0f) == "pan L50");
    CHECK(pan(1.0f) == "pan R50");
}

TEST_CASE("the outputs the board names fit, and their roles", "[strip]")
{
    lv_init();
    /* An OUT strip for a hardware level has the output's name on this line. */
    for (const char* name : {"Out 1/2", "Out 3/4", "USB"}) {
        INFO(name);
        CHECK(strip::fits(name));
        CHECK(strip::fits(strip::output_role(name)));
    }
    CHECK(std::string(strip::output_role("Out 1/2")) == "phones");
    CHECK(std::string(strip::output_role("Out 3/4")) == "line out");
    CHECK(std::string(strip::output_role("USB")) == "master");
}

TEST_CASE("the app takes the line's texts from the table", "[strip]")
{
    /* A text written straight into the call is one this test never measures. */
    std::ifstream f(MIXER_APP_SOURCE);
    REQUIRE(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string src = ss.str();
    CHECK(src.find("set_text(r.sub, ") != std::string::npos);   // the call this looks for is still there
    const std::regex direct(R"(set_text\(r\.sub,[^;\n]*")");
    std::smatch m;
    const bool found = std::regex_search(src, m, direct);
    INFO("a literal on the strip's line: " << (found ? m.str() : std::string()));
    CHECK_FALSE(found);
    /* ... and nothing formats into the line's buffer beside the table's own. */
    CHECK(src.find("\"gain %") == std::string::npos);
}
