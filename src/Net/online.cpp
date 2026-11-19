#include "online.h"

namespace band3::online {

namespace {

std::string_view Trim(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    return s;
}

}  // namespace

bool IsRockCentralHost(std::string_view host) {
    constexpr std::string_view kHmxServices = ".hmxservices.com";
    constexpr std::string_view kSandbox = "DummySandboxAddress.quazal.com";
    return (host.size() > kHmxServices.size() && host.ends_with(kHmxServices)) || host == kSandbox;
}

bool IsOwnAccountName(std::string_view username) {
    username = Trim(username);
    if (username.empty()) return false;
    // GoCentral matches names ignoring case
    constexpr std::string_view kDefault = "user";
    if (username.size() != kDefault.size()) return true;
    for (size_t i = 0; i < kDefault.size(); i++) {
        const char c = username[i];
        if ((c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c) != kDefault[i]) return true;
    }
    return false;
}

std::optional<Endpoint> ParseEndpoint(std::string_view text, uint16_t default_port) {
    text = Trim(text);
    const size_t colon = text.rfind(':');
    std::string_view host = text;
    uint32_t port = default_port;
    if (colon != std::string_view::npos) {
        host = text.substr(0, colon);
        const std::string_view digits = text.substr(colon + 1);
        if (digits.empty() || digits.size() > 5) return std::nullopt;
        port = 0;
        for (char c : digits) {
            if (c < '0' || c > '9') return std::nullopt;
            port = port * 10 + static_cast<uint32_t>(c - '0');
        }
    }
    host = Trim(host);
    if (host.empty() || port == 0 || port > 65535) return std::nullopt;
    return Endpoint{std::string(host), static_cast<uint16_t>(port)};
}

std::optional<Endpoint> ParseJoinAddress(std::string_view text, uint16_t own_port) {
    auto join = ParseEndpoint(text, kGamePort);
    if (join && Trim(text).find(':') == std::string_view::npos &&
        (join->host == "127.0.0.1" || join->host == "localhost")) {
        join->port = own_port;
    }
    return join;
}

std::optional<uint32_t> ParseIpv4(std::string_view text) {
    uint32_t address = 0;
    for (int part = 0; part < 4; part++) {
        if (part > 0) {
            if (text.empty() || text.front() != '.') return std::nullopt;
            text.remove_prefix(1);
        }
        size_t digits = 0;
        uint32_t value = 0;
        while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9') {
            value = value * 10 + static_cast<uint32_t>(text[digits] - '0');
            if (++digits > 3) return std::nullopt;
        }
        if (digits == 0 || value > 255) return std::nullopt;
        text.remove_prefix(digits);
        // network order: the first number is the lowest byte in memory
        address |= value << (8 * part);
    }
    if (!text.empty()) return std::nullopt;
    return address;
}

bool IsThisGame(std::string_view host, uint16_t port, uint16_t own_port, uint32_t own_address) {
    if (port != own_port) return false;
    host = Trim(host);
    if (host == "localhost") return true;
    const auto address = ParseIpv4(host);
    if (!address) return false;
    // 127.x is its first byte, the lowest in memory
    return (*address & 0xFF) == 127 || (own_address != 0 && *address == own_address);
}

}
