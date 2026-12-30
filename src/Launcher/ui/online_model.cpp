#include "online_model.h"
#include <algorithm>
#include "src/Net/liveless_rooms_client.h"

namespace band3::launcher::ui {

namespace {

constexpr int kRoomsPort = 9103;

OnlineClock::duration Lasts(const Banner& banner) {
    if (banner.error) return BannerQueue::kErrorFor;
    if (banner.highlight) return BannerQueue::kHighlightFor;
    return BannerQueue::kShowFor;
}

// how the menu's footer names the connection's state
std::string_view StateWords(rooms::State state) {
    switch (state) {
        case rooms::State::kOff: return "off";
        case rooms::State::kConnecting: return "connecting";
        case rooms::State::kConnected: return "logging in";
        case rooms::State::kLoggedIn: return "logged in";
        case rooms::State::kDisconnected: return "disconnected";
        case rooms::State::kFailed: return "not connected";
    }
    return "off";
}

}  // namespace

void BannerQueue::Show(Banner banner, OnlineClock::time_point now) {
    if (banner.end) return End(banner.key);
    const auto same = std::find_if(entries_.begin(), entries_.end(),
                                   [&](const Entry& e) { return !banner.key.empty() && e.banner.key == banner.key; });
    if (same != entries_.end()) {
        same->banner = std::move(banner);
        if (same->shown) same->since = now;
        return;
    }
    entries_.push_back({std::move(banner), false, now});
    Promote(now);
}

void BannerQueue::End(std::string_view key) {
    std::erase_if(entries_, [&](const Entry& e) { return e.banner.key == key; });
}

void BannerQueue::Promote(OnlineClock::time_point now) {
    size_t shown = 0;
    for (Entry& e : entries_) {
        if (e.shown) {
            shown++;
        } else if (shown < kMaxShown) {
            e.shown = true;
            e.since = e.appeared = now;
            shown++;
        }
    }
}

std::vector<Banner> BannerQueue::Showing(OnlineClock::time_point now) {
    std::erase_if(entries_, [&](const Entry& e) { return e.shown && now - e.since >= Lasts(e.banner); });
    Promote(now);
    std::vector<Banner> out;
    for (const Entry& e : entries_) {
        if (!e.shown) continue;
        Banner& b = out.emplace_back(e.banner);
        b.age = std::chrono::duration<float>(now - e.appeared).count();
        b.left = std::chrono::duration<float>(e.since + Lasts(e.banner) - now).count();
    }
    return out;
}

std::vector<RoomsItem> RoomsItems(const rooms::Status& status, bool rooms_on, bool lan_on) {
    std::vector<RoomsItem> items;
    const rooms::State state = rooms_on ? status.state : rooms::State::kOff;
    if (state != rooms::State::kOff) items.push_back(RoomsItem::kJoin);
    if (lan_on) items.push_back(RoomsItem::kLanGames);
    switch (state) {
        case rooms::State::kDisconnected:
        case rooms::State::kFailed: items.push_back(RoomsItem::kReconnect); break;
        case rooms::State::kLoggedIn:
            if (status.port_check_supported && status.game_socket_seen) items.push_back(RoomsItem::kCheckPort);
            break;
        default: break;
    }
    items.push_back(RoomsItem::kClose);
    return items;
}

std::string_view RoomsItemLabel(RoomsItem item) {
    switch (item) {
        case RoomsItem::kJoin: return "Join a Friend";
        case RoomsItem::kLanGames: return "LAN Games";
        case RoomsItem::kCheckPort: return "Check Port";
        case RoomsItem::kReconnect: return "Reconnect";
        case RoomsItem::kClose: return "Close";
    }
    return "";
}

RoomsHeading RoomsHeadingFor(const rooms::Status& status, bool rooms_on, bool lan_on) {
    // the menu is the LAN's: Rooms' advice would only be in the way
    if (!rooms_on && lan_on) return {.label = "LAN Play"};
    switch (status.state) {
        case rooms::State::kOff:
            return {.label = "Rooms are off",
                    .detail = "Turn on Play online and Rooms in Settings > Online, set your profile "
                              "name, then restart."};
        case rooms::State::kLoggedIn: return {.label = "Your code", .code = status.code};
        case rooms::State::kConnecting:
        case rooms::State::kConnected: return {.label = "Connecting..."};
        case rooms::State::kDisconnected:
        case rooms::State::kFailed: {
            RoomsHeading heading;
            heading.label = status.retry_in_s > 0 ? "Reconnecting in " + std::to_string(status.retry_in_s) + " s"
                                                  : "Not connected";
            heading.detail = status.error;
            heading.error = !status.error.empty();
            return heading;
        }
    }
    return {};
}

std::string RoomsFooter(const rooms::Status& status, int liveless_port) {
    std::string footer;
    if (!status.server.empty()) footer = status.server + ", ";
    footer += StateWords(status.state);
    if (liveless_port != kRoomsPort) {
        footer += ". liveless_port is " + std::to_string(liveless_port) +
                  ", but joins by code come to 9103";
    }
    return footer;
}

std::string RoomsPortLine(const rooms::Status& status, int liveless_port) {
    if (status.state != rooms::State::kLoggedIn) return {};
    const int port = status.port_check_port ? status.port_check_port : liveless_port;
    const std::string label = "Port " + std::to_string(port) + ": ";
    // just online: the check waits for the router to open the port
    if (status.port_opening && status.port_check != rooms::PortCheck::kChecking &&
        status.port_check != rooms::PortCheck::kUnsupported) {
        return label + "opening it on the router...";
    }
    switch (status.port_check) {
        case rooms::PortCheck::kNotChecked:
            // a server that checks says so as it logs the game in
            if (!status.game_socket_seen) return label + "checked once you're online";
            return label + "not checked yet";
        case rooms::PortCheck::kChecking: return label + "checking...";
        case rooms::PortCheck::kOpen: return label + "open";
        case rooms::PortCheck::kClosed: return label + "closed";
        case rooms::PortCheck::kUnsupported: return label + "this server can't check it";
    }
    return {};
}

std::vector<LanRow> LanRows(const lan::Status& status) {
    std::vector<LanRow> rows;
    for (const lan::HostEntry& host : status.hosts) {
        const lan::Announcement& a = host.announcement;
        rows.push_back({.name = a.name,
                        .detail = std::to_string(a.players) + "/" + std::to_string(a.max_players) +
                                  " players \xC2\xB7 " + rooms::Ipv4Text(host.address),
                        .session = a.session});
    }
    if (!rows.empty()) return rows;
    // the discovery port taken: "looking" would never end
    if (!status.error.empty()) return {{.name = "Can't look for games on this network", .detail = status.error}};
    return {{.name = "Looking for games on this network..."}};
}

std::string LanShownLine(const lan::Status& status, bool going_online) {
    if (!status.running) return {};
    if (status.announcing) {
        return status.name.empty() ? "Others on this network can join you"
                                   : "Others on this network can join you as " + status.name;
    }
    switch (status.unannounced) {
        case lan::Unannounced::kNone:
        case lan::Unannounced::kOffline:
            // the next second's check announces it, or says why not
            return going_online ? "Going online..." : "Not shown to others until you're online";
        case lan::Unannounced::kSettingOff: return "Not shown to others: Show this game on the LAN is off";
        case lan::Unannounced::kJoinedOther: return "Not shown to others while you're in another band";
        case lan::Unannounced::kInSong: return "Not shown to others during a song";
        case lan::Unannounced::kBandFull: return "Not shown to others: your band is full";
        case lan::Unannounced::kNoPrivateNetwork: return "Not shown to others: this PC isn't on a private network";
    }
    return {};
}

void DiscordBanners::Update(const discord_join::Status& status, BannerQueue& banners,
                            OnlineClock::time_point now) {
    // the notices said before the overlay first looked are old news
    if (seen_notice_ == 0 && status.notice_id != 0 && now - status.notice_at > BannerQueue::kShowFor) {
        seen_notice_ = status.notice_id;
    }
    if (status.notice_id != seen_notice_) {
        seen_notice_ = status.notice_id;
        if (!status.notice.empty()) {
            banners.Show({.key = "discord", .title = "Discord", .line = status.notice, .error = status.notice_error},
                         now);
        }
    }
    const bool accepting = !status.accepting_user.empty();
    // the step "Going online..." was for is over; what came of it is the next notice
    if (accepting_ && !accepting && status.notice == "Going online...") banners.End("discord");
    accepting_ = accepting;
}

void RoomsBanners::Asked(const std::string& code, const std::string& error, BannerQueue& banners,
                         OnlineClock::time_point now) {
    if (!error.empty()) {
        banners.Show({.key = "rooms", .title = "Rooms", .line = error, .error = true}, now);
        return;
    }
    banners.Show({.key = "rooms", .title = "Rooms", .line = "Asking for " + code + "..."}, now);
}

void RoomsBanners::Update(const rooms::Status& status, BannerQueue& banners, OnlineClock::time_point now,
                          bool lan_join) {
    // the state before the overlay first looked is no news
    if (!seen_) {
        seen_ = true;
        waiting_ = status.join_waiting_online;
        join_user_ = status.last_join_user;
        join_ipv4_ = status.last_join_ipv4;
        error_ = status.error;
        join_error_ = status.join_error;
        port_check_ = status.port_check;
        return;
    }
    if (status.join_waiting_online && !waiting_ && !lan_join) {
        banners.Show({.key = "rooms", .title = "Rooms", .line = "Going online to join..."}, now);
    }
    waiting_ = status.join_waiting_online;
    if (!status.last_join_user.empty() &&
        (status.last_join_user != join_user_ || status.last_join_ipv4 != join_ipv4_)) {
        banners.Show({.key = "rooms", .title = "Rooms", .line = "Joining " + status.last_join_user + "..."}, now);
    }
    join_user_ = status.last_join_user;
    join_ipv4_ = status.last_join_ipv4;
    if (status.error != error_ && !status.error.empty()) {
        banners.Show({.key = "rooms", .title = "Rooms", .line = status.error, .error = true}, now);
    }
    error_ = status.error;
    if (status.join_error != join_error_ && !status.join_error.empty() && !lan_join) {
        banners.Show({.key = "rooms", .title = "Rooms", .line = status.join_error, .error = true}, now);
    }
    join_error_ = status.join_error;
    // each check that finds it closed: a router to see to
    if (status.port_check == rooms::PortCheck::kClosed && port_check_ != rooms::PortCheck::kClosed) {
        banners.Show({.key = "rooms_port",
                      .title = "Rooms",
                      .line = "Friends can't reach you: UDP " + std::to_string(status.port_check_port) +
                              " is closed. Forward it on your router.",
                      .error = true},
                     now);
    }
    port_check_ = status.port_check;
}

void LanBanners::Show(std::string line, bool error, BannerQueue& banners, OnlineClock::time_point now) {
    banners.Show({.key = "lan", .title = "LAN Play", .line = std::move(line), .error = error}, now);
}

void LanBanners::Asked(const std::string& name, const std::string& error, const JoinWait& after,
                       BannerQueue& banners, OnlineClock::time_point now) {
    if (!error.empty()) {
        active_ = false;
        Show(error, true, banners, now);
        return;
    }
    active_ = true;
    name_ = name;
    waiting_ = after.waiting;
    // lan::Join cleared it: anything from here on is this join's
    error_ = after.error;
    until_ = now + kWatchFor;
    Show(waiting_ ? "Going online to join..." : "Joining " + name_ + "...", false, banners, now);
}

void LanBanners::Update(const JoinWait& join, BannerQueue& banners, OnlineClock::time_point now) {
    if (active_) {
        if (!join.error.empty() && join.error != error_) {
            active_ = false;
            Show(join.error, true, banners, now);
        } else if (waiting_ && !join.waiting) {
            // online: the invite goes, and an error it brings may follow
            waiting_ = false;
            until_ = now + kWatchFor;
            Show("Joining " + name_ + "...", false, banners, now);
        } else if (!waiting_ && join.waiting) {
            // the wait began after lan::Join returned
            waiting_ = true;
            Show("Going online to join...", false, banners, now);
        } else if (!waiting_ && now >= until_) {
            active_ = false;
        }
    }
    error_ = join.error;
}

}
