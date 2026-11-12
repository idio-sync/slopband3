// Checks reading files out of STFS packages (src/Content/stfs_reader.cpp),
// with packages built here. Where the hash tables and data blocks sit comes
// from the X360 library's formulas (StfsPackage::ComputeDataBlockNumber and
// the level backing hash block numbers), not from the reader's own.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include "src/Content/stfs_reader.h"
#include "stfs_builder.h"

namespace fs = std::filesystem;
using band3::content::StfsReader;

namespace {

using namespace stfs_test;

fs::path WriteTemp(const std::string& name, const std::vector<uint8_t>& bytes) {
    const fs::path path = fs::temp_directory_path() / ("band3_stfs_test_" + name);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                std::streamsize(bytes.size()));
    return path;
}

std::vector<uint32_t> Range(uint32_t first, uint32_t count) {
    std::vector<uint32_t> out;
    for (uint32_t i = 0; i < count; i++) out.push_back(first + i);
    return out;
}

const StfsReader::Node* Find(StfsReader& reader, const std::string& name) {
    for (const auto& node : reader.nodes()) {
        if (node.name == name) return &node;
    }
    return nullptr;
}

std::vector<uint8_t> ReadWhole(StfsReader& reader, const StfsReader::Node& node, uint64_t offset = 0,
                               size_t size = SIZE_MAX) {
    StfsReader::Blocks blocks;
    REQUIRE(reader.FileBlocks(node, &blocks));
    std::vector<uint8_t> out(std::min<size_t>(size, node.length));
    size_t got = 0;
    REQUIRE(reader.Read(blocks, node.length, offset, out, &got));
    out.resize(got);
    return out;
}

void CheckPackage(uint32_t sex, const char* file_name) {
    // blocks 1..399: a contiguous file over the first group boundaries, a
    // chained one out of order, and one in a folder
    std::vector<uint32_t> scattered = {350, 310, 399, 305, 303, 380};
    const std::vector<FileSpec> files = {
        {"songs", 0xFFFF, true, false, {}, 0},
        {"songs.dta", 0, false, false, {2}, 1234},
        {"big.mogg", 0xFFFF, false, true, Range(3, 300), 300 * 0x1000 - 17},
        {"chained.mid", 0xFFFF, false, false, scattered, 5 * 0x1000 + 1},
    };
    const Built built = Build(sex, 400, files);
    const fs::path path = WriteTemp(file_name, built.bytes);
    std::string error;
    auto reader = StfsReader::Open(path, &error);
    REQUIRE_MESSAGE(reader, error);
    REQUIRE(reader->nodes().size() == 4);
    const auto* songs = Find(*reader, "songs");
    REQUIRE(songs);
    CHECK(songs->directory);
    const auto* dta = Find(*reader, "songs.dta");
    REQUIRE(dta);
    CHECK(dta->parent == songs->index);
    for (const auto& f : files) {
        if (f.directory) continue;
        const auto* node = Find(*reader, f.name);
        REQUIRE(node);
        CHECK(node->length == f.length);
        CHECK(ReadWhole(*reader, *node) == built.contents.at(f.name));
        // the chain through the hash tables gives the same blocks as the table
        std::vector<uint32_t> chain;
        REQUIRE(reader->ChainBlocks(node->start_block, uint32_t(f.blocks.size()), &chain));
        CHECK(chain == f.blocks);
    }
    // a read in the middle, across a hash table, and one past the end
    const auto* big = Find(*reader, "big.mogg");
    const auto& want = built.contents.at("big.mogg");
    const uint64_t at = 166 * 0x1000 + 100;
    const auto middle = ReadWhole(*reader, *big, at, 0x6000);
    CHECK(middle == std::vector<uint8_t>(want.begin() + at, want.begin() + at + 0x6000));
    const auto tail = ReadWhole(*reader, *big, big->length - 10, 100);
    CHECK(tail == std::vector<uint8_t>(want.end() - 10, want.end()));
    reader.reset();
    fs::remove(path);
}

}

TEST_CASE("StfsReader reads files from a package with two copies of each hash table") {
    CheckPackage(1, "male.con");
}

TEST_CASE("StfsReader reads files from a read-only package") {
    CheckPackage(0, "female.con");
}

TEST_CASE("StfsReader turns down what isn't an STFS package") {
    std::vector<uint8_t> bytes(0x2000, 0);
    std::string error;
    const fs::path junk = WriteTemp("junk", bytes);
    CHECK_FALSE(StfsReader::Open(junk, &error));
    CHECK(error == "not a package");
    bytes[0] = 'L'; bytes[1] = 'I'; bytes[2] = 'V'; bytes[3] = 'E';
    PutBe32(bytes, 0x3A9, 1);  // SVOD
    const fs::path svod = WriteTemp("svod", bytes);
    CHECK_FALSE(StfsReader::Open(svod, &error));
    CHECK(error == "not an STFS package");
    fs::remove(junk);
    fs::remove(svod);
}
