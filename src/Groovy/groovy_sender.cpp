#include "groovy_sender.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>

#include "src/Groovy/crt_audio.h"
#include "src/Groovy/groovy_protocol.h"
#include "src/Hooks/frame_pacing.h"
#include "src/Launcher/launcher_platform.h"
#include "src/Net/native_socket.h"
#include "src/ThirdParty/lz4/lz4.h"
#include "src/settings.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace band3::groovy {

namespace {

#ifdef _WIN32
using socket_t = SOCKET;
constexpr socket_t kNoSocket = INVALID_SOCKET;
void CloseSocket(socket_t s) { closesocket(s); }
#else
using socket_t = int;
constexpr socket_t kNoSocket = -1;
void CloseSocket(socket_t s) { close(s); }
#endif

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// a MiSTer that doesn't answer is asked again this often
constexpr int64_t kRetryNs = 2'000'000'000;
// no ACK for this long while connected: it's gone
constexpr int64_t kSilenceNs = 2'000'000'000;
// pictures' slack to their ticks, a window of them steering the game's beat
constexpr int kSlackWindow = 30;
// a picture older than this when its tick comes isn't the game running (it
// stopped presenting: a load, minimized with nothing drawn), so the tick
// sending it again isn't counted a repeat
constexpr int64_t kStaleNs = 250'000'000;

struct Settings {
    bool on = false;
    std::string address;
    bool lz4 = true, audio = true, pattern = false;
    uint8_t field_order = 0;  // bff
    FlickerFilter filter = FlickerFilter::kLight;
    CrtAspect aspect = CrtAspect::kRelayout;
    PictureGeometry geometry;
    int safe_area = 90;
    int64_t lead_ns = 4'000'000;
    CrtVideo video = CrtVideo::kNtsc;
    const Modeline& Mode() const { return ModelineOf(video); }
    uint32_t Height() const { return Mode().v_active; }
};

Settings ReadSettings() {
    Settings s;
    s.on = REXCVAR_GET(crt_output);
    ParseCrtVideo(REXCVAR_GET(crt_video).c_str(), s.video);
    s.address = REXCVAR_GET(crt_mister_address);
    s.lz4 = REXCVAR_GET(crt_lz4);
    s.audio = REXCVAR_GET(crt_audio);
    s.pattern = REXCVAR_GET(crt_pattern);
    s.field_order = REXCVAR_GET(crt_field_order) == "tff" ? 1 : 0;
    ParseFlickerFilter(REXCVAR_GET(crt_flicker_filter).c_str(), s.filter);
    ParseCrtAspect(REXCVAR_GET(crt_aspect).c_str(), s.aspect);
    s.geometry.h_size = REXCVAR_GET(crt_h_size);
    s.geometry.v_size = REXCVAR_GET(crt_v_size);
    s.geometry.h_offset = REXCVAR_GET(crt_h_offset);
    s.geometry.v_offset = REXCVAR_GET(crt_v_offset);
    s.safe_area = REXCVAR_GET(crt_safe_area);
    s.lead_ns = int64_t(REXCVAR_GET(crt_frame_lead_ms) * 1e6);
    return s;
}

// what the renderer and the audio hook hand over, and what's reported
struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false;
    bool running = false;
    std::thread thread;
    // the newest picture, not yet taken by a tick
    // and its lines (kCrtHeight or kCrtHeightPal)
    std::vector<uint32_t> picture;
    uint32_t picture_height = 0;
    int64_t picture_ready_ns = 0;
    bool picture_new = false;
    uint64_t skipped = 0;
    CrtStatus status;
    // crt_shot's
    std::vector<uint8_t> sent_field[2];
    std::vector<uint32_t> last_picture;
    uint32_t sent_height = 0;
};
Shared g;

std::atomic<bool> g_wanted{false};
std::atomic<bool> g_audio_wanted{false};

std::mutex g_audio_mutex;
CrtAudio g_audio;
std::vector<float> g_fold_scratch;

// one session's socket and state, on the thread
class Session {
 public:
    explicit Session(const Settings& s) : settings_(s) {}
    ~Session() { Close(); }

