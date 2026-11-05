// src/text_encoding.h: the game's Latin-1 strings made UTF-8 for the SDK

#include <doctest/doctest.h>
#include "src/text_encoding.h"

using namespace band3::text;

TEST_CASE("UTF-8 passes as it is; Latin-1 is turned to UTF-8") {
    CHECK(IsUtf8("songs/abc/abc.mid"));
    CHECK(IsUtf8("songs/caf\xC3\xA9/caf\xC3\xA9.mid"));
    CHECK_FALSE(IsUtf8("songs/caf\xE9/caf\xE9.mid"));
    // cut short, and a stray continuation byte
    CHECK_FALSE(IsUtf8("caf\xC3"));
    CHECK_FALSE(IsUtf8("\x80"));
    CHECK(AsUtf8("songs/caf\xC3\xA9") == "songs/caf\xC3\xA9");
    CHECK(AsUtf8("songs/caf\xE9") == "songs/caf\xC3\xA9");
    CHECK(AsUtf8("\xFF") == "\xC3\xBF");
    CHECK(AsUtf8("") == "");
}
