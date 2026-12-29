// Checks where the cursor goes on setup's screens of cards
// (src/Launcher/ui/board_model.h).

#include <doctest/doctest.h>
#include <vector>
#include "src/Launcher/ui/board_model.h"

using namespace band3::launcher::ui;

TEST_CASE("cards: up and down stay in a column, left and right change it") {
    // two on the left, three on the right
    const std::vector<Rect> cards = {{40, 200, 620, 330},  {40, 340, 620, 470},  {660, 200, 1240, 270},
                                     {660, 270, 1240, 340}, {660, 340, 1240, 410}};
    CHECK(NextCard(cards, 0, Action::kDown) == 1);
    CHECK(NextCard(cards, 1, Action::kUp) == 0);
    CHECK(NextCard(cards, 0, Action::kRight) == 2);
    CHECK(NextCard(cards, 1, Action::kRight) == 4);
    CHECK(NextCard(cards, 2, Action::kDown) == 3);
    CHECK(NextCard(cards, 4, Action::kLeft) == 1);
    // nothing that way
    CHECK(NextCard(cards, 0, Action::kUp) == 0);
    CHECK(NextCard(cards, 0, Action::kLeft) == 0);
    CHECK(NextCard(cards, 4, Action::kDown) == 4);
    // not a direction
    CHECK(NextCard(cards, 3, Action::kSelect) == 3);
}

TEST_CASE("cards: a short column's last card reaches the button under the other one") {
    const std::vector<Rect> cards = {{40, 200, 620, 330}, {660, 200, 1240, 330}, {660, 600, 1240, 650}};
    CHECK(NextCard(cards, 0, Action::kDown) == 2);
    CHECK(NextCard(cards, 2, Action::kUp) == 1);
}

TEST_CASE("cards: with none there's nowhere to go, and a lost cursor starts over") {
    CHECK(NextCard({}, 0, Action::kDown) == -1);
    const std::vector<Rect> one = {{0, 0, 10, 10}};
    CHECK(NextCard(one, -1, Action::kDown) == 0);
    CHECK(NextCard(one, 5, Action::kDown) == 0);
}

TEST_CASE("a list scrolls only as far as it takes to show a card") {
    CHECK(ScrollToShow(0, 0, 100, 500, 200) == 0);
    CHECK(ScrollToShow(0, 150, 250, 500, 200) == 50);
    CHECK(ScrollToShow(200, 100, 200, 500, 200) == 100);
    CHECK(ScrollToShow(50, 100, 200, 500, 200) == 50);
    // never past its end, nor at all when it fits
    CHECK(ScrollToShow(900, 400, 500, 500, 200) == 300);
    CHECK(ScrollToShow(40, 0, 100, 150, 200) == 0);
}
