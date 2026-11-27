#include "character_sections.h"

#include "src/sdk_compat/cvar.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "src/Content/character_list.h"
#include "src/Content/character_sections.h"
#include "src/Game/Symbol.h"
#include "src/settings.h"

// The overshell's Change Character list in sections: after the game builds
// the list (CharProvider::Reload), its rows are put in the order
// content::ArrangeCharacterList gives, with title rows the game already knows
// (CharacterEntry type 4, which can't be picked). Left and Right, which Rock
// Band 3 Deluxe's script makes jump 5 rows, jump to the previous or next
// section. See docs/superpowers/specs/2026-11-22-overshell-character-sections-design.md.

extern "C" void __imp__CharProvider__Reload(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__UIList__SetSelectedSimulateScroll_827F9008(PPCContext& ctx, uint8_t* base);
REX_EXTERN(Locale__Localize);
REX_EXTERN(UIList__SelectedData);
REX_EXTERN(ProfileMgr__GetProfileForUser);
REX_EXTERN(Profile__GetName);
// vector<CharProvider::CharacterEntry>::push_back, folded with PressRec's (same 20 bytes)
REX_EXTERN(stlpmtx_std__vector_PressRec_stlpmtx_std_StlNodeAlloc_PressRec__push_back);

namespace {

namespace content = band3::content;

constexpr uint32_t kTheLocale = 0x82E07138;      // Locale object
constexpr uint32_t kTheProfileMgr = 0x82DFD818;  // ProfileMgr object

// CharProvider (CharProvider::ct, ::Reload)
constexpr uint32_t kCharProviderVtable = 0x820D75EC;
constexpr uint32_t kProvider_User = 44;       // LocalBandUser*
constexpr uint32_t kProvider_Entries = 48;    // vector<CharacterEntry>: begin, end, capacity
constexpr uint32_t kProvider_StandIns = 61;   // bool: Manage Band's stand-in list
// CharacterEntry, 20 bytes (rb3 decomp CharProvider.h)
constexpr uint32_t kEntrySize = 20;
constexpr uint32_t kEntry_Type = 0;      // 0 none, 1 new, 2 prefab, 3 own, 4 title
constexpr uint32_t kEntry_Token = 8;     // Symbol
constexpr uint32_t kEntry_Current = 16;  // bool
enum EntryType : uint32_t { kNone = 0, kNew = 1, kPrefab = 2, kOwn = 3, kTitle = 4 };
// UIList: its UIListState, whose provider is at +32
constexpr uint32_t kList_State = 392;
constexpr uint32_t kState_Provider = 32;

constexpr std::string_view kTokenPrefix = "b3_charsec_";

uint32_t Load32(uint8_t* base, uint32_t addr) { return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr); }
void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}
const char* GuestStr(uint8_t* base, uint32_t addr) { return addr ? rex::memory::GuestPtr<const char*>(base, addr) : ""; }

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

using Entry = std::array<uint8_t, kEntrySize>;

std::vector<Entry> ReadEntries(uint8_t* base, uint32_t provider) {
    const uint32_t begin = Load32(base, provider + kProvider_Entries);
    const uint32_t end = Load32(base, provider + kProvider_Entries + 4);
    std::vector<Entry> out;
    if (end < begin || (end - begin) % kEntrySize != 0) return out;
    for (uint32_t at = begin; at < end; at += kEntrySize) {
        Entry e;
        std::memcpy(e.data(), base + at, kEntrySize);
        out.push_back(e);
    }
    return out;
}

uint32_t EntryWord(const Entry& e, uint32_t offset) {
    uint32_t v;
    std::memcpy(&v, e.data() + offset, 4);
    return __builtin_bswap32(v);
}
void SetEntryWord(Entry& e, uint32_t offset, uint32_t value) {
    const uint32_t v = __builtin_bswap32(value);
    std::memcpy(e.data() + offset, &v, 4);
}

// the header titles, each with a token of its own; never forgotten, as the
// game keeps the text Locale::Localize hands it
std::mutex g_mutex;
std::map<std::string, std::string> g_token_titles;  // token -> title
std::map<std::string, std::string> g_title_tokens;  // title -> token

std::string TokenFor(const std::string& title) {
    std::lock_guard lock(g_mutex);
    auto found = g_title_tokens.find(title);
    if (found != g_title_tokens.end()) return found->second;
    const std::string token = std::string(kTokenPrefix) + std::to_string(g_title_tokens.size());
    g_title_tokens[title] = token;
    g_token_titles[token] = title;
    return token;
}

// the providers whose rows are in sections (the game thread's)
std::unordered_set<uint32_t> g_sectioned;

