#include "src/Hooks/head_to_head_gauge_dialog.h"
#include <imgui.h>
#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "src/Hooks/aspect_model.h"
#include "src/Hooks/head_to_head_gauge.h"
#include "src/Hooks/head_to_head_gauge_look.h"
#include "src/Launcher/ui/motion.h"
#include "src/Net/http_game.h"
#include "src/Net/http_server.h"
#include "src/Net/milo.h"
#include "src/Render/native_view.h"
#include "src/Render/renderer_switch.h"
#include "src/settings.h"

namespace band3::head_to_head::gauge {

namespace {

constexpr size_t kMaxFontFile = 4 * 1024 * 1024;
// the game may be too busy to read it for a few seconds
constexpr int kFontReadTries = 5;
constexpr float kPi = 3.14159265f;
// anti-aliasing: each shape's edge fades out over this many window pixels
constexpr float kFringe = 1.0f;
// the lettering's textures kept: past this many, those not drawn this frame
// go (Score Duel's gold text changes with the lead)
constexpr size_t kMaxTexts = 48;

// The font, read once on a thread of its own, since the game thread reads the
// file and the UI thread can't wait on it (as song_pick_qr.cpp's)
struct FontLoad {
    enum class Status { kLoading, kReady, kFailed };
    std::atomic<Status> status{Status::kLoading};
    // written before status turns kReady
    milo::Font font;
    http::Image texture;
};

std::shared_ptr<FontLoad> StartFontLoad() {
    auto load = std::make_shared<FontLoad>();
    std::thread([load] {
        std::optional<std::string> file;
        bool read = false;
        for (int i = 0; i < kFontReadTries && !read; i++) {
            read = http::RunOnGameThreadAndWait([&file](PPCContext& ctx, uint8_t* base) {
                file = http::game::GameFile(ctx, base, kFontPath, kMaxFontFile);
            });
        }
        const auto raw = file ? milo::Decompress(*file) : std::nullopt;
        auto font = raw ? milo::FindFont(*raw) : std::nullopt;
        auto texture = raw ? milo::FindBitmap(*raw) : std::nullopt;
        if (font && texture) {
            load->font = std::move(*font);
            load->texture = std::move(*texture);
            load->status = FontLoad::Status::kReady;
            REXLOG_INFO("Head to Head gauge: read its lettering, {}", kFontPath);
        } else {
            REXLOG_WARN("Head to Head gauge: couldn't read {}{}, its lettering is in ImGui's font", kFontPath,
                        read ? "" : " (the game was busy)");
            load->status = FontLoad::Status::kFailed;
        }
    }).detach();
    return load;
}

double NowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

// Shapes ------------------------------------------------------------------------------
//
// ImGui's own shapes are one colour; the mockup's are gradients of up to six
// stops, so these build their own triangles, a vertex where each colour
// changes, and fade each edge out over kFringe for anti-aliasing.

class Mesh {
public:
    Mesh() : uv_(ImGui::GetFontTexUvWhitePixel()) {}

