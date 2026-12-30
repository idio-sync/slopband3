// What the player is told about a drop (drop_songs.h)
#include <algorithm>
#include <cstdio>
#include "drop_songs.h"
#include "song_zip.h"

namespace band3::content::drop {

namespace fs = std::filesystem;

namespace {

constexpr size_t kNamesShown = 3;
constexpr size_t kNameBytes = 60;

// a name as text: whatever a file is called, short and in UTF-8
std::string Shown(std::string_view name) {
    const std::string text = song_zip::IsUtf8(name) ? std::string(name) : song_zip::SafeFileName(name);
    if (text.size() <= kNameBytes) return text;
    size_t end = kNameBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) end--;
    return text.substr(0, end) + "...";
}

std::string Songs(size_t count, std::string_view kind = "") {
    return std::to_string(count) + " " + std::string(kind) + (count == 1 ? "song" : "songs");
}

// "A, B, C and 9 more"
std::string Names(const std::vector<std::string>& names, size_t count) {
    std::string out;
    const size_t shown = std::min(names.size(), kNamesShown);
    const size_t more = count > shown ? count - shown : 0;
    for (size_t i = 0; i < shown; i++) {
        if (i > 0) out += i + 1 == shown && more == 0 ? " and " : ", ";
        out += Shown(names[i]);
    }
    if (more && !out.empty()) out += " and " + std::to_string(more) + " more";
    return out;
}

std::string Size(uint64_t bytes) {
    char text[32];
    const double gb = double(bytes) / double(uint64_t{1} << 30);
    if (gb >= 1) {
        std::snprintf(text, sizeof(text), "%.1f GB", gb);
    } else {
        std::snprintf(text, sizeof(text), "%llu MB", static_cast<unsigned long long>((bytes >> 20) + 1));
    }
    return text;
}

std::string ConversionLine(Conversion conversion, bool one) {
    const std::string they = one ? "It" : "They";
    switch (conversion) {
        case Conversion::kRunning:
            return (one ? "It's" : "They're") + std::string(" being converted, and in the Music Library after that.");
        case Conversion::kAtStart:
            return they + "'ll be converted when the game starts.";
        case Conversion::kPaused:
            return they + (one ? " waits" : " wait") + ": converting is paused in Settings > Content Import.";
        case Conversion::kNeedsAnswer:
            return they + (one ? " needs" : " need") +
                   " converting first: say yes to its one-time download in Settings > Content Import.";
        case Conversion::kDeclined:
            return they + (one ? " needs" : " need") +
                   " a converter you said no to downloading. You can change that in Settings > Content Import.";
        case Conversion::kUnsupported:
            return "But band3 can't convert " + std::string(one ? "it" : "them") + " here.";
    }
    return {};
}

std::string OtherLine(Other other, const std::string& name) {
    const std::string shown = Shown(name);
    switch (other) {
        case Other::kArchive:
            return shown + " has to be extracted first. Then drop the songs in it here.";
        case Other::kGameVersion:
            return shown + " is part of the game, not songs. Add it on the launcher's Game Version screen.";
        case Other::kDiscImage:
            return shown + " is a disc image, not songs. Choose it on the launcher's Find Game screen.";
        case Other::kSave:
            return shown + " is a save. Settings > Game > Profile > Import Xbox 360 save takes it.";
        case Other::kPs3:
            return shown + " is for PS3. band3 reads the Xbox 360 version of a song.";
        case Other::kWii:
            return shown + " is for Wii. band3 reads the Xbox 360 version of a song.";
    }
    return {};
}

// a folder by its own name, as its whole path would lose that end when it's
// cut short; a drive by its path
std::string FolderName(const fs::path& folder) {
    return Shown(song_zip::Utf8(IsDriveRoot(folder)      ? folder
                                : folder.has_filename() ? folder.filename()
                                                        : folder.parent_path().filename()));
}

void Say(std::string& text, const std::string& sentence) {
    if (sentence.empty()) return;
    if (!text.empty()) text += ' ';
    text += sentence;
}

}  // namespace

