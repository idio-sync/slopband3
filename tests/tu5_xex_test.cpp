// Checks the parts of making Title Update 5's default.xex that don't need the
// SDK (src/Content/tu5_xex.h).

#include <doctest/doctest.h>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include "src/Content/tu5_xex.h"
#include "update_builder.h"

using namespace band3::content;

namespace {

using Bytes = std::vector<uint8_t>;
Bytes ToBytes(const std::string& s) { return {s.begin(), s.end()}; }

// headers whose image is runs of (kept, zeros), encrypted as a disc's is
Bytes Headers(const std::vector<std::pair<uint32_t, uint32_t>>& runs, uint32_t kind = 0x00010001) {
    std::string h(0x80, '\0');
    update_test::PutWord(h, 0, 0x58455832);
    update_test::PutWord(h, 0x08, 0x80);
    update_test::PutWord(h, 0x14, 1);
    update_test::PutWord(h, 0x18, 0x000003FF);
    update_test::PutWord(h, 0x1C, 0x40);
    update_test::PutWord(h, 0x40, uint32_t(8 + 8 * runs.size()));
    update_test::PutWord(h, 0x44, kind);
    for (size_t i = 0; i < runs.size(); i++) {
        update_test::PutWord(h, 0x48 + i * 8, runs[i].first);
        update_test::PutWord(h, 0x4C + i * 8, runs[i].second);
    }
    return ToBytes(h);
}

}  // namespace

TEST_CASE("tu5 xex: a patch says which update it is and which default.xex it goes on") {
    const std::string disc = update_test::DiscXex();
    const auto patch = ReadXexPatch(ToBytes(update_test::Xexp(disc)));
    REQUIRE(patch);
    CHECK(patch->update == 5);
    CHECK(PatchFits(*patch, ToBytes(disc)));
    CHECK_FALSE(PatchFits(*patch, ToBytes(update_test::DiscXex("another disc's"))));
    CHECK_FALSE(PatchFits(*patch, ToBytes(disc.substr(0, 0x107))));
    CHECK_FALSE(PatchFits(*patch, {}));
    CHECK(ReadXexPatch(ToBytes(update_test::Xexp(disc, 4)))->update == 4);
    // a whole default.xex isn't one, nor is one cut short
    CHECK_FALSE(ReadXexPatch(ToBytes(disc)));
    CHECK_FALSE(ReadXexPatch(ToBytes(update_test::Xexp(disc).substr(0, 0x50))));
    CHECK_FALSE(ReadXexPatch({}));
}

TEST_CASE("tu5 xex: a copy without the original disc's default.xex is told apart") {
    // the real one can't be here: only that another isn't taken for it
    struct Copy final : GameSource {
        std::string xex;
        std::optional<Entry> Stat(std::string_view) const override { return std::nullopt; }
        std::vector<Entry> List(std::string_view) const override { return {}; }
        std::unique_ptr<GameFile> Open(std::string_view) const override {
            struct File final : GameFile {
                std::string bytes;
                uint64_t Size() const override { return bytes.size(); }
                std::optional<size_t> Read(uint64_t, std::span<uint8_t> out) override {
                    const size_t n = std::min(out.size(), bytes.size());
                    std::copy_n(bytes.begin(), n, out.begin());
                    return n;
                }
            };
            if (xex.empty()) return nullptr;
            auto file = std::make_unique<File>();
            file->bytes = xex;
            return file;
        }
    } copy;
    CHECK_FALSE(HasDiscXex(copy));
    copy.xex = update_test::DiscXex();
    CHECK_FALSE(HasDiscXex(copy));
}

TEST_CASE("tu5 xex: it's written unencrypted, without the runs of zeros") {
    const Bytes image = {1, 2, 3, 0, 0, 4, 5, 0};
    Bytes xex;
    REQUIRE(WriteXex(Headers({{3, 2}, {2, 1}}), image, xex) == "");
    REQUIRE(xex.size() == 0x80 + 5);
    CHECK(Bytes(xex.end() - 5, xex.end()) == Bytes{1, 2, 3, 4, 5});
    CHECK(xex[0x45] == 0);  // the encryption
    CHECK(xex[0x47] == 1);  // the compression, as it was

    // anything lost, short or over is refused
    CHECK(WriteXex(Headers({{2, 3}, {2, 1}}), image, xex) != "");
    CHECK(WriteXex(Headers({{3, 2}, {2, 0}}), image, xex) != "");
    CHECK(WriteXex(Headers({{3, 2}, {2, 2}}), image, xex) != "");
    CHECK(WriteXex(Headers({{3, 0xFFFFFFFF}}), image, xex) != "");
    CHECK(WriteXex(Headers({{3, 2}, {2, 1}}, 0x00010002), image, xex) != "");
    CHECK(WriteXex({}, image, xex) != "");
}

TEST_CASE("tu5 xex: its archive is read from the game's drive") {
    Bytes image(0x89B40 + 16, 7);
    CHECK_FALSE(ReadPatchFromGame(image));
    const std::string update("UPDATE:\0", 8);
    std::copy(update.begin(), update.end(), image.begin() + 0x89B40);
    REQUIRE(ReadPatchFromGame(image));
    CHECK(std::string(image.begin() + 0x89B40, image.begin() + 0x89B48) == std::string("D:\0\0\0\0\0\0", 8));
    CHECK(image[0x89B3F] == 7);
    CHECK(image[0x89B48] == 7);
    Bytes small(0x89B42, 7);
    CHECK_FALSE(ReadPatchFromGame(small));
    CHECK_FALSE(IsTu5Image(image));
}
