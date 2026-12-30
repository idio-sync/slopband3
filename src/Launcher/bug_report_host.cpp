#include "bug_report_host.h"
#include <fstream>
#include <iterator>
#include <utility>
#include <SDL3/SDL_misc.h>
#include <rex/logging/logger.h>
#include "launcher_cvars.h"
#include "launcher_settings.h"
#include "src/Content/profiles.h"
#include "src/Net/report_sender.h"
#include "src/Net/update_check.h"
#include "src/build_tag.h"
#include "src/config.h"
#include "src/crash_trace.h"
#include "src/issue_report.h"
#include "src/sdk_compat/filesystem.h"
#include "src/settings.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace band3::launcher {

namespace fs = std::filesystem;

namespace {

constexpr size_t kEarlierRuns = 5;

// the zip, selected in its folder (where the system can't, the folder)
void ShowInFolder(const fs::path& file) {
#ifdef _WIN32
    const std::wstring select = L"/select,\"" + file.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
#else
    SDL_OpenURL(("file://" + file.parent_path().string()).c_str());
#endif
}

void OpenFile(const fs::path& file) {
#ifdef _WIN32
    ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    SDL_OpenURL(("file://" + file.string()).c_str());
#endif
}

issue_report::Setup SetupNow(const std::string& where) {
    return {.build = BuildTag(), .renderer = REXCVAR_GET(renderer), .gpu = crash_trace::GpuName(), .where = where};
}

// the profiles', from their list: the launcher hasn't opened it
void AddProfiles(bug_report::Known& known) {
    std::ifstream in(UserDataRoot() / "profiles.toml", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    profiles::Store store;
    if (!text.empty()) profiles::ParseStore(text, store);
    for (const profiles::Profile& p : store.profiles) {
        known.names.push_back(p.name);
        known.xuids.push_back(profiles::XuidText(p.xuid));
    }
    known.names.push_back(REXCVAR_GET(username));
}

void Prepare(bug_report::Request& request, bool settings, const std::string& where) {
    // this run's log, up to now
    rex::GetLogger().Flush();
    request.logs = crash_trace::LogsFolder();
    request.setup = issue_report::SetupText(SetupNow(where));
    if (request.run) {
        request.setup += "Run: " + request.run->id + "\n";
        if (!request.run->build.empty() && request.run->build != BuildTag()) {
            request.setup += "Run's build: " + request.run->build + "\n";
        }
    }
    // the build it happened on, which an update may have replaced since
    request.info = {.id = bug_report::NewId(),
                    .build = request.run && !request.run->build.empty() ? request.run->build : BuildTag(),
                    .os = std::string(issue_report::kOs),
                    .renderer = REXCVAR_GET(renderer),
                    .gpu = crash_trace::GpuName(),
                    .from = where};
    AddProfiles(request.known);
    std::vector<bug_report::SettingValue> values;
    for (const RegistryCvar& cvar : ReadRegistry()) {
        std::string value = rex::cvar::GetFlagByName(cvar.name);
        if (SameValue(cvar.type, value, cvar.default_value)) continue;
        if (cvar.type == ValueType::kString && bug_report::PrivateSetting(cvar.name)) {
            request.known.secrets.emplace_back(cvar.name, value);
        }
        values.push_back({cvar.name, std::move(value), cvar.default_value});
    }
    if (settings) request.settings = bug_report::SettingsText(std::move(values));
}

void OpenForm(const bug_report::Request& request, const bug_report::Made& made, const std::string& where) {
    const std::string repo(issue_report::RepoOr(update::Repo()));
    std::string url;
    if (request.run && !request.run->crash.empty()) {
        url = issue_report::CrashUrl(repo,
                                     {.report = request.run->crash.filename().string(),
                                      .kind = bug_report::KindOf(made.crash_text),
                                      .build = request.run->build},
                                     made.crash_text, request.what);
    } else {
        issue_report::Setup setup = SetupNow(where);
        // the build it happened on, which an update may have replaced since
        if (request.run && !request.run->build.empty()) setup.build = request.run->build;
        url = issue_report::BugUrl(repo, setup, request.what);
    }
    REXLOG_INFO("Report a Bug: opening the {} form for {}", request.run && !request.run->crash.empty() ? "crash" : "bug",
                made.zip.filename().string());
    ShowInFolder(made.zip);
    // after the folder, so the browser comes up in front of it
    SDL_OpenURL(url.c_str());
}

}

ui::ReportHost MakeReportHost(bug_report::Opened from, std::string where, std::function<void()> back,
                              std::function<std::string()> back_label) {
    return {.from = from,
            .runs =
                [] {
                    // this run's log is read while it's still written
                    rex::GetLogger().Flush();
                    return bug_report::ListRuns(crash_trace::LogsFolder(), crash_trace::RunId(), kEarlierRuns);
                },
            .make = [](const bug_report::Request& request) { return bug_report::MakeReport(request); },
            .prepare = [where](bug_report::Request& request, bool settings) { Prepare(request, settings, where); },
            .open_form = [where](const bug_report::Request& request,
                                 const bug_report::Made& made) { OpenForm(request, made, where); },
            .open_zip = [](const bug_report::Made& made) { OpenFile(made.zip); },
            .send_to =
                [] {
                    const std::string url = REXCVAR_GET(report_url);
                    return report_sender::Usable(url) ? url : std::string();
                },
            .pack = [](const bug_report::Request& request) { return bug_report::PackReport(request); },
            .preview = [](const bug_report::Request& request) { return bug_report::MakePreview(request); },
            .send = [](const std::string& url, const std::string& zip) { return report_sender::Send(url, zip); },
            .back = std::move(back),
            .back_label = std::move(back_label)};
}

}
