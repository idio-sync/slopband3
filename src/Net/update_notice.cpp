#include "update_notice.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>
#include "update_apply.h"

namespace band3::update {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kNotice = "update/notice.txt";

std::optional<std::string> ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream text;
    text << in.rdbuf();
    if (in.bad()) return std::nullopt;
    return std::move(text).str();
}

}

std::string ShortCommit(std::string_view commit) { return std::string(commit.substr(0, 7)); }

std::string UpdatedNotice(std::string_view commit) { return "Updated to " + ShortCommit(commit); }

std::string BackNotice(std::string_view commit) { return "Back on " + ShortCommit(commit); }

std::string RecoveredNotice(std::string_view commit) {
    return "The last update didn't finish; band3 is back on " +
           (commit.empty() ? std::string("the build it had before") : ShortCommit(commit));
}

std::string UnrecoveredNotice() {
    return "An update was cut off and band3 couldn't put its files back. Unpack a nightly's zip over "
           "band3's folder, delete update/swap.toml there, then start band3 again.";
}

bool WriteNotice(const fs::path& root, std::string_view line) {
    std::error_code ec;
    fs::create_directories(PathIn(root, "update"), ec);
    std::ofstream out(PathIn(root, kNotice), std::ios::binary | std::ios::trunc);
    out << line << '\n';
    out.close();
    return bool(out);
}

std::optional<std::string> TakeNotice(const fs::path& root) {
    const fs::path path = PathIn(root, kNotice);
    const auto text = ReadFile(path);
    if (!text) return std::nullopt;
    // deleted whatever it says, so a notice that can't be shown isn't kept
    std::error_code ec;
    fs::remove(path, ec);
    std::string line = text->substr(0, text->find('\n'));
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t") == std::string::npos) return std::nullopt;
    return line;
}

std::optional<State> ReadInstalledState(const fs::path& root) {
    const auto text = ReadFile(PathIn(root, "update/state.toml"));
    if (!text) return std::nullopt;
    return ReadState(*text);
}

bool IsExecutableName(std::string_view running, std::string_view expected, bool windows) {
    if (running.size() != expected.size()) return false;
    for (size_t i = 0; i < running.size(); i++) {
        char a = running[i], b = expected[i];
        if (windows) {
            a = char(std::tolower(static_cast<unsigned char>(a)));
            b = char(std::tolower(static_cast<unsigned char>(b)));
        }
        if (a != b) return false;
    }
    return true;
}

void DeleteDownload(const fs::path& root) {
    std::error_code ec;
    fs::remove(PathIn(root, "update/download.zip"), ec);
    fs::remove(PathIn(root, "update/download.zip.part"), ec);
}

bool SwapUnfinished(const fs::path& root) {
    std::error_code ec;
    return fs::exists(PathIn(root, "update/swap.toml"), ec);
}

std::string DateOf(std::chrono::system_clock::time_point when) {
    const std::chrono::year_month_day day{std::chrono::floor<std::chrono::days>(when)};
    char text[16];
    std::snprintf(text, sizeof(text), "%04d-%02u-%02u", int(day.year()), unsigned(day.month()),
                  unsigned(day.day()));
    return text;
}

}
