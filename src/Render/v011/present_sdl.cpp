#include "present_sdl.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <imgui.h>

#include <rex/logging/logger.h>
#include <rex/module.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "src/Render/png_writer.h"
#include "src/Render/present_model.h"
#include "src/ThirdParty/imgui_backends/imgui_impl_sdlgpu3.h"
#include "src/sdk_compat/ui_host.h"

namespace band3::render {

namespace {

// One present on the GPU at a time, waited for before the next is drawn, as
// present_d3d12.cpp's kFrameLatency: a queue of them only makes the picture
// older.
constexpr Uint32 kFramesInFlight = 1;
constexpr auto kIdleTimeout = std::chrono::seconds(5);
constexpr auto kPresentTimeout = std::chrono::seconds(3);
// overlay presents after which a texture band3 let go is freed (Overlays)
constexpr uint64_t kTextureKeep = 2;

// the device is gone: nothing here makes it again, so band3 stops, as with
// Direct3D 12
[[noreturn]] void DeviceLost(const char* error) {
  REXLOG_ERROR("gpu band3: the GPU device was lost ({}); band3 stops", error);
  std::abort();
}

// BAND3_PRESENT_DUMP=<folder>, for tests: a present now and then saved there as
// a PNG, the game's picture and the overlays as they reach the window
constexpr uint64_t kDumpEvery = 300;
const std::string& DumpFolder() {
  static const std::string folder = [] {
    const char* wanted = std::getenv("BAND3_PRESENT_DUMP");
    return std::string(wanted ? wanted : "");
  }();
  return folder;
}

// BAND3_PRESENT, for tests: "sdl" presents through SDL_gpu on Windows too, and
// "offscreen" draws every present through it into a texture and leaves the
// window alone, for a session that shows no windows (a disconnected remote
// desktop never hands Vulkan its images back)
std::string_view PresentEnv() {
  const char* wanted = std::getenv("BAND3_PRESENT");
  return wanted ? wanted : "";
}
bool Offscreen() {
  static const bool offscreen = PresentEnv() == "offscreen";
  return offscreen;
}

bool Lost(std::string_view error) {
  return error.find("DEVICE_LOST") != error.npos || error.find("DEVICE_REMOVED") != error.npos;
}

}  // namespace

bool UsePresentSdl() {
#ifdef _WIN32
  static const bool use = Offscreen() || PresentEnv() == "sdl";
  return use;
#else
  return true;
#endif
}

struct PresentSdl::Impl {
  SDL_Window* window = nullptr;
  SDL_GPUDevice* device = nullptr;
  bool video_started = false;
  // the window is the device's (Claim); present_mutex held once presents run
  bool claimed = false;
  // a Claim was posted to the UI thread
  std::atomic<bool> claim_posted{false};

  // between Begin and End (present thread)
  SDL_GPUCommandBuffer* commands = nullptr;
  SDL_GPUTexture* target = nullptr;
  uint32_t width = 0, height = 0;
  // this present's own texture (StartOwnTarget), and the window's image it
  // goes to
  SDL_GPUTexture* own = nullptr;
  SDL_GPUTexture* swapchain = nullptr;
  bool told_acquire = false, told_submit = false;

  bool imgui_ready = false;
  // shut down (Shutdown): no overlays from then on
  bool imgui_done = false;
  bool vsync = true;
  uint32_t vsync_checks = 0;

  std::mutex hook_mutex;
  PictureHook picture;
  // held from a successful Begin to its End (Idle)
  std::timed_mutex present_mutex;

  // what the present is at, for the log when it never gets past it
  std::atomic<const char*> step{"none begun"};

  // presents the GPU hasn't finished, oldest first; present_mutex held
  std::deque<std::pair<uint64_t, SDL_GPUFence*>> pending;
  uint64_t next_submission = 1;
  uint64_t completed = 0;

  // user textures band3 let go (WantDestroy), with the overlay present they
  // were first seen at
  std::unordered_map<ImTextureData*, uint64_t> dying;
  uint64_t overlay_presents = 0;

  bool DumpDue() const { return !DumpFolder().empty() && next_submission % kDumpEvery == 0; }

  // a present to save is drawn into a texture of its own, as a swap chain's
  // can't be read back; off-screen all of them are
  void StartOwnTarget() {
    if (!Offscreen() && !DumpDue()) return;
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = Format();
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = width;
    ti.height = height;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    own = SDL_CreateGPUTexture(device, &ti);
    if (own) swapchain = std::exchange(target, own);
  }

