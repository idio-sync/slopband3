// Checks the walk that points Rock Band 3 Deluxe's note callbacks at their own
// player (src/Game/deluxe_own_player.h) on scripts laid out as the game parses
// them: DataArrays and DataNodes, big-endian, in a stand-in for guest memory.

#include <doctest/doctest.h>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>
#include "src/Game/deluxe_own_player.h"

using namespace band3::deluxe_own_player;

namespace {

constexpr uint32_t kInt = 0, kVar = 2, kSymbol = 5, kArray = 16, kCommand = 17, kProperty = 19;

struct Node {
    uint32_t type;
    uint32_t value;
};

// guest memory: addresses are offsets into `bytes`, 0 left unused
struct Guest {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x10000);
    uint32_t next = 0x100;

    uint8_t* base() { return bytes.data(); }

    uint32_t Alloc(uint32_t size) {
        const uint32_t at = next;
        next += (size + 15) & ~15u;
        REQUIRE(next <= bytes.size());
        return at;
    }
    void Store32(uint32_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) bytes[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
    }
    void Store16(uint32_t at, uint16_t v) {
        bytes[at] = static_cast<uint8_t>(v >> 8);
        bytes[at + 1] = static_cast<uint8_t>(v);
    }
    uint32_t Load32(uint32_t at) const {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v = (v << 8) | bytes[at + i];
        return v;
    }
    int16_t Load16(uint32_t at) const {
        return static_cast<int16_t>((bytes[at] << 8) | bytes[at + 1]);
    }

    // a symbol: its string's address, one per name
    uint32_t Sym(const std::string& name) {
        for (auto& [n, at] : symbols)
            if (n == name) return at;
        const uint32_t at = Alloc(static_cast<uint32_t>(name.size()) + 1);
        std::memcpy(&bytes[at], name.c_str(), name.size() + 1);
        symbols.push_back({name, at});
        return at;
    }
    std::vector<std::pair<std::string, uint32_t>> symbols;

    // a DataArray: mNodes, mFile, mSize, mRefs, mLine, mDeprecated
    uint32_t Array(std::initializer_list<Node> nodes) {
        const uint32_t array = Alloc(16);
        const uint32_t at = Alloc(static_cast<uint32_t>(nodes.size()) * 8);
        uint32_t i = 0;
        for (const Node& n : nodes) {
            Store32(at + i * 8, n.value);
            Store32(at + i * 8 + 4, n.type);
            ++i;
        }
        Store32(array, at);
        Store32(array + 4, Sym("dx/track/callbacks/dx_track_callbacks.dta"));
        Store16(array + 8, static_cast<uint16_t>(nodes.size()));
        Store16(array + 10, 1);
        return array;
    }
    Node NodeAt(uint32_t array, int i) const {
        const uint32_t at = Load32(array) + i * 8;
        return {Load32(at + 4), Load32(at)};
    }
    int16_t Refs(uint32_t array) const { return Load16(array + 10); }

    Node S(const std::string& name) { return {kSymbol, Sym(name)}; }
};

Node A(uint32_t array) { return {kArray, array}; }
Node C(uint32_t array) { return {kCommand, array}; }
Node P(uint32_t array) { return {kProperty, array}; }
Node V(uint32_t var) { return {kVar, var}; }

// Deluxe's dx_create_instrument_callback before 2026-11-18, cut down to the
// nodes that matter: {new Object <name> (player none) (hit ($gem_id) {do ($diff
// {switch {{$player get_user} get_difficulty_sym} ...})} {if_else {< $next_gem
// {[player] get_gem_count}} ...} ...) (miss ... {$player get_user} ...)}
struct OldDeluxe {
    Guest g;
    Names names;
    uint32_t gem_id_var, next_gem_var;
    uint32_t player_path;       // [player]'s array: (player)
    uint32_t get_user_cmd;      // {$player get_user} in hit
    uint32_t task_get_user;     // {$player get_user} in hit's thread_task
    uint32_t miss_get_user;     // {$player get_user} in miss
    uint32_t command;           // {new Object ...}