Message ResultMessage(const Report& report, Conversion conversion) {
    Message message;
    const size_t taken = report.added + report.converting;
    if (report.no_folder) {
        message.title = "No songs added";
        message.line = "band3 has no songs folder to put them in. Choose one in Settings > Game.";
        message.problem = true;
        return message;
    }
    if (taken) {
        message.title = report.failed ? "Some songs weren't added" : taken == 1 ? "Song added" : "Songs added";
        const std::string kind = report.added ? "" : "Clone Hero ";
        message.line = "Added " + Songs(taken, kind);
        if (const std::string names = Names(report.names, taken); !names.empty()) message.line += ": " + names;
        message.line += ".";
        if (report.converting) {
            if (report.added) Say(message.line, Songs(report.converting, "Clone Hero ") + (report.converting == 1 ? " is" : " are") + " among them.");
            Say(message.line, ConversionLine(conversion, report.converting == 1));
        }
        if (report.already) {
            Say(message.line, std::to_string(report.already) + (report.already == 1 ? " was" : " were") +
                                  " already in your library.");
        }
        if (report.versions) {
            Say(message.line, std::to_string(report.versions) +
                                  (report.versions == 1 ? " is another version of a song you have, so it was left out."
                                                        : " are other versions of songs you have, so they were left out."));
        }
    } else {
        message.title = "No songs added";
        if (report.already) {
            Say(message.line, report.already == 1 ? "That song is already in your library."
                                                  : "Those " + Songs(report.already) + " are already in your library.");
        }
        if (report.versions) {
            const std::string also = report.already ? "The other" : "That";
            Say(message.line, report.versions == 1
                                  ? also + (report.already ? " is" : "'s") + " another version of a song you have."
                                  : std::to_string(report.versions) + " are other versions of songs you have.");
        }
    }
    if (report.missing) {
        Say(message.line, "There isn't room for " + std::string(taken ? "the rest" : "them") + ": the drive with your songs folder needs " +
                              Size(report.missing) + " more free space.");
    } else if (report.failed) {
        Say(message.line, Songs(report.failed) + " couldn't be added.");
    }
    if (!report.problems.empty()) {
        message.detail = report.problems.front() + ".";
        if (!song_zip::IsUtf8(message.detail)) message.detail = "The log says why.";
        const size_t more = report.problems.size() - 1;
        if (more) Say(message.detail, std::to_string(more) + (more == 1 ? " more problem is" : " more problems are") + " in the log.");
    }
    // what wasn't songs: the news when there's none, else an aside
    std::string rest;
    for (const auto& [other, name] : report.others) Say(rest, OtherLine(other, name));
    if (report.nothing_in.size() == 1) {
        Say(rest, "No songs were found in " + Shown(report.nothing_in.front()) + ".");
    } else if (!report.nothing_in.empty()) {
        Say(rest, "No songs were found in " + std::to_string(report.nothing_in.size()) + " of the things you dropped.");
    }
    if (message.line.empty()) {
        message.line = rest.empty() ? message.detail : rest;
        if (rest.empty()) message.detail.clear();
    } else {
        Say(message.detail, rest);
    }
    message.problem = report.failed || report.missing || !report.problems.empty() ||
                      (!taken && !report.already && !report.versions);
    return message;
}

Message StartMessage() {
    return {.title = "Adding songs", .line = "Looking through what you dropped and copying its songs. You can play on."};
}

Message AskMessage(const std::vector<fs::path>& folders, bool in_game) {
    Message message;
    message.title = "Add these songs?";
    if (folders.empty()) return message;
    const fs::path& first = folders.front();
    if (folders.size() > 1) {
        message.line = "You dropped " + std::to_string(folders.size()) + " big folders of songs.";
    } else if (IsDriveRoot(first)) {
        message.line = FolderName(first) + " is a whole drive.";
    } else {
        message.line = FolderName(first) + " is a big folder of songs.";
    }
    const bool one = folders.size() == 1;
    message.detail = "band3 can use " + std::string(one ? "it where it is" : "them where they are") +
                     (in_game ? ", from the next time it starts" : "") +
                     ". Or it can copy the songs to your songs folder" + (in_game ? " now" : "") +
                     ", which takes time and as much space again.";
    return message;
}

Message UsedMessage(const std::vector<fs::path>& folders, bool in_game) {
    const bool one = folders.size() == 1;
    return {.title = one ? "Folder added" : "Folders added",
            .line = (one ? FolderName(folders.front()) + " is one of your song folders now. Its"
                         : std::to_string(folders.size()) + " folders are among your song folders now. Their") +
                    std::string(" songs are there ") +
                    (in_game ? "the next time band3 starts." : "when the game starts.")};
}

}
