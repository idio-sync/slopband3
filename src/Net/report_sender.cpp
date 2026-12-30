#include "report_sender.h"
#include "web_client.h"

namespace band3::report_sender {

Sent Send(const std::string& url, const std::string& zip) {
    if (!Usable(url)) return {.error = "report_url isn't an https address."};
    web::Reply reply;
    for (int attempt = 0; attempt < 2; attempt++) {
        reply = web::Send({.method = "POST",
                           .url = url,
                           .headers = {"Content-Type: application/zip"},
                           .body = zip,
                           .timeout_ms = 30000,
                           .max_bytes = 64 * 1024});
        if (reply.status != 0) break;
    }
    return ReadReply(reply.status, reply.body, reply.error);
}

}