    // false (logged once) if the address doesn't resolve or the MiSTer
    // didn't answer INIT
    bool Open(bool log);
    // one tick's blit and sound; false if the socket failed
    bool Tick(int64_t now);
    // reads ACKs until `until` (steady ns)
    void Drain(int64_t until);
    bool Silent(int64_t now) const { return now - last_ack_ns_ > kSilenceNs; }
    int64_t NextTick() const { return clock_.Next(); }
    void Close();
    void SetSettings(const Settings& s) {
        settings_ = s;
        parity_.SetWant(s.field_order);
    }
    // the slack window's median once full, then cleared; else -1
    int64_t TakeSlack();

 private:
    bool Send(const uint8_t* data, size_t size);
    bool SendPayload(const uint8_t* data, size_t size);
    void OnAck(const Ack& a, int64_t now);

    Settings settings_;
    socket_t s_ = kNoSocket;
    uint32_t address_ = 0;
    uint16_t port_ = 0;
    FieldClock clock_;
    FieldParity parity_;
    uint32_t frame_ = 0;
    uint32_t last_echo_ = 0, last_corrected_ = 0;
    int64_t last_ack_ns_ = 0;
    bool audio_ready_ = false;
    double audio_carry_ = 0;
    // congestion: the last blit's payload size and its start
    size_t last_blit_bytes_ = 0;
    int64_t last_blit_ns_ = 0;
    // the picture the last tick sent, to tell a repeat
    int64_t last_ready_ns_ = -1;
    std::vector<uint32_t> picture_, pattern_;
    std::vector<uint8_t> field_, lz4_, pcm_;
    int64_t slack_[kSlackWindow] = {};
    int slack_count_ = 0;
};

bool Session::Open(bool log) {
    const std::vector<uint32_t> found = net::ResolveIPv4(settings_.address);
    if (found.empty()) {
        if (log) REXLOG_WARN("CRT output: {} doesn't resolve", settings_.address);
        return false;
    }
    address_ = found[0];
    port_ = htons(kPort);
    if (s_ == kNoSocket) {
        s_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s_ == kNoSocket) {
            if (log) REXLOG_WARN("CRT output: no UDP socket ({})", net::LastSocketError());
            return false;
        }
        // a field's datagrams queue at once
        const int sndbuf = 2 * 1024 * 1024;
        setsockopt(s_, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndbuf),
                   sizeof(sndbuf));
        sockaddr_in local{};
        local.sin_family = AF_INET;
        bind(s_, reinterpret_cast<const sockaddr*>(&local), sizeof(local));
    }
    uint8_t buf[64];
    uint32_t from = 0;
    uint16_t from_port = 0;
    // what a session before left waiting
    while (net::ReceiveFrom(uint64_t(s_), buf, sizeof(buf), from, from_port, 0) >= 0) {
    }
    const auto init = InitPacket(settings_.lz4, settings_.audio ? kSound48k : kSoundOff,
                                 settings_.audio ? 2 : 0, kRgb888);
    std::optional<Ack> ack;
    for (int tries = 0; tries < kInitTries && !ack; tries++) {
        if (!Send(init.data(), init.size())) return false;
        const int64_t until = NowNs() + kInitAckNs;
        while (!ack) {
            const int64_t left = until - NowNs();
            if (left <= 0) break;
            const int n = net::ReceiveFrom(uint64_t(s_), buf, sizeof(buf), from, from_port,
                                           int(std::max<int64_t>(1, left / 1'000'000)));
            if (n == net::kSocketError) return false;
            if (n > 0 && from == address_) ack = ParseAck(buf, size_t(n));
        }
    }
    if (!ack) {
        if (log)
            REXLOG_WARN("CRT output: the MiSTer at {} didn't answer (is the Groovy core "
                        "loaded?); asking again every 2 s",
                        settings_.address);
        return false;
    }
    const auto switchres = SwitchresPacket(settings_.Mode());
    if (!Send(switchres.data(), switchres.size())) return false;
    const int64_t now = NowNs();
    clock_ = FieldClock(now, settings_.Mode().FieldPeriodNs());
    parity_ = FieldParity(settings_.field_order);
    frame_ = 0;
    last_echo_ = last_corrected_ = 0;
    last_ack_ns_ = now;
    audio_ready_ = settings_.audio && ack->AudioReady();
    audio_carry_ = 0;
    last_blit_bytes_ = 0;
    last_ready_ns_ = -1;
    slack_count_ = 0;
    {
        std::lock_guard lock(g_audio_mutex);
        g_audio.Reset();
    }
    REXLOG_INFO("CRT output: the MiSTer at {} answered; {}, {}, sound {}",
                settings_.address, settings_.video == CrtVideo::kPal ? "PAL 576i" : "NTSC 480i", settings_.lz4 ? "LZ4" : "raw", settings_.audio ? "on" : "off");
    return true;
}