    uint32_t Vertex(ImVec2 p, ImU32 colour) {
        vertices_.push_back(ImDrawVert{p, uv_, colour});
        return uint32_t(vertices_.size() - 1);
    }
    void Triangle(uint32_t a, uint32_t b, uint32_t c) { indices_.insert(indices_.end(), {a, b, c}); }
    void Quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        Triangle(a, b, c);
        Triangle(a, c, d);
    }
    // onto the draw list, as one primitive
    void Draw(ImDrawList* dl) {
        if (indices_.empty() || vertices_.size() >= 0xFFFF) return;
        dl->PrimReserve(int(indices_.size()), int(vertices_.size()));
        const auto base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (const uint32_t i : indices_) dl->PrimWriteIdx(ImDrawIdx(base + i));
        for (const ImDrawVert& v : vertices_) dl->PrimWriteVtx(v.pos, v.uv, v.col);
    }

private:
    ImVec2 uv_;
    std::vector<ImDrawVert> vertices_;
    std::vector<uint32_t> indices_;
};

ImU32 Clear(ImU32 colour) { return colour & ~IM_COL32_A_MASK; }

// A rounded rectangle (`r` its corners' radius, a capsule at half its height)
// coloured down it by `colour` (t 0 at its top, 1 at its bottom): rows across
// it at the corners' curve and every 1/24 of its height between
template <typename Colour>
void ShadedRoundRect(ImDrawList* dl, const Rect& box, float r, const Colour& colour) {
    if (box.W() <= 0 || box.H() <= 0) return;
    r = std::clamp(r, 0.5f, std::min(box.W(), box.H()) / 2);
    std::vector<float> rows;
    const int arc = std::clamp(int(r / 1.5f), 3, 12);
    for (int k = 0; k <= arc; k++) {
        const float a = float(k) / float(arc) * kPi / 2;
        rows.push_back(box.y0 + r - r * std::cos(a));
        rows.push_back(box.y1 - r + r * std::cos(a));
    }
    for (int k = 0; k <= 24; k++) rows.push_back(box.y0 + box.H() * float(k) / 24.0f);
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end(), [](float a, float b) { return b - a < 0.05f; }), rows.end());

    Mesh m;
    struct Row {
        uint32_t l, r, lo, ro;
    };
    std::vector<Row> made;
    for (const float y : rows) {
        float dy = 0, sign = 0;
        if (y < box.y0 + r) {
            dy = box.y0 + r - y;
            sign = -1;
        } else if (y > box.y1 - r) {
            dy = y - (box.y1 - r);
            sign = 1;
        }
        dy = std::min(dy, r);
        const float across = std::sqrt(std::max(0.0f, r * r - dy * dy));
        const float inset = r - across;
        // the left edge's outward normal (the right's mirrors it)
        const ImVec2 n = dy > 0 ? ImVec2(-across / r, sign * dy / r) : ImVec2(-1, 0);
        const ImU32 c = colour(Clamp01((y - box.y0) / box.H()));
        const ImVec2 lp(box.x0 + inset, y), rp(box.x1 - inset, y);
        made.push_back({m.Vertex(lp, c), m.Vertex(rp, c),
                        m.Vertex(ImVec2(lp.x + n.x * kFringe, y + n.y * kFringe), Clear(c)),
                        m.Vertex(ImVec2(rp.x - n.x * kFringe, y + n.y * kFringe), Clear(c))});
    }
    for (size_t i = 0; i + 1 < made.size(); i++) {
        const Row& a = made[i];
        const Row& b = made[i + 1];
        m.Quad(a.l, a.r, b.r, b.l);
        m.Quad(a.lo, a.l, b.l, b.lo);
        m.Quad(a.r, a.ro, b.ro, b.r);
    }
    // the top and bottom edges
    const Row& top = made.front();
    const Row& bottom = made.back();
    const ImVec2 tl = ImVec2(box.x0 + r, box.y0 - kFringe), tr = ImVec2(box.x1 - r, box.y0 - kFringe);
    const ImVec2 bl = ImVec2(box.x0 + r, box.y1 + kFringe), br = ImVec2(box.x1 - r, box.y1 + kFringe);
    const ImU32 tc = Clear(colour(0.0f)), bc = Clear(colour(1.0f));
    m.Quad(m.Vertex(tl, tc), m.Vertex(tr, tc), top.r, top.l);
    m.Quad(bottom.l, bottom.r, m.Vertex(br, bc), m.Vertex(bl, bc));
    m.Draw(dl);
}

void RoundRect(ImDrawList* dl, const Rect& box, float r, std::span<const Stop> stops, float alpha = 1) {
    ShadedRoundRect(dl, box, r, [&](float t) { return ImU32(Faded(GradientAt(stops, t), alpha)); });
}

