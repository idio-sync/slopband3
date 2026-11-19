#include "deluxe_own_player.h"

namespace band3::deluxe_own_player {

namespace {

// DataNode types (src/Game/DataNode.h)
constexpr uint32_t kVar = 2, kSymbol = 5, kArray = 16, kCommand = 17, kProperty = 19;

// DataArray: mNodes, mFile, then shorts mSize and mRefs; a DataNode: value, type
constexpr uint32_t kNodes = 0x0, kSize = 0x8, kRefs = 0xA;
constexpr uint32_t kNodeSize = 8;

// scripts nest a few levels; this only stops an array that holds itself
constexpr int kMaxDepth = 32;

uint32_t Load32(const uint8_t* base, uint32_t addr) {
    const uint8_t* p = base + addr;
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    uint8_t* p = base + addr;
    p[0] = uint8_t(value >> 24), p[1] = uint8_t(value >> 16), p[2] = uint8_t(value >> 8);
    p[3] = uint8_t(value);
}

int16_t Load16(const uint8_t* base, uint32_t addr) {
    return int16_t((base[addr] << 8) | base[addr + 1]);
}

void Store16(uint8_t* base, uint32_t addr, int16_t value) {
    base[addr] = uint8_t(uint16_t(value) >> 8), base[addr + 1] = uint8_t(value);
}

int Size(const uint8_t* base, uint32_t array) {
    return Load32(base, array + kNodes) ? Load16(base, array + kSize) : 0;
}

uint32_t Node(const uint8_t* base, uint32_t array, int i) {
    return Load32(base, array + kNodes) + i * kNodeSize;
}

uint32_t Type(const uint8_t* base, uint32_t node) { return Load32(base, node + 4); }
uint32_t Value(const uint8_t* base, uint32_t node) { return Load32(base, node); }

// arrays the walk goes into: (...) and {...}, not a property's path
bool HoldsScript(uint32_t type) { return type == kArray || type == kCommand; }

// (hit ...): an array whose first node is the symbol hit
uint32_t HitHandler(const uint8_t* base, uint32_t command, const Names& names) {
    for (int i = 0; i < Size(base, command); ++i) {
        const uint32_t node = Node(base, command, i);
        const uint32_t array = Value(base, node);
        if (Type(base, node) != kArray || !array || Size(base, array) < 1) continue;
        const uint32_t first = Node(base, array, 0);
        if (Type(base, first) == kSymbol && Value(base, first) == names.hit) return array;
    }
    return 0;
}

// a [player] in `array`: a property node whose path is the symbol player alone
uint32_t OwnPlayer(const uint8_t* base, uint32_t array, const Names& names, int depth) {
    if (depth > kMaxDepth) return 0;
    for (int i = 0; i < Size(base, array); ++i) {
        const uint32_t node = Node(base, array, i);
        const uint32_t type = Type(base, node), value = Value(base, node);
        if (!value) continue;
        if (type == kProperty && Size(base, value) == 1) {
            const uint32_t step = Node(base, value, 0);
            if (Type(base, step) == kSymbol && Value(base, step) == names.player) return value;
        } else if (HoldsScript(type)) {
            if (const uint32_t path = OwnPlayer(base, value, names, depth + 1)) return path;
        }
    }
    return 0;
}

// the $player nodes throughout `array`, each made [player] (`path`) unless
// `path` is 0
int Replace(uint8_t* base, uint32_t array, const Names& names, uint32_t path, int depth) {
    if (depth > kMaxDepth) return 0;
    int found = 0;
    for (int i = 0; i < Size(base, array); ++i) {
        const uint32_t node = Node(base, array, i);
        const uint32_t type = Type(base, node), value = Value(base, node);
        if (type == kVar && value == names.player_var) {
            ++found;
            if (!path) continue;
            // a property node holds its path, as the game's DataNode copies do
            Store32(base, node, path);
            Store32(base, node + 4, kProperty);
            Store16(base, path + kRefs, int16_t(Load16(base, path + kRefs) + 1));
        } else if (HoldsScript(type) && value) {
            found += Replace(base, value, names, path, depth + 1);
        }
    }
    return found;
}

}  // namespace

bool IsCallbackFile(std::string_view file) {
    constexpr std::string_view kFile = "dx/track/callbacks/dx_track_callbacks.dta";
    if (file == kFile) return true;
    return file.size() > kFile.size() && file.ends_with(kFile) &&
           file[file.size() - kFile.size() - 1] == '/';
}

Result UseOwnPlayer(uint8_t* base, uint32_t command, const Names& names) {
    Result result;
    if (!command) return result;
    const uint32_t hit = HitHandler(base, command, names);
    if (!hit) return result;
    result.hit_handler = true;
    result.global_player = Replace(base, hit, names, 0, 0);
    const uint32_t path = OwnPlayer(base, hit, names, 0);
    if (!path) return result;
    result.own_player = true;
    if (result.global_player) result.replaced = Replace(base, hit, names, path, 0);
    return result;
}

}  // namespace band3::deluxe_own_player