void Session::Close() {
    if (s_ == kNoSocket) return;
    const uint8_t close = kClose;
    Send(&close, 1);
    CloseSocket(s_);
    s_ = kNoSocket;
}

bool Session::Send(const uint8_t* data, size_t size) {
    return net::SendTo(uint64_t(s_), data, size, address_, port_) >= 0;
}

bool Session::SendPayload(const uint8_t* data, size_t size) {
    const int total = int((size + kMaxDatagram - 1) / kMaxDatagram);
    const int64_t start = NowNs();
    int sent = 0;
    for (size_t at = 0; at < size; at += kMaxDatagram) {
        if (!Send(data + at, std::min(kMaxDatagram, size - at))) return false;
        sent++;
        if (const int64_t wait = PaceDeadlineNs(sent, total)) {
            const int64_t until = start + wait;
            if (until > NowNs()) pacing::WaitUntil(until);
        }
    }
    return true;
}

void Session::OnAck(const Ack& a, int64_t now) {
    last_ack_ns_ = now;
    audio_ready_ = settings_.audio && a.AudioReady();
    if (a.frame_echo == 0 || a.frame_echo == last_echo_) return;
    last_echo_ = a.frame_echo;
    if (parity_.Observe(a.fpga_frame, a.F1()))
        REXLOG_INFO("CRT output: fields flipped to follow the MiSTer's raster");
    if (const auto c = RasterCorrectionNs(a, settings_.Mode(), last_corrected_)) {
        clock_.Correct(*c);
        last_corrected_ = a.frame_echo;
    }
    const int64_t v_total = settings_.Mode().v_total;
    int64_t sent = int64_t(a.frame_echo - 1) * v_total + a.vcount_echo;
    int64_t scanned = int64_t(a.fpga_frame) * v_total + a.fpga_vcount;
    std::lock_guard lock(g.mutex);
    g.status.lead_lines = int32_t((sent - scanned) / 2);
    g.status.parity_flips = parity_.Flips();
}

void Session::Drain(int64_t until) {
    uint8_t buf[64];
    uint32_t from = 0;
    uint16_t from_port = 0;
    for (;;) {
        const int64_t left = until - NowNs();
        const int wait_ms = left > 1'500'000 ? 1 : 0;
        const int n = net::ReceiveFrom(uint64_t(s_), buf, sizeof(buf), from, from_port, wait_ms);
        if (n > 0 && from == address_) {
            if (const auto a = ParseAck(buf, size_t(n))) OnAck(*a, NowNs());
            continue;
        }
        if (n == net::kSocketError || NowNs() >= until - 1'000'000) break;
    }
}

int64_t Session::TakeSlack() {
    if (slack_count_ < kSlackWindow) return -1;
    slack_count_ = 0;
    std::nth_element(slack_, slack_ + kSlackWindow / 2, slack_ + kSlackWindow);
    return slack_[kSlackWindow / 2];
}

