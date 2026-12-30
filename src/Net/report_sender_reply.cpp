#include <algorithm>
#include "json.h"
#include "report_sender.h"

namespace band3::report_sender {

bool Usable(std::string_view url) {
    const auto to = [&](std::string_view start) { return url.size() > start.size() && url.starts_with(start); };
    return to("https://") || to("http://127.0.0.1:") || to("http://localhost:");
}

Sent ReadReply(int status, std::string_view body, std::string_view failure) {
    if (status == 0) {
        std::string error = "band3's server didn't answer";
        if (!failure.empty()) error += ": " + std::string(failure);
        return {.error = error + "."};
    }
    const auto reply = json::Parse(body);
    if (status == 202 && reply) {
        const std::string number = (*reply)["number"].Text();
        const bool plain = std::ranges::all_of(number, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
        if (!number.empty() && number.size() <= 12 && plain) return {.number = number};
    }
    // the server's own words, when they're its and not a proxy's page
    if (status >= 400 && reply) {
        const std::string why = (*reply)["error"].Text();
        if (!why.empty() && why.size() <= 200) return {.error = why};
    }
    if (status == 413) return {.error = "The report is too big for band3's server."};
    return {.error = "band3's server couldn't take the report (it answered " + std::to_string(status) + ")."};
}

}
