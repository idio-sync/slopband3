#include "src/bug_report_files.h"
#include <algorithm>
#include <ctime>
#include <fstream>
#include <iterator>
#include <system_error>
#include "src/Net/zip_writer.h"

namespace band3::bug_report {

namespace fs = std::filesystem;

namespace {

constexpr size_t kKeepReports = 5;
constexpr std::string_view kReportName = "band3-report-";
// how far into a log to look for its run and for the game starting
constexpr size_t kLookIn = 4 << 20;
// logs written before kGameLine: the game's files are mounted as it starts
constexpr std::string_view kOldGameLine = ") writes go to ";
constexpr std::string_view kBuildLine = "band3 build ";

std::string ReadPart(const fs::path& path, uint64_t from, size_t size) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(std::streamoff(from));
    std::string text(size, '\0');
    in.read(text.data(), std::streamsize(size));
    text.resize(size_t(in.gcount()));
    return text;
}

bool StartsWithTime(std::string_view line) {
    return line.size() > 19 && line[4] == '-' && line[7] == '-' && line[10] == ' ' && line[13] == ':' && line[16] == ':';
}

// the word after `mark`, "" without it
std::string WordAfter(std::string_view text, std::string_view mark) {
    const size_t at = text.find(mark);
    if (at == std::string_view::npos) return {};
    const std::string_view rest = text.substr(at + mark.size());
    return std::string(rest.substr(0, rest.find_first_of(" \r\n")));
}

std::string FirstTime(std::string_view text) {
    for (size_t at = 0; at < text.size();) {
        if (StartsWithTime(text.substr(at))) return std::string(text.substr(at, 19));
        const size_t next = text.find('\n', at);
        if (next == std::string_view::npos) break;
        at = next + 1;
    }
    return {};
}

std::string LastTime(std::string_view text) {
    std::string last;
    for (size_t at = 0; at < text.size();) {
        if (StartsWithTime(text.substr(at))) last = text.substr(at, 19);
        const size_t next = text.find('\n', at);
        if (next == std::string_view::npos) break;
        at = next + 1;
    }
    return last;
}

struct Dated {
    fs::path path;
    fs::file_time_type time;
};
// the files in `folder` that `wanted` takes, the newest first
template <typename F>
std::vector<Dated> Newest(const fs::path& folder, F&& wanted) {
    std::vector<Dated> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code file;
        if (!it->is_regular_file(file) || !wanted(it->path())) continue;
        const auto time = it->last_write_time(file);
        if (!file) out.push_back({it->path(), time});
    }
    std::ranges::sort(out, std::greater{}, &Dated::time);
    return out;
}

std::string Stamp() {
    const std::time_t now = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    char text[32];
    std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", &t);
    return text;
}

bool Named(const fs::path& path, std::string_view start, std::string_view extension) {
    return path.filename().string().starts_with(start) && path.extension() == extension;
}

}  // namespace

std::vector<Run> ListRuns(const fs::path& logs, std::string_view current_id, size_t count) {
    const auto crashes = Newest(logs, [](const fs::path& p) { return Named(p, "crash-", ".txt"); });
    std::vector<Run> out;
    size_t earlier = 0;
    for (const Dated& log : Newest(logs, [](const fs::path& p) { return Named(p, "band3", ".log"); })) {
        if (earlier >= count) break;
        const std::string text = ReadPart(log.path, 0, kLookIn);
        Run run{.log = log.path};
        run.id = WordAfter(text, kRunLine);
        run.build = WordAfter(text, kBuildLine);
        run.started = FirstTime(text);
        run.current = !run.id.empty() && run.id == current_id;
        run.game = text.find(kGameLine) != std::string::npos || text.find(kOldGameLine) != std::string::npos;
        for (const Dated& crash : crashes) {
            const std::string id = crash.path.stem().string().substr(6);
            // a run from before they had IDs ended as its report was written
            const auto apart = crash.time > log.time ? crash.time - log.time : log.time - crash.time;
            if (run.id.empty() ? apart > std::chrono::minutes(2) : id != run.id) continue;
            run.id = id;
            run.crash = crash.path;
            break;
        }
        if (!run.current && !run.game && run.crash.empty()) continue;
        std::error_code ec;
        const uint64_t size = fs::file_size(log.path, ec);
        constexpr uint64_t kEnd = 64 << 10;
        run.ended = LastTime(ReadPart(log.path, !ec && size > kEnd ? size - kEnd : 0, kEnd));
        if (run.current) {
            out.insert(out.begin(), std::move(run));
        } else {
            out.push_back(std::move(run));
            earlier++;
        }
    }
    return out;
}