bool Session::Tick(int64_t now) {
    clock_.Fired(now);
    frame_++;
    // the newest picture
    int64_t ready = -1;
    bool fresh = false;
    {
        std::lock_guard lock(g.mutex);
        if (g.picture_new) {
            picture_.swap(g.picture);
            g.picture_new = false;
            fresh = true;
        }
        ready = g.picture_ready_ns;
    }
    const uint32_t height = settings_.Height();
    const std::vector<uint32_t>* picture = &picture_;
    if (settings_.pattern) {
        CalibrationPattern(settings_.geometry, pattern_, height);
        picture = &pattern_;
    } else if (picture_.size() != size_t(kCrtWidth) * height) {
        // none yet, or drawn for the other standard: black
        picture_.assign(size_t(kCrtWidth) * height, 0xff000000u);
    }
    bool repeat = false;
    if (fresh) {
        if (slack_count_ < kSlackWindow) slack_[slack_count_++] = clock_.Next() - clock_.Period() - ready;
    } else if (ready >= 0 && now - ready < kStaleNs) {
        repeat = true;
    }
    last_ready_ns_ = ready;
    const uint8_t field = parity_.Take(frame_);
    PackField(picture->data(), field, settings_.filter, field_, height);
    // after a raw blit past the congestion size, the relay's wait
    if (last_blit_bytes_ > kCongestionBytes) {
        const int64_t until = last_blit_ns_ + kCongestionWaitNs;
        if (until > NowNs()) pacing::WaitUntil(until);
    }
    uint8_t header[13];
    const uint8_t* payload = field_.data();
    size_t size = field_.size();
    size_t header_size;
    double lz4_ms = 0;
    if (settings_.lz4) {
        const int64_t t = NowNs();
        lz4_.resize(size_t(LZ4_compressBound(int(size))));
        const int n = LZ4_compress_default(reinterpret_cast<const char*>(field_.data()),
                                           reinterpret_cast<char*>(lz4_.data()), int(size),
                                           int(lz4_.size()));
        lz4_ms = (NowNs() - t) / 1e6;
        if (n <= 0) return true;  // can't happen at the bound; nothing sent
        payload = lz4_.data();
        size = size_t(n);
        header_size = BlitHeader(header, frame_, field, 0, uint32_t(size));
    } else {
        header_size = BlitHeader(header, frame_, field, 0, std::nullopt);
    }
    last_blit_ns_ = NowNs();
    last_blit_bytes_ = size;
    const bool ok = Send(header, header_size) && SendPayload(payload, size);
    // the field's sound, while the MiSTer asks for it
    bool audio_ok = true;
    uint32_t kept = 0;
    double ratio = 1;
    uint64_t underruns = 0, dropped = 0;
    if (settings_.audio) {
        const size_t frames = FieldFrames(settings_.Mode().FieldRate(), audio_carry_);
        std::lock_guard lock(g_audio_mutex);
        if (audio_ready_) g_audio.Take(frames, pcm_);
        kept = uint32_t(g_audio.Kept());
        ratio = g_audio.Ratio();
        underruns = g_audio.Underruns();
        dropped = g_audio.Dropped();
    }
    if (settings_.audio && audio_ready_ && !pcm_.empty()) {
        const auto ah = AudioHeader(uint16_t(pcm_.size()));
        audio_ok = Send(ah.data(), ah.size()) && SendPayload(pcm_.data(), pcm_.size());
        pcm_.clear();
    }
    std::lock_guard lock(g.mutex);
    CrtStatus& st = g.status;
    st.fields++;
    if (fresh) st.fresh++;
    if (repeat) st.repeats++;
    st.skipped = g.skipped;
    if (!ok || !audio_ok) st.send_errors++;
    st.bytes += header_size + size;
    st.last_field_bytes = uint32_t(size);
    st.last_lz4_ms = lz4_ms;
    st.audio_kept = kept;
    st.audio_ratio = ratio;
    st.audio_underruns = underruns;
    st.audio_dropped = dropped;
    st.ack_age_ms = (now - last_ack_ns_) / 1'000'000;
    g.sent_field[field].assign(field_.begin(), field_.end());
    g.sent_height = height;
    if (fresh || settings_.pattern) g.last_picture = *picture;
    return ok;
}

void SetState(CrtStatus::State s, const std::string& address = {}) {
    std::lock_guard lock(g.mutex);
    g.status.state = s;
    g.status.address = address;
    if (s != CrtStatus::State::kConnected) {
        g.status.paced = false;
        g.status.ack_age_ms = -1;
    }
}

