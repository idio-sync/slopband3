// Checks the party queue (src/Party/party_queue.cpp): who can ask for and sign
// up for what, that turns go round, that nobody can hold an instrument for the
// night, what the host can override, and the save.

#include <doctest/doctest.h>
#include <string>
#include <vector>
#include "src/Party/party_queue.h"

using namespace band3::party_queue;

namespace {

Song Of(const std::string& name, uint8_t parts = kAllParts) { return {name, name, "Artist", 200000, parts}; }

struct Night {
    Queue q;
    int ann = 0, bo = 0, cy = 0;
    Night() {
        CHECK(q.Join("Ann", "ta", "1", ann).empty());
        CHECK(q.Join("Bo", "tb", "2", bo).empty());
        CHECK(q.Join("Cy", "tc", "3", cy).empty());
    }
    int Add(int by, const std::string& song, const std::vector<Part>& parts = {}) {
        int id = 0;
        const std::string error = q.Add(by, Of(song), parts, false, &id);
        CHECK_MESSAGE(error.empty(), error);
        return id;
    }
    std::string Titles() const {
        std::string out;
        for (const int id : q.Order()) out += q.Get(id)->song.title + " ";
        return out;
    }
};

}  // namespace

TEST_CASE("Names are cleaned, and nobody shares one") {
    Night n;
    int id = 0;
    CHECK_FALSE(n.q.Join("  ann ", "x", "", id).empty());
    CHECK_FALSE(n.q.Join(" \t\n", "x", "", id).empty());
    CHECK(Queue::CleanName("  a \n b  ") == "a b");
    // cut between characters, not in one
    CHECK(Queue::CleanName(std::string(39, 'a') + "\xC3\xA9") == std::string(39, 'a'));
    CHECK(n.q.Rename(n.ann, "ANN").empty());
    CHECK_FALSE(n.q.Rename(n.ann, "bo").empty());
    CHECK(n.q.ByToken("") == nullptr);
    CHECK(n.q.ByToken("tb")->id == n.bo);
}

TEST_CASE("Songs asked for in a row spread out as others ask") {
    Night n;
    n.q.rules.max_requests = 0;
    for (const char* s : {"a1", "a2", "a3", "a4", "a5"}) n.Add(n.ann, s, {Part::kGuitar});
    CHECK(n.Titles() == "a1 a2 a3 a4 a5 ");
    n.Add(n.bo, "b1");
    n.Add(n.bo, "b2");
    n.Add(n.cy, "c1");
    CHECK(n.Titles() == "a1 b1 c1 a2 b2 a3 a4 a5 ");
    // whoever just played goes to the back
    CHECK(n.q.Begin(n.q.Order().front(), 1).empty());
    CHECK(n.Titles() == "b1 c1 a2 b2 a3 a4 a5 ");
    n.q.rules.fair = false;
    CHECK(n.Titles() == "b1 a2 a3 a4 a5 b2 c1 ");
}

TEST_CASE("Turns are remembered across songs") {
    Night n;
    CHECK(n.q.Begin(n.Add(n.ann, "a1"), 1).empty());
    CHECK(n.q.Begin(n.Add(n.bo, "b1"), 2).empty());
    // with nobody waiting there's nothing settled, so Cy, who's had none, is first
    n.Add(n.bo, "b2");
    n.Add(n.ann, "a2");
    n.Add(n.cy, "c1");
    CHECK(n.Titles() == "c1 a2 b2 ");
}

TEST_CASE("The song after the one playing stays put") {
    Night n;
    const int a1 = n.Add(n.ann, "a1");
    n.Add(n.ann, "a2");
    CHECK(n.q.Begin(a1, 1).empty());
    n.Add(n.cy, "c1");
    CHECK(n.Titles() == "a2 c1 ");
}

