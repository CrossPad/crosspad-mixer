// SPDX-License-Identifier: GPL-3.0-or-later
/// The line under a strip's name: what the row is (its pan, its preamp, its
/// socket, its role).
///
/// The strip is narrow and its labels are clipped to it, centred, so a text
/// that is too wide loses letters at both ends ("gain +24 dB" read
/// "jain +24 dE"). Every text the line can show is made here, and
/// tests/ui/test_strip_text.cpp measures each of them in the line's font: one
/// that does not fit fails `ctest` instead of reaching a board.
#pragma once

#include "lvgl.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mixer_strip {

/// The width the texts are written for: five strips across the 320 px screen
/// are 60 px each, and a label keeps 2 px off each edge.
constexpr int32_t kWidth = 56;

inline const lv_font_t* font() { return &lv_font_montserrat_10; }

/// True when @p text is drawn whole in @p width px.
/// (lv_text_get_size: public with this signature on LVGL 9.3 and 9.4+.)
inline bool fits(const char* text, int32_t width = kWidth)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x <= width;
}

/* The fixed texts: X(name, text). */
#define MIXER_STRIP_SUB_FIXED(X)                                           \
    X(kNotInPair, "not in pair") /* an input the pair switch leaves out */ \
    X(kSocketIdle, "tap name")   /* a socket that is not the live one */   \
    X(kSocketLive, "listening")                                            \
    X(kScKey, "sc key")                                                    \
    X(kScDuck, "sc duck")                                                  \
    X(kRolePhones, "phones")                                               \
    X(kRoleLineOut, "line out")                                            \
    X(kRoleMaster, "master")

#define MIXER_STRIP_DECLARE(name, text) constexpr char name[] = text;
MIXER_STRIP_SUB_FIXED(MIXER_STRIP_DECLARE)
#undef MIXER_STRIP_DECLARE

/// What an output is, under its name, for the outputs a board names as pairs.
inline const char* output_role(const char* name)
{
    static const struct { const char* name; const char* role; } kRoles[] = {
        {"Out 1/2", kRolePhones},
        {"Out 3/4", kRoleLineOut},
    };
    for (const auto& r : kRoles) if (std::strcmp(r.name, name) == 0) return r.role;
    return kRoleMaster;
}

/// "pan C", "pan L12", "pan R50".
inline void pan_text(char* buf, size_t n, float pan)
{
    const int p = (int)lroundf(pan * 50.0f);
    if (p == 0) std::snprintf(buf, n, "pan C");
    else        std::snprintf(buf, n, "pan %c%d", p < 0 ? 'L' : 'R', p < 0 ? -p : p);
}

/// An input's preamp: "gain +24", "gain -6", "gain 0". Whole dB, and no unit:
/// with " dB" a two-digit gain is wider than the strip.
inline void gain_text(char* buf, size_t n, float db)
{
    const int d = (int)lroundf(db);
    if (d == 0) std::snprintf(buf, n, "gain 0");
    else        std::snprintf(buf, n, "gain %+d", d);
}

}  // namespace mixer_strip
