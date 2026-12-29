#include "src/Render/vblank_clock.h"

#include <format>
#include <mutex>
#include <string>

#include <rex/logging/logger.h>

#if defined(__linux__) && __has_include(<drm/drm.h>)
#define BAND3_DRM_VBLANK 1
#include <cerrno>
#include <cstring>

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace band3::render::vblank {

namespace {

std::mutex g_mutex;
Scanout g_followed;  // hz 0: none
std::string g_told;

#ifdef BAND3_DRM_VBLANK

int Ioctl(int fd, unsigned long request, void* arg) {
    int result;
    do {
        result = ioctl(fd, request, arg);
    } while (result == -1 && (errno == EINTR || errno == EAGAIN));
    return result;
}

// the cards, opened once and kept
const std::vector<int>& Cards() {
    static const std::vector<int> cards = [] {
        std::vector<int> out;
        for (int i = 0; i < 8; i++) {
            const int fd = open(("/dev/dri/card" + std::to_string(i)).c_str(), O_RDWR | O_CLOEXEC);
            if (fd < 0) continue;
            // whoever opens a card nobody holds becomes its master, which
            // would keep a compositor starting later from it
            (void)ioctl(fd, DRM_IOCTL_DROP_MASTER, 0);
            out.push_back(fd);
        }
        return out;
    }();
    return cards;
}

std::vector<Scanout> Lit() {
    std::vector<Scanout> lit;
    for (const int fd : Cards()) {
        drm_mode_card_res count{};
        if (Ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &count) || !count.count_crtcs) continue;
        std::vector<uint32_t> ids(count.count_crtcs);
        drm_mode_card_res res{};
        res.count_crtcs = count.count_crtcs;
        res.crtc_id_ptr = reinterpret_cast<uintptr_t>(ids.data());
        if (Ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) continue;
        for (uint32_t pipe = 0; pipe < ids.size() && pipe < res.count_crtcs; pipe++) {
            drm_mode_crtc crtc{};
            crtc.crtc_id = ids[pipe];
            if (Ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) || !crtc.mode_valid) continue;
            const drm_mode_modeinfo& m = crtc.mode;
            if (!m.htotal || !m.vtotal) continue;
            lit.push_back({fd, pipe, m.hdisplay, m.vdisplay,
                           m.clock * 1000.0 / (double(m.htotal) * m.vtotal)});
        }
    }
    return lit;
}

// the display's last refresh, on CLOCK_MONOTONIC (the steady clock); a query,
// which doesn't wait
std::optional<int64_t> LastRefresh(const Scanout& s) {
    drm_wait_vblank v{};
    v.request.type = drm_vblank_seq_type(
        _DRM_VBLANK_RELATIVE |
        ((s.pipe << _DRM_VBLANK_HIGH_CRTC_SHIFT) & _DRM_VBLANK_HIGH_CRTC_MASK));
    if (Ioctl(s.device, DRM_IOCTL_WAIT_VBLANK, &v)) return std::nullopt;
    return int64_t(v.reply.tval_sec) * 1'000'000'000 + int64_t(v.reply.tval_usec) * 1000;
}

#else

std::vector<Scanout> Lit() { return {}; }
std::optional<int64_t> LastRefresh(const Scanout&) { return std::nullopt; }

#endif

}  // namespace

void Follow(const WindowDisplay& window) {
    const std::vector<Scanout> lit = Lit();
    std::optional<size_t> pick = PickScanout(lit, window);
    if (pick && !LastRefresh(lit[*pick])) pick.reset();
    const std::string told =
        pick ? std::format("following the display's refreshes ({}x{}, {:.3f} Hz)",
                           lit[*pick].width, lit[*pick].height, lit[*pick].hz)
             : std::format("no display to follow ({} lit; the window's is {}x{}, {:.2f} Hz), so "
                           "native_phase_lock doesn't steer",
                           lit.size(), window.width, window.height, window.hz);
    std::lock_guard lock(g_mutex);
    g_followed = pick ? lit[*pick] : Scanout{};
    if (told == g_told) return;
    g_told = told;
    REXLOG_INFO("native present: {}", told);
}

double Hz() {
    std::lock_guard lock(g_mutex);
    return g_followed.hz;
}

std::optional<int64_t> NextTaken(int64_t now_ns) {
    std::lock_guard lock(g_mutex);
    if (!(g_followed.hz > 0)) return std::nullopt;
    const std::optional<int64_t> last = LastRefresh(g_followed);
    if (!last) {
        g_followed = {};
        return std::nullopt;
    }
    return NextTaken(*last, int64_t(1e9 / g_followed.hz), now_ns);
}

}  // namespace band3::render::vblank