  // submits the present, saving it if it's due; the fence is the caller's
  SDL_GPUFence* SubmitOwnTarget() {
    if (swapchain) {
      SDL_GPUBlitInfo blit{};
      blit.source.texture = own;
      blit.destination.texture = swapchain;
      blit.source.w = blit.destination.w = width;
      blit.source.h = blit.destination.h = height;
      blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
      SDL_BlitGPUTexture(commands, &blit);
    }
    SDL_GPUFence* fence =
        DumpDue() ? SubmitAndSave() : SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    // SDL keeps it until the GPU is done with it
    SDL_ReleaseGPUTexture(device, own);
    own = swapchain = nullptr;
    return fence;
  }

  // waits for the present and writes `own` to the folder
  SDL_GPUFence* SubmitAndSave() {
    SDL_GPUTransferBufferCreateInfo bi{};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    bi.size = width * height * 4;
    SDL_GPUTransferBuffer* buffer = SDL_CreateGPUTransferBuffer(device, &bi);
    if (SDL_GPUCopyPass* pass = buffer ? SDL_BeginGPUCopyPass(commands) : nullptr) {
      SDL_GPUTextureRegion region{};
      region.texture = own;
      region.w = width;
      region.h = height;
      region.d = 1;
      SDL_GPUTextureTransferInfo to{};
      to.transfer_buffer = buffer;
      SDL_DownloadFromGPUTexture(pass, &region, &to);
      SDL_EndGPUCopyPass(pass);
    }
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    const void* mapped = fence && buffer && SDL_WaitForGPUFences(device, true, &fence, 1)
                             ? SDL_MapGPUTransferBuffer(device, buffer, false)
                             : nullptr;
    if (mapped) {
      std::vector<uint32_t> rgba(size_t(width) * height);
      std::memcpy(rgba.data(), mapped, rgba.size() * 4);
      SDL_UnmapGPUTransferBuffer(device, buffer);
      if (Format() == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) {
        for (uint32_t& p : rgba) p = (p & 0xFF00FF00) | (p >> 16 & 0xFF) | (p & 0xFF) << 16;
      }
      const std::string file = DumpFolder() + "/present-" + std::to_string(next_submission) + ".png";
      if (!WritePng(file, rgba, width, height))
        REXLOG_WARN("gpu band3: couldn't save {}", file);
    }
    if (buffer) SDL_ReleaseGPUTransferBuffer(device, buffer);
    return fence;
  }

  void Poll() {
    while (!pending.empty() && SDL_QueryGPUFence(device, pending.front().second)) {
      completed = pending.front().first;
      SDL_ReleaseGPUFence(device, pending.front().second);
      pending.pop_front();
    }
  }

  // SDL_ClaimWindowForGPUDevice, on the window's thread. SDL 3.4's Vulkan
  // backend answers yes for a window without a size (minimized) and yet
  // doesn't keep it, which shows as no format: false then, to claim later
  // (Begin). `failed` says SDL refused.
  bool Claim(bool& failed) {
    failed = false;
    if (claimed) return true;
    if (!SDL_ClaimWindowForGPUDevice(device, window)) {
      failed = true;
      return false;
    }
    claimed = SDL_GetGPUSwapchainTextureFormat(device, window) != SDL_GPU_TEXTUREFORMAT_INVALID;
    if (!claimed) return false;
    if (!SDL_SetGPUAllowedFramesInFlight(device, kFramesInFlight))
      REXLOG_WARN("gpu band3: couldn't set the swap chain's frames in flight ({})", SDL_GetError());
    return true;
  }

  // SDL_GetGPUSwapchainTextureFormat, or the one SDL prefers before a Claim
  SDL_GPUTextureFormat Format() const {
    return claimed ? SDL_GetGPUSwapchainTextureFormat(device, window) : SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
  }

  // ImGui's renderer, under the SDK's context (none current outside a present)
  void ShutdownImGui() {
    if (!imgui_ready) return;
    rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem);
    ImGuiContext* context = ui ? ui->GetImGuiIO().Ctx : nullptr;
    if (!context) return;
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(context);
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::SetCurrentContext(previous);
    imgui_ready = false;
    imgui_done = true;
  }

