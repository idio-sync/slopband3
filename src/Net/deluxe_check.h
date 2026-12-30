#pragma once
#include <optional>
#include <string_view>
#include "deluxe_news.h"

// Whether a newer Rock Band 3 Deluxe is out than the one the player has: the
// launcher asks GitHub, once for each Deluxe it finds, when update_check is on.
// Any build of band3 asks. Nothing is downloaded: the player gets Deluxe
// themselves.

namespace band3::update {

// The Deluxe newer than one built from `commit` ("228fb43"); the first call for
// a commit asks GitHub, on a thread of its own. nullopt until it answers, when
// there's none, or when it couldn't say (the log has which).
std::optional<DeluxeNews> NewerDeluxe(std::string_view commit);

}