    OldDeluxe() {
        gem_id_var = g.Alloc(8);
        next_gem_var = g.Alloc(8);
        names.player_var = g.Alloc(8);
        names.hit = g.Sym("hit");
        names.player = g.Sym("player");

        player_path = g.Array({g.S("player")});
        get_user_cmd = g.Array({V(names.player_var), g.S("get_user")});
        const uint32_t diff_cmd = g.Array({C(get_user_cmd), g.S("get_difficulty_sym")});
        const uint32_t sw = g.Array({g.S("switch"), C(diff_cmd),
                                     A(g.Array({g.S("expert"), g.S("kDifficultyExpert")}))});
        const uint32_t diff = g.Array({V(g.Alloc(8)), C(sw)});
        const uint32_t do_cmd = g.Array({g.S("do"), A(diff)});
        const uint32_t gem_count = g.Array({P(player_path), g.S("get_gem_count")});
        const uint32_t less = g.Array({g.S("<"), V(next_gem_var), C(gem_count)});
        const uint32_t if_else = g.Array({g.S("if_else"), C(less), {kInt, 0}, {kInt, 0}});
        task_get_user = g.Array({V(names.player_var), g.S("get_user")});
        const uint32_t task_type = g.Array({C(task_get_user), g.S("get_track_type")});
        const uint32_t task_script = g.Array({g.S("script"), C(task_type)});
        const uint32_t task = g.Array({g.S("thread_task"), g.S("kTaskBeats"), A(task_script)});
        const uint32_t set_gem = g.Array({g.S("set"), V(gem_id_var), V(gem_id_var)});
        const uint32_t hit = g.Array({g.S("hit"), A(g.Array({V(gem_id_var)})), C(set_gem),
                                      C(do_cmd), C(if_else), C(task)});

        miss_get_user = g.Array({V(names.player_var), g.S("get_user")});
        const uint32_t miss = g.Array({g.S("miss"), C(miss_get_user)});

        command = g.Array({g.S("new"), g.S("Object"), g.S("fc_guitar_callback"),
                           A(g.Array({g.S("player"), g.S("none")})), A(hit), A(miss)});
    }
};

}  // namespace

TEST_CASE("Deluxe's callback file is told by its path") {
    CHECK(IsCallbackFile("dx/track/callbacks/dx_track_callbacks.dta"));
    CHECK(IsCallbackFile("ark/dx/track/callbacks/dx_track_callbacks.dta"));
    CHECK_FALSE(IsCallbackFile("dx/track/textures/dx_track_texture_funcs.dta"));
    CHECK_FALSE(IsCallbackFile("my_dx_track_callbacks.dta"));
    CHECK_FALSE(IsCallbackFile(""));
}

TEST_CASE("the hit handler's $player becomes its own [player]") {
    OldDeluxe d;
    const int16_t refs = d.g.Refs(d.player_path);

    const Result r = UseOwnPlayer(d.g.base(), d.command, d.names);

    CHECK(r.hit_handler);
    CHECK(r.own_player);
    CHECK(r.global_player == 2);
    CHECK(r.replaced == 2);  // the switch's and the thread task's
    for (uint32_t cmd : {d.get_user_cmd, d.task_get_user}) {
        const Node n = d.g.NodeAt(cmd, 0);
        CHECK(n.type == kProperty);
        CHECK(n.value == d.player_path);
    }
    // each copy holds the shared (player) array, as the game's copies do
    CHECK(d.g.Refs(d.player_path) == refs + 2);
}

TEST_CASE("only the hit handler's $player, and no other variable") {
    OldDeluxe d;
    UseOwnPlayer(d.g.base(), d.command, d.names);

    // miss isn't what Deluxe changed, and $gem_id is the handler's own
    const Node miss = d.g.NodeAt(d.miss_get_user, 0);
    CHECK(miss.type == kVar);
    CHECK(miss.value == d.names.player_var);
    const uint32_t hit = d.g.NodeAt(d.command, 4).value;
    const uint32_t args = d.g.NodeAt(hit, 1).value;
    CHECK(d.g.NodeAt(args, 0).type == kVar);
    CHECK(d.g.NodeAt(args, 0).value == d.gem_id_var);
    // the (player none) property definition stays a symbol
    const uint32_t def = d.g.NodeAt(d.command, 3).value;
    CHECK(d.g.NodeAt(def, 0).type == kSymbol);
}

TEST_CASE("doing it again changes nothing more") {
    OldDeluxe d;
    UseOwnPlayer(d.g.base(), d.command, d.names);
    const int16_t refs = d.g.Refs(d.player_path);

    const Result again = UseOwnPlayer(d.g.base(), d.command, d.names);

    CHECK(again.hit_handler);
    CHECK(again.global_player == 0);
    CHECK(again.replaced == 0);
    CHECK(d.g.Refs(d.player_path) == refs);
}