  // the ImGui context is the SDK's
  bool EnsureImGui() {
    if (imgui_ready) {
      // the window claimed since
      ImGui_ImplSDLGPU3_SetColorTargetFormat(Format());
      return true;
    }
    if (imgui_done || !ImGui::GetCurrentContext()) return false;
    ImGui_ImplSDLGPU3_InitInfo info;
    info.Device = device;
    info.ColorTargetFormat = Format();
    imgui_ready = ImGui_ImplSDLGPU3_Init(&info);
    if (!imgui_ready) {
      REXLOG_ERROR("gpu band3: Dear ImGui's SDL_gpu renderer didn't start; no overlays");
      return false;
    }
    // otherwise made in its NewFrame, which the SDK's frames don't call
    ImGui_ImplSDLGPU3_CreateDeviceObjects();
    // textures made before this renderer (the fonts) carry another's ids:
    // made again, here
    int remade = 0;
    for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
      if (texture->BackendUserData || texture->Status == ImTextureStatus_Destroyed) continue;
      texture->SetTexID(ImTextureID_Invalid);
      texture->SetStatus(ImTextureStatus_WantCreate);
      remade++;
    }
    REXLOG_INFO("gpu band3: Dear ImGui's SDL_gpu renderer up; {} texture(s) to upload again", remade);
    return true;
  }

  // gpu.vsync, looked up about once a second: off presents without waiting for
  // the vertical blank, by the mode that doesn't tear if there is one
  void FollowVsync() {
    if (vsync_checks++ % 64 != 0) return;
    bool want = true;
    if (auto setting = REX_SETTINGS().Find("gpu.vsync"); setting && *setting)
      want = (*setting)->GetText() != "false";
    if (want == vsync) return;
    vsync = want;
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (!want) {
      for (SDL_GPUPresentMode m : {SDL_GPU_PRESENTMODE_MAILBOX, SDL_GPU_PRESENTMODE_IMMEDIATE}) {
        if (!SDL_WindowSupportsGPUPresentMode(device, window, m)) continue;
        mode = m;
        break;
      }
    }
    if (!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
      REXLOG_WARN("gpu band3: couldn't turn vsync {} ({})", want ? "on" : "off", SDL_GetError());
    } else if (!want && mode == SDL_GPU_PRESENTMODE_VSYNC) {
      REXLOG_WARN("gpu band3: vsync stays on: this display can't present without it");
    } else {
      REXLOG_INFO("gpu band3: vsync {}", want ? "on" : "off");
    }
  }
};

PresentSdl::PresentSdl() : impl_(std::make_shared<Impl>()) {}
PresentSdl::~PresentSdl() = default;

void* PresentSdl::sdl_device() const { return impl_->device; }

void PresentSdl::SetPictureHook(PictureHook hook) {
  std::lock_guard lock(impl_->hook_mutex);
  impl_->picture = std::move(hook);
}

bool PresentSdl::ClientSize(uint32_t& width, uint32_t& height) const {
  int w = 0, h = 0;
  if (!impl_->window || !SDL_GetWindowSizeInPixels(impl_->window, &w, &h)) return false;
  width = uint32_t(std::max(w, 0));
  height = uint32_t(std::max(h, 0));
  return true;
}