std::string ReadLog(const fs::path& log, size_t head, size_t tail) {
    std::error_code ec;
    const uint64_t size = fs::file_size(log, ec);
    if (ec) return {};
    if (size <= head + tail) return ReadPart(log, 0, size_t(size));
    std::string start = ReadPart(log, 0, head), end = ReadPart(log, size - tail, tail);
    if (const size_t cut = start.rfind('\n'); cut != std::string::npos) start.resize(cut + 1);
    if (const size_t cut = end.find('\n'); cut != std::string::npos) end.erase(0, cut + 1);
    return start + "[... " + std::to_string(size - start.size() - end.size()) + " bytes left out ...]\n" + end;
}

namespace {

// a request's text files, cleaned; `head` and `tail`: how much of the log
struct Texts {
    std::string setup, log, crash, settings;
};
Texts Read(const Request& request, size_t head = 1 << 20, size_t tail = 8 << 20) {
    std::string log, crash;
    if (request.run && !request.run->log.empty()) log = ReadLog(request.run->log, head, tail);
    if (request.run && !request.run->crash.empty()) crash = ReadLog(request.run->crash);
    Cleaner cleaner(request.known);
    cleaner.Learn(log);
    // in the order they're read, so the first stand-ins are in the first file
    Texts out;
    out.setup = cleaner.Clean(request.setup);
    out.log = cleaner.Clean(log);
    out.crash = cleaner.Clean(crash);
    out.settings = cleaner.Clean(request.settings);
    return out;
}

void AddTexts(std::vector<zip::File>& files, const Texts& texts) {
    if (!texts.log.empty()) files.push_back({"band3.log", texts.log});
    if (!texts.crash.empty()) files.push_back({"crash.txt", texts.crash});
    if (!texts.settings.empty()) files.push_back({"settings.txt", texts.settings});
}

Made WriteZip(const fs::path& path, const std::string& packed) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(packed.data(), std::streamsize(packed.size()));
    out.close();
    if (out) return {.zip = path};
    fs::remove(path, ec);
    return {.error = "The report couldn't be written to the logs folder. The disk may be full."};
}

}  // namespace

fs::path DumpOf(const Run& run) {
    if (run.crash.empty()) return {};
    fs::path dump = run.crash;
    dump.replace_extension(".dmp");
    std::error_code ec;
    return fs::is_regular_file(dump, ec) ? dump : fs::path();
}

Made MakeReport(const Request& request) {
    const Texts texts = Read(request);
    std::vector<zip::File> files;
    files.push_back({"report.txt", "What happened:\n" + request.what + "\n\n" + texts.setup});
    AddTexts(files, texts);
    Made made = WriteZip(request.logs / (std::string(kReportName) + Stamp() + ".zip"), zip::Write(files));
    made.crash_text = texts.crash;
    if (!made.error.empty()) return made;
    std::error_code ec;
    const auto reports = Newest(request.logs, [](const fs::path& p) { return Named(p, kReportName, ".zip"); });
    for (size_t i = kKeepReports; i < reports.size(); i++) {
        if (reports[i].path != made.zip) fs::remove(reports[i].path, ec);
    }
    return made;
}

Packed PackReport(const Request& request, size_t limit) {
    // the server unpacks no more than 32 MB
    constexpr uint64_t kMaxDump = 20 << 20;
    std::string dump, no_dump;
    bool cut = false;
    if (request.dump && request.run) {
        const fs::path path = DumpOf(*request.run);
        std::error_code ec;
        const uint64_t size = path.empty() ? 0 : fs::file_size(path, ec);
        if (!ec && size > 0 && size <= kMaxDump) dump = ReadPart(path, 0, size_t(size));
        if (dump.empty()) no_dump = "The crash dump couldn't be included.";
    }
    for (size_t head = 1 << 20, tail = 8 << 20; tail >= 64 << 10; head /= 2, tail /= 2) {
        const Texts texts = Read(request, head, tail);
        Info info = request.info;
        info.what = request.what;
        info.contact = request.contact;
        if (request.run) info.run = request.run->id;
        if (!texts.crash.empty()) {
            info.crash = CrashWord(texts.crash);
            info.signature = Signature(texts.crash);
        }
        std::vector<zip::File> files;
        files.push_back({"report.json", InfoJson(info)});
        AddTexts(files, texts);
        if (!dump.empty()) {
            files.push_back({"crash.dmp", dump});
            std::string packed = zip::Write(files);
            if (packed.size() <= limit) return {.zip = std::move(packed)};
            files.pop_back();
            dump.clear();
            no_dump = "The crash dump was too big to include.";
        }
        std::string packed = zip::Write(files);
        if (packed.size() <= limit) {
            if (cut) no_dump += std::string(no_dump.empty() ? "" : " ") + "Only the end of the log fitted.";
            return {.zip = std::move(packed), .left_out = no_dump};
        }
        cut = true;
    }
    return {.error = "The report is too big to send."};
}

Made MakePreview(const Request& request) {
    const Packed packed = PackReport(request);
    if (!packed.error.empty()) return {.error = packed.error};
    return WriteZip(request.logs / "report-preview.zip", packed.zip);
}

}  // namespace band3::bug_report