TEST_CASE("A guest's limits") {
    Night n;
    n.Add(n.ann, "a1");
    n.Add(n.ann, "a2");
    n.Add(n.ann, "a3");
    CHECK_FALSE(n.q.Add(n.ann, Of("a4"), {}, false).empty());
    CHECK(n.q.Add(n.ann, Of("a4"), {}, true).empty());
    CHECK_FALSE(n.q.Add(n.bo, Of("a1"), {}, false).empty());  // there already
    n.q.rules.repeats = false;
    CHECK(n.q.Begin(n.q.Order().front(), 1).empty());
    CHECK_FALSE(n.q.Add(n.bo, Of("a1"), {}, false).empty());
    n.q.Finish();
    CHECK_FALSE(n.q.Add(n.bo, Of("a1"), {}, false).empty());
    n.q.rules.open = false;
    CHECK_FALSE(n.q.Add(n.bo, Of("b1"), {}, false).empty());
    CHECK_FALSE(n.q.SignUp(n.q.Order().front(), Part::kDrums, n.bo, false).empty());
    CHECK(n.q.SignUp(n.q.Order().front(), Part::kDrums, n.bo, true).empty());
}

TEST_CASE("Nobody holds an instrument for song after song") {
    Night n;
    n.q.rules.max_requests = 0;
    const int one = n.Add(n.cy, "c1"), two = n.Add(n.cy, "c2"), three = n.Add(n.cy, "c3");
    for (const int id : {one, two, three}) CHECK(n.q.SignUp(id, Part::kDrums, n.ann, false).empty());
    // her first is hers; the later ones go to someone on fewer
    CHECK_FALSE(n.q.SignUp(one, Part::kDrums, n.bo, false).empty());
    CHECK(n.q.Yields(two, Part::kDrums, n.bo));
    CHECK(n.q.SignUp(two, Part::kDrums, n.bo, false).empty());
    CHECK(n.q.Get(two)->At(Part::kDrums).guest == n.bo);
    CHECK(n.q.Find(n.ann)->notes.size() == 1);
    // now they have one each before the third
    CHECK_FALSE(n.q.Yields(three, Part::kDrums, n.bo));
    // she can't take it straight back
    CHECK_FALSE(n.q.SignUp(two, Part::kDrums, n.ann, false).empty());
    // another instrument is no reason
    CHECK(n.q.SignUp(three, Part::kGuitar, n.bo, false).empty());
}

TEST_CASE("One's own song and the host's choices aren't taken") {
    Night n;
    n.Add(n.ann, "a1", {Part::kGuitar});
    const int a2 = n.Add(n.ann, "a2", {Part::kGuitar});
    CHECK_FALSE(n.q.SignUp(a2, Part::kGuitar, n.bo, false).empty());
    CHECK(n.q.SignUp(a2, Part::kGuitar, n.bo, true).empty());  // the host can
    CHECK_FALSE(n.q.SignUp(a2, Part::kGuitar, n.cy, false).empty());
    CHECK_FALSE(n.q.Leave(a2, Part::kGuitar, n.cy, false).empty());
    CHECK(n.q.Leave(a2, Part::kGuitar, n.bo, false).empty());
}

TEST_CASE("Parts, and the band's room") {
    Night n;
    int id = 0;
    CHECK(n.q.Add(n.ann, Of("s", Bit(Part::kGuitar) | Bit(Part::kVocals)), {}, false, &id).empty());
    CHECK_FALSE(n.q.SignUp(id, Part::kKeys, n.ann, false).empty());
    // an instrument and singing go together; two instruments don't
    const int all = n.Add(n.ann, "all", {Part::kGuitar, Part::kVocals});
    CHECK(n.q.SignUp(all, Part::kBass, n.ann, false).empty());
    CHECK(n.q.Get(all)->At(Part::kGuitar).guest == 0);
    CHECK(n.q.Get(all)->At(Part::kVocals).guest == n.ann);
    CHECK(n.q.SignUp(all, Part::kHarm2, n.bo, false).empty());
    CHECK(n.q.SignUp(all, Part::kGuitar, n.bo, false).empty());
    CHECK(n.q.SignUp(all, Part::kDrums, n.cy, false).empty());
    // guitar, bass, drums and the singers are four
    int dee = 0;
    CHECK(n.q.Join("Dee", "td", "", dee).empty());
    CHECK_FALSE(n.q.SignUp(all, Part::kKeys, dee, false).empty());
    CHECK(n.q.SignUp(all, Part::kHarm3, dee, false).empty());
    // an instrument the party hasn't got
    n.q.rules.parts = kAllParts & ~Bit(Part::kKeys);
    CHECK_FALSE(n.q.Add(dee, Of("k"), {Part::kKeys}, false).empty());
    CHECK(n.q.FindSong("k") == 0);  // nothing half done
}

