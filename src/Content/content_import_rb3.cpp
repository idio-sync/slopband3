#include "content_import_rb3.h"

#include <filesystem>
#include <optional>
#include <string_view>

#include "src/Net/sha256.h"

namespace band3::content_import {

namespace {

constexpr const char* kMainHeader = "gen/main_xbox.hdr";
constexpr const char* kPatchHeader = "gen/patch_xbox.hdr";
// a header is half a megabyte
constexpr uint64_t kMaxHeader = uint64_t{64} << 20;

std::string HeaderSha(const content::GameSource& files, const char* header) {
    const auto bytes = files.ReadAll(header, kMaxHeader);
    if (!bytes) return {};
    return net::Sha256Hex(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
}

std::string Utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

}  // namespace

std::string Rb3Fingerprint(const content::GameSource& files) {
    const std::string main = HeaderSha(files, kMainHeader);
    if (main.empty()) return {};
    const std::string patch = HeaderSha(files, kPatchHeader);
    return net::Sha256Hex("rb3-main:" + main + "|patch:" + (patch.empty() ? "none" : patch));
}

std::vector<std::string> Rb3Args(const content::Game& game) {
    if (!game.files->HasFile(kMainHeader)) return {};
    std::vector<std::string> args{"--rb3", Utf8(game.copy.file)};
    if (game.added) {
        args.push_back("--rb3-version");
        args.push_back(Utf8(game.added->folder));
    }
    return args;
}

}  // namespace band3::content_import
