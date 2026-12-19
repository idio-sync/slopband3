// Checks what band3 tells the player when the game can't read a file a data
// file includes (src/Game/missing_include.cpp).

#include <doctest/doctest.h>
#include <string>
#include "src/Game/missing_include.h"

using band3::missing_include::Message;

TEST_CASE("the message names the file, what includes it and the game data folder") {
    const std::string text = Message("game:/config/missing.dta", "config/rb3.dta", "D:\\Games\\rb3");
    CHECK(text.find("couldn't read game:/config/missing.dta, which config/rb3.dta includes") !=
          std::string::npos);
    CHECK(text.find("(D:\\Games\\rb3)") != std::string::npos);
    CHECK(text.find("Title Update 5") != std::string::npos);
}

TEST_CASE("the message leaves out what it doesn't know") {
    const std::string text = Message("ui/x.dta", "", "");
    CHECK(text.find("couldn't read ui/x.dta, so") != std::string::npos);
    CHECK(text.find("includes") == std::string::npos);
    CHECK(text.find("game data folder is missing") != std::string::npos);
    CHECK(Message("", "", "").find("couldn't read a data file") != std::string::npos);
}
