// Checks setup's search for the game (src/Launcher/game_search.h): it
// finds a folder holding the game in a tree, stops at its depth and folder
// limits, leaves system folders alone, and lists a folder's folders in order.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <string>
#include <vector>
#include "disc_builder.h"
#include "update_builder.h"
#include "src/Launcher/game_search.h"

namespace fs = std::filesystem;
using namespace band3::launcher;

namespace {

struct Tree {
    fs::path root = fs::temp_directory_path() / "band3_game_search";

    Tree() {
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~Tree() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    // a folder holding the game, at `path` under the root
    fs::path Game(const fs::path& path) {
        const fs::path folder = root / path;
        fs::create_directories(folder / "gen");
        std::ofstream(folder / "gen" / "main_xbox.hdr") << "hdr";
        return folder;
    }
    void Folder(const fs::path& path) { fs::create_directories(root / path); }
};

}

TEST_CASE("a folder holds the game when it has gen/main_xbox.hdr") {
    Tree t;
    const fs::path game = t.Game("Games/Rock Band 3");
    CHECK(HoldsGame(game));
    CHECK_FALSE(HoldsGame(t.root / "Games"));
    CHECK_FALSE(HoldsGame(t.root / "missing"));
}

TEST_CASE("the search finds the game's folders under the roots it's given") {
    Tree t;
    const fs::path a = t.Game("Games/Rock Band 3");
    const fs::path b = t.Game("Backup/RB3/disc");
    t.Folder("Music/Albums");
    const fs::path roots[] = {t.root};
    std::vector<fs::path> found = FindGameCopies(roots, SearchLimits{}).folders;
    std::sort(found.begin(), found.end());
    CHECK(found == std::vector<fs::path>{b, a});
}

TEST_CASE("the search stops at its depth and its folder count") {
    Tree t;
    t.Game("one/two/three/four/game");
    const fs::path roots[] = {t.root};
    CHECK(FindGameCopies(roots, SearchLimits{.depth = 3}).folders.empty());
    CHECK(FindGameCopies(roots, SearchLimits{.depth = 5}).folders.size() == 1);
    // so many folders before it that it gives up first
    for (int i = 0; i < 30; i++) t.Folder("aaa/f" + std::to_string(i));
    CHECK(FindGameCopies(roots, SearchLimits{.depth = 5, .max_folders = 10}).folders.empty());
}

TEST_CASE("the search counts the folders it has looked in, as it goes") {
    Tree t;
    t.Game("one/two/game");
    const fs::path roots[] = {t.root};
    std::atomic<size_t> looked_in{0};
    CHECK(FindGameCopies(roots, SearchLimits{}, nullptr, &looked_in).folders.size() == 1);
    // the root, one, two and the game's folder
    CHECK(looked_in.load() == 4);
}

TEST_CASE("the search leaves the system's folders alone") {
    Tree t;
    t.Game("Windows/Rock Band 3");
    t.Game("$Recycle.Bin/Rock Band 3");
    const fs::path roots[] = {t.root};
    CHECK(FindGameCopies(roots, SearchLimits{}).folders.empty());
}

TEST_CASE("a folder's folders are listed by name, files left out") {
    Tree t;
    t.Folder("b");
    t.Folder("A");
    t.Folder("c");
    std::ofstream(t.root / "file.txt") << "x";
    const std::vector<fs::path> folders = ListFolders(t.root);
    REQUIRE(folders.size() == 3);
    CHECK(folders[0].filename() == "A");
    CHECK(folders[1].filename() == "b");
    CHECK(folders[2].filename() == "c");
}

TEST_CASE("a folder's disc images are listed, and the search notes Rock Band 3's") {
    Tree t;
    t.Folder("Downloads/sub.iso");  // a folder, not an image
    std::ofstream(t.root / "Downloads" / "Rock Band 3 (USA, Europe).iso") << "x";
    std::ofstream(t.root / "Downloads" / "a.ISO") << "x";
    std::ofstream(t.root / "Downloads" / "Windows 11.iso") << "x";
    std::ofstream(t.root / "Downloads" / "rb3.zip") << "x";
    const std::vector<fs::path> images = ListFiles(t.root / "Downloads", ".iso");
    REQUIRE(images.size() == 3);
    CHECK(images[0].filename() == "a.ISO");
    CHECK(images[2].filename() == "Windows 11.iso");
    // only the folders are listed as folders
    CHECK(ListFolders(t.root / "Downloads").size() == 1);

    CHECK(NamedLikeRockBand3("Rock Band 3 (USA, Europe).iso"));
    CHECK(NamedLikeRockBand3("RockBand3.iso"));
    CHECK(NamedLikeRockBand3("rb3_disc.iso"));
    CHECK_FALSE(NamedLikeRockBand3("Rock Band 2.iso"));
    CHECK_FALSE(NamedLikeRockBand3("Windows 11.iso"));

    const fs::path roots[] = {t.root};
    const FoundCopies found = FindGameCopies(roots, SearchLimits{});
    CHECK(found.folders.empty());
    CHECK(found.disc_images == std::vector<fs::path>{t.root / "Downloads" / "Rock Band 3 (USA, Europe).iso"});
}

TEST_CASE("a copy that's still packed is found by its size, which tells it from Deluxe's zip") {
    Tree t;
    const fs::path downloads = t.root / "Downloads";
    t.Folder("Downloads");
    const auto file = [&](const char* name, size_t bytes) {
        std::ofstream(downloads / name) << std::string(bytes, 'x');
    };
    file("Rock Band 3 (USA).7z", 200);
    file("rb3.ZIP", 200);
    file("Another Game.rar", 200);
    file("RB3DX-Xbox.zip", 50);
    file("RB3 TU5.zip", 5);
    file("rb3 notes.txt", 200);

    const std::vector<fs::path> packed = ListPacked(downloads, 100);
    REQUIRE(packed.size() == 3);
    CHECK(packed[0].filename() == "Another Game.rar");
    CHECK(packed[1].filename() == "rb3.ZIP");
    CHECK(packed[2].filename() == "Rock Band 3 (USA).7z");
    // none of them is as big as the game
    CHECK(ListPacked(downloads).empty());

    const fs::path roots[] = {t.root};
    const FoundCopies found = FindGameCopies(roots, SearchLimits{.packed_bytes = 100});
    CHECK(found.packed == std::vector<fs::path>{downloads / "rb3.ZIP", downloads / "Rock Band 3 (USA).7z"});
    CHECK(found.disc_images.empty());
    CHECK(FindGameCopies(roots, SearchLimits{}).packed.empty());
}

TEST_CASE("the search finds Games on Demand copies, and not the game's DLC") {
    Tree t;
    const std::string volume = disc_test::Volume({{"default.xex", "xex"}, {"gen/main_xbox.hdr", "hdr"}}).bytes();
    const fs::path god = t.root / "Content" / "0000000000000000" / "45410914";
    disc_test::WriteGod(god / "00007000" / "AABB", 0x45410914, volume);
    // the same title's folder with only DLC, and another game's copy
    t.Folder("Usb/45410914/00000002");
    std::ofstream(t.root / "Usb" / "45410914" / "00000002" / "SONGPACK") << "CON not a game";
    disc_test::WriteGod(t.root / "Other" / "45410869" / "00007000" / "CCDD", 0x45410869, volume);
    CHECK(HoldsGamesOnDemand(god));
    CHECK_FALSE(HoldsGamesOnDemand(god.parent_path()));
    CHECK_FALSE(HoldsGamesOnDemand(t.root / "Usb" / "45410914"));
    const fs::path roots[] = {t.root};
    const FoundCopies found = FindGameCopies(roots, SearchLimits{});
    CHECK(found.on_demand == std::vector<fs::path>{god});
    CHECK(found.folders.empty());
}

TEST_CASE("a folder holds a game version with default.xex and the patch beside it") {
    Tree t;
    t.Folder("tu5/gen");
    std::ofstream(t.root / "tu5" / "default.xex") << "x";
    CHECK_FALSE(HoldsVersion(t.root / "tu5"));
    std::ofstream(t.root / "tu5" / "gen" / "patch_xbox.hdr") << "x";
    CHECK(HoldsVersion(t.root / "tu5"));
    CHECK_FALSE(HoldsVersion(t.root));

    // or Title Update 5 where an Xbox 360 keeps it
    const fs::path updates = t.root / "usb" / "45410914" / "000B0000";
    t.Folder("usb/45410914/000B0000");
    std::ofstream(updates / "tu00000009_00000000") << "not a package";
    CHECK_FALSE(HoldsVersion(updates));
    disc_test::WriteFile(updates / "tu00000001_00000000",
                         update_test::Package(update_test::Xexp(update_test::DiscXex())));
    CHECK(HoldsVersion(updates));
    CHECK(HoldsVersion(updates.parent_path()));
    CHECK(HoldsVersion(t.root / "usb"));
    CHECK_FALSE(HoldsVersion(t.root));
}

// names outside the system's code page (Japanese, emoji) on an English
// Windows: path::string() throws on those, and the search thread died with it
TEST_CASE("folders named outside the code page are listed and searched") {
    Tree t;
    t.Folder(fs::path(u8"音楽"));
    t.Folder(fs::path(u8"\U0001F3B8 songs"));
    const fs::path game = t.Game(fs::path(u8"ゲーム") / "Rock Band 3");
    const fs::path roots[] = {t.root};
    std::vector<fs::path> folders;
    CHECK_NOTHROW(folders = ListFolders(t.root));
    CHECK(folders.size() == 3);
    std::vector<fs::path> found;
    CHECK_NOTHROW(found = FindGameCopies(roots, SearchLimits{}).folders);
    CHECK(found == std::vector<fs::path>{game});
}

TEST_CASE("a drive reads with its name and size") {
    const std::string dot = " \xC2\xB7 ";
    CHECK(DriveText("D:\\", "Games", 1'800'000'000'000) == "D:\\  Games" + dot + "1.8 TB");
    CHECK(DriveText("C:\\", "", 500'107'862'016) == "C:\\  500 GB");
    CHECK(DriveText("E:\\", "Stick", 31'000'000) == "E:\\  Stick" + dot + "31 MB");
    // big drives in whole terabytes
    CHECK(DriveText("S:\\", "Steam", 220'000'000'000'000) == "S:\\  Steam" + dot + "220 TB");
    // nothing known: the root alone
    CHECK(DriveText("F:\\", "", 0) == "F:\\");
    CHECK(DriveText("G:\\", "Card", 0) == "G:\\  Card");
}

TEST_CASE("the search notes copies of Rock Band 1 and 2 for their songs") {
    CHECK(NamedLikeOlderRockBand("Rock Band 2 (USA) (En,Fr).iso") == 2);
    CHECK(NamedLikeOlderRockBand("RB2.iso") == 2);
    CHECK(NamedLikeOlderRockBand("Rock Band (USA).iso") == 1);
    CHECK(NamedLikeOlderRockBand("rock_band_1.iso") == 1);
    CHECK(NamedLikeOlderRockBand("Rock Band 3 (USA).iso") == 0);
    CHECK(NamedLikeOlderRockBand("Rock Band Blitz.iso") == 0);
    CHECK(NamedLikeOlderRockBand("The Beatles Rock Band.iso") == 0);

    Tree t;
    t.Folder("Discs");
    std::ofstream(t.root / "Discs" / "Rock Band 2 (USA).iso") << "x";
    std::ofstream(t.root / "Discs" / "Rock Band 2 notes.txt") << "x";
    std::ofstream(t.root / "Discs" / "Rock Band 3.iso") << "x";
    const std::string volume(64 * 1024, 'v');
    const fs::path god = t.root / "Usb" / "45410829";
    disc_test::WriteGod(god / "00007000" / "AABB", 0x45410829, volume);
    const fs::path roots[] = {t.root};
    const FoundCopies found = FindGameCopies(roots, SearchLimits{});
    REQUIRE(found.older.size() == 2);
    CHECK(found.older[0] == OlderCopy{2, t.root / "Discs" / "Rock Band 2 (USA).iso"});
    CHECK(found.older[1] == OlderCopy{1, god});
    CHECK(found.disc_images == std::vector<fs::path>{t.root / "Discs" / "Rock Band 3.iso"});
    CHECK(found.on_demand.empty());
}