// the outline of a rounded rectangle, clockwise from its top left corner,
// `per_corner` points round each corner, each with its outward normal
struct Edge {
    ImVec2 p, n;
};
std::vector<Edge> Outline(const Rect& box, float r, int per_corner) {
    std::vector<Edge> out;
    const ImVec2 centres[4] = {{box.x0 + r, box.y0 + r}, {box.x1 - r, box.y0 + r}, {box.x1 - r, box.y1 - r},
                               {box.x0 + r, box.y1 - r}};
    for (int corner = 0; corner < 4; corner++) {
        const float from = kPi + float(corner) * kPi / 2;
        for (int k = 0; k <= per_corner; k++) {
            const float a = from + float(k) / float(per_corner) * kPi / 2;
            const ImVec2 n(std::cos(a), std::sin(a));
            out.push_back({ImVec2(centres[corner].x + n.x * r, centres[corner].y + n.y * r), n});
        }
    }
    return out;
}

// CSS's box-shadow of a rounded rectangle, unshifted (shift `box` for an
// offset), `blur` its blur radius: solid well inside, half at the edge,
// gone `blur` outside it, as a Gaussian of half that
void Halo(ImDrawList* dl, const Rect& box, float r, float blur, ImU32 colour) {
    if (box.W() <= 0 || box.H() <= 0 || !(colour & IM_COL32_A_MASK)) return;
    if (blur < 0.5f) {
        ShadedRoundRect(dl, box, r, [&](float) { return colour; });
        return;
    }
    const float d0 = std::min({blur, box.W() / 2, box.H() / 2});
    const Rect inner{box.x0 + d0, box.y0 + d0, box.x1 - d0, box.y1 - d0};
    const std::vector<Edge> edge = Outline(inner, std::max(0.0f, r - d0), 6);
    // the Gaussian's fall across the edge, at -blur, -blur/2, 0, blur/2, blur
    constexpr float kFall[5] = {0.977f, 0.84f, 0.5f, 0.16f, 0.0f};
    Mesh m;
    const uint32_t centre = m.Vertex(ImVec2(inner.Cx(), inner.Cy()), Faded(colour, kFall[0]));
    std::vector<uint32_t> rings[5];
    for (int k = 0; k < 5; k++) {
        const float d = std::max(0.0f, d0 + (float(k) * 0.5f - 1.0f) * blur);
        for (const Edge& e : edge) {
            rings[k].push_back(m.Vertex(ImVec2(e.p.x + e.n.x * d, e.p.y + e.n.y * d), Faded(colour, kFall[k])));
        }
    }
    const size_t n = edge.size();
    for (size_t i = 0; i < n; i++) {
        const size_t j = (i + 1) % n;
        m.Triangle(centre, rings[0][i], rings[0][j]);
        for (int k = 0; k < 4; k++) m.Quad(rings[k][i], rings[k + 1][i], rings[k + 1][j], rings[k][j]);
    }
    m.Draw(dl);
}

// An ellipse coloured by `colour(x, y)`, each -1..1 across it from its centre
template <typename Colour>
void Ellipse(ImDrawList* dl, ImVec2 c, float rx, float ry, const Colour& colour) {
    if (rx <= 0 || ry <= 0) return;
    const int segments = std::clamp(int(std::max(rx, ry) * 0.9f), 20, 72);
    constexpr int kRings = 8;
    Mesh m;
    const uint32_t centre = m.Vertex(c, colour(0.0f, 0.0f));
    std::vector<uint32_t> rings[kRings + 1];
    for (int j = 1; j <= kRings + 1; j++) {
        const bool fringe = j == kRings + 1;
        const float f = fringe ? 1.0f : float(j) / float(kRings);
        for (int i = 0; i < segments; i++) {
            const float a = float(i) / float(segments) * 2 * kPi;
            const float x = std::cos(a) * f, y = std::sin(a) * f;
            const float px = c.x + x * rx + (fringe ? std::cos(a) * kFringe : 0);
            const float py = c.y + y * ry + (fringe ? std::sin(a) * kFringe : 0);
            const ImU32 col = colour(x, y);
            rings[j - 1].push_back(m.Vertex(ImVec2(px, py), fringe ? Clear(col) : col));
        }
    }
    for (int i = 0; i < segments; i++) {
        const int k = (i + 1) % segments;
        m.Triangle(centre, rings[0][size_t(i)], rings[0][size_t(k)]);
        for (int j = 0; j < kRings; j++) {
            m.Quad(rings[j][size_t(i)], rings[j + 1][size_t(i)], rings[j + 1][size_t(k)], rings[j][size_t(k)]);
        }
    }
    m.Draw(dl);
}

