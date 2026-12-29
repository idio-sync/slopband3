// A song's envelope read from its package (song_audio.h): the package opened
// as package_songs.cpp opens them, its mogg read whole, its Ogg decoded. A
// song in no package is looked for in the game's archive (the disc's songs);
// an encrypted mogg is decrypted first (mogg_crypt.h).

#include "src/Video/song_audio.h"

#include "src/sdk_compat/filesystem.h"
#include "src/sdk_compat/kernel.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include "src/Content/ark_archive.h"
#include "src/Content/game_version.h"
#include "src/Content/live_content.h"
#include "src/Content/package_songs.h"
#include "src/Content/package_files.h"
#include "src/Video/mogg.h"
#include "src/Video/mogg_crypt.h"
#include "src/Video/video_decoder.h"
#include "src/config.h"
#include "src/settings.h"

namespace band3::video {

namespace {

// bigger than any song's audio
constexpr size_t kMaxMogg = size_t{1} << 30;

uint32_t Version(std::span<const uint8_t> head) {
    return uint32_t(head[0]) | uint32_t(head[1]) << 8 | uint32_t(head[2]) << 16 |
           uint32_t(head[3]) << 24;
}

// A mogg read whole, decrypted in place if it's encrypted; its Ogg's offset
SongAudioResult Decrypted(std::vector<uint8_t>& mogg, const std::string& name, uint32_t& ogg_offset,
                          std::string& error) {
    const std::optional<MoggHeader> header = ParseMoggHeader(mogg);
    if (!header) {
        error = name + " isn't a song's audio";
        return SongAudioResult::kFailed;
    }
    if (header->version != kMoggUnencrypted) {
        if (!MoggDecryptable(header->version)) return SongAudioResult::kEncrypted;
        std::string why;
        if (!DecryptMogg(mogg, why)) {
            error = name + " couldn't be decrypted: " + why;
            return SongAudioResult::kFailed;
        }
    }
    ogg_offset = header->ogg_offset;
    return SongAudioResult::kOk;
}

// A mogg read whole: its Ogg decoded, decrypted first if it's encrypted
SongAudioResult MoggEnvelope(std::vector<uint8_t>& mogg, const std::string& name,
                             std::vector<float>& envelope, std::string& error) {
    uint32_t ogg_offset = 0;
    if (const SongAudioResult r = Decrypted(mogg, name, ogg_offset, error); r != SongAudioResult::kOk)
        return r;
    envelope = OggVorbisEnvelope(std::span(mogg).subspan(ogg_offset), kPackageSongSeconds, error);
    return envelope.empty() ? SongAudioResult::kFailed : SongAudioResult::kOk;
}

// The song's mogg from its package, read whole (an encrypted one band3 can't
// decrypt isn't read past its header), and with `dta` its package's
// songs/songs.dta's text, if it has one
SongAudioResult ReadPackageMogg(const SongMogg& where, std::vector<uint8_t>& mogg,
                                std::string* dta, std::string& error) {
    const auto files = content::PackageFiles::Open(rex::string::to_path(where.package));
    if (!files) {
        error = "its package couldn't be opened";
        return SongAudioResult::kFailed;
    }
    const std::optional<uint64_t> size = files->Size(where.mogg);
    if (!size) {
        error = "its package has no " + where.mogg;
        return SongAudioResult::kFailed;
    }
    if (*size < 8 || *size > kMaxMogg) {
        error = where.mogg + " isn't a song's audio";
        return SongAudioResult::kFailed;
    }
    // the header first: one band3 can't decrypt isn't read further
    uint8_t head[8];
    if (!files->Read(where.mogg, 0, head)) {
        error = "its audio couldn't be read";
        return SongAudioResult::kFailed;
    }
    const uint32_t version = Version(head);
    if (version != kMoggUnencrypted && !MoggDecryptable(version)) return SongAudioResult::kEncrypted;
    mogg.resize(*size);
    if (!files->Read(where.mogg, 0, mogg)) {
        error = "its audio couldn't be read";
        return SongAudioResult::kFailed;
    }
    if (dta) {
        // up to 16 MB, as v0.10's read of it
        constexpr uint64_t kMaxDta = uint64_t{16} << 20;
        const std::optional<uint64_t> dta_size = files->Size("songs/songs.dta");
        if (dta_size && *dta_size <= kMaxDta) {
            std::vector<uint8_t> text(*dta_size);
            if (files->Read("songs/songs.dta", 0, text)) dta->assign(text.begin(), text.end());
        }
    }
    return SongAudioResult::kOk;
}

SongAudioResult FromPackage(const SongMogg& where, std::vector<float>& envelope,
                            std::string& error) {
    std::vector<uint8_t> mogg;
    if (const SongAudioResult r = ReadPackageMogg(where, mogg, nullptr, error); r != SongAudioResult::kOk)
        return r;
    return MoggEnvelope(mogg, where.mogg, envelope, error);
}

// The game's archives, title update's first (the game takes its files over
// the main one's), each read once and kept while its header's unchanged
std::vector<std::shared_ptr<const content::ArkArchive>> Archives() {
    struct Kept {
        std::filesystem::path header;
        std::filesystem::file_time_type stamp;
        std::shared_ptr<const content::ArkArchive> ark;
    };
    static std::mutex mutex;
    static std::vector<Kept> kept;
    std::lock_guard lock(mutex);
    std::vector<std::shared_ptr<const content::ArkArchive>> out;
    const content::Game game = content::OpenGame(GameDataRoot());
    const content::GameCopy& copy = game.copy;
    for (const std::string name : {"patch_xbox.hdr", "main_xbox.hdr"}) {
        // the version's own, when one's added over the copy
        const bool added = game.added && name == "patch_xbox.hdr";
        const std::filesystem::path header = (added ? game.added->folder : copy.file) / "gen" / name;
        std::error_code ec;
        // a disc image's own time, for what's in it
        const auto stamp =
            std::filesystem::last_write_time(added || copy.kind == content::CopyKind::kFolder ? header : copy.file, ec);
        if (ec) continue;
        auto it = std::find_if(kept.begin(), kept.end(), [&](const Kept& k) { return k.header == header; });
        if (it == kept.end() || it->stamp != stamp) {
            std::string error;
            std::optional<content::ArkArchive> ark = content::ArkArchive::Open(game.files, "gen/" + name, error);
            if (!ark) continue;
            if (it == kept.end()) it = kept.insert(kept.end(), Kept{header, stamp, nullptr});
            it->stamp = stamp;
            it->ark = std::make_shared<const content::ArkArchive>(std::move(*ark));
        }
        out.push_back(it->ark);
    }
    return out;
}

// a song of the game's own from its archive: songs/<shortname>/<shortname>.mogg
SongAudioResult FromArchive(std::string_view shortname, std::vector<float>& envelope,
                            std::string& error) {
    const std::string name = std::format("songs/{0}/{0}.mogg", shortname);
    for (const auto& ark : Archives()) {
        if (!ark->Has(name)) continue;
        std::vector<uint8_t> mogg;
        if (!ark->Read(name, mogg, error)) return SongAudioResult::kFailed;
        return MoggEnvelope(mogg, name, envelope, error);
    }
    return SongAudioResult::kNotFound;
}

}

std::optional<std::string> MissingSongDrive(std::string_view shortname) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::optional<SongMogg> where =
        FindSongMogg(content::PackageSongsNow(std::chrono::seconds(20)), shortname);
    if (where) {
        const fs::path package = rex::string::to_path(where->package);
        if (fs::exists(package, ec)) return std::nullopt;
        // the nearest folder that's gone: the drive's, or the songs folder on it
        fs::path gone = package.parent_path();
        while (gone.has_parent_path() && gone.parent_path() != gone && !fs::exists(gone.parent_path(), ec))
            gone = gone.parent_path();
        return fs::exists(gone, ec) ? "its package " + rex::string::PathToUTF8(package) + " isn't there"
                                    : "the folder " + rex::string::PathToUTF8(gone) + " isn't there";
    }
    const std::string name = std::format("songs/{0}/{0}.mogg", shortname);
    for (const auto& ark : Archives())
        if (ark->Has(name)) return std::nullopt;
    for (const fs::path& folder : content::ContentFolders(REXCVAR_GET(content_folders)))
        if (!fs::exists(folder, ec)) return "the folder " + rex::string::PathToUTF8(folder) + " isn't there";
    return std::nullopt;
}

