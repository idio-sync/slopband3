#include "discord_join_dialog.h"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <imgui.h>
#include <rex/input/input_system.h>
#include "discord.h"
#include "src/Input/input_lock.h"
#include "src/Input/input_system.h"
#include "src/Input/instruments.h"
#include "src/Input/xinput_state.h"
#include "src/Launcher/launcher_style.h"

namespace band3::discord_join {

namespace {

// how long a notice stays up
constexpr auto kNoticeTime = std::chrono::seconds(8);
// at 1280x720, as the pause menu's lengths are
constexpr float kWidth = 440.0f;

const ImVec4 kGood(0.4f, 0.9f, 0.4f, 1.0f);
const ImVec4 kBusy(1.0f, 0.8f, 0.3f, 1.0f);
const ImVec4 kBad(1.0f, 0.4f, 0.4f, 1.0f);

struct PadKey {
    uint16_t button;
    ImGuiKey key;
};
// B is the dialog's own: Decline
constexpr PadKey kPadKeys[] = {
    {input::xbox::kDpadUp, ImGuiKey_GamepadDpadUp},
    {input::xbox::kDpadDown, ImGuiKey_GamepadDpadDown},
    {input::xbox::kDpadLeft, ImGuiKey_GamepadDpadLeft},
    {input::xbox::kDpadRight, ImGuiKey_GamepadDpadRight},
    {input::xbox::kButtonA, ImGuiKey_GamepadFaceDown},
};

void Wrapped(const ImVec4& color, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

void Hint(const std::string& text) { Wrapped(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), text); }

// every controller's buttons at once, past the blocker the dialog holds, as
// the Rooms panel reads them; nothing while the game has the input lock
std::optional<uint16_t> ReadPads() {
    rex::input::InputSystem* system = input::GameInputSystem();
    if (!system) return std::nullopt;
    std::unique_lock<std::recursive_mutex> lock(input::InputLock(), std::try_to_lock);
    if (!lock.owns_lock()) return std::nullopt;
    using rex::X_RESULT;  // X_ERROR_SUCCESS names it unqualified
    uint16_t buttons = 0;
    for (uint32_t user = 0; user < rex::input::kMaxGuestUsers; user++) {
        rex::input::X_INPUT_STATE state{};
        if (system->GetStateForUI(user, &state) != X_ERROR_SUCCESS) continue;
        buttons |= input::LoadGamepad(state.gamepad).buttons;
    }
    return buttons;
}

// The pause menu's look (launcher_style.h) over the SDK's, for one draw: the
// pop-up is for the player, not a debug window.
class Look {
public:
    explicit Look(const ImGuiIO& io) : saved_(ImGui::GetStyle()) {
        launcher::SetScale(launcher::ScaleFor(io.DisplaySize));
        launcher::ApplyStyle(ImGui::GetStyle(), launcher::Scale());
        font_.emplace(launcher::kBodySize);
    }
    ~Look() {
        font_.reset();
        ImGui::GetStyle() = saved_;
    }
    Look(const Look&) = delete;
    Look& operator=(const Look&) = delete;

private:
    ImGuiStyle saved_;
    std::optional<launcher::FontScope> font_;
};

}  // namespace

void JoinDialog::OnDraw(ImGuiIO& io) {
    if (!discord::Enabled()) {
        ReleasePad(io);
        return;
    }
    const Status status = discord::JoinStatus();
    // an answer the worker has taken (or a request run out) no longer hides
    // that friend's next request
    if (std::none_of(status.requests.begin(), status.requests.end(),
                     [&](const Request& r) { return r.user_id == answered_user_; })) {
        answered_user_.clear();
    }
    const Request* request = nullptr;
    if (status.accepting_user.empty()) {
        for (const Request& r : status.requests) {
            if (r.user_id != answered_user_) {
                request = &r;
                break;
            }
        }
    }
    const bool notice = status.notice_id != 0 && Clock::now() - status.notice_at < kNoticeTime;
    if (!request && status.accepting_user.empty() && !notice) {
        shown_user_.clear();
        ReleasePad(io);
        return;
    }

    const bool focus = request && request->user_id != shown_user_;
    shown_user_ = request ? request->user_id : std::string();
    const Look look(io);
    const float width = launcher::Px(kWidth);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.3f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
    if (focus) ImGui::SetNextWindowFocus();
    // the width set above, the height its contents'
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;
    // only a request takes the pads and the mouse
    if (!request) {
        flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    }
    // End pairs with every Begin, whatever Begin returns
    if (!ImGui::Begin("Discord##ask_to_join", nullptr, flags)) {
        ImGui::End();
        ReleasePad(io);
        return;
    }
    if (request) {
        ImGui::TextWrapped("%s wants to join your band", request->name.c_str());
        const auto left = std::chrono::duration_cast<std::chrono::seconds>(
            kRequestLifetime - (Clock::now() - request->received));
        Hint("Accepting takes your game online. " + std::to_string(std::max<long long>(left.count(), 0)) +
             " s to answer.");
        if (status.requests.size() > 1) Hint(std::to_string(status.requests.size() - 1) + " more waiting.");
        ImGui::Spacing();
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 button((width - 2.0f * style.WindowPadding.x - style.ItemSpacing.x) * 0.5f, 0.0f);
        if (ImGui::Button("Accept", button)) {
            answered_user_ = request->user_id;
            discord::Answer(request->user_id, true);
        }
        if (focus) ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Decline", button)) {
            answered_user_ = request->user_id;
            discord::Answer(request->user_id, false);
        }
        Hint("Pad: d-pad moves, A presses, B declines.");
    } else if (!status.accepting_user.empty()) {
        Wrapped(kBusy, "Going online...");
        Hint(status.accepting_name + " joins once your game is online.");
    }
    // the accept's own notice says what the line above does
    const bool repeats = !status.accepting_user.empty() && status.notice == "Going online...";
    if (notice && !repeats) {
        if (request || !status.accepting_user.empty()) ImGui::Separator();
        Wrapped(status.notice_error ? kBad : (request ? kBusy : kGood), status.notice);
    }

