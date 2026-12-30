#include "song_unpack.h"

#include <algorithm>
#include <set>
#include <span>
#include <system_error>
#include <utility>
#include "src/Content/drop_songs.h"
#include "src/Content/package_scan.h"
#include "src/Content/song_zip.h"

namespace band3::rhythmverse {

namespace fs = std::filesystem;
namespace song_zip = content::song_zip;

namespace {

bool IsRockBand(const fs::path& zip, const zip::Entry& entry) {
    const std::string head = song_zip::Peek(zip, entry, content::kHeaderBytes);
    const auto header = content::ParsePackageHeader(
        std::span(reinterpret_cast<const uint8_t*>(head.data()), head.size()));
    return header && std::ranges::find(content::kRb3TitleIds, header->title_id) != std::end(content::kRb3TitleIds);
}

// path's own name, or the numbered one beside it
fs::path Beside(const fs::path& path, size_t number) {
    if (number == 1) return path;
    const std::string suffix = "_" + std::to_string(number);
    if (path.extension() == fs::path(content::kPendingSuffix)) {
        fs::path out = fs::path(path).replace_extension();
        out += suffix;
        out += content::kPendingSuffix;
        return out;
    }
    fs::path out = path;
    out += suffix;
    return out;
}

}

bool LooksLikeZip(std::string_view first_bytes) { return first_bytes.starts_with("PK\x03\x04"); }

Unpacked UnpackSongs(const fs::path& zip, const fs::path& path, const std::function<bool()>& stop) {
    Unpacked out;
    std::string error;
    auto listing = song_zip::List(zip, &error);
    if (!listing) {
        out.error = "the zip can't be read: " + error;
        return out;
    }
    // by name, so an update's packages fall as the first download's did
    std::ranges::sort(listing->files, {}, [](const song_zip::File& f) { return f.folder + "/" + f.name; });
    song_zip::Budget budget;
    std::set<int32_t> had;
    std::error_code ec;
    // each is put in place once all are here: with some of a zip's songs the
    // download would count as done, and the rest never be fetched
    std::vector<std::pair<fs::path, fs::path>> parts;  // and where each goes
    bool whole = true;
    for (const song_zip::File& file : listing->files) {
        if (stop && stop()) {
            error = "stopped";
            whole = false;
            break;
        }
        if (!file.entry.problem.empty()) {
            if (error.empty()) error = song_zip::WhyNot(file.entry);
            continue;
        }
        if (!IsRockBand(zip, file.entry)) continue;
        const fs::path to = Beside(path, parts.size() + 1);
        fs::path part = to;
        // the zip itself is path.part
        part += ".unpacked";
        part += content::kPartialSuffix;
        if (std::string why = song_zip::Extract(zip, file.entry, part, budget, stop); !why.empty()) {
            error = std::move(why);
            whole = false;
            break;
        }
        const auto songs = content::drop::SongsIn(part);
        const bool again = std::ranges::all_of(songs, [&](const content::DtaSong& song) {
            return song.song_id && had.contains(song.song_id);
        });
        if (songs.empty() || again) {
            fs::remove(part, ec);
            continue;
        }
        for (const content::DtaSong& song : songs) had.insert(song.song_id);
        parts.emplace_back(part, to);
    }
    for (const auto& [part, to] : parts) {
        if (whole) {
            fs::rename(part, to, ec);
            if (!ec) {
                out.files.push_back(to);
                continue;
            }
            // those in place already are replaced when it's downloaded again
            error = "couldn't put the file in place: " + ec.message();
            whole = false;
        }
        fs::remove(part, ec);
    }
    if (!whole) out.files.clear();
    if (out.files.empty()) out.error = error.empty() ? "there's no Xbox 360 song in the zip" : error;
    return out;
}

}
