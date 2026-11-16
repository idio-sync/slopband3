#include "discord.h"

#include <algorithm>
#include <cstdio>
#include <iterator>

// discord.h's formatting: what band3 sends Discord, apart from the worker that
// sends it, so the unit tests can check it.

namespace band3::discord {

namespace detail {

namespace {

// Discord rejects details/state shorter than 2 characters
constexpr size_t kMinChars = 2;
constexpr size_t kMaxChars = 128;

bool IsContinuation(unsigned char c) { return (c & 0xC0) == 0x80; }

bool IsValidUtf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = s[i];
        size_t extra;
        if (c < 0x80) extra = 0;
        else if (c >= 0xC2 && c <= 0xDF) extra = 1;
        else if (c >= 0xE0 && c <= 0xEF) extra = 2;
        else if (c >= 0xF0 && c <= 0xF4) extra = 3;
        else return false;
        for (size_t k = 1; k <= extra; k++) {
            if (i + k >= s.size() || !IsContinuation(s[i + k])) return false;
        }
        i += extra + 1;
    }
    return true;
}

size_t CountChars(std::string_view utf8) {
    return std::count_if(utf8.begin(), utf8.end(),
                         [](char c) { return !IsContinuation(static_cast<unsigned char>(c)); });
}

void AppendJsonString(std::string& out, std::string_view s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

// fits text to Discord's 2..128 character limits
std::string Field(std::string text) {
    text = Truncate(text, kMaxChars);
    while (CountChars(text) < kMinChars) text += "\xE2\x80\x8B";  // zero-width space
    return text;
}

}

std::string ToUtf8(std::string_view text) {
    if (IsValidUtf8(text)) return std::string(text);
    std::string out;
    out.reserve(text.size() * 2);
    for (unsigned char c : text) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

std::string Truncate(std::string_view utf8, size_t max_chars) {
    size_t chars = 0;
    for (size_t i = 0; i < utf8.size(); i++) {
        if (!IsContinuation(static_cast<unsigned char>(utf8[i]))) {
            if (chars == max_chars) return std::string(utf8.substr(0, i));
            chars++;
        }
    }
    return std::string(utf8);
}

std::string BandText(const events::BandInfo& band) {
    // RB3E's TrackType and Difficulty enums
    static const char* const kTracks[] = {"Drums", "Guitar", "Bass", "Vocals", "Keys",
                                          "Pro Keys", "Pro Guitar", "Pro Guitar",
                                          "Pro Bass", "Pro Bass"};
    static const char* const kDifficulties[] = {"Easy", "Medium", "Hard", "Expert"};

    std::string text;
    for (int i = 0; i < 4; i++) {
        if (!band.member_exists[i] || band.track_type[i] >= std::size(kTracks)) continue;
        if (!text.empty()) text += " \xC2\xB7 ";  // middle dot
        text += kTracks[band.track_type[i]];
        if (band.difficulty[i] < std::size(kDifficulties)) {
            text += " (";
            text += kDifficulties[band.difficulty[i]];
            text += ")";
        }
    }
    return Truncate(text, kMaxChars);
}

std::string ActivityJson(const Presence& p, uint32_t pid, uint64_t nonce, bool clear,
                         const discord_join::Party* party) {
    std::string json = "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid);
    if (!clear) {
        std::string details, state, large_text = "Rock Band 3";
        if (p.playing) {
            details = p.title.empty() ? "Unknown Song" : p.title;
            state = p.artist.empty() ? "Playing" : "by " + p.artist;
            if (!p.band.empty()) large_text = p.band;
        } else {
            details = "Browsing Songs";
            state = "In Menus";
        }

        json += ",\"activity\":{\"details\":";
        AppendJsonString(json, Field(details));
        json += ",\"state\":";
        AppendJsonString(json, Field(state));
        if (p.playing && p.start > 0) {
            json += ",\"timestamps\":{\"start\":" + std::to_string(p.start) + "}";
        }
        json += ",\"assets\":{\"large_image\":\"guitar\",\"large_text\":";
        AppendJsonString(json, Field(large_text));
        json += "}";
        if (party) {
            // privacy 1 (public) as tools/discord_join_probe.py sent it, which
            // Discord answered with flags 195: joinable by friends and voice
            // channel members. Every join still waits for the host's yes.
            const int players = std::clamp(party->players, 1, discord_join::kMaxPlayers);
            json += ",\"party\":{\"id\":";
            AppendJsonString(json, party->id);
            json += ",\"size\":[" + std::to_string(players) + "," +
                    std::to_string(discord_join::kMaxPlayers) + "],\"privacy\":1}";
            json += ",\"secrets\":{\"join\":";
            AppendJsonString(json, party->secret);
            json += "},\"instance\":true";
        }
        json += "}";
    }
    json += "},\"nonce\":\"" + std::to_string(nonce) + "\"}";
    return json;
}

std::string SubscribeJson(std::string_view event, uint64_t nonce) {
    std::string json = "{\"cmd\":\"SUBSCRIBE\",\"args\":{},\"evt\":";
    AppendJsonString(json, event);
    json += ",\"nonce\":\"" + std::to_string(nonce) + "\"}";
    return json;
}

namespace {

std::string UserCommand(std::string_view cmd, std::string_view user_id, uint64_t nonce) {
    std::string json = "{\"cmd\":";
    AppendJsonString(json, cmd);
    json += ",\"args\":{\"user_id\":";
    AppendJsonString(json, user_id);
    json += "},\"nonce\":\"" + std::to_string(nonce) + "\"}";
    return json;
}

}

std::string InviteJson(std::string_view user_id, uint64_t nonce) {
    return UserCommand("SEND_ACTIVITY_JOIN_INVITE", user_id, nonce);
}

std::string CloseRequestJson(std::string_view user_id, uint64_t nonce) {
    return UserCommand("CLOSE_ACTIVITY_REQUEST", user_id, nonce);
}

std::string Frame(uint32_t opcode, std::string_view json) {
    std::string frame(8, '\0');
    uint32_t length = static_cast<uint32_t>(json.size());
    for (int i = 0; i < 4; i++) {
        frame[i] = static_cast<char>((opcode >> (8 * i)) & 0xFF);
        frame[4 + i] = static_cast<char>((length >> (8 * i)) & 0xFF);
    }
    frame.append(json);
    return frame;
}

}

}