std::shared_ptr<const std::set<std::string>> Favorites() {
    static std::mutex mutex;
    static std::shared_ptr<const std::set<std::string>> favorites;
    static std::once_flag following;
    const auto follow = [](std::string_view value) {
        const std::vector<std::string> names = content::SplitFavoriteCharacters(value);
        auto set = std::make_shared<const std::set<std::string>>(names.begin(), names.end());
        std::lock_guard lock(mutex);
        favorites = std::move(set);
    };
    std::call_once(following, [&] {
        rex::cvar::RegisterChangeCallback("favorite_characters",
                                          [follow](std::string_view, std::string_view value) { follow(value); });
        follow(REXCVAR_GET(favorite_characters));
    });
    std::lock_guard lock(mutex);
    return favorites;
}

const content::SectionRules& Rules() {
    static const content::SectionRules rules = content::LoadSectionRules();
    return rules;
}

content::RecentCharacters& Recent() {
    static content::RecentCharacters recent = content::LoadRecentCharacters();
    return recent;
}

// a prefab's title as the game shows it, by its name
std::string TitleOf(PPCContext& ctx, uint8_t* base, uint32_t token) {
    static std::unordered_map<uint32_t, std::string> titles;
    if (const auto found = titles.find(token); found != titles.end()) return found->second;
    PPCContext call = CallContext(ctx, 0x100);
    call.r3.u64 = kTheLocale;
    call.r4.u64 = token;
    call.r5.u64 = 0;
    Locale__Localize(call, base);
    std::string title = call.r3.u32 ? content::CleanCharacterTitle(GuestStr(base, call.r3.u32)) : std::string();
    if (title.empty()) title = content::TidyCharacterName(GuestStr(base, token));
    return titles[token] = title;
}

// the profile's name for a LocalBandUser, as CharProvider::Reload finds the
// profile; empty without one
std::string ProfileName(PPCContext& ctx, uint8_t* base, uint32_t user) {
    if (!user) return {};
    // the BandUser base, through the virtual base offset
    const uint32_t adjusted = user + Load32(base, Load32(base, user + 4) + 12) + 4;
    PPCContext call = CallContext(ctx, 0x100);
    call.r3.u64 = kTheProfileMgr;
    call.r4.u64 = adjusted;
    ProfileMgr__GetProfileForUser(call, base);
    const uint32_t profile = call.r3.u32;
    if (!profile) return {};
    call = CallContext(ctx, 0x100);
    call.r3.u64 = profile;
    Profile__GetName(call, base);
    return GuestStr(base, call.r3.u32);
}

// the provider's rows replaced by `entries`, through the game's push_back so
// its vector grows as the game's own does
void WriteEntries(PPCContext& ctx, uint8_t* base, uint32_t provider, const std::vector<Entry>& entries) {
    const uint32_t vector = provider + kProvider_Entries;
    Store32(base, vector + 4, Load32(base, vector));
    for (const Entry& e : entries) {
        PPCContext call = CallContext(ctx, 0x200);
        // the entry above the callee's frame
        const uint32_t scratch = call.r1.u32 + 0x100;
        std::memcpy(base + scratch, e.data(), kEntrySize);
        call.r3.u64 = vector;
        call.r4.u64 = scratch;
        stlpmtx_std__vector_PressRec_stlpmtx_std_StlNodeAlloc_PressRec__push_back(call, base);
    }
}