void Run() {
    Settings settings = ReadSettings();
    std::unique_ptr<Session> session;
    bool logged = false;
    int64_t retry_at = 0;
    pacing::FrameCap cap{};
    auto set_cap = [&](bool on) {
        const Modeline& m = settings.Mode();
        const pacing::FrameCap want =
            on ? pacing::FrameCap{pacing::FrameCapMode::kCrt, m.FieldRate(), m.FieldPeriodNs()}
               : pacing::FrameCap{};
        if (want.period_ns == cap.period_ns) return;
        cap = want;
        pacing::SetCrtCap(cap);
    };
    for (;;) {
        {
            std::unique_lock lock(g.mutex);
            if (g.stop) break;
        }
        const Settings now_settings = ReadSettings();
        const bool reconnect = now_settings.address != settings.address ||
                               now_settings.lz4 != settings.lz4 ||
                               now_settings.audio != settings.audio ||
                               now_settings.video != settings.video;
        settings = now_settings;
        g_audio_wanted.store(settings.audio && session != nullptr, std::memory_order_relaxed);
        if (session && reconnect) {
            session.reset();
            set_cap(false);
            logged = false;
            retry_at = 0;
        }
        if (session) session->SetSettings(settings);
        if (!session) {
            if (settings.address.empty()) {
                SetState(CrtStatus::State::kNoAddress);
                if (!logged) REXLOG_WARN("CRT output: on, but no MiSTer address (crt_mister_address)");
                logged = true;
                std::unique_lock lock(g.mutex);
                g.wake.wait_for(lock, std::chrono::milliseconds(500), [] { return g.stop; });
                continue;
            }
            const int64_t now = NowNs();
            if (now < retry_at) {
                std::unique_lock lock(g.mutex);
                g.wake.wait_for(lock, std::chrono::nanoseconds(std::min<int64_t>(retry_at - now, 250'000'000)),
                                [] { return g.stop; });
                continue;
            }
            SetState(CrtStatus::State::kConnecting, settings.address);
            auto s = std::make_unique<Session>(settings);
            if (!s->Open(!logged)) {
                logged = true;
                retry_at = NowNs() + kRetryNs;
                SetState(CrtStatus::State::kNoReply, settings.address);
                continue;
            }
            logged = false;
            session = std::move(s);
            SetState(CrtStatus::State::kConnected, settings.address);
            set_cap(true);
            {
                std::lock_guard lock(g.mutex);
                g.status.paced = true;
            }
        }
        // until the tick, ACKs; then the tick
        session->Drain(session->NextTick());
        pacing::WaitUntil(session->NextTick());
        const int64_t tick = NowNs();
        if (!session->Tick(tick) || session->Silent(tick)) {
            REXLOG_WARN("CRT output: the MiSTer at {} stopped answering; asking again",
                        settings.address);
            session.reset();
            set_cap(false);
            retry_at = NowNs() + kRetryNs;
            SetState(CrtStatus::State::kNoReply, settings.address);
            continue;
        }
        // the game's frames moved to be ready lead_ns before the ticks
        const int64_t slack = session->TakeSlack();
        if (slack >= 0) {
            const int64_t nudge =
                pacing::PhaseLock::Correction(slack, settings.Mode().FieldPeriodNs(),
                                              settings.lead_ns);
            if (nudge) pacing::NudgeBeat(nudge);
        }
        if (slack >= 0) {
            std::lock_guard lock(g.mutex);
            g.status.slack_ms = slack / 1e6;
        }
    }
    session.reset();
    set_cap(false);
    g_audio_wanted.store(false, std::memory_order_relaxed);
    SetState(CrtStatus::State::kOff);
}

void StartThread() {
    std::lock_guard lock(g.mutex);
    if (g.running) return;
    g.stop = false;
    g.running = true;
    g.status = {};
    g.thread = std::thread(Run);
}

void StopThread() {
    std::thread t;
    {
        std::lock_guard lock(g.mutex);
        if (!g.running) return;
        g.stop = true;
        g.running = false;
        t = std::move(g.thread);
    }
    g.wake.notify_all();
    if (t.joinable()) t.join();
}