Rect Shifted(const Rect& r, float dx, float dy) { return {r.x0 + dx, r.y0 + dy, r.x1 + dx, r.y1 + dy}; }
Rect Inset(const Rect& r, float d) { return {r.x0 + d, r.y0 + d, r.x1 - d, r.y1 - d}; }

// A player's gem, as on the highway: chrome round a gem of their colour, a
// highlight across its top; `u` window pixels per unit (1% of the frame),
// `glow` 0..1 the playing side's pulse
void Gem(ImDrawList* dl, const Rect& box, int side, float glow, float u) {
    // the mockup's --gs: an end's gem is 1, a readout's 0.9
    const float gs = box.H() / (0.72f * u);
    const float r = 0.22f * u * gs;
    Halo(dl, Shifted(box, 0, 0.06f * u), r, 0.18f * u, IM_COL32(0, 0, 0, 230));
    if (glow > 0) {
        Halo(dl, box, r, 0.8f * u, Faded(kGemGlow[size_t(side)], glow));
        Halo(dl, box, r, 0.25f * u, Faded(Colour(0xffffff), glow));
    }
    RoundRect(dl, box, r, kChrome);
    RoundRect(dl, Inset(box, 0.1f * u * gs), 0.14f * u * gs, kGem[size_t(side)]);
    const Rect shine{box.x0 + 0.18f * box.W(), box.y0 + 0.16f * box.H(), box.x1 - 0.18f * box.W(),
                     box.y0 + 0.42f * box.H()};
    ShadedRoundRect(dl, shine, shine.H() / 2, [](float) { return ImU32(Colour(0xffffff, 0.7f)); });
}

// Lettering -------------------------------------------------------------------------

enum class Ink { kWhite, kGold };

}  // namespace

struct GaugeDialog::State {
    std::shared_ptr<FontLoad> font;
    Motion motion;
    // a line's picture, made for its text, height, ink and shadows, and the
    // frame it was last drawn in
    struct Text {
        std::unique_ptr<rex::ui::ImmediateTexture> texture;
        int width = 0, height = 0, pad = 0;
        uint64_t drawn = 0;
    };
    std::unordered_map<std::string, Text> texts;
    rex::ui::ImmediateDrawer* texts_drawer = nullptr;
    uint64_t frame = 0;
    // The lines' fitting and widths (each a SetLine), worked out again only
    // when what they're for changes: the ends' (names, who's playing) and the
    // head line's (title, gold text), in RB3's lettering or ImGui's
    struct EndsFit {
        bool valid = false, lettered = false;
        std::array<std::string, 2> names;
        int playing = -1;
        Ends ends;
        std::array<float, 2> name_w{};
        float playing_w = 0;
    } ends_fit;
    struct HeadFit {
        bool valid = false, lettered = false;
        std::string title, sub;
        float title_w = 0;
        Fitted sub_fit;
    } head_fit;
};

GaugeDialog::GaugeDialog(rex::ui::ImGuiDrawer* imgui_drawer, DrawerGetter drawer, std::function<bool()> covered)
    : rex::ui::ImGuiDialog(imgui_drawer),
      drawer_(std::move(drawer)),
      covered_(std::move(covered)),
      state_(std::make_unique<State>()) {}

GaugeDialog::~GaugeDialog() = default;