bool PresentSdl::Minimized() const {
  return impl_->window && (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0;
}

bool PresentSdl::Idle() {
  Impl& s = *impl_;
  // a present may wait for the display, and for ever for one that has stopped
  // taking frames: SDL's wait for the window's next image has no timeout
  std::unique_lock lock(s.present_mutex, kPresentTimeout);
  if (!lock.owns_lock()) {
    REXLOG_WARN("gpu band3: present {} didn't finish in {} s ({}); not waiting for the GPU",
                s.next_submission, kPresentTimeout.count(), s.step.load());
    return false;
  }
  if (!s.device) return true;
  // SDL's own waits have no timeout
  const auto until = std::chrono::steady_clock::now() + kIdleTimeout;
  for (s.Poll(); !s.pending.empty(); s.Poll()) {
    if (std::chrono::steady_clock::now() >= until) {
      REXLOG_WARN("gpu band3: the GPU didn't finish its presents in 5 s");
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return true;
}

void PresentSdl::Shutdown() {
  Impl& s = *impl_;
  const bool idle = Idle();
  std::unique_lock lock(s.present_mutex, std::try_to_lock);
  if (!lock.owns_lock() || !s.device) return;
  s.ShutdownImGui();
  // a hung GPU's device is left, as band3 is quitting: SDL would wait for it
  if (!idle) return;
  if (s.claimed) SDL_ReleaseWindowFromGPUDevice(s.device, s.window);
  s.claimed = false;
  s.window = nullptr;
  SDL_DestroyGPUDevice(s.device);
  s.device = nullptr;
  if (s.video_started) SDL_QuitSubSystem(SDL_INIT_VIDEO);
  s.video_started = false;
}

bool PresentSdl::Create(void* window) {
  Impl& s = *impl_;
  if (!window) {
    REXLOG_ERROR("gpu band3: the window isn't SDL's, so SDL_gpu can't present to it");
    return false;
  }
  s.window = static_cast<SDL_Window*>(window);
  // SDL's video already runs (the window's); this keeps it until Shutdown
  s.video_started = SDL_InitSubSystem(SDL_INIT_VIDEO);
  s.device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC | SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
  if (!s.device) {
    REXLOG_ERROR("gpu band3: no GPU device to draw with ({}). band3 needs Vulkan and a driver for "
                 "it; --renderer=emulated uses the emulated GPU instead",
                 SDL_GetError());
    return false;
  }
  bool failed = false;
  if (!Offscreen() && !s.Claim(failed) && failed) {
    REXLOG_ERROR("gpu band3: couldn't make the swap chain ({})", SDL_GetError());
    SDL_DestroyGPUDevice(s.device);
    s.device = nullptr;
    return false;
  }
  // ImGui's renderer now, before the SDK's first overlay frame, so its fonts
  // are built for a renderer that takes textures (SetSurface runs on the UI
  // thread, before any frame)
  if (rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem)) {
    if (ImGuiContext* context = ui->GetImGuiIO().Ctx) {
      ImGuiContext* previous = ImGui::GetCurrentContext();
      ImGui::SetCurrentContext(context);
      s.EnsureImGui();
      ImGui::SetCurrentContext(previous);
    }
  }
  REXLOG_INFO("gpu band3: presenting through SDL_gpu ({}, {} video)", SDL_GetGPUDeviceDriver(s.device),
              SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "no");
  return true;
}

// SDL watches the window's size itself
void PresentSdl::Resize(uint32_t, uint32_t) {}

// present thread: the window claimed, or a Claim on its way
bool PresentSdl::Claimed() {
  Impl& s = *impl_;
  if (Offscreen()) return true;
  {
    std::lock_guard lock(s.present_mutex);
    if (s.claimed) return true;
  }
  uint32_t w = 0, h = 0;
  if (!ClientSize(w, h) || !w || !h) return false;
  rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem);
  if (!ui || s.claim_posted.exchange(true)) return false;
  ui->PostTask([weak = std::weak_ptr<Impl>(impl_)] {
    const std::shared_ptr<Impl> s = weak.lock();
    if (!s) return;
    std::lock_guard lock(s->present_mutex);
    // shut down meanwhile
    if (!s->device || !s->window) return;
    bool failed = false;
    if (s->Claim(failed)) {
      REXLOG_INFO("gpu band3: the window is up; presenting to it");
    } else if (failed) {
      REXLOG_ERROR("gpu band3: couldn't make the swap chain ({})", SDL_GetError());
      // left posted: no other try
      return;
    }
    s->claim_posted.store(false);
  });
  return false;
}

bool PresentSdl::Begin() {
  Impl& s = *impl_;
  if (!s.device || Minimized()) return false;
  if (!Claimed()) return false;
  // the last present done (kFramesInFlight), before the mutex: Idle needn't
  // wait for it
  if (!Offscreen()) SDL_WaitForGPUSwapchain(s.device, s.window);
  s.present_mutex.lock();
  if (!Offscreen()) {
    s.step = "setting vsync";
    s.FollowVsync();
  }
  s.step = "waiting for the window's next image";
  s.commands = SDL_AcquireGPUCommandBuffer(s.device);
  Uint32 w = 0, h = 0;
  bool acquired = s.commands != nullptr;
  if (acquired && Offscreen()) {
    if (!s.pending.empty()) SDL_WaitForGPUFences(s.device, true, &s.pending.back().second, 1);
    acquired = ClientSize(w, h);
  } else if (acquired) {
    acquired = SDL_WaitAndAcquireGPUSwapchainTexture(s.commands, s.window, &s.target, &w, &h);
  }
  if (!acquired && !std::exchange(s.told_acquire, true))
    REXLOG_ERROR("gpu band3: no frame to draw the window in ({})", SDL_GetError());
  if (!acquired || (!s.target && !Offscreen()) || !w || !h) {
    // hidden or without a size: nothing to present this time
    if (s.commands) SDL_SubmitGPUCommandBuffer(s.commands);
    s.commands = nullptr;
    s.target = nullptr;
    s.present_mutex.unlock();
    return false;
  }
  s.told_acquire = false;
  if (w != s.width || h != s.height) REXLOG_INFO("gpu band3: swap chain now {}x{}", w, h);
  s.width = w;
  s.height = h;
  s.StartOwnTarget();
  if (!s.target) {
    // off-screen without a texture
    SDL_SubmitGPUCommandBuffer(s.commands);
    s.commands = nullptr;
    s.present_mutex.unlock();
    return false;
  }

  s.step = "drawing the picture";
  SDL_GPUColorTargetInfo clear{};
  clear.texture = s.target;
  clear.clear_color = {0, 0, 0, 1};
  clear.load_op = SDL_GPU_LOADOP_CLEAR;
  clear.store_op = SDL_GPU_STOREOP_STORE;
  SDL_EndGPURenderPass(SDL_BeginGPURenderPass(s.commands, &clear, 1, nullptr));

  // the game's picture, under the overlays
  std::lock_guard lock(s.hook_mutex);
  if (s.picture) {
    s.Poll();
    PresentFrame frame;
    frame.sdl_commands = s.commands;
    frame.sdl_target = s.target;
    frame.width = w;
    frame.height = h;
    frame.submission_current = s.next_submission;
    frame.submission_completed = s.completed;
    s.picture(frame);
  }
  return true;
}

void PresentSdl::Overlays(ImDrawData& draw_data) {
  Impl& s = *impl_;
  if (!s.commands) return;
  s.step = "drawing the overlays";
  // under the SDK's context and the lock on its out-of-frame work, as
  // PresentD3D12::Overlays
  rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem);
  ImGuiContext* context = ui ? ui->GetImGuiIO().Ctx : nullptr;
  if (!context) return;
  std::lock_guard render_lock(band3::ui::OverlayRenderMutex());
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(context);
  if (s.EnsureImGui()) {
    // ImGui works in the window's logical size; the swap chain is its pixels
    if (draw_data.DisplaySize.x > 0 && draw_data.DisplaySize.y > 0) {
      draw_data.FramebufferScale =
          ImVec2(float(s.width) / draw_data.DisplaySize.x, float(s.height) / draw_data.DisplaySize.y);
    }
    // ImGui's core ages (UnusedFrames) only the textures it owns, and the
    // backend frees only aged ones: a user texture band3 let go
    // (sdk_compat/ui_host.cpp) ages here. SDL keeps it for frames still on
    // the GPU.
    s.overlay_presents++;
    if (draw_data.Textures) {
      for (ImTextureData* tex : *draw_data.Textures) {
        if (tex->Status != ImTextureStatus_WantDestroy) continue;
        const uint64_t since = s.dying.try_emplace(tex, s.overlay_presents).first->second;
        if (s.overlay_presents - since >= kTextureKeep) tex->UnusedFrames = std::max(tex->UnusedFrames, 1);
      }
    }
    // uploads first: SDL takes no copies inside a render pass
    ImGui_ImplSDLGPU3_PrepareDrawData(&draw_data, s.commands);
    SDL_GPUColorTargetInfo over{};
    over.texture = s.target;
    over.load_op = SDL_GPU_LOADOP_LOAD;
    over.store_op = SDL_GPU_STOREOP_STORE;
    if (SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(s.commands, &over, 1, nullptr)) {
      if (draw_data.TotalVtxCount > 0) ImGui_ImplSDLGPU3_RenderDrawData(&draw_data, s.commands, pass);
      SDL_EndGPURenderPass(pass);
    }
    // destroyed now: forgotten before the UI thread frees them (it waits
    // while this draws)
    std::erase_if(s.dying, [](const auto& e) { return e.first->Status != ImTextureStatus_WantDestroy; });
  }
  ImGui::SetCurrentContext(previous);
}