    // the pads are the dialog's while a request has focus
    if (request && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        TakePad(io, request->user_id);
    } else {
        ReleasePad(io);
    }
    ImGui::End();
}

void JoinDialog::TakePad(ImGuiIO& io, const std::string& user_id) {
    rex::input::InputSystem* system = input::GameInputSystem();
    if (!system) return;
    const std::optional<uint16_t> read = ReadPads();
    if (!pad_taken_) {
        input::AddGameInputBlocker(*system);
        pad_taken_ = true;
        // only what isn't on already, so letting go leaves the SDK's as it was
        config_flags_added_ = ImGuiConfigFlags_NavEnableGamepad & ~io.ConfigFlags;
        backend_flags_added_ = ImGuiBackendFlags_HasGamepad & ~io.BackendFlags;
        io.ConfigFlags |= config_flags_added_;
        io.BackendFlags |= backend_flags_added_;
        pad_buttons_ = 0;
        // unread: everything, until a read shows it let go
        pad_ignored_ = read.value_or(0xFFFF);
    }
    if (!read) return;
    pad_ignored_ &= *read;
    const uint16_t buttons = *read & ~pad_ignored_;
    const uint16_t pressed = buttons & ~pad_buttons_;
    if (pressed & input::xbox::kButtonB) {
        answered_user_ = user_id;
        discord::Answer(user_id, false);
        ReleasePad(io);
        return;
    }
    for (const PadKey& pad_key : kPadKeys) {
        if ((buttons ^ pad_buttons_) & pad_key.button) {
            io.AddKeyEvent(pad_key.key, (buttons & pad_key.button) != 0);
        }
    }
    pad_buttons_ = buttons;
}

// Not from the destructor: the input system may be gone by then.
void JoinDialog::ReleasePad(ImGuiIO& io) {
    if (!pad_taken_) return;
    for (const PadKey& pad_key : kPadKeys) {
        if (pad_buttons_ & pad_key.button) io.AddKeyEvent(pad_key.key, false);
    }
    io.ConfigFlags &= ~config_flags_added_;
    io.BackendFlags &= ~backend_flags_added_;
    config_flags_added_ = 0;
    backend_flags_added_ = 0;
    pad_buttons_ = 0;
    pad_ignored_ = 0;
    if (rex::input::InputSystem* system = input::GameInputSystem()) {
        input::RemoveGameInputBlocker(*system);
    }
    pad_taken_ = false;
}

}  // namespace band3::discord_join