void Follow(bool on) {
    const bool renderer_ok = REXCVAR_GET(renderer) != "emulated";
    g_wanted.store(on && renderer_ok, std::memory_order_relaxed);
    if (on && !renderer_ok) {
        REXLOG_WARN("CRT output: needs the native renderer (renderer native or both)");
        std::lock_guard lock(g.mutex);
        g.status.state = CrtStatus::State::kNoRenderer;
        return;
    }
    if (on) StartThread();
    else StopThread();
}

}  // namespace

void StartCrtOutput() {
    rex::cvar::RegisterChangeCallback("crt_output", [](std::string_view, std::string_view value) {
        Follow(value == "true" || value == "1");
    });
    Follow(REXCVAR_GET(crt_output));
}

void StopCrtOutput() {
    g_wanted.store(false, std::memory_order_relaxed);
    StopThread();
}

CrtWanted CrtFrameWanted() {
    CrtWanted w;
    w.on = g_wanted.load(std::memory_order_relaxed);
    if (!w.on) return w;
    ParseCrtAspect(REXCVAR_GET(crt_aspect).c_str(), w.aspect);
    w.geometry.h_size = REXCVAR_GET(crt_h_size);
    w.geometry.v_size = REXCVAR_GET(crt_v_size);
    w.geometry.h_offset = REXCVAR_GET(crt_h_offset);
    w.geometry.v_offset = REXCVAR_GET(crt_v_offset);
    w.safe_area = REXCVAR_GET(crt_safe_area);
    CrtVideo video = CrtVideo::kNtsc;
    ParseCrtVideo(REXCVAR_GET(crt_video).c_str(), video);
    w.height = ModelineOf(video).v_active;
    return w;
}

void SubmitCrtPicture(std::vector<uint32_t>& rgba, int64_t ready_ns) {
    // either standard's; a tick for the other takes it as black
    if (rgba.size() != size_t(kCrtWidth) * kCrtHeight &&
        rgba.size() != size_t(kCrtWidth) * kCrtHeightPal)
        return;
    std::lock_guard lock(g.mutex);
    if (!g.running) return;
    if (g.picture_new) g.skipped++;
    g.picture.swap(rgba);
    g.picture_ready_ns = ready_ns;
    g.picture_new = true;
}

bool CrtAudioWanted() { return g_audio_wanted.load(std::memory_order_relaxed); }

void PushCrtAudio(const uint8_t* planar_be) {
    if (!CrtAudioWanted()) return;
    std::lock_guard lock(g_audio_mutex);
    g_fold_scratch.clear();
    FoldBlock(planar_be, Fold{}, g_fold_scratch);
    g_audio.Push(g_fold_scratch.data(), g_fold_scratch.size() / 2);
}

CrtStatus GetCrtStatus() {
    std::lock_guard lock(g.mutex);
    return g.status;
}

const char* CrtStateName(CrtStatus::State s) {
    switch (s) {
        case CrtStatus::State::kOff: return "off";
        case CrtStatus::State::kNoAddress: return "no address";
        case CrtStatus::State::kNoRenderer: return "needs the native renderer";
        case CrtStatus::State::kConnecting: return "connecting";
        case CrtStatus::State::kNoReply: return "no reply";
        case CrtStatus::State::kConnected: return "connected";
    }
    return "?";
}

bool CrtShot(std::vector<uint32_t>& woven, std::vector<uint32_t>& picture, uint32_t& height) {
    std::lock_guard lock(g.mutex);
    height = g.sent_height;
    const size_t field_bytes = size_t(kCrtWidth) * (height / 2) * 3;
    if (!height || g.sent_field[0].size() != field_bytes || g.sent_field[1].size() != field_bytes)
        return false;
    woven.assign(size_t(kCrtWidth) * height, 0xff000000u);
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t* row = g.sent_field[y & 1].data() + size_t(y / 2) * kCrtWidth * 3;
        for (uint32_t x = 0; x < kCrtWidth; x++) {
            const uint8_t* p = row + x * 3;  // B G R
            woven[size_t(y) * kCrtWidth + x] =
                0xff000000u | uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
        }
    }
    picture = g.last_picture;
    return true;
}

}  // namespace band3::groovy