void PresentSdl::End() {
  Impl& s = *impl_;
  if (!s.commands) return;
  s.step = "submitting";
  SDL_GPUFence* fence = s.own ? s.SubmitOwnTarget() : SDL_SubmitGPUCommandBufferAndAcquireFence(s.commands);
  s.commands = nullptr;
  s.target = nullptr;
  const uint64_t submission = s.next_submission++;
  if (fence) {
    s.pending.emplace_back(submission, fence);
    s.told_submit = false;
  } else {
    const char* error = SDL_GetError();
    if (Lost(error)) DeviceLost(error);
    if (!std::exchange(s.told_submit, true)) REXLOG_ERROR("gpu band3: a present failed ({})", error);
  }
  s.present_mutex.unlock();
}

// ---------------------------------------------------------------------------

SdlPicture::~SdlPicture() {
  if (texture_) SDL_ReleaseGPUTexture(device_, texture_);
  if (buffer_) SDL_ReleaseGPUTransferBuffer(device_, buffer_);
}

void SdlPicture::Draw(const PresentFrame& frame, const ImageRect& rect, void* texture, uint32_t width,
                      uint32_t height) {
  if (!frame.sdl_commands || !texture || !width || !height || !rect.w || !rect.h) return;
  SDL_GPUBlitInfo blit{};
  blit.source.texture = static_cast<SDL_GPUTexture*>(texture);
  blit.source.w = width;
  blit.source.h = height;
  blit.destination.texture = static_cast<SDL_GPUTexture*>(frame.sdl_target);
  blit.destination.x = rect.x;
  blit.destination.y = rect.y;
  blit.destination.w = std::min(rect.w, frame.width - std::min(blit.destination.x, frame.width));
  blit.destination.h = std::min(rect.h, frame.height - std::min(blit.destination.y, frame.height));
  // Begin cleared it: the bars stay black
  blit.load_op = SDL_GPU_LOADOP_LOAD;
  // texel for texel at the rectangle's size, bilinear while a resize catches up
  const bool same = width == blit.destination.w && height == blit.destination.h;
  blit.filter = same ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
  if (blit.destination.w && blit.destination.h)
    SDL_BlitGPUTexture(static_cast<SDL_GPUCommandBuffer*>(frame.sdl_commands), &blit);
}