void GaugeDialog::OnDraw(ImGuiIO& io) {
    State& st = *state_;
    // the lettering, read once a Head to Head mode is picked (LetteringWanted),
    // or failing that the first time the gauge shows
    if (!st.font && LetteringWanted()) st.font = StartFontLoad();
    if (hidden_ || (covered_ && covered_())) return;
    if (io.DisplaySize.x < 1 || io.DisplaySize.y < 1) return;
    const Snapshot s = TheFeed().Get();
    if (!s.show || !s.anchored || s.mode == Mode::kNone) return;
    // Tug of War's text rope draws where the gauge would while the CRT stream
    // or VR is on (head_to_head.cpp's RopeDrawn), the only meter they can
    // show; the window shows it too rather than the gauge over it, its title
    // between the gauge's
    if (s.mode == Mode::kTug && (REXCVAR_GET(crt_output) || REXCVAR_GET(vr))) return;
    if (!st.font) st.font = StartFontLoad();

    // where the rope's centre is in the window, and how big a frame pixel is
    // there (step 1's notes in the design)
    const auto window_w = uint32_t(io.DisplaySize.x), window_h = uint32_t(io.DisplaySize.y);
    const bool native = render::ShowsNativePicture();
    const bool fill = native && REXCVAR_GET(native_fill_window);
    const bool letterbox =
        !rex::cvar::GetFlagInfo("present_letterbox") || rex::cvar::Query<bool>("present_letterbox");
    const Picture picture = PictureInWindow(window_w, window_h, fill, letterbox);
    Move move;
    if (native && aspect::RelaidWindow(window_w, window_h, fill)) {
        const render::TracksMove tracks = render::WindowTracksMove();
        move = {tracks.k, tracks.du, tracks.dv};
    }
    const Point centre = ToWindow(picture, move, s.anchor);
    const float scale = FrameScale(picture, move);
    if (scale <= 0) return;
    static const Layout l = GaugeLayout();
    const float u = kUnit * scale;  // window pixels per unit
    auto at = [&](float x, float y) { return ImVec2(centre.x + x * scale, centre.y + y * scale); };
    auto win = [&](const Rect& r) {
        return Rect{centre.x + r.x0 * scale, centre.y + r.y0 * scale, centre.x + r.x1 * scale,
                    centre.y + r.y1 * scale};
    };

    const double now = NowSeconds();
    const Drawn d = st.motion.Update(s, now, launcher::ui::MotionOn(now), l);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    // the lettering: RB3's font once it's read, else ImGui's
    rex::ui::ImmediateDrawer* drawer = drawer_ ? drawer_() : nullptr;
    const bool font_ready = st.font->status == FontLoad::Status::kReady;
    if (st.texts_drawer != drawer) {
        st.texts.clear();
        st.texts_drawer = drawer;
    }
    st.frame++;
    const bool lettered = font_ready && drawer;
    // a line's width in frame pixels at `px`
    const Measure measure = [&](std::string_view text, float px, float tracking) -> float {
        if (lettered) {
            const FontLoad& f = *st.font;
            return SetLine(f.font, text, px, tracking, f.texture.width, f.texture.height).width;
        }
        return ImGui::GetFont()->CalcTextSizeA(px, FLT_MAX, 0, text.data(), text.data() + text.size()).x +
               tracking * px * float(text.size());
    };
    // a line drawn with its cell's top left at `x`, `y` (window pixels), or
    // its right end at `x` with `right`
    auto text = [&](std::string_view line, float x, float y, float px, float tracking, Ink ink, float alpha,
                    bool right) {
        if (line.empty() || alpha <= 0) return;
        const int height = std::max(1, int(std::lround(px * scale)));
        if (!lettered) {
            const float w = measure(line, float(height), 0);
            const float left = std::round(right ? x - w : x), top = std::round(y);
            const ImU32 col = ink == Ink::kGold ? Colour(0xffc040, alpha) : Colour(0xffffff, alpha);
            dl->AddText(ImGui::GetFont(), float(height), ImVec2(left + 1, top + 1), IM_COL32(0, 0, 0, int(220 * alpha)),
                        line.data(), line.data() + line.size());
            dl->AddText(ImGui::GetFont(), float(height), ImVec2(left, top), col, line.data(),
                        line.data() + line.size());
            return;
        }
        const int unit10 = int(std::lround(u * 10));
        std::string key(line);
        key += '\n' + std::to_string(height) + ' ' + std::to_string(unit10) + ' ' +
               std::to_string(int(tracking * 100)) + (ink == Ink::kGold ? 'g' : 'w');
        auto found = st.texts.find(key);
        if (found == st.texts.end()) {
            const FontLoad& f = *st.font;
            TextImage image = RasterizeRgba(SetLine(f.font, line, float(height), tracking, f.texture.width,
                                                    f.texture.height),
                                            f.texture, height);
            if (ink == Ink::kGold) TintRows(image, kGold);
            // the mockup's: white lettering's --hud-shadow, gold's drop-shadow
            const Shadow white[2] = {{0.07f * u, 0.12f * u, 0.95f}, {0, 0.35f * u, 0.7f}};
            const Shadow gold[1] = {{0.06f * u, 0.08f * u, 0.95f}};
            image = WithShadows(image, ink == Ink::kGold ? std::span<const Shadow>(gold) : std::span<const Shadow>(white));
            State::Text made;
            if (image.width > 0) {
                made.texture = drawer->CreateTexture(uint32_t(image.width), uint32_t(image.height),
                                                     rex::ui::ImmediateTextureFilter::kNearest, false,
                                                     image.rgba.data());
                made.width = image.width;
                made.height = image.height;
                made.pad = image.pad;
            }
            found = st.texts.emplace(std::move(key), std::move(made)).first;
        }
        State::Text& t = found->second;
        t.drawn = st.frame;
        if (!t.texture) return;
        const float letters = float(t.width - 2 * t.pad);
        const float left = std::round(right ? x - letters : x) - float(t.pad);
        const float top = std::round(y) - float(t.pad);
        const ImTextureRef texture(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(t.texture.get())));
        dl->AddImage(texture, ImVec2(left, top), ImVec2(left + float(t.width), top + float(t.height)),
                     ImVec2(0, 0), ImVec2(1, 1), Colour(0xffffff, alpha));
    };
    if (!lettered && st.font->status == FontLoad::Status::kLoading) {
        // a moment's wait for RB3's lettering rather than a flash of ImGui's
        return;
    }

    // the tube: its shadow, the chrome bezel, the glass and what's in it
    const Rect tube = win(l.tube), glass = win(l.glass);
    Halo(dl, Shifted(tube, 0, 0.12f * u), l.tube_radius * scale, 0.3f * u, IM_COL32(0, 0, 0, 217));
    RoundRect(dl, tube, l.tube_radius * scale, kChrome);
    const float glass_r = l.glass_radius * scale;
    RoundRect(dl, glass, glass_r, kGlass);
    // its inner shadow, darkest at the top
    const float inner_shadow = std::min(1.0f, 0.37f * u / glass.H());
    ShadedRoundRect(dl, glass, glass_r, [&](float t) {
        const float k = Clamp01(1 - t / inner_shadow);
        return ImU32(Colour(0x000000, 0.9f * k * k));
    });
    const float step_w = std::max(1.0f, scale);
    for (const float x : l.steps) {
        const float wx = centre.x + x * scale;
        RoundRect(dl, Rect{wx - step_w / 2, glass.y0, wx + step_w / 2, glass.y1}, 0, kStep);
    }
    // the fill, from the centre to the needle, glowing within the glass
    const Rect fill_box = win(FillRect(l, d.lean));
    const int leader = d.lean < 0 ? kLeft : kRight;
    dl->PushClipRect(ImVec2(glass.x0, glass.y0), ImVec2(glass.x1, glass.y1), true);
    if (fill_box.W() >= 0.5f) {
        Halo(dl, fill_box, 0, kFillGlowBlur[size_t(leader)] * u, kFillGlow[size_t(leader)]);
        RoundRect(dl, fill_box, 0, kFill[size_t(leader)]);
    }
    dl->PopClipRect();
    // the gloss across the top of it all
    const Rect gloss{glass.x0 + 0.04f * glass.W(), glass.y0 + 0.06f * glass.H(), glass.x1 - 0.04f * glass.W(),
                     glass.y0 + 0.40f * glass.H()};
    RoundRect(dl, gloss, gloss.H() / 2, kGloss);
    // the chrome tick at the centre
    const Rect notch = win(l.notch);
    Halo(dl, notch, 0.1f * u, 0.15f * u, IM_COL32(0, 0, 0, 230));
    RoundRect(dl, notch, 0.1f * u, kChrome);

    // the needle: a chrome ring with a gold rim round glass, plain blue at the
    // centre and the leader's colour otherwise
    {
        const ImVec2 c = at(NeedleX(l, d.lean), l.tube.Cy());
        const float radius = l.needle_d * scale / 2;
        const Rect box{c.x - radius, c.y - radius, c.x + radius, c.y + radius};
        Halo(dl, Shifted(box, 0, 0.12f * u), radius, 0.35f * u, IM_COL32(0, 0, 0, 230));
        const float rim = l.rim * scale;
        Ellipse(dl, c, radius + rim, radius + rim, [](float, float) { return ImU32(kNeedleRim); });
        // 160deg: down and a little to the right, over a gradient line
        // |sin| + |cos| of the box long
        Ellipse(dl, c, radius, radius, [](float x, float y) {
            const float t = 0.5f + (x * 0.342f + y * 0.940f) / 2.564f;
            return ImU32(GradientAt(kNeedleChrome, t));
        });
        const float inner = radius - l.ring * scale;
        const std::span<const Stop> glass_stops =
            std::fabs(d.lean) < 0.005 ? std::span<const Stop>(kNeedleGlassCentre)
                                      : std::span<const Stop>(kNeedleGlass[size_t(leader)]);
        // a circle from 50% across, 70% down, to the box's farthest corner
        Ellipse(dl, c, inner, inner, [&](float x, float y) {
            const float dist = std::sqrt(x * x + (y - 0.4f) * (y - 0.4f)) / 1.72f;
            return ImU32(GradientAt(glass_stops, dist));
        });
        // its inner shadow at the top
        const float shade = 0.3f * u / inner;
        Ellipse(dl, c, inner, inner, [&](float x, float y) {
            const float from_top = y + std::sqrt(std::max(0.0f, 1 - x * x));
            const float k = Clamp01(1 - from_top / shade);
            return ImU32(Colour(0x000000, 0.8f * k * k));
        });
        // the highlight: 26% to 74% across, 18% to 44% down the needle
        const float d2 = radius * 2;
        Ellipse(dl, ImVec2(c.x, c.y - radius + 0.31f * d2), 0.24f * d2, 0.13f * d2,
                [](float, float y) { return ImU32(GradientAt(kHighlight, (y + 1) / 2)); });
    }

    // a turn's end: a white-gold flash bursting at the needle's new place
    if (d.flash) {
        const ImVec2 c = at(NeedleX(l, d.flash_lean), l.tube.Cy());
        dl->PushClipRect(at(l.tube.x0, l.tube.Cy() - l.flash_h / 2), at(l.tube.x1, l.tube.Cy() + l.flash_h / 2),
                         true);
        const float alpha = d.flash_alpha;
        Ellipse(dl, c, d.flash_rx * scale * 0.7f, d.flash_ry * scale * 0.7f, [&](float x, float y) {
            return ImU32(Faded(GradientAt(kFlashLight, std::sqrt(x * x + y * y) * 0.7f), alpha));
        });
        dl->PopClipRect();
    }

    // the head line: the title on the left, the gold text on the right, on
    // one baseline
    const float title_top = l.head.Cy() - l.title_px / 2;
    State::HeadFit& head = st.head_fit;
    if (!head.valid || head.lettered != lettered || head.title != s.title || head.sub != s.sub) {
        head.valid = true;
        head.lettered = lettered;
        head.title = s.title;
        head.sub = s.sub;
        head.title_w = measure(s.title, l.title_px, kTitleTracking);
        head.sub_fit = FitSub(s.sub, l.sub_px, l.head.W() - head.title_w - 0.5f * kUnit, measure);
    }
    const Fitted& sub = head.sub_fit;
    const float sub_px = l.sub_px * sub.scale;
    const float sub_top = title_top + kBaseline * (l.title_px - sub_px);
    text(s.title, at(l.head.x0, 0).x, at(0, title_top).y, l.title_px, kTitleTracking, Ink::kWhite, 1, false);
    text(sub.text, at(l.head.x1, 0).x, at(0, sub_top).y, sub_px, kSubTracking, Ink::kGold, 1, true);

    // the ends: each player's gem and name, PLAYING by the one whose turn it is
    State::EndsFit& fit = st.ends_fit;
    if (!fit.valid || fit.lettered != lettered || fit.playing != s.playing ||
        fit.names[kLeft] != s.sides[kLeft].name || fit.names[kRight] != s.sides[kRight].name) {
        fit.valid = true;
        fit.lettered = lettered;
        fit.playing = s.playing;
        fit.names = {s.sides[kLeft].name, s.sides[kRight].name};
        fit.ends = FitEnds(l, fit.names, s.playing, measure);
        for (int side : {kLeft, kRight}) {
            fit.name_w[size_t(side)] =
                measure(fit.ends.names[size_t(side)], l.name_px * fit.ends.scale, 0);
        }
        fit.playing_w = measure(kPlaying, l.playing_px * fit.ends.scale, kPlayingTracking);
    }
    const Ends& ends = fit.ends;
    const float name_px = l.name_px * ends.scale, playing_px = l.playing_px * ends.scale;
    for (int side : {kLeft, kRight}) {
        const Rect gem = EndGem(l, side);
        const bool playing = s.playing == side;
        Gem(dl, win(gem), side, playing ? d.glow : 0, u);
        const std::string& name = ends.names[size_t(side)];
        const float name_w = fit.name_w[size_t(side)];
        const float playing_w = fit.playing_w;
        // left: gem, name, PLAYING; right: PLAYING, name, gem
        const float name_x = side == kLeft ? gem.x1 + l.gap : gem.x0 - l.gap - name_w;
        text(name, at(name_x, 0).x, at(0, l.ends.Cy() - name_px / 2).y, name_px, 0, Ink::kWhite, 1, false);
        if (playing) {
            const float gap = l.gap * ends.scale;
            const float playing_x = side == kLeft ? name_x + name_w + gap : name_x - gap - playing_w;
            text(kPlaying, at(playing_x, 0).x, at(0, l.ends.Cy() - playing_px / 2).y, playing_px,
                 kPlayingTracking, Ink::kGold, d.playing_alpha, false);
        }
    }

    // a gem beside each player's readouts, tying their colour to them: by the
    // accuracy, the top of the readout's two lines, as the mockup has it
    for (int side : {kLeft, kRight}) {
        const Side& p = s.sides[size_t(side)];
        if (!p.readout) continue;
        const Point a = ToWindow(picture, move, {p.readout_box.u0, p.readout_box.v0});
        const Point b = ToWindow(picture, move, {p.readout_box.u1, p.readout_box.v1});
        Gem(dl, ReadoutGem(Rect{a.x, a.y, b.x, (a.y + b.y) / 2}, side, scale), side, 0, u);
    }

    // the lettering not drawn this frame goes, once there's too much
    if (st.texts.size() > kMaxTexts) {
        std::erase_if(st.texts, [&](const auto& entry) { return entry.second.drawn != st.frame; });
    }
}

}  // namespace band3::head_to_head::gauge
