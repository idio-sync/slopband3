#include "heap_track.h"
#include "src/sdk_compat/filesystem.h"
#include "src/app_folder.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

// A diagnostic for heap growth over a long session (BAND3_HEAP_TRACK=1): every
// block MemHeap::Alloc hands out, with the guest return addresses that asked
// for it, until MemHeap::Free takes it back. Dump writes the live blocks
// grouped by heap and caller to logs/heap_track-<n>-<when>.csv, so two dumps
// from the same point in the game (a song starting) diff to what stayed.

// The small-object pool (PoolAlloc, up to 512 bytes) gets the same: its nodes
// come out of 50 KB chunks of main that are never given back, so a pool that
// outgrows its first chunk (mem.dta's big_hunk) leaves them all through main.

extern "C" void __imp__MemHeap__Alloc(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MemHeap__Free(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PoolAlloc(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PoolFree(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__XPhysicalAlloc(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__XPhysicalFree(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kHeaps = 0x82E06BA8;  // Heap[], heap_report.cpp's
constexpr uint32_t kHeapStride = 36;
// the pool's ChunkAllocator*: 32 FixedSizeAlloc*, one per 16-byte size class
constexpr uint32_t kChunkAllocator = 0x82E0699C;
constexpr int kPoolClasses = 32;
// FixedSizeAlloc::RawAlloc's chunk: bytes handed out over the run, its end
// and where the next node comes from
constexpr uint32_t kPoolRawTotal = 0x82E06994;
constexpr uint32_t kPoolRawEnd = 0x82E069A0;
constexpr uint32_t kPoolRawNext = 0x82E069A4;
// a heap column for pool nodes in the dumps
constexpr uint32_t kPoolHeap = 99;
// and for physical memory (XPhysicalAlloc: RB3's PhysicalAlloc and XMemAlloc's
// physical blocks, outside every heap: textures, vertex and audio buffers)
constexpr uint32_t kPhysicalHeap = 98;
// DataNode::Load's PoolAllocs of a loaded array's DataArray (an array,
// command or property node) and of a string or glob's, by return address
constexpr uint32_t kLoadArrayAt = 0x8274BA88;
constexpr uint32_t kLoadGlobAt = 0x8274BA40;
constexpr int kFrames = 8;
// the allocator itself (pools, MemHeap, MemAlloc, MemRealloc and friends):
// frames in here say nothing about who asked
constexpr uint32_t kAllocatorBegin = 0x827BA000;
constexpr uint32_t kAllocatorEnd = 0x827BD400;

// a script command, by its DataArray's file (a Symbol: its string's guest
// address) and line
struct ScriptAt {
    uint32_t file = 0;
    uint32_t line = 0;
};

struct Block {
    std::array<uint32_t, kFrames> frames{};
    uint32_t heap = 0;
    uint32_t seq = 0;
    // the innermost script command running when it was allocated, if any
    ScriptAt script;
    // a MemHeap block's bytes, from its header
    uint32_t bytes = 0;
    // the file a DirLoader was loading when it was allocated (g_files), 0 none
    uint32_t file = 0;
};

// the files DirLoaders load, by the number Block::file holds; under g_mutex
std::vector<std::string> g_files{""};
std::unordered_map<std::string, uint32_t> g_file_ids;
// the file this thread's DirLoader is loading
thread_local uint32_t t_file = 0;

// bytes live and the most live since the last dump, per MemHeap (0-15), the
// pool (16) and physical memory (17): the high-water marks song loads reach,
// which the dumps at a song's start and end miss
constexpr int kPoolSlot = 16;
constexpr int kPhysicalSlot = 17;
constexpr int kSlots = 18;
std::array<int64_t, kSlots> g_slot_live{};
std::array<int64_t, kSlots> g_slot_peak{};
std::array<int64_t, kSlots> g_slot_peak_ever{};

void SlotAdd(int slot, int64_t bytes) {
    if (slot < 0 || slot >= kSlots) return;
    g_slot_live[slot] += bytes;
    g_slot_peak[slot] = std::max(g_slot_peak[slot], g_slot_live[slot]);
    g_slot_peak_ever[slot] = std::max(g_slot_peak_ever[slot], g_slot_live[slot]);
}

// the script command each thread is running, innermost
thread_local ScriptAt t_script;

const bool g_enabled = [] {
    const char* v = std::getenv("BAND3_HEAP_TRACK");
    return v && *v && *v != '0';
}();
const bool g_layout_main = [] {
    const char* v = std::getenv("BAND3_HEAP_TRACK_LAYOUT");
    return v && *v && *v != '0';
}();
std::mutex g_mutex;
std::unordered_map<uint32_t, Block> g_live;
// pool nodes, with their size class's bytes in Block::heap's place
std::unordered_map<uint32_t, Block> g_pool_live;
// physical blocks, with their bytes in Block::heap's place
std::unordered_map<uint32_t, Block> g_physical_live;
uint32_t g_seq = 0;
int g_dumps = 0;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

bool IsStack(uint32_t addr) { return addr >= 0x70000000 && addr < 0x80000000 && !(addr & 3); }
bool IsCode(uint32_t addr) { return addr >= 0x82000000 && addr < 0x83000000; }

// the return addresses above MemHeap::Alloc, past the allocator's own: its
// caller's frame is ctx.r1, each frame's first word links to the one above,
// and a function saves its return address 8 bytes below its caller's frame
std::array<uint32_t, kFrames> Callers(const PPCContext& ctx, uint8_t* base) {
    std::array<uint32_t, kFrames> out{};
    int n = 0;
    auto add = [&](uint32_t ret) {
        if (n < kFrames && !(ret >= kAllocatorBegin && ret < kAllocatorEnd)) out[n++] = ret;
    };
    add(ctx.lr);
    uint32_t frame = ctx.r1.u32;
    for (int depth = 0; depth < 32 && n < kFrames && IsStack(frame); depth++) {
        const uint32_t up = Load32(base, frame);
        if (!IsStack(up) || up <= frame) break;
        const uint32_t ret = Load32(base, up - 8);
        if (!IsCode(ret)) break;
        add(ret);
        frame = up;
    }
    return out;
}

}

extern "C" REX_FUNC(MemHeap__Alloc)
{
    if (!g_enabled) {
        __imp__MemHeap__Alloc(ctx, base);
        return;
    }
    const uint32_t heap = (ctx.r3.u32 - kHeaps) / kHeapStride;
    const auto frames = Callers(ctx, base);
    __imp__MemHeap__Alloc(ctx, base);
    if (ctx.r3.u32) {
        // the block's header word, before it: its size in words from bit 8
        const uint32_t bytes = ((Load32(base, ctx.r3.u32 - 4) >> 8) & 0xFFFFFF) * 4;
        std::lock_guard lock(g_mutex);
        g_live.insert_or_assign(ctx.r3.u32, Block{frames, heap, g_seq++, t_script, bytes, t_file});
        SlotAdd(int(heap), bytes);
    }
}

extern "C" REX_FUNC(MemHeap__Free)
{
    if (g_enabled) {
        std::lock_guard lock(g_mutex);
        if (auto it = g_live.find(ctx.r4.u32); it != g_live.end()) {
            SlotAdd(int(it->second.heap), -int64_t(it->second.bytes));
            g_live.erase(it);
        }
    }
    __imp__MemHeap__Free(ctx, base);
}

extern "C" REX_FUNC(PoolAlloc)
{
    if (!g_enabled) {
        __imp__PoolAlloc(ctx, base);
        return;
    }
    // the size class's bytes: PoolAlloc picks it as (size - 1) >> 4
    const uint32_t bytes = ((ctx.r3.u32 - 1) / 16 + 1) * 16;
    const auto frames = Callers(ctx, base);
    __imp__PoolAlloc(ctx, base);
    if (ctx.r3.u32) {
        std::lock_guard lock(g_mutex);
        g_pool_live[ctx.r3.u32] = Block{frames, bytes, g_seq++, t_script, 0, t_file};
        SlotAdd(kPoolSlot, bytes);
    }
}

extern "C" REX_FUNC(PoolFree)
{
    if (g_enabled) {
        std::lock_guard lock(g_mutex);
        if (auto it = g_pool_live.find(ctx.r4.u32); it != g_pool_live.end()) {
            SlotAdd(kPoolSlot, -int64_t(it->second.heap));
            g_pool_live.erase(it);
        }
    }
    __imp__PoolFree(ctx, base);
}

// XPhysicalAlloc(size, highest address, alignment, protect)
extern "C" REX_FUNC(XPhysicalAlloc)
{
    if (!g_enabled) {
        __imp__XPhysicalAlloc(ctx, base);
        return;
    }
    const uint32_t bytes = ctx.r3.u32;
    const auto frames = Callers(ctx, base);
    __imp__XPhysicalAlloc(ctx, base);
    if (ctx.r3.u32) {
        std::lock_guard lock(g_mutex);
        g_physical_live[ctx.r3.u32] = Block{frames, bytes, g_seq++, t_script, 0, t_file};
        SlotAdd(kPhysicalSlot, bytes);
    }
}

extern "C" REX_FUNC(XPhysicalFree)
{
    if (g_enabled) {
        std::lock_guard lock(g_mutex);
        if (auto it = g_physical_live.find(ctx.r3.u32); it != g_physical_live.end()) {
            SlotAdd(kPhysicalSlot, -int64_t(it->second.heap));
            g_physical_live.erase(it);
        }
    }
    __imp__XPhysicalFree(ctx, base);
}

// DirLoader::PollLoading(this): every step of a milo's load (header, objects,
// resources, PostLoad's textures) runs under it, so what's allocated meanwhile
// is tagged with the file, its path's chars at this+0x14 (GetFilePath's)
extern "C" void __imp__DirLoader__PollLoading(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(DirLoader__PollLoading)
{
    if (!g_enabled || !ctx.r3.u32) {
        __imp__DirLoader__PollLoading(ctx, base);
        return;
    }
    thread_local std::string last_name;
    thread_local uint32_t last_id = 0;
    const uint32_t chars = Load32(base, ctx.r3.u32 + 0x14);
    uint32_t id = 0;
    if (chars >= 0x10000 && chars < 0xA0000000) {
        const char* text = rex::memory::GuestPtr<const char*>(base, chars);
        const size_t len = strnlen(text, 260);
        if (last_id && last_name.size() == len && last_name.compare(0, len, text, len) == 0) {
            id = last_id;
        } else {
            std::string name(text, len);
            std::lock_guard lock(g_mutex);
            auto [it, fresh] = g_file_ids.try_emplace(name, uint32_t(g_files.size()));
            if (fresh) g_files.push_back(name);
            id = it->second;
            last_name = std::move(name);
            last_id = id;
        }
    }
    const uint32_t outer = t_file;
    t_file = id;
    __imp__DirLoader__PollLoading(ctx, base);
    t_file = outer;
}

namespace band3::heap_track {

bool Enabled() { return g_enabled; }

// the command's DataArray: its file Symbol at +4, its line at +0xC
ScriptScope::ScriptScope(uint8_t* base, uint32_t command) {
    if (!g_enabled || !command) return;
    active_ = true;
    outer_file_ = t_script.file;
    outer_line_ = t_script.line;
    t_script.file = Load32(base, command + 4);
    t_script.line = *rex::memory::GuestPtr<rex::BE<uint16_t>*>(base, command + 0xC);
}

ScriptScope::~ScriptScope() {
    if (!active_) return;
    t_script.file = outer_file_;
    t_script.line = outer_line_;
}

std::string Dump(uint8_t* base, const char* when) {
    if (!g_enabled) return {};
    struct Group {
        uint64_t count = 0;
        uint64_t bytes = 0;
        uint32_t newest = 0;
        // the newest block, and its size, for a look at what's in it
        uint32_t sample = 0;
        uint32_t sample_bytes = 0;
    };
    auto add = [](Group& g, uint32_t ptr, const Block& b, uint64_t bytes) {
        g.count++;
        g.bytes += bytes;
        if (b.seq >= g.newest) {
            g.newest = b.seq;
            g.sample = ptr;
            g.sample_bytes = uint32_t(bytes);
        }
    };
    std::map<std::pair<uint32_t, std::array<uint32_t, kFrames>>, Group> groups;
    // the same blocks by the script command that was running: heap, file, line
    std::map<std::array<uint32_t, 3>, Group> scripts;
    // the DataArrays a script command's file read made (read_file and the
    // like), to decode below
    std::vector<std::pair<uint32_t, ScriptAt>> loaded_arrays;
    // main's (heap 0's) live blocks as [start, end), for the gaps between them
    std::vector<std::pair<uint32_t, uint32_t>> main_blocks;
    uint64_t total = 0;
    size_t live = 0;
    uint64_t physical_bytes = 0;
    size_t physical_blocks = 0;
    std::array<int64_t, kSlots> peaks{}, peaks_ever{}, lives{};
    // the char heap's live blocks (and main's with BAND3_HEAP_TRACK_LAYOUT=1)
    // in address order, for what splits its free space
    struct Placed {
        uint32_t start;
        uint32_t bytes;
        const Block* block;
    };
    std::vector<Placed> layout;
    std::vector<std::string> layout_rows;
    std::map<std::pair<uint32_t, uint32_t>, std::pair<uint64_t, uint64_t>> by_file;
    std::vector<std::string> file_names;
    int n = 0;
    {
        std::lock_guard lock(g_mutex);
        live = g_live.size();
        for (const auto& [ptr, b] : g_live) {
            // the block's header word, before it: its size in words from bit 8
            const uint64_t bytes = uint64_t((Load32(base, ptr - 4) >> 8) & 0xFFFFFF) * 4;
            add(groups[{b.heap, b.frames}], ptr, b, bytes);
            if (b.script.file) add(scripts[{b.heap, b.script.file, b.script.line}], ptr, b, bytes);
            total += bytes;
            if (b.heap == 0) main_blocks.push_back({ptr - 4, uint32_t(ptr - 4 + bytes)});
            if (b.heap == 1 || (b.heap == 0 && g_layout_main))
                layout.push_back({ptr - 4, uint32_t(bytes), &b});
        }
        for (const auto& [ptr, b] : g_pool_live) {
            add(groups[{kPoolHeap, b.frames}], ptr, b, b.heap);
            if (b.script.file)
                add(scripts[{kPoolHeap, b.script.file, b.script.line}], ptr, b, b.heap);
            if (b.script.file &&
                (b.frames[0] == kLoadArrayAt || b.frames[0] == kLoadGlobAt))
                loaded_arrays.push_back({ptr, b.script});
        }
        for (const auto& [ptr, b] : g_physical_live) {
            add(groups[{kPhysicalHeap, b.frames}], ptr, b, b.heap);
            if (b.script.file)
                add(scripts[{kPhysicalHeap, b.script.file, b.script.line}], ptr, b, b.heap);
            physical_bytes += b.heap;
        }
        physical_blocks = g_physical_live.size();
        // the blocks by the file a DirLoader was loading: heap column, file
        for (const auto& [ptr, b] : g_live) {
            auto& f = by_file[{b.heap, b.file}];
            f.first++;
            f.second += b.bytes;
        }
        for (const auto& [ptr, b] : g_pool_live) {
            auto& f = by_file[{kPoolHeap, b.file}];
            f.first++;
            f.second += b.heap;
        }
        for (const auto& [ptr, b] : g_physical_live) {
            auto& f = by_file[{kPhysicalHeap, b.file}];
            f.first++;
            f.second += b.heap;
        }
        file_names = g_files;
        // the rows now, while the blocks they point at are still held
        std::sort(layout.begin(), layout.end(),
                  [](const Placed& a, const Placed& b) { return a.start < b.start; });
        layout_rows.reserve(layout.size());
        char row[160];
        for (const auto& p : layout) {
            const auto& f = p.block->frames;
            std::snprintf(row, sizeof(row), "%u,%08X,%u,%u,%08X,%08X,%08X,%08X\n", p.block->heap,
                          p.start, p.bytes, p.block->seq, f[0], f[1], f[2], f[3]);
            layout_rows.emplace_back(row);
        }
        n = ++g_dumps;
        peaks = g_slot_peak;
        peaks_ever = g_slot_peak_ever;
        lives = g_slot_live;
        g_slot_peak = g_slot_live;
    }
    // main's free space as the gaps between its live blocks: Heap's start
    // address at +4, its size in words at +0xC
    const uint32_t main_start = Load32(base, kHeaps + 4);
    const uint32_t main_end = main_start + Load32(base, kHeaps + 0xC) * 4;
    std::sort(main_blocks.begin(), main_blocks.end());
    uint64_t gap_bytes = 0, gap_largest = 0, gaps = 0;
    uint32_t at = main_start;
    auto gap = [&](uint32_t to) {
        if (to > at) {
            gap_bytes += to - at;
            gap_largest = std::max<uint64_t>(gap_largest, to - at);
            gaps++;
        }
    };
    for (const auto& [start, end] : main_blocks) {
        if (start < main_start || end > main_end) continue;
        gap(start);
        at = std::max(at, end);
    }
    gap(main_end);
    std::vector<std::pair<const decltype(groups)::key_type*, const Group*>> sorted;
    sorted.reserve(groups.size());
    for (const auto& [key, g] : groups) sorted.push_back({&key, &g});
    std::sort(sorted.begin(), sorted.end(),
              [](const auto& a, const auto& b) { return a.second->bytes > b.second->bytes; });

    const std::filesystem::path dir = band3::AppFolder() / "logs";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string name = when;
    std::replace(name.begin(), name.end(), ' ', '_');
    const std::filesystem::path path =
        dir / ("heap_track-" + std::to_string(n) + "-" + name + ".csv");
    // guest bytes as CSV-safe text, up to len of them or a NUL if stop_at_nul
    auto text = [&](std::ostream& out, uint32_t addr, uint32_t len, bool stop_at_nul) {
        for (uint32_t i = 0; i < len; i++) {
            const char c = char(*rex::memory::GuestPtr<uint8_t*>(base, addr + i));
            if (stop_at_nul && !c) break;
            out << (c >= 0x20 && c < 0x7F && c != ',' && c != '"' ? c : '.');
        }
    };
    std::ofstream file(path, std::ios::binary);
    file << "heap,count,bytes,newest";
    for (int i = 0; i < kFrames; i++) file << ",f" << i;
    file << ",sample\n";
    char hex[16];
    for (const auto& [key, g] : sorted) {
        file << key->first << "," << g->count << "," << g->bytes << "," << g->newest;
        for (uint32_t f : key->second) {
            std::snprintf(hex, sizeof(hex), "%08X", f);
            file << "," << hex;
        }
        // the newest block's first bytes as text, for strings and names: it may
        // have been freed since the lock, which only makes the sample stale
        file << ",";
        text(file, g->sample, std::min<uint32_t>(64, g->sample_bytes), false);
        file << "\n";
    }
    // by script command: file is a Symbol, its string's guest address
    {
        std::vector<std::pair<const std::array<uint32_t, 3>*, const Group*>> by_bytes;
        for (const auto& [key, g] : scripts) by_bytes.push_back({&key, &g});
        std::sort(by_bytes.begin(), by_bytes.end(),
                  [](const auto& a, const auto& b) { return a.second->bytes > b.second->bytes; });
        std::ofstream out(dir / ("heap_track-" + std::to_string(n) + "-" + name + "-script.csv"),
                          std::ios::binary);
        out << "heap,file,line,count,bytes,newest,sample\n";
        for (const auto& [key, g] : by_bytes) {
            out << (*key)[0] << ",";
            // a Symbol's string is in the image or a heap, never low or in the stacks
            if (((*key)[1] >= 0x10000 && (*key)[1] < 0x70000000) || IsCode((*key)[1]))
                text(out, (*key)[1], 160, true);
            out << "," << (*key)[2] << "," << g->count << "," << g->bytes << "," << g->newest
                << ",";
            text(out, g->sample, std::min<uint32_t>(64, g->sample_bytes), false);
            out << "\n";
        }
    }
    // the DataArrays script commands' file reads made that are still live, by
    // what they are: a DataArray is its nodes at +0, its file Symbol +4, its
    // size (negative for a string's bytes) +8, its refs +10 and line +12; a
    // node is its value then its type (5 a symbol)
    {
        auto str = [&](uint32_t addr) {
            std::ostringstream s;
            if ((addr >= 0x10000 && addr < 0x70000000) || IsCode(addr)) text(s, addr, 48, true);
            return s.str();
        };
        std::map<std::tuple<uint32_t, uint32_t, std::string, int, int, std::string, int>,
                 uint64_t>
            kinds;
        for (const auto& [ptr, at] : loaded_arrays) {
            const int size = int16_t(*rex::memory::GuestPtr<rex::BE<uint16_t>*>(base, ptr + 8));
            const int refs = *rex::memory::GuestPtr<rex::BE<uint16_t>*>(base, ptr + 10);
            const int line = *rex::memory::GuestPtr<rex::BE<uint16_t>*>(base, ptr + 12);
            std::string first;
            const uint32_t nodes = Load32(base, ptr);
            if (size > 0 && nodes) {
                const uint32_t type = Load32(base, nodes + 4);
                first = type == 5 ? str(Load32(base, nodes)) : "<type " + std::to_string(type) + ">";
            } else if (size < 0 && nodes) {
                first = "\"" + str(nodes) + "\"";
            }
            // the source line only for empty arrays, which say nothing else
            kinds[{at.file, at.line, str(Load32(base, ptr + 4)), size < 0 ? -1 : size, refs,
                   first, size == 0 ? line : -1}]++;
        }
        std::ofstream out(dir / ("heap_track-" + std::to_string(n) + "-" + name + "-arrays.csv"),
                          std::ios::binary);
        out << "script,line,file,size,refs,first,array_line,count\n";
        for (const auto& [k, count] : kinds)
            out << str(std::get<0>(k)) << "," << std::get<1>(k) << "," << std::get<2>(k) << ","
                << std::get<3>(k) << "," << std::get<4>(k) << "," << std::get<5>(k) << ","
                << std::get<6>(k) << "," << count << "\n";
    }
    REXLOG_INFO("Heap track #{} ({}): {} live blocks, {} bytes, {} callers; main {} bytes free "
                "in {} gaps, the largest {} -> {}",
                n, when, live, total, groups.size(), gap_bytes, gaps, gap_largest,
                path.string());
    REXLOG_INFO("Heap track #{} ({}): physical {} bytes in {} blocks", n, when, physical_bytes,
                physical_blocks);
    {
        std::ofstream out(dir / ("heap_track-" + std::to_string(n) + "-" + name + "-files.csv"),
                          std::ios::binary);
        out << "heap,file,count,bytes\n";
        for (const auto& [key, v] : by_file)
            out << key.first << "," << (key.second < file_names.size() ? file_names[key.second] : "?")
                << "," << v.first << "," << v.second << "\n";
    }
    {
        std::ofstream out(dir / ("heap_track-" + std::to_string(n) + "-" + name + "-layout.csv"),
                          std::ios::binary);
        out << "heap,start,bytes,seq,f0,f1,f2,f3\n";
        for (const auto& r : layout_rows) out << r;
        // each heap's bounds: Heap's start address at +4, its size in words at +0xC
        for (uint32_t h = 0; h < 2; h++) {
            const uint32_t start = Load32(base, kHeaps + h * kHeapStride + 4);
            const uint32_t end = start + Load32(base, kHeaps + h * kHeapStride + 0xC) * 4;
            std::snprintf(hex, sizeof(hex), "%08X", start);
            out << "# heap " << h << " start " << hex;
            std::snprintf(hex, sizeof(hex), "%08X", end);
            out << " end " << hex << "\n";
        }
    }
    // the most each held since the last dump, and since the start; only what
    // was allocated while tracking (from boot) counts
    REXLOG_INFO("Heap track #{} ({}): peak since last dump / ever / now, bytes: main {} / {} / {}; "
                "char {} / {} / {}; pool {} / {} / {}; physical {} / {} / {}",
                n, when, peaks[0], peaks_ever[0], lives[0], peaks[1], peaks_ever[1], lives[1],
                peaks[kPoolSlot], peaks_ever[kPoolSlot], lives[kPoolSlot], peaks[kPhysicalSlot],
                peaks_ever[kPhysicalSlot], lives[kPhysicalSlot]);

    // the pool by size class, from its FixedSizeAllocs: node size in words
    // at +4, live nodes +8, the most ever live +12, refills +16 of +24 nodes
    const uint32_t chunk_alloc = Load32(base, kChunkAllocator);
    if (chunk_alloc) {
        std::ofstream pool(dir / ("heap_track-" + std::to_string(n) + "-" + name + "-pool.csv"),
                           std::ios::binary);
        pool << "class,live,peak,capacity\n";
        uint64_t live_bytes = 0, peak_bytes = 0, capacity_bytes = 0;
        for (int i = 0; i < kPoolClasses; i++) {
            const uint32_t fsa = Load32(base, chunk_alloc + i * 4);
            if (!fsa) continue;
            const uint32_t node = Load32(base, fsa + 4) * 4;
            const uint32_t n_live = Load32(base, fsa + 8);
            const uint32_t n_peak = Load32(base, fsa + 12);
            const uint32_t n_cap = Load32(base, fsa + 16) * Load32(base, fsa + 24);
            pool << node << "," << n_live << "," << n_peak << "," << n_cap << "\n";
            live_bytes += uint64_t(n_live) * node;
            peak_bytes += uint64_t(n_peak) * node;
            capacity_bytes += uint64_t(n_cap) * node;
        }
        REXLOG_INFO("Heap track #{} ({}): pool {} bytes live, {} at the most, {} carved into "
                    "nodes; RawAlloc has handed out {} bytes, {} left in its current chunk",
                    n, when, live_bytes, peak_bytes, capacity_bytes,
                    Load32(base, kPoolRawTotal),
                    Load32(base, kPoolRawEnd) - Load32(base, kPoolRawNext));
    }
    return path.string();
}

}