TEST_CASE("The host's order") {
    Night n;
    n.Add(n.ann, "a1");
    n.Add(n.ann, "a2");
    n.Add(n.bo, "b1");
    CHECK(n.Titles() == "a1 b1 a2 ");
    const int a2 = n.q.FindSong("a2");
    CHECK(n.q.Move(a2, 0).empty());
    n.Add(n.cy, "c1");
    CHECK(n.Titles() == "a2 b1 c1 a1 ");
    CHECK(n.q.Pinned(a2));
    n.q.Unpin(a2);
    CHECK(n.Titles() == "a1 b1 c1 a2 ");
    CHECK(n.q.Move(a2, 99).empty());
    CHECK(n.Titles() == "a1 b1 c1 a2 ");
    CHECK_FALSE(n.q.Move(999, 0).empty());
    CHECK_FALSE(n.q.Remove(a2, n.bo, false).empty());
    CHECK(n.q.Remove(a2, n.ann, false).empty());
}

TEST_CASE("Playing, and playing again") {
    Night n;
    const int a1 = n.Add(n.ann, "a1", {Part::kGuitar, Part::kVocals});
    n.Add(n.bo, "b1");
    CHECK(n.q.Begin(a1, 50).empty());
    CHECK(n.q.Find(n.ann)->played == 1);  // once for both
    CHECK(n.q.PlayAgain(a1).empty());
    CHECK_FALSE(n.q.Current());
    CHECK(n.Titles() == "a1 b1 ");
    CHECK(n.q.Get(a1)->At(Part::kGuitar).guest == n.ann);
    CHECK(n.q.Find(n.ann)->played == 0);
    CHECK(n.q.Begin(a1, 60).empty());
    n.q.Finish();
    CHECK(n.q.History().front().played_at == 60);
}

TEST_CASE("A blocked guest is out of everything") {
    Night n;
    n.Add(n.ann, "a1", {Part::kGuitar});
    const int b1 = n.Add(n.bo, "b1");
    CHECK(n.q.SignUp(b1, Part::kDrums, n.ann, false).empty());
    n.q.SetBlocked(n.ann, true);
    CHECK(n.Titles() == "b1 ");
    CHECK(n.q.Get(b1)->At(Part::kDrums).guest == 0);
}

TEST_CASE("Saved and read back") {
    Night n;
    n.q.rules.max_requests = 7;
    const int a1 = n.Add(n.ann, "a \"quoted\" song", {Part::kGuitar});
    const int b1 = n.Add(n.bo, "b1");
    n.Add(n.ann, "a2");
    CHECK(n.q.SignUp(b1, Part::kDrums, n.cy, true).empty());
    CHECK(n.q.Begin(a1, 5).empty());
    const std::string saved = n.q.ToJson();
    Queue back;
    CHECK(back.FromJson(saved));
    CHECK(back.ToJson() == saved);
    CHECK(back.Order() == n.q.Order());
    CHECK(back.Get(b1)->At(Part::kDrums).by_host);
    CHECK(back.Current()->song.title == "a \"quoted\" song");
    CHECK_FALSE(back.FromJson("{}"));
    CHECK_FALSE(back.FromJson("nonsense"));
    CHECK(back.ToJson() == saved);

    back.StartOver();
    CHECK(back.Order().empty());
    CHECK(back.Guests().empty());
    CHECK(back.rules.max_requests == 7);
    int id = 0;
    CHECK(back.Join("New", "t", "", id).empty());
    CHECK(id > n.cy);
}
