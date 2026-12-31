#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "custom_characters.h"
#include "src/Game/classic_characters_model.h"
#include "src/Game/custom_character_lengths_model.h"
#include "src/Game/custom_character_names_model.h"
#include "src/Game/head_shape_model.h"
#include "src/game_writes.h"
#include "src/Hooks/loose_name.h"
#include "src/Hooks/milo_scene_paths.h"

// RB3Enhanced's custom characters (source/MiloSceneHooks.c), ported: each
// char/main/custom/characters/gen/<name>.milo_xbox (glTFMilo's output) is
// added to the game's prefabs as a session musician, with its own portrait,
// and a head for prefabs that hide their own. Addresses are RB3E's Xbox 360
// TU5 ones (include/ports_xbox360.h), which match this project's function
// map; layouts are its include/rb3/BandCharDesc.h, checked against the
// generated BandCharDesc::MakeOutfitPath, Outfit::GetPiece and
// BandCharDesc::NewObject. See docs/integrations.md.

extern "C" void __imp__BandCharDesc__MakeOutfitPath(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__DirLoader__LoadObjects(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GetPrefabPortraitPath(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BandCharacter__DeformHead(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharIKScale__CaptureAfter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharIKScale__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharIKScale__dt(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharFaceServo__ApplyProceduralWeights(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharFaceServo__dt(PPCContext& ctx, uint8_t* base);
REX_EXTERN(ObjectDir__Find_CharEyes);
REX_EXTERN(ObjectDir__Find_RndMesh);
REX_EXTERN(ObjectDir__Find_RndTransformable);
REX_EXTERN(RndTransformable__SetDirty_Force);
REX_EXTERN(ObjectDir__Find_CharClip);
REX_EXTERN(CharClip__PoseMeshes);
REX_EXTERN(FilePath__Set);
REX_EXTERN(FileExists);
REX_EXTERN(Symbol__Symbol);
REX_EXTERN(ObjectDir__FindObject);
REX_EXTERN(BandCharDesc__NewObject);
REX_EXTERN(ObjDirItr_Hmx_Object__ObjDirItr_Hmx_Object);
REX_EXTERN(ObjDirItr_Hmx_Object__op_inc);
REX_EXTERN(FileStream____ct);

namespace {

// BandCharDesc
constexpr uint32_t kBandCharDesc_ObjectOffset = 0x238;  // where its Hmx::Object is
constexpr uint32_t kBandCharDesc_Vtable2 = 0x8;         // the vtable whose +4 places the Object
constexpr uint32_t kBandCharDesc_Prefab = 0x0C;         // Symbol
constexpr uint32_t kBandCharDesc_Gender = 0x10;         // Symbol: male, female
constexpr uint32_t kBandCharDesc_HideHead = 0x20;       // bool, its Head's
constexpr uint32_t kBandCharDesc_Parts = 0x78;          // its Outfit's 12 pieces, eyebrows first
constexpr uint32_t kOutfitParts = 12;
constexpr uint32_t kOutfitPiece_Size = 0x18;
constexpr uint32_t kOutfitPiece_Name = 0x8;  // Symbol

// Hmx::Object's vtable
constexpr uint32_t kObject_Load = 10;     // void (Object*, BinStream&)
constexpr uint32_t kObject_SetName = 16;  // void (Object*, const char*, ObjectDir*)

// BinStream's vtable, and FileStream (see milo_scene.cpp)
constexpr uint32_t kBinStream_Dtor = 0;  // (BinStream*, int flags), 0 doesn't free it
constexpr uint32_t kBinStream_ReadImpl = 8;
constexpr uint32_t kBinStream_SeekImpl = 10;
constexpr uint32_t kBinStream_LittleEndian = 4;
constexpr uint32_t kFileStream_Size = 40;
constexpr uint32_t kFileStream_Fail = 28;

// BandCharacter, as its DeformHead reads them
constexpr uint32_t kBandCharacter_Gender = 632;      // Symbol: male, female
constexpr uint32_t kBandCharacter_OutfitDir = 1424;  // ObjectDir*, the outfit's meshes
// BandHeadShaper's head dirs (gHeadMale, gHeadFemale: char/main/shared/head_<gender>.milo,
// loaded at boot), as its Start picks them by gender
constexpr uint32_t kHeadShaperMale = 0x82CBCDB8;
constexpr uint32_t kHeadShaperFemale = 0x82CBCDBC;
constexpr uint32_t kCharClip_Range = 56;  // -> the clip's start beat (its first float)
// BandCharacter::SetDeformation: its BandCharDesc (ComputeDeformWeights gets
// this + 616; the gender above is that desc's +0x10) and the CharIKScale list
// it calls CaptureAfter on (ObjPtrList nodes: object, next)
constexpr uint32_t kBandCharacter_Desc = 616;
constexpr uint32_t kBandCharacter_IKScales = 1576;
// RndTransformable, as CharBonesMeshes::PoseMeshes writes a bone's position
constexpr uint32_t kTrans_LocalPos = 76;  // the local Transform's v (x, y, z)
constexpr uint32_t kTrans_Dirty = 156;
// CharIKScale, as its CaptureBefore/CaptureAfter read them: mDest (the pelvis;
// its ObjPtr's object) and mScale (the clips' pelvis height factor)
constexpr uint32_t kCharIKScale_Dest = 40;
constexpr uint32_t kCharIKScale_Scale = 44;
// what Poll's `this` points at (its CharPollable: Poll reads mDest at +16 and
// mScale at +20) and its destructor's (it stores the vtable at -84)
constexpr uint32_t kCharIKScale_Pollable = 24;
constexpr uint32_t kCharIKScale_Dtor = 84;
// BandCharacter::SetInstrumentType's Symbol (the part it plays: drum, ...)
constexpr uint32_t kBandCharacter_InstrumentType = 1516;
// CharEyes::ProceduralBlinkUpdate: its face servo (a CharFaceServo*) and the
// blink weight it writes there, which CharFaceServo::ApplyProceduralWeights
// adds the Blink clip at
constexpr uint32_t kCharEyes_FaceServo = 80;
constexpr uint32_t kCharFaceServo_BlinkWeight = 220;

// RndMesh's bone list (RndMesh::SetBone, ScaleBones): a vector of RndBone, each
// its ObjPtr<RndTransformable> (the object at +8) and its offset Transform
// (Matrix3 rows 16 bytes apart, then the translation)
constexpr uint32_t kRndMesh_BonesBegin = 276;
constexpr uint32_t kRndMesh_BonesEnd = 280;
constexpr uint32_t kRndBone_Size = 76;
constexpr uint32_t kRndBone_Trans = 8;
constexpr uint32_t kRndBone_Offset = 12;
constexpr uint32_t kXfm_RowStride = 16;
constexpr uint32_t kXfm_Trans = 48;
// ObjDirItr<Hmx::Object>(ObjectDir*, bool subdirs) and its operator++: the
// directory it is in (+4), the hash entry ({name, object}, +8), the object
// (+12, 0 at the end); 20 bytes, kept this far below the hook's stack pointer
constexpr uint32_t kItr_Dir = 4;
constexpr uint32_t kItr_Entry = 8;
constexpr uint32_t kItr_Object = 12;
constexpr uint32_t kItrStack = 0x340;

constexpr uint32_t kNullSymbol = 0x82C71838;  // gNullSymbol
// the String MakeOutfitPath passes FilePath::Set as the root, its chars at +8
constexpr uint32_t kOutfitPathRoot = 0x82E06E14;
constexpr uint32_t kString_Chars = 8;

constexpr const char* kPrefabsMilo = "char/main/shared/prefabs.milo";
constexpr const char* kCustomFolder = "char/main/custom/characters/";
// RB3E keeps up to 128
constexpr size_t kMaxCustomCharacters = 256;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : nullptr;
}

// context for calling a guest function from a hook: a stack below the
// caller's frame, with its r13 (as band3::Symbol does)
PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

// calls the object's virtual method `slot`; the arguments after `this` are set in `call`
void CallVirtual(PPCContext& call, uint8_t* base, uint32_t object, uint32_t slot) {
    const uint32_t method = Load32(base, Load32(base, object) + slot * 4);
    call.r3.u64 = object;
    rex::ppc::ResolveFunction(method)(call, base);
}

// a guest copy of text below the caller's frame, at `below` under it, for a
// call that copies it
uint32_t StackString(const PPCContext& ctx, uint8_t* base, uint32_t below, const std::string& text) {
    const uint32_t addr = ctx.r1.u32 - below;
    std::memcpy(base + addr, text.c_str(), text.size() + 1);
    return addr;
}

// the game's Symbol for name: its interned string, which lasts
uint32_t MakeSymbol(PPCContext& ctx, uint8_t* base, const std::string& name) {
    const uint32_t text = StackString(ctx, base, 0x300, name);
    const uint32_t symbol = ctx.r1.u32 - 0x310;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = symbol;
    call.r4.u64 = text;
    Symbol__Symbol(call, base);
    return Load32(base, symbol);
}

// whether the game can read the ARK path `gen_path` (a gen/..._xbox one): a
// loose file, or one in the ARK
bool GameHas(PPCContext& ctx, uint8_t* base, const std::string& gen_path) {
    if (band3::GameFileExists(band3::LooseName(gen_path))) return true;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = StackString(ctx, base, 0x300, gen_path);
    call.r4.u64 = 0;
    FileExists(call, base);
    return (call.r3.u32 & 0xFF) != 0;
}

// FilePath::Set(out, root, path), as MakeOutfitPath ends
void SetOutfitPath(PPCContext& ctx, uint8_t* base, uint32_t out, const std::string& path) {
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = out;
    call.r4.u64 = Load32(base, kOutfitPathRoot + kString_Chars);
    call.r5.u64 = StackString(ctx, base, 0x300, path);
    FilePath__Set(call, base);
}

std::atomic<bool> g_head_logged[2];
std::atomic<bool> g_shape_logged[2];

// the custom characters added to the prefabs, each with a guest copy of its
// portrait's path, made once and kept
std::mutex g_mutex;
std::vector<std::string> g_characters;
std::unordered_map<std::string, uint32_t> g_portraits;
// the names shown for them, from the folder's names.txt and names_*.txt
// (custom_character_names_model.h), each text kept for good: Locale::Localize's
// hook copies a text into guest memory once per pointer
std::set<std::string, std::less<>> g_name_texts;
std::map<std::string, const char*, std::less<>> g_names;

bool IsCustomCharacter(const char* name) {
    std::lock_guard lock(g_mutex);
    return std::find(g_characters.begin(), g_characters.end(), name) != g_characters.end();
}

// The names the folder's names.txt and names_*.txt give the custom characters
// added, if there are any (custom_character_names_model.h: names.txt first,
// the first name for a character wins).
void LoadCustomCharacterNames() {
    namespace names = band3::custom_character_names;
    names::Parsed parsed;
    std::string read;
    for (const std::string& file : names::NamesFilesInOrder(band3::GameFolderFiles(names::kFolder))) {
        const std::string path = std::string(names::kFolder) + "/" + file;
        const auto bytes = band3::ReadGameFile(path);
        if (!bytes) continue;
        const auto one = names::Parse(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
        if (one.bad_lines) {
            REXLOG_WARN("Custom character: {} lines of {} aren't \"prefab_name<TAB>name\", so they're skipped",
                        one.bad_lines, path);
        }
        names::MergeInto(parsed, one);
        read += (read.empty() ? "" : ", ") + file;
    }
    std::lock_guard lock(g_mutex);
    g_names.clear();
    for (const auto& [prefab, text] : parsed.names) {
        if (std::find(g_characters.begin(), g_characters.end(), prefab) == g_characters.end()) continue;
        g_names.emplace(prefab, g_name_texts.insert(text).first->c_str());
    }
    if (!g_names.empty()) {
        REXLOG_INFO("Custom character: {} named by {}/{}", g_names.size(), names::kFolder,
                    read.find(',') == std::string::npos ? read : "{" + read + "}");
    }
}

// Reads a saved BandCharDesc (RB3E's optional gen/<name> beside the scene)
// into the new prefab. RB3E takes a first word over 0xFFFF for a
// little-endian file.
bool LoadDescription(PPCContext& ctx, uint8_t* base, uint32_t object, const std::string& path) {
    const uint32_t stream = ctx.r1.u32 - 0x380;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = stream;
    call.r4.u64 = StackString(ctx, base, 0x300, path);
    call.r5.u64 = 0;  // through NewFile, which finds the loose file
    call.r6.u64 = 0;
    FileStream____ct(call, base);
    const bool opened = !base[stream + kFileStream_Fail];
    if (opened) {
        const uint32_t first_word = ctx.r1.u32 - 0x3A0;
        std::memset(base + first_word, 0, 4);
        call = CallContext(ctx, 0x400);
        call.r4.u64 = first_word;
        call.r5.u64 = 4;
        CallVirtual(call, base, stream, kBinStream_ReadImpl);
        base[stream + kBinStream_LittleEndian] = Load32(base, first_word) > 0xFFFF ? 1 : 0;
        call = CallContext(ctx, 0x400);
        call.r4.u64 = 0;
        call.r5.u64 = 0;  // kSeekBegin
        CallVirtual(call, base, stream, kBinStream_SeekImpl);
        call = CallContext(ctx, 0x400);
        call.r4.u64 = stream;
        CallVirtual(call, base, object, kObject_Load);
    }
    call = CallContext(ctx, 0x400);
    call.r4.u64 = 0;
    CallVirtual(call, base, stream, kBinStream_Dtor);
    return opened;
}

// Adds a prefab for each custom character to the prefabs' ObjectDir, as RB3E
// does: a new BandCharDesc, read from a saved one if there is one, else
// naming itself as its prefab, with every outfit piece empty but the
// eyebrows, named for the character, which MakeOutfitPath (below) turns into
// the character's scene.
void AddCustomCharacters(PPCContext& ctx, uint8_t* base, uint32_t prefabs) {
    const std::string gen_folder = std::string(kCustomFolder) + "gen";
    std::vector<std::string> names;
    for (const std::string& file : band3::GameFolderFiles(gen_folder)) {
        const std::string name = band3::CustomCharacterName(file);
        if (name.empty()) {
            if (band3::detail::EndsWithNoCase(file, ".milo_xbox")) {
                REXLOG_WARN("Custom character: {}/{} isn't one: its name needs \"prefab_\" in it, "
                            "up to {} letters, digits, _ and -",
                            gen_folder, file, band3::kMaxCustomCharacterName);
            }
            continue;
        }
        names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    if (names.size() > kMaxCustomCharacters) {
        REXLOG_WARN("Custom character: {} found, only the first {} are added", names.size(),
                    kMaxCustomCharacters);
        names.resize(kMaxCustomCharacters);
    }

    {
        std::lock_guard lock(g_mutex);
        g_characters.clear();
    }
    const uint32_t null_symbol = Load32(base, kNullSymbol);
    for (const std::string& name : names) {
        PPCContext call = CallContext(ctx, 0x400);
        call.r3.u64 = prefabs;
        call.r4.u64 = StackString(ctx, base, 0x300, name);
        call.r5.u64 = 0;
        ObjectDir__FindObject(call, base);
        if (call.r3.u32) {
            REXLOG_WARN("Custom character: {} is a prefab the game has already, so it isn't added",
                        name);
            continue;
        }

        call = CallContext(ctx, 0x400);
        BandCharDesc__NewObject(call, base);
        const uint32_t object = call.r3.u32;
        if (!object) {
            REXLOG_WARN("Custom character: couldn't make a prefab for {}", name);
            continue;
        }
        const uint32_t desc = object - kBandCharDesc_ObjectOffset;
        if (Load32(base, Load32(base, desc + kBandCharDesc_Vtable2) + 4) + 8 != kBandCharDesc_ObjectOffset) {
            REXLOG_ERROR("Custom character: a BandCharDesc isn't laid out as RB3E's, so none are added");
            return;
        }

        const uint32_t symbol = MakeSymbol(ctx, base, name);
        const std::string description = gen_folder + "/" + name;
        const bool saved = band3::GameFileExists(band3::LooseName(description)) &&
                           LoadDescription(ctx, base, object, description);
        if (!saved) Store32(base, desc + kBandCharDesc_Prefab, symbol);
        for (uint32_t i = 0; i < kOutfitParts; i++) {
            Store32(base, desc + kBandCharDesc_Parts + i * kOutfitPiece_Size + kOutfitPiece_Name,
                    i == 0 ? symbol : null_symbol);
        }

        call = CallContext(ctx, 0x400);
        call.r4.u64 = symbol;
        call.r5.u64 = prefabs;
        CallVirtual(call, base, object, kObject_SetName);
        {
            std::lock_guard lock(g_mutex);
            g_characters.push_back(name);
        }
        REXLOG_INFO("Custom character: {}{}", name, saved ? " (with its saved description)" : "");
    }
    LoadCustomCharacterNames();
}

// classic characters (classic_characters_model.h): prefab name -> the name shown
std::mutex g_classic_mutex;
std::map<std::string, std::string> g_classic_names;

// Adds each saved classic character to the prefabs, as it was saved: its
// prefab, gender, face, outfit and instruments are Rock Band 3's own pieces,
// so nothing else of the game's is touched.
void AddClassicCharacters(PPCContext& ctx, uint8_t* base, uint32_t prefabs) {
    namespace classic = band3::classic_characters;
    std::vector<std::string> names;
    for (const std::string& file : band3::GameFolderFiles(classic::kFolder)) {
        if (classic::IsCharacterFile(file)) names.push_back(file);
    }
    std::sort(names.begin(), names.end());
    size_t added = 0;
    for (const std::string& name : names) {
        PPCContext call = CallContext(ctx, 0x400);
        call.r3.u64 = prefabs;
        call.r4.u64 = StackString(ctx, base, 0x300, name);
        call.r5.u64 = 0;
        ObjectDir__FindObject(call, base);
        if (call.r3.u32) {
            REXLOG_WARN("Classic character: {} is a prefab the game has already, so it isn't added", name);
            continue;
        }
        const std::string path = std::string(classic::kFolder) + "/" + name;
        const auto bytes = band3::ReadGameFile(path);
        const auto note = bytes ? classic::SavedNote(*bytes) : std::nullopt;
        if (!note) {
            REXLOG_WARN("Classic character: {} isn't a saved character (BandCharDesc rev 0x11 with a name)", path);
            continue;
        }
        call = CallContext(ctx, 0x400);
        BandCharDesc__NewObject(call, base);
        const uint32_t object = call.r3.u32;
        if (!object) continue;
        const uint32_t desc = object - kBandCharDesc_ObjectOffset;
        if (Load32(base, Load32(base, desc + kBandCharDesc_Vtable2) + 4) + 8 != kBandCharDesc_ObjectOffset) {
            REXLOG_ERROR("Classic character: a BandCharDesc isn't laid out as expected, so none are added");
            return;
        }
        if (!LoadDescription(ctx, base, object, path)) {
            REXLOG_WARN("Classic character: {} couldn't be read", path);
            continue;
        }
        const uint32_t symbol = MakeSymbol(ctx, base, name);
        call = CallContext(ctx, 0x400);
        call.r4.u64 = symbol;
        call.r5.u64 = prefabs;
        CallVirtual(call, base, object, kObject_SetName);
        {
            std::lock_guard lock(g_classic_mutex);
            g_classic_names[name] = *note;
        }
        added++;
    }
    if (added) REXLOG_INFO("Classic characters: {} added to the game's characters", added);
}

// A custom character's sidecar (custom_character_lengths_model.h): its own
// bone lengths and blink scale, read from its gen/<name>.lengths once; null
// when it has neither.
struct Sidecar {
    std::vector<band3::custom_character_lengths::Joint> joints;
    std::optional<float> blink_scale;
    std::optional<band3::custom_character_lengths::DrumSeat> drum_seat;
};
std::mutex g_lengths_mutex;
std::map<std::string, std::shared_ptr<const Sidecar>> g_lengths;

std::shared_ptr<const Sidecar> CharacterSidecar(const std::string& name) {
    namespace lengths = band3::custom_character_lengths;
    std::lock_guard lock(g_lengths_mutex);
    if (auto it = g_lengths.find(name); it != g_lengths.end()) return it->second;
    std::shared_ptr<const Sidecar> sidecar;
    std::string folder(kCustomFolder);
    folder.pop_back();  // its trailing /
    const std::string path = lengths::SidecarPath(folder, name);
    if (const auto bytes = band3::ReadGameFile(path)) {
        auto parsed = lengths::Parse(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
        if (!parsed.magic) {
            REXLOG_WARN("Custom character: {} doesn't start with \"{}\", so it's not used", path, lengths::kMagic);
        } else {
            if (parsed.bad_lines) {
                REXLOG_WARN("Custom character: {} lines of {} aren't \"bone_<name>.mesh x y z\", \"{} <{}..{}>\" or "
                            "\"{} <forward> <down>\", so they're skipped",
                            parsed.bad_lines, path, lengths::kBlinkScale, lengths::kMinBlinkScale,
                            lengths::kMaxBlinkScale, lengths::kDrumSeat);
            }
            if (!parsed.joints.empty() || parsed.blink_scale || parsed.drum_seat) {
                sidecar = std::make_shared<const Sidecar>(
                    Sidecar{std::move(parsed.joints), parsed.blink_scale, parsed.drum_seat});
            }
        }
    }
    g_lengths.emplace(name, sidecar);
    return sidecar;
}

// the custom character's name, if the BandCharacter wears one
const char* CustomCharacterOf(uint8_t* base, uint32_t character) {
    const uint32_t desc = character + kBandCharacter_Desc;
    const char* name = GuestStr(base, Load32(base, desc + kBandCharDesc_Parts + kOutfitPiece_Name));
    return name && *name && IsCustomCharacter(name) ? name : nullptr;
}

// Gives a custom character that ships them its own bone lengths: each listed
// joint's local translation, as CharBonesMeshes::PoseMeshes sets a bone's.
// True if it had any.
bool ApplyOwnLengths(PPCContext& ctx, uint8_t* base, uint32_t character) {
    const char* name = CustomCharacterOf(base, character);
    if (!name) return false;
    const auto sidecar = CharacterSidecar(name);
    if (!sidecar || sidecar->joints.empty()) return false;
    size_t set = 0;
    std::string missing;
    for (const auto& j : sidecar->joints) {
        PPCContext call = CallContext(ctx, 0x400);
        call.r3.u64 = character;
        call.r4.u64 = StackString(ctx, base, 0x300, j.name);
        call.r5.u64 = 0;
        ObjectDir__Find_RndTransformable(call, base);
        const uint32_t t = call.r3.u32;
        if (!t) {
            missing += (missing.empty() ? "" : ", ") + j.name;
            continue;
        }
        Store32(base, t + kTrans_LocalPos, std::bit_cast<uint32_t>(j.x));
        Store32(base, t + kTrans_LocalPos + 4, std::bit_cast<uint32_t>(j.y));
        Store32(base, t + kTrans_LocalPos + 8, std::bit_cast<uint32_t>(j.z));
        if (!base[t + kTrans_Dirty]) {
            call = CallContext(ctx, 0x400);
            call.r3.u64 = t;
            RndTransformable__SetDirty_Force(call, base);
        }
        set++;
    }
    static std::mutex logged_mutex;
    static std::set<std::string> logged;
    std::lock_guard lock(logged_mutex);
    if (logged.insert(name).second) {
        REXLOG_INFO("Custom character: {} posed on its own bone lengths ({} joints{}{})", name, set,
                    missing.empty() ? "" : "; not in the skeleton: ", missing);
    }
    return set > 0;
}

// The pelvis height factor of each CharIKScale whose character is posed on its
// own lengths: `own` (its own legs over RB3's, what CaptureAfter gave) and
// `rb3` (what it would have been on RB3's lengths). A seated drummer keeps
// `rb3`: the throne doesn't move with leg length, so the own factor sank short-
// legged characters into it (Pandora, 5.3 in) and floated long-legged ones over
// it (Grim Ripper, 4.8 in); the pedal IK takes the feet down to the pedals.
// But the kick foot stays where the drum clips' FK leg puts it (the hi-hat foot
// is IK'd onto its pedal): from RB3's seat a short-legged character's kick foot
// hovered over the pedal (GH3 Midori's toe 3.45 in up, RB3-length legs' 1.3).
// Its sidecar's drum_seat moves it forward and down by that much (`seat`).
// The clips set the pelvis every frame and CharIKScale::Poll scales it in
// place; `written` is the position the move last left, so a frame no clip set
// it isn't moved twice.
struct SeatScale {
    uint32_t character;
    float own;
    float rb3;
    std::optional<band3::custom_character_lengths::DrumSeat> seat;
    std::optional<band3::custom_character_lengths::Vec3> written;
    band3::custom_character_lengths::Vec3 unmoved;
};
std::mutex g_seat_mutex;
std::unordered_map<uint32_t, SeatScale> g_seat_scales;

float LoadF32(uint8_t* base, uint32_t addr) {
    return std::bit_cast<float>(Load32(base, addr));
}

bool InIKScaleList(uint8_t* base, uint32_t character, uint32_t scale) {
    uint32_t node = Load32(base, character + kBandCharacter_IKScales);
    for (int i = 0; node && i < 16; i++) {
        if (Load32(base, node) == scale) return true;
        node = Load32(base, node + 4);
    }
    return false;
}

// The blink scale of each CharFaceServo whose character's sidecar has one
// (see CharFaceServo::ApplyProceduralWeights below), set for every
// BandCharacter as its outfit is deformed (a pooled character's servo changes
// hands) and dropped with the servo.
std::mutex g_blink_mutex;
std::unordered_map<uint32_t, float> g_blink_scales;

// The character's face servo (main.milo's face.faceservo), as its CharEyes
// (CharEyes.eyes) holds it and hands it the procedural blink weight.
uint32_t FaceServo(PPCContext& ctx, uint8_t* base, uint32_t character) {
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = character;
    call.r4.u64 = StackString(ctx, base, 0x300, "CharEyes.eyes");
    call.r5.u64 = 0;
    ObjectDir__Find_CharEyes(call, base);
    return call.r3.u32 ? Load32(base, call.r3.u32 + kCharEyes_FaceServo) : 0;
}

void SetBlinkScale(PPCContext& ctx, uint8_t* base, uint32_t character) {
    const char* name = CustomCharacterOf(base, character);
    const auto sidecar = name ? CharacterSidecar(name) : nullptr;
    const std::optional<float> scale = sidecar ? sidecar->blink_scale : std::nullopt;
    const uint32_t servo = FaceServo(ctx, base, character);
    {
        std::lock_guard lock(g_blink_mutex);
        if (!servo) {
            if (!scale) return;
        } else if (scale) {
            g_blink_scales[servo] = *scale;
        } else {
            g_blink_scales.erase(servo);
            return;
        }
    }
    static std::mutex logged_mutex;
    static std::set<std::string> logged;
    std::lock_guard lock(logged_mutex);
    if (logged.insert(name).second) {
        if (servo) {
            REXLOG_INFO("Custom character: {} blinks at {:g} times the game's blink", name, *scale);
        } else {
            REXLOG_WARN("Custom character: {} has a blink scale but no face servo, so it blinks as the game's", name);
        }
    }
}

}  // namespace

const char* band3::ClassicCharacterName(const char* prefab) {
    if (!prefab) return nullptr;
    std::lock_guard lock(g_classic_mutex);
    const auto it = g_classic_names.find(prefab);
    return it == g_classic_names.end() ? nullptr : it->second.c_str();
}

const char* band3::CustomCharacterDisplayName(const char* prefab) {
    if (!prefab) return nullptr;
    std::lock_guard lock(g_mutex);
    const auto it = g_names.find(std::string_view(prefab));
    return it == g_names.end() ? nullptr : it->second;
}

std::vector<std::string> band3::CustomCharacters() {
    std::lock_guard lock(g_mutex);
    return g_characters;
}

// BandCharDesc::MakeOutfitPath(BandCharDesc*, Symbol part, FilePath* out): the
// .milo a character's part is loaded from, or "" for none.
// - A prefab whose description hides its head (one made whole in a single
//   scene) gets no head; with a char/main/head/<gender>/head_custom.milo in
//   the game, RB3E loads that as the head instead, as this does.
// - A custom character's eyebrows (see AddCustomCharacters) are its whole
//   scene, char/main/custom/characters/<name>.milo.
extern "C" REX_FUNC(BandCharDesc__MakeOutfitPath) {
    const uint32_t desc = ctx.r3.u32;
    const uint32_t out = ctx.r5.u32;
    const char* part = GuestStr(base, ctx.r4.u32);
    if (desc && out && part && std::strcmp(part, "head") == 0 && base[desc + kBandCharDesc_HideHead]) {
        const char* gender = GuestStr(base, Load32(base, desc + kBandCharDesc_Gender));
        const bool female = gender && std::strcmp(gender, "female") == 0;
        if (gender && (female || std::strcmp(gender, "male") == 0)) {
            const std::string folder = std::string("char/main/head/") + gender + "/";
            if (GameHas(ctx, base, folder + "gen/head_custom.milo_xbox")) {
                const std::string path = folder + "head_custom.milo";
                if (!g_head_logged[female].exchange(true)) {
                    REXLOG_INFO("Custom head: {} for {} prefabs that hide their own", path, gender);
                }
                SetOutfitPath(ctx, base, out, path);
                return;
            }
        }
    }
    if (desc && out && part && std::strcmp(part, "eyebrows") == 0) {
        const char* name = GuestStr(base, Load32(base, desc + kBandCharDesc_Parts + kOutfitPiece_Name));
        if (name && IsCustomCharacter(name)) {
            SetOutfitPath(ctx, base, out, std::string(kCustomFolder) + name + ".milo");
            return;
        }
    }
    __imp__BandCharDesc__MakeOutfitPath(ctx, base);
}

namespace {

namespace head_shape = band3::head_shape;

// the RndTransformable `name` in `dir` (or its subdirectories), or 0
uint32_t FindTrans(PPCContext& ctx, uint8_t* base, uint32_t dir, const char* name) {
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = dir;
    call.r4.u64 = StackString(ctx, base, 0x300, name);
    call.r5.u64 = 0;
    ObjectDir__Find_RndTransformable(call, base);
    return call.r3.u32;
}

// Poses the gender's head clips' "base" (what BandHeadShaper gives sliders at
// 0.5) on the character's face bones. False if the clip isn't there.
bool PoseHeadBase(PPCContext& ctx, uint8_t* base, uint32_t character, bool female) {
    const uint32_t head = Load32(base, female ? kHeadShaperFemale : kHeadShaperMale);
    if (!head) return false;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = head;
    call.r4.u64 = StackString(ctx, base, 0x300, "base");
    call.r5.u64 = 0;
    ObjectDir__Find_CharClip(call, base);
    const uint32_t clip = call.r3.u32;
    if (!clip) return false;
    const uint32_t range = Load32(base, clip + kCharClip_Range);
    const float start = range ? std::bit_cast<float>(Load32(base, range)) : 0.0f;
    call = CallContext(ctx, 0x400);
    call.r3.u64 = clip;
    call.r4.u64 = character;
    call.f1.f64 = double(start);
    CharClip__PoseMeshes(call, base);
    return true;
}

// Gives the character's face a head shape: a gender's "base", or the
// skeleton's rest ("base" for the rotations, then skeleton.milo's positions).
bool PoseHeadShape(PPCContext& ctx, uint8_t* base, uint32_t character, bool female, head_shape::Shape shape) {
    if (shape != head_shape::Shape::Skeleton) {
        return PoseHeadBase(ctx, base, character, shape == head_shape::Shape::Female);
    }
    if (!PoseHeadBase(ctx, base, character, female)) return false;
    for (const auto& b : head_shape::kSkeletonFace) {
        const uint32_t t = FindTrans(ctx, base, character, b.name);
        if (!t) continue;
        Store32(base, t + kTrans_LocalPos, std::bit_cast<uint32_t>(b.pos.x));
        Store32(base, t + kTrans_LocalPos + 4, std::bit_cast<uint32_t>(b.pos.y));
        Store32(base, t + kTrans_LocalPos + 8, std::bit_cast<uint32_t>(b.pos.z));
        if (!base[t + kTrans_Dirty]) {
            PPCContext call = CallContext(ctx, 0x400);
            call.r3.u64 = t;
            RndTransformable__SetDirty_Force(call, base);
        }
    }
    return true;
}

head_shape::Xfm LoadXfm(uint8_t* base, uint32_t addr) {
    head_shape::Xfm x;
    for (uint32_t r = 0; r < 3; r++) {
        for (uint32_t c = 0; c < 3; c++) x.m[r][c] = LoadF32(base, addr + r * kXfm_RowStride + c * 4);
    }
    x.v = {LoadF32(base, addr + kXfm_Trans), LoadF32(base, addr + kXfm_Trans + 4),
           LoadF32(base, addr + kXfm_Trans + 8)};
    return x;
}

// Where the outfit's meshes were bound to the left eye (or, for a model without
// eyeballs, the left upper lid), in the head's frame: from the first mesh with
// both that bone and bone_head.mesh in its bone list.
struct FaceBind {
    head_shape::Bone bone;
    head_shape::Vec3 pos;
    std::string mesh;
};

std::optional<FaceBind> MeasureFaceBind(PPCContext& ctx, uint8_t* base, uint32_t character, uint32_t outfit) {
    const uint32_t head = FindTrans(ctx, base, character, "bone_head.mesh");
    const uint32_t eye = FindTrans(ctx, base, character, "bone_L-eye.mesh");
    const uint32_t lid = FindTrans(ctx, base, character, "bone_L-lid.mesh");
    if (!head || (!eye && !lid)) return std::nullopt;
    const uint32_t it = ctx.r1.u32 - kItrStack;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = it;
    call.r4.u64 = outfit;
    call.r5.u64 = 1;  // its subdirectories too
    ObjDirItr_Hmx_Object__ObjDirItr_Hmx_Object(call, base);
    std::optional<FaceBind> lid_bind;
    for (int n = 0; n < 4096 && Load32(base, it + kItr_Object); n++) {
        const uint32_t dir = Load32(base, it + kItr_Dir);
        const uint32_t entry = Load32(base, it + kItr_Entry);
        const uint32_t name = entry ? Load32(base, entry) : 0;
        uint32_t mesh = 0;
        if (dir && name) {
            call = CallContext(ctx, 0x400);
            call.r3.u64 = dir;
            call.r4.u64 = name;
            call.r5.u64 = 0;
            ObjectDir__Find_RndMesh(call, base);
            mesh = call.r3.u32;
        }
        if (mesh) {
            const uint32_t first = Load32(base, mesh + kRndMesh_BonesBegin);
            const uint32_t last = Load32(base, mesh + kRndMesh_BonesEnd);
            std::optional<head_shape::Xfm> head_off, eye_off, lid_off;
            if (first && last >= first && (last - first) / kRndBone_Size <= 256) {
                for (uint32_t b = first; b + kRndBone_Size <= last; b += kRndBone_Size) {
                    const uint32_t t = Load32(base, b + kRndBone_Trans);
                    if (t == head) {
                        head_off = LoadXfm(base, b + kRndBone_Offset);
                    } else if (eye && t == eye) {
                        eye_off = LoadXfm(base, b + kRndBone_Offset);
                    } else if (lid && t == lid) {
                        lid_off = LoadXfm(base, b + kRndBone_Offset);
                    }
                }
            }
            if (head_off && eye_off) {
                if (const auto pos = head_shape::BindInHead(*eye_off, *head_off)) {
                    return FaceBind{head_shape::Bone::Eye, *pos, GuestStr(base, name)};
                }
            }
            if (head_off && lid_off && !lid_bind) {
                if (const auto pos = head_shape::BindInHead(*lid_off, *head_off)) {
                    lid_bind = FaceBind{head_shape::Bone::Lid, *pos, GuestStr(base, name)};
                }
            }
        }
        call = CallContext(ctx, 0x400);
        call.r3.u64 = it;
        ObjDirItr_Hmx_Object__op_inc(call, base);
    }
    return lid_bind;
}

// prefabs whose head shape has been logged
std::mutex g_face_logged_mutex;
std::set<std::string> g_face_logged;

bool FirstFaceLog(const std::string& prefab) {
    std::lock_guard lock(g_face_logged_mutex);
    return g_face_logged.insert(prefab).second;
}

const char* BoneWord(head_shape::Bone bone) {
    return bone == head_shape::Bone::Eye ? "eye" : "lid";
}

}  // namespace

// BandCharacter::DeformHead(SyncMeshCB*): the head shape (BandHeadShaper: the
// description's eye, nose, mouth, chin and brow sliders on the head mesh and on
// the face bones they move: the eyes' and lids' pivots, the brows' and teeth's).
// The game shapes only an outfit with a head.mesh, so a prefab that hides its
// head (the custom characters, Rock Band 3 Deluxe's whole-body ones) keeps the
// face its pooled BandCharacter last had: the skeleton's when fresh, else the
// last stock head's, either gender's, as on the Xbox 360. Their models were
// bound at one face, so on another their eyes sat about an inch off: a stock
// male head's shape left Rumi's (bound at the female shape) 0.94 in from where
// her eyes were made, sticking out of her face.
// - A character band3's converters made (tools/gh2, gh3, ghwt, bl,
//   content_import: the ones with a gen/<name>.lengths sidecar) gets its
//   gender's neutral shape (the head clips' "base"), the face they bind at.
// - Every other headless prefab (Rock Band 3 Deluxe's, glTFMilo customs made
//   for RB3Enhanced) gets the face its meshes were bound at: the nearest of the
//   skeleton's rest and the two genders' neutral shapes to its eye's (or upper
//   lid's) bind (src/Game/head_shape_model.h). Deluxe's women are mostly bound
//   at the female shape, its men and a few women at the skeleton's. A model
//   with no eye or lid bound, or a bind near none of them, is left as the game
//   leaves it.
extern "C" REX_FUNC(BandCharacter__DeformHead) {
    const uint32_t self = ctx.r3.u32;
    __imp__BandCharacter__DeformHead(ctx, base);
    const uint32_t outfit = self ? Load32(base, self + kBandCharacter_OutfitDir) : 0;
    if (!outfit) return;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = outfit;
    call.r4.u64 = StackString(ctx, base, 0x300, "head.mesh");
    call.r5.u64 = 0;
    ObjectDir__Find_RndMesh(call, base);
    if (call.r3.u32) return;  // the game shaped it
    const char* gender = GuestStr(base, Load32(base, self + kBandCharacter_Gender));
    const bool female = gender && std::strcmp(gender, "female") == 0;
    const char* name = CustomCharacterOf(base, self);
    if (name && CharacterSidecar(name)) {
        if (PoseHeadBase(ctx, base, self, female) && !g_shape_logged[female].exchange(true)) {
            REXLOG_INFO("Headless character: given the {} neutral head shape", female ? "female" : "male");
        }
        return;
    }
    const char* prefab_name = GuestStr(base, Load32(base, self + kBandCharacter_Desc + kBandCharDesc_Prefab));
    const std::string prefab = prefab_name ? prefab_name : "";
    const auto bind = MeasureFaceBind(ctx, base, self, outfit);
    const auto fit = bind ? head_shape::Nearest(bind->bone, female, bind->pos) : std::nullopt;
    if (!fit) {
        // (a character with no prefab yet, at boot, has no outfit to measure: not worth a line)
        if (!prefab.empty() && FirstFaceLog(prefab)) {
            if (bind) {
                REXLOG_INFO("Headless character: {}'s {} (bound at {:.2f} {:.2f} {:.2f} in {}) is near none of the "
                            "head shapes, so it keeps the face its character had",
                            prefab, BoneWord(bind->bone), bind->pos.x, bind->pos.y, bind->pos.z, bind->mesh);
            } else {
                REXLOG_INFO("Headless character: {} has no mesh bound to its eyes or lids, so it keeps the face "
                            "its character had", prefab);
            }
        }
        return;
    }
    if (PoseHeadShape(ctx, base, self, female, fit->shape) && FirstFaceLog(prefab)) {
        REXLOG_INFO("Headless character: {} given the {} it was bound at (its {} {:.2f} in from it, in {})", prefab,
                    head_shape::ShapeName(fit->shape), BoneWord(bind->bone), fit->distance, bind->mesh);
    }
}

// CharIKScale::CaptureAfter(): BandCharacter::SetDeformation calls it on each of
// the character's CharIKScales (main.milo's pelvis_height.ikscale) once the
// description's deform clip has set the bone lengths, then
// CharIKHand::MeasureLengths: the scale (the clips' pelvis height x the deformed
// pelvis height / the base one) and the hand IK's arm lengths are taken from
// the skeleton as it then stands. A custom character with a gen/<name>.lengths
// (tools/gh2/lengths.py: the Guitar Hero characters' own joint offsets) gets
// them here, just before, so it is posed on the body its mesh was bound to and
// the pelvis height and hand IK follow its legs and arms. RB3's body clips only
// turn the limb joints (only bone_pelvis gets a position), so the lengths
// stay. SetDeformation keeps the BandCharacter in r30 across its CaptureAfter
// loop (this function shares its caller's registers, band3_registers.toml); it
// is used only if that character's list holds this CharIKScale.
// Both factors are kept for the Poll below (mScale holds the deform's base
// pelvis height between CaptureBefore and CaptureAfter).
extern "C" REX_FUNC(CharIKScale__CaptureAfter) {
    const uint32_t scale = ctx.r3.u32;
    const uint32_t character = ctx.r30.u32;
    if (!scale || !character || !InIKScaleList(base, character, scale)) {
        __imp__CharIKScale__CaptureAfter(ctx, base);
        return;
    }
    const uint32_t dest = Load32(base, scale + kCharIKScale_Dest);
    const float before = LoadF32(base, scale + kCharIKScale_Scale);
    const float deformed = dest ? LoadF32(base, dest + kTrans_LocalPos + 8) : 0.0f;
    const bool own = ApplyOwnLengths(ctx, base, character);
    SetBlinkScale(ctx, base, character);
    __imp__CharIKScale__CaptureAfter(ctx, base);
    const char* name = own ? CustomCharacterOf(base, character) : nullptr;
    const auto sidecar = name ? CharacterSidecar(name) : nullptr;
    std::lock_guard lock(g_seat_mutex);
    if (own && dest && before != 0.0f) {
        g_seat_scales[scale] = {character, LoadF32(base, scale + kCharIKScale_Scale), deformed / before,
                                sidecar ? sidecar->drum_seat : std::nullopt, std::nullopt, {}};
    } else {
        g_seat_scales.erase(scale);
    }
}

// CharIKScale::Poll(): scales the clips' pelvis height by mScale. A custom
// character on its own lengths gets its own factor standing and RB3's on drums
// (see SeatScale).
extern "C" REX_FUNC(CharIKScale__Poll) {
    const uint32_t scale = ctx.r3.u32 ? ctx.r3.u32 - kCharIKScale_Pollable : 0;
    SeatScale seat{};
    bool found = false;
    {
        std::lock_guard lock(g_seat_mutex);
        if (const auto it = g_seat_scales.find(scale); it != g_seat_scales.end()) {
            seat = it->second;
            found = true;
        }
    }
    namespace lengths = band3::custom_character_lengths;
    const uint32_t dest = found ? Load32(base, scale + kCharIKScale_Dest) : 0;
    auto load_pos = [&](uint32_t t) {
        return lengths::Vec3{LoadF32(base, t + kTrans_LocalPos), LoadF32(base, t + kTrans_LocalPos + 4),
                             LoadF32(base, t + kTrans_LocalPos + 8)};
    };
    auto store_pos = [&](uint32_t t, const lengths::Vec3& v) {
        Store32(base, t + kTrans_LocalPos, std::bit_cast<uint32_t>(v.x));
        Store32(base, t + kTrans_LocalPos + 4, std::bit_cast<uint32_t>(v.y));
        Store32(base, t + kTrans_LocalPos + 8, std::bit_cast<uint32_t>(v.z));
    };
    auto same = [](const lengths::Vec3& a, const lengths::Vec3& b) {
        return std::bit_cast<uint32_t>(a.x) == std::bit_cast<uint32_t>(b.x) &&
               std::bit_cast<uint32_t>(a.y) == std::bit_cast<uint32_t>(b.y) &&
               std::bit_cast<uint32_t>(a.z) == std::bit_cast<uint32_t>(b.z);
    };
    bool move_seat = false;
    if (found && InIKScaleList(base, seat.character, scale)) {
        const char* part = GuestStr(base, Load32(base, seat.character + kBandCharacter_InstrumentType));
        const bool seated = part && std::strcmp(part, "drum") == 0;
        {
            static std::mutex parts_mutex;
            static std::set<std::string> parts;
            std::lock_guard lock(parts_mutex);
            if (parts.insert(part ? part : "").second) {
                REXLOG_INFO("Custom character on its own lengths plays \"{}\"{}", part ? part : "",
                            seated ? ": seated, so RB3's pelvis height" : "");
            }
        }
        Store32(base, scale + kCharIKScale_Scale, std::bit_cast<uint32_t>(seated ? seat.rb3 : seat.own));
        move_seat = seated && seat.seat && dest;
        if (dest && seat.written && same(load_pos(dest), *seat.written)) {
            // no clip set the pelvis since the last move: put it back as the game left it
            store_pos(dest, seat.unmoved);
        }
    }
    __imp__CharIKScale__Poll(ctx, base);
    if (!found) return;
    std::lock_guard lock(g_seat_mutex);
    const auto it = g_seat_scales.find(scale);
    if (it == g_seat_scales.end()) return;
    if (!move_seat) {
        it->second.written.reset();
        return;
    }
    const lengths::Vec3 unmoved = load_pos(dest);
    const lengths::Vec3 moved = lengths::SeatedPelvis(unmoved, *seat.seat);
    store_pos(dest, moved);
    if (!base[dest + kTrans_Dirty]) {
        PPCContext call = CallContext(ctx, 0x400);
        call.r3.u64 = dest;
        RndTransformable__SetDirty_Force(call, base);
    }
    it->second.unmoved = unmoved;
    it->second.written = moved;
    static std::mutex logged_mutex;
    static std::set<uint32_t> logged;
    std::lock_guard log_lock(logged_mutex);
    if (logged.insert(seat.character).second) {
        const char* name = CustomCharacterOf(base, seat.character);
        REXLOG_INFO("Custom character: {} sits {:g} in forward and {:g} in down on drums, so its kick foot reaches the pedal",
                    name ? name : "?", seat.seat->forward, seat.seat->down);
    }
}

extern "C" REX_FUNC(CharIKScale__dt) {
    {
        std::lock_guard lock(g_seat_mutex);
        g_seat_scales.erase(ctx.r3.u32 - kCharIKScale_Dtor);
    }
    __imp__CharIKScale__dt(ctx, base);
}

// CharFaceServo::ApplyProceduralWeights(): CharLipSyncDriver::Poll calls it
// once a frame; it adds the Blink clip(s) to the face's bones at the blink
// weight CharEyes::ProceduralBlinkUpdate gave it (mBlinkWeight). The upper
// lids' rotations add as weight x quaternion, and the servo's Poll then fills
// each with the identity at 1 - the summed weight (CharBones::
// ScaleAddIdentity, which lets it go negative), so a weight past 1 turns the
// lids further than the clip. RB3's female Blink turns the upper lids 16
// degrees (the male's 27), too little for the Guitar Hero II women's wide-open
// lids: a custom character whose sidecar has a blink_scale gets the clip at
// that many times the weight (its lower lids rise that much more too). The
// weight is put back afterwards, so nothing else sees the scaled one. Every
// other character's servo isn't in the map, so it blinks as the game's.
extern "C" REX_FUNC(CharFaceServo__ApplyProceduralWeights) {
    const uint32_t servo = ctx.r3.u32;
    std::optional<float> scale;
    if (servo) {
        std::lock_guard lock(g_blink_mutex);
        if (const auto it = g_blink_scales.find(servo); it != g_blink_scales.end()) scale = it->second;
    }
    if (!scale) {
        __imp__CharFaceServo__ApplyProceduralWeights(ctx, base);
        return;
    }
    const uint32_t weight_addr = servo + kCharFaceServo_BlinkWeight;
    const uint32_t weight = Load32(base, weight_addr);
    Store32(base, weight_addr, std::bit_cast<uint32_t>(
        band3::custom_character_lengths::ScaledBlinkWeight(std::bit_cast<float>(weight), scale)));
    __imp__CharFaceServo__ApplyProceduralWeights(ctx, base);
    Store32(base, weight_addr, weight);
}

extern "C" REX_FUNC(CharFaceServo__dt) {
    {
        std::lock_guard lock(g_blink_mutex);
        g_blink_scales.erase(ctx.r3.u32);
    }
    __imp__CharFaceServo__dt(ctx, base);
}

// DirLoader::LoadObjects(FilePath*, callback, BinStream*): a scene loaded
// whole, returning its ObjectDir. After the game's prefabs, the custom
// characters are added to them.
extern "C" REX_FUNC(DirLoader__LoadObjects) {
    const uint32_t path = ctx.r3.u32;
    const char* text = path ? GuestStr(base, Load32(base, path + kString_Chars)) : nullptr;
    if (!text || std::strcmp(text, kPrefabsMilo) != 0) {
        __imp__DirLoader__LoadObjects(ctx, base);
        return;
    }
    __imp__DirLoader__LoadObjects(ctx, base);
    const uint32_t prefabs = ctx.r3.u32;
    if (!prefabs) {
        REXLOG_WARN("Custom character: the game's {} didn't load, so none are added", kPrefabsMilo);
        return;
    }
    AddCustomCharacters(ctx, base, prefabs);
    AddClassicCharacters(ctx, base, prefabs);
    ctx.r3.u64 = prefabs;
}

// GetPortraitPath(PrefabChar*): the picture shown for a prefab, a path with
// its name in it (Rock Band 3 Deluxe's are char/prefab/images/<name>_keep.bmp).
// A custom character's is char/main/custom/characters/<name>.bmp, so
// gen/<name>.bmp_xbox on disk. Rock Band 3 Deluxe's overshell Characters list
// loads its portraits itself, from char/prefab/images/gen/<name>_keep.bmp_xbox
// (ui/overshell/slot_states.dta), which a loose file there gives it.
extern "C" REX_FUNC(GetPrefabPortraitPath) {
    __imp__GetPrefabPortraitPath(ctx, base);
    const char* path = GuestStr(base, ctx.r3.u32);
    if (!path) return;
    std::lock_guard lock(g_mutex);
    // the longest name in it, so prefab_a doesn't take prefab_ab's
    const std::string* found = nullptr;
    for (const std::string& name : g_characters) {
        if (std::strstr(path, name.c_str()) && (!found || name.size() > found->size())) found = &name;
    }
    if (!found) return;
    uint32_t& portrait = g_portraits[*found];
    if (!portrait) {
        const std::string text = std::string(kCustomFolder) + *found + ".bmp";
        portrait = band3::sdk::SystemHeap()->SystemHeapAlloc(static_cast<uint32_t>(text.size() + 1), 4);
        if (!portrait) return;
        std::memcpy(base + portrait, text.c_str(), text.size() + 1);
    }
    ctx.r3.u64 = portrait;
}