void Arrange(PPCContext& ctx, uint8_t* base, uint32_t provider) {
    const std::vector<Entry> entries = ReadEntries(base, provider);
    if (entries.empty()) return;
    const bool stand_ins = base[provider + kProvider_StandIns] != 0;

    std::vector<content::GameRow> rows;
    rows.reserve(entries.size());
    for (const Entry& e : entries) {
        const uint32_t type = EntryWord(e, kEntry_Type);
        const uint32_t token = EntryWord(e, kEntry_Token);
        const char* name = GuestStr(base, token);
        content::GameRow row{content::GameRow::kLead, name, "", e[kEntry_Current] != 0};
        switch (type) {
        case kNone:
        case kNew: row.kind = content::GameRow::kLead; break;
        case kOwn: row.kind = content::GameRow::kOwn; break;
        case kPrefab:
            row.kind = content::GameRow::kPrefab;
            row.title = TitleOf(ctx, base, token);
            break;
        case kTitle:
            row.kind = std::string_view(name) == "char_header" ? content::GameRow::kOwnHeader
                                                                : content::GameRow::kOtherHeader;
            break;
        default:
            REXLOG_WARN("Character sections: a row of an unknown kind ({}), so the list is left as it is", type);
            g_sectioned.erase(provider);
            return;
        }
        rows.push_back(std::move(row));
    }

    // Recent: the profile's picks, the current character first
    std::vector<std::string> recent;
    if (!stand_ins) {
        const std::string profile = ProfileName(ctx, base, Load32(base, provider + kProvider_User));
        if (!profile.empty()) {
            std::vector<std::string>& list = Recent()[profile];
            for (const content::GameRow& r : rows) {
                if (!r.current || r.name.empty()) continue;
                if (r.kind != content::GameRow::kPrefab && r.kind != content::GameRow::kOwn) continue;
                std::vector<std::string> pushed = content::PushRecent(list, r.name);
                if (pushed != list) {
                    list = std::move(pushed);
                    content::KeepRecentCharacters(Recent());
                }
                break;
            }
            recent = list;
        }
    }

    const std::vector<content::ListRow> arranged =
        content::ArrangeCharacterList(rows, recent, *Favorites(), Rules(), !stand_ins);
    std::vector<Entry> out;
    out.reserve(arranged.size());
    std::string sections;
    for (const content::ListRow& r : arranged) {
        Entry e{};
        if (r.header) {
            const std::string token = TokenFor(r.title);
            SetEntryWord(e, kEntry_Type, kTitle);
            SetEntryWord(e, kEntry_Token, band3::Symbol(ctx, base, token.c_str()).value(base));
            sections += (sections.empty() ? "" : ", ") + r.title;
        } else {
            e = entries[r.game];
            e[kEntry_Current] = r.current ? 1 : 0;
        }
        out.push_back(e);
    }
    WriteEntries(ctx, base, provider, out);
    g_sectioned.insert(provider);
    // once for each layout: the list is built again as it's looked at
    static std::unordered_map<uint32_t, std::string> logged;
    const std::string layout = std::to_string(out.size()) + ": " + sections;
    if (logged[provider] != layout) {
        logged[provider] = layout;
        REXLOG_INFO("Character sections: {} rows ({} from the game){}: {}", out.size(), entries.size(),
                    stand_ins ? " for stand-ins" : "", sections);
    }
}

}  // namespace

const char* band3::character_sections::FallbackName(std::string_view token) {
    if (!token.starts_with(kTokenPrefix)) return nullptr;
    std::lock_guard lock(g_mutex);
    const auto found = g_token_titles.find(std::string(token));
    return found == g_token_titles.end() ? nullptr : found->second.c_str();
}

// CharProvider::Reload(CharProvider*, LocalBandUser*): the character list
// built for a player, then put in sections
extern "C" REX_FUNC(CharProvider__Reload) {
    const uint32_t provider = ctx.r3.u32;
    __imp__CharProvider__Reload(ctx, base);
    Arrange(ctx, base, provider);
}

// UIList::SetSelectedSimulateScroll(UIList*, int): Rock Band 3 Deluxe's Left
// and Right in the character list ({+/- selected_pos 5}). On a list in
// sections, back goes to the start of the section, or of the one before when
// already there; on to the start of the next.
extern "C" REX_FUNC(UIList__SetSelectedSimulateScroll_827F9008) {
    const uint32_t list = ctx.r3.u32;
    const int32_t target = ctx.r4.s32;
    const uint32_t provider = Load32(base, list + kList_State + kState_Provider);
    if (!provider || !g_sectioned.contains(provider) || Load32(base, provider) != kCharProviderVtable) {
        __imp__UIList__SetSelectedSimulateScroll_827F9008(ctx, base);
        return;
    }
    PPCContext call = CallContext(ctx, 0x100);
    call.r3.u64 = list;
    UIList__SelectedData(call, base);
    const int32_t at = call.r3.s32;

    // where each section's rows start: the top, and after each title
    const std::vector<Entry> entries = ReadEntries(base, provider);
    std::vector<int32_t> starts = {0};
    for (size_t i = 0; i + 1 < entries.size(); i++) {
        if (EntryWord(entries[i], kEntry_Type) == kTitle && EntryWord(entries[i + 1], kEntry_Type) != kTitle) {
            starts.push_back(int32_t(i + 1));
        }
    }
    int32_t to = at;
    if (target < at) {
        const auto here = std::ranges::upper_bound(starts, at);  // past this section's start
        const int32_t start = *std::prev(here);
        to = start < at ? start : (here - starts.begin() >= 2 ? *std::prev(here, 2) : 0);
    } else if (target > at) {
        const auto next = std::ranges::upper_bound(starts, at);
        if (next != starts.end()) to = *next;
    }
    ctx.r4.s64 = to;
    __imp__UIList__SetSelectedSimulateScroll_827F9008(ctx, base);
}
