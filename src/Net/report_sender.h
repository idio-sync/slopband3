#pragma once
#include <string>
#include <string_view>

// Sending a bug report's zip (src/bug_report_files.h) to band3's server
// (report_url), which passes it on to a private GitHub repository: band3-reports
// in the band3-rooms repository.

namespace band3::report_sender {

// whether `url` (report_url) is one to send to: https, or this PC for tests.
// Empty, as it is until there's a server, isn't.
bool Usable(std::string_view url);

struct Sent {
    // what the player can quote: "K7M2QX"
    std::string number;
    // why it wasn't taken, a sentence
    std::string error;
};
// what the server's answer means; `failure`: why there was none
Sent ReadReply(int status, std::string_view body, std::string_view failure);

// Takes as long as the network does. Asked once more when no answer came: the
// report's ID, inside it, keeps the server from taking it twice.
Sent Send(const std::string& url, const std::string& zip);

}