SongAudioResult PackageSongAudio(std::string_view shortname, SongAudioFile& audio, std::string& error) {
    audio = {};
    const std::optional<SongMogg> where =
        FindSongMogg(content::PackageSongsNow(std::chrono::seconds(20)), shortname);
    std::string name;
    if (where) {
        std::string dta;
        if (const SongAudioResult r = ReadPackageMogg(*where, audio.mogg, &dta, error);
            r != SongAudioResult::kOk)
            return r;
        audio.tracks = content::SongTracks(dta, shortname);
        name = where->mogg;
    } else {
        name = std::format("songs/{0}/{0}.mogg", shortname);
        bool found = false;
        for (const auto& ark : Archives()) {
            if (!ark->Has(name)) continue;
            if (!ark->Read(name, audio.mogg, error)) return SongAudioResult::kFailed;
            found = true;
            break;
        }
        if (!found) return SongAudioResult::kNotFound;
    }
    return Decrypted(audio.mogg, name, audio.ogg_offset, error);
}

SongAudioResult PackageSongEnvelope(std::string_view shortname, std::vector<float>& envelope,
                                    std::string& error) {
    envelope.clear();
    // on a thread of its own, so it can wait a while for the packages' first read
    const std::optional<SongMogg> where =
        FindSongMogg(content::PackageSongsNow(std::chrono::seconds(20)), shortname);
    if (where) return FromPackage(*where, envelope, error);
    return FromArchive(shortname, envelope, error);
}

}