TEST_CASE("Deluxe since 2026-11-18 reads [player] already: nothing to change") {
    Guest g;
    Names names{g.Sym("hit"), g.Sym("player"), g.Alloc(8)};
    const uint32_t path = g.Array({g.S("player")});
    const uint32_t get_user = g.Array({P(path), g.S("get_user")});
    const uint32_t hit = g.Array({g.S("hit"), C(g.Array({C(get_user), g.S("get_difficulty_sym")}))});
    const uint32_t command = g.Array({g.S("new"), g.S("Object"), g.S("fc_drum_callback"), A(hit)});

    const Result r = UseOwnPlayer(g.base(), command, names);

    CHECK(r.hit_handler);
    CHECK(r.own_player);
    CHECK(r.global_player == 0);
    CHECK(r.replaced == 0);
    CHECK(g.NodeAt(get_user, 0).type == kProperty);
}

TEST_CASE("a hit handler that reads no player at all is nothing to change") {
    // Deluxe's fc_callback and dx_streak_callback: hit handlers of their own
    Guest g;
    Names names{g.Sym("hit"), g.Sym("player"), g.Alloc(8)};
    const uint32_t brutal = g.Array({{kVar, g.Alloc(8)}, g.S("brutal")});
    const uint32_t hit = g.Array({g.S("hit"), C(brutal)});
    const uint32_t command = g.Array({g.S("new"), g.S("Object"), g.S("fc_callback"), A(hit)});

    const Result r = UseOwnPlayer(g.base(), command, names);

    CHECK(r.hit_handler);
    CHECK_FALSE(r.own_player);
    CHECK(r.global_player == 0);
    CHECK(r.replaced == 0);
}

TEST_CASE("a hit handler with no [player] to copy is left alone") {
    Guest g;
    Names names{g.Sym("hit"), g.Sym("player"), g.Alloc(8)};
    const uint32_t get_user = g.Array({V(names.player_var), g.S("get_user")});
    const uint32_t hit = g.Array({g.S("hit"), C(get_user)});
    const uint32_t command = g.Array({g.S("new"), g.S("Object"), g.S("other"), A(hit)});

    const Result r = UseOwnPlayer(g.base(), command, names);

    CHECK(r.hit_handler);
    CHECK_FALSE(r.own_player);
    CHECK(r.global_player == 1);  // what's worth a warning
    CHECK(r.replaced == 0);
    CHECK(g.NodeAt(get_user, 0).type == kVar);
}

TEST_CASE("a [player] path that isn't just player isn't copied") {
    Guest g;
    Names names{g.Sym("hit"), g.Sym("player"), g.Alloc(8)};
    const uint32_t path = g.Array({g.S("player"), {kInt, 0}});
    const uint32_t other = g.Array({P(path), g.S("x")});
    const uint32_t get_user = g.Array({V(names.player_var), g.S("get_user")});
    const uint32_t hit = g.Array({g.S("hit"), C(other), C(get_user)});
    const uint32_t command = g.Array({g.S("new"), g.S("Object"), g.S("other"), A(hit)});

    const Result r = UseOwnPlayer(g.base(), command, names);

    CHECK_FALSE(r.own_player);
    CHECK(g.NodeAt(get_user, 0).type == kVar);
}

TEST_CASE("a command with no hit handler, or another object, is left alone") {
    Guest g;
    Names names{g.Sym("hit"), g.Sym("player"), g.Alloc(8)};
    const uint32_t get_user = g.Array({V(names.player_var), g.S("get_user")});
    const uint32_t miss = g.Array({g.S("miss"), C(get_user)});
    const uint32_t command = g.Array({g.S("new"), g.S("Object"), g.S("x"), A(miss)});

    const Result r = UseOwnPlayer(g.base(), command, names);

    CHECK_FALSE(r.hit_handler);
    CHECK(r.replaced == 0);
    CHECK(g.NodeAt(get_user, 0).type == kVar);
    CHECK_FALSE(UseOwnPlayer(g.base(), 0, names).hit_handler);
}

TEST_CASE("an array that holds itself doesn't loop forever") {
    Guest g;
    Names names{g.Sym("hit"), g.Sym("player"), g.Alloc(8)};
    const uint32_t path = g.Array({g.S("player")});
    const uint32_t loop = g.Array({g.S("do"), {kInt, 0}, P(path)});
    // its node 1 is the array itself
    g.Store32(g.Load32(loop) + 8, loop);
    g.Store32(g.Load32(loop) + 12, kCommand);
    const uint32_t hit = g.Array({g.S("hit"), C(loop)});
    const uint32_t command = g.Array({g.S("new"), g.S("Object"), g.S("x"), A(hit)});

    const Result r = UseOwnPlayer(g.base(), command, names);

    CHECK(r.hit_handler);
    CHECK(r.replaced == 0);
}