bool SdlPicture::Upload(const PresentFrame& frame, const uint32_t* rgba, uint32_t width, uint32_t height) {
  if (!frame.sdl_commands || !rgba || !width || !height) return false;
  if (!texture_ || !buffer_ || width_ != width || height_ != height) {
    // SDL keeps the old ones for frames still on the GPU
    if (texture_) SDL_ReleaseGPUTexture(device_, texture_);
    if (buffer_) SDL_ReleaseGPUTransferBuffer(device_, buffer_);
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = width;
    ti.height = height;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    texture_ = SDL_CreateGPUTexture(device_, &ti);
    SDL_GPUTransferBufferCreateInfo bi{};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    bi.size = width * height * 4;
    buffer_ = SDL_CreateGPUTransferBuffer(device_, &bi);
    width_ = width;
    height_ = height;
    if (!texture_ || !buffer_) {
      REXLOG_WARN("native present: no {}x{} upload texture ({})", width, height, SDL_GetError());
      return false;
    }
  }
  void* mapped = SDL_MapGPUTransferBuffer(device_, buffer_, true);
  if (!mapped) return false;
  std::memcpy(mapped, rgba, size_t(width) * height * 4);
  SDL_UnmapGPUTransferBuffer(device_, buffer_);
  SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(static_cast<SDL_GPUCommandBuffer*>(frame.sdl_commands));
  if (!pass) return false;
  SDL_GPUTextureTransferInfo source{};
  source.transfer_buffer = buffer_;
  SDL_GPUTextureRegion region{};
  region.texture = texture_;
  region.w = width;
  region.h = height;
  region.d = 1;
  SDL_UploadToGPUTexture(pass, &source, &region, true);
  SDL_EndGPUCopyPass(pass);
  return true;
}

bool SdlPicture::DrawUploaded(const PresentFrame& frame, const ImageRect& rect) {
  if (!texture_ || !buffer_) return false;
  Draw(frame, rect, texture_, width_, height_);
  return true;
}

}  // namespace band3::render
