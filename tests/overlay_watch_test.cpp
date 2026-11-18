// Checks how band3 tells whether the SDK's settings overlay it opened
// ("Every SDK setting") is still showing (src/Launcher/overlay_watch.h):
// v0.11 only says whether any of its overlays shows.

#include <doctest/doctest.h>

#include "src/Launcher/overlay_watch.h"

using band3::launcher::OverlayWatch;

TEST_CASE("an overlay band3 never asked for isn't band3's") {
  OverlayWatch watch;
  CHECK_FALSE(watch.Open(true));  // F3's debug overlay, say
  CHECK_FALSE(watch.Open(false));
}

TEST_CASE("the asked-for overlay counts while it shows") {
  OverlayWatch watch;
  watch.Asked();
  CHECK_FALSE(watch.Open(false));  // not shown yet: the show is posted
  CHECK_FALSE(watch.Open(false));
  CHECK(watch.Open(true));
  CHECK(watch.Open(true));
}

TEST_CASE("once it has shown and gone, another overlay doesn't count") {
  OverlayWatch watch;
  watch.Asked();
  CHECK(watch.Open(true));
  CHECK_FALSE(watch.Open(false));  // closed with F4
  CHECK_FALSE(watch.Open(true));   // F3's debug overlay later
}

TEST_CASE("closing it forgets the ask") {
  OverlayWatch watch;
  watch.Asked();
  CHECK(watch.Open(true));
  watch.Closed();
  CHECK_FALSE(watch.Open(true));
  watch.Asked();  // asked again: counts again
  CHECK(watch.Open(true));
}
