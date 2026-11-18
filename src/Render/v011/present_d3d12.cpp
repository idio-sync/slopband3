#include "present_d3d12.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <imgui.h>

#include <rex/logging/logger.h>
#include <rex/module.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "src/ThirdParty/imgui_backends/imgui_impl_dx12.h"
#include "src/crash_trace.h"
#include "src/sdk_compat/ui_host.h"
#include "src/settings.h"

namespace band3::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT kBuffers = 3;
constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
// One present queued at a time, waited for on the CPU before a frame is
// drawn (Begin), as the SDK's v0.10 presenter did (Xenia's). With DXGI's
// default of three, Present itself blocked whenever three were queued, and
// the native renderer's submits on its own queue blocked with it (~30 ms a
// frame at the window's ~32 presents a second over Remote Desktop), paints ran
// three behind and the renderer drew one frame per paint: its pictures were
// ~46 ms old where v0.10's were ~6 ms (the 1440p bench, docs/port/rexglue-0.11.md).
constexpr UINT kSwapChainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
constexpr UINT kFrameLatency = 1;
// a present that never completes (a hung GPU, a lost display) doesn't stop
// the next frame for longer than this
constexpr DWORD kLatencyWaitMs = 1000;
// the overlays' textures: the native view (F9) makes one a frame, freed a few
// presents later (Overlays), so a burst needs room
constexpr UINT kSrvDescriptors = 1024;

// the device is gone: nothing here makes it again, so band3 stops with the
// crash trace's DRED (crash_trace.h), as v0.10's sync GPU did
[[noreturn]] void DeviceLost(HRESULT hr, const char* where) {
  REXLOG_ERROR("gpu band3: the Direct3D 12 device was lost ({:#010x}, {}); band3 stops so the crash "
               "report has the device's DRED (with dred on)",
               uint32_t(hr), where);
  std::abort();
}

bool Lost(HRESULT hr) {
  return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
         hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

}  // namespace

struct PresentD3D12::Impl {
  ComPtr<IDXGIFactory4> factory;
  ComPtr<ID3D12Device> device;
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<IDXGISwapChain3> swap_chain;
  ComPtr<ID3D12DescriptorHeap> rtv_heap;
  ComPtr<ID3D12DescriptorHeap> srv_heap;
  UINT rtv_size = 0, srv_size = 0;
  std::array<ComPtr<ID3D12Resource>, kBuffers> buffers;
  std::array<ComPtr<ID3D12CommandAllocator>, kBuffers> allocators;
  std::array<UINT64, kBuffers> fence_values{};
  ComPtr<ID3D12GraphicsCommandList> list;
  ComPtr<ID3D12Fence> fence;
  HANDLE fence_event = nullptr;
  // signalled as a queued present completes (kFrameLatency); Begin waits on it
  HANDLE latency_waitable = nullptr;
  bool warned_latency = false;
  UINT64 next_fence = 1;
  UINT frame = 0;
  HWND hwnd = nullptr;

  std::atomic<uint32_t> want_width{0}, want_height{0};
  uint32_t width = 0, height = 0;
  bool imgui_ready = false;
  // shut down (Shutdown): no overlays from then on
  bool imgui_done = false;
  bool in_present = false;
  // gpu.vsync (End)
  bool vsync = true;
  uint32_t vsync_checks = 0;

  std::mutex hook_mutex;
  PictureHook picture;
  // held from a successful Begin to its End (Idle)
  std::timed_mutex present_mutex;

  // the SRV descriptors ImGui's textures take
  std::mutex srv_mutex;
  std::vector<UINT> free_srvs;
  bool warned_srvs = false;

  // user textures band3 let go (WantDestroy), with the overlay present they
  // were first seen at (Overlays ages them)
  std::unordered_map<ImTextureData*, uint64_t> dying;
  uint64_t overlay_presents = 0;

  ~Impl() {
    if (queue) WaitIdle();
    // ImGui's renderer went in Shutdown, under the SDK's context; with no
    // context left there's nothing to shut down it with (exit frees it)
    if (fence_event) CloseHandle(fence_event);
    if (latency_waitable) CloseHandle(latency_waitable);
  }

  // ImGui's renderer, under the SDK's context (none current outside a
  // present)
  void ShutdownImGui() {
    if (!imgui_ready) return;
    rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem);
    ImGuiContext* context = ui ? ui->GetImGuiIO().Ctx : nullptr;
    if (!context) return;
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(context);
    ImGui_ImplDX12_Shutdown();
    ImGui::SetCurrentContext(previous);
    imgui_ready = false;
    imgui_done = true;
  }

  // whether the GPU reached `value` within about 5 s; the fence is checked
  // again after each wake, since a wait that timed out before leaves the event
  // set. Callers hold present_mutex (or are the destructor), so one waits at a time.
  bool WaitFor(UINT64 value) {
    for (int i = 0; i < 2 && fence->GetCompletedValue() < value; i++) {
      if (FAILED(fence->SetEventOnCompletion(value, fence_event))) break;
      WaitForSingleObject(fence_event, i == 0 ? 5000 : 0);
    }
    return fence->GetCompletedValue() >= value;
  }

  // everything submitted so far finished; present_mutex held (or the destructor)
  bool WaitIdle() {
    const UINT64 value = next_fence++;
    if (FAILED(queue->Signal(fence.Get(), value))) return false;
    return WaitFor(value);
  }

  void MakeTargets() {
    const D3D12_CPU_DESCRIPTOR_HANDLE start = rtv_heap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < kBuffers; i++) {
      swap_chain->GetBuffer(i, IID_PPV_ARGS(&buffers[i]));
      D3D12_CPU_DESCRIPTOR_HANDLE rtv{start.ptr + SIZE_T(i) * rtv_size};
      device->CreateRenderTargetView(buffers[i].Get(), nullptr, rtv);
    }
  }

  static void AllocSrv(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
                       D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
    auto* self = static_cast<Impl*>(info->UserData);
    std::lock_guard lock(self->srv_mutex);
    if (self->free_srvs.empty()) {
      if (!self->warned_srvs) {
        self->warned_srvs = true;
        REXLOG_ERROR("gpu band3: out of texture descriptors for the overlays; new ones wait for some "
                     "to be freed");
      }
      cpu->ptr = 0;
      gpu->ptr = 0;
      return;
    }
    const UINT index = self->free_srvs.back();
    self->free_srvs.pop_back();
    cpu->ptr = self->srv_heap->GetCPUDescriptorHandleForHeapStart().ptr + SIZE_T(index) * self->srv_size;
    gpu->ptr = self->srv_heap->GetGPUDescriptorHandleForHeapStart().ptr + UINT64(index) * self->srv_size;
  }

  static void FreeSrv(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    auto* self = static_cast<Impl*>(info->UserData);
    if (!cpu.ptr) return;
    std::lock_guard lock(self->srv_mutex);
    self->free_srvs.push_back(
        UINT((cpu.ptr - self->srv_heap->GetCPUDescriptorHandleForHeapStart().ptr) / self->srv_size));
  }

  // ImGui's renderer, on the first overlays (ImGui's context is the SDK's)
  bool EnsureImGui() {
    if (imgui_ready) return true;
    if (imgui_done) return false;
    if (!ImGui::GetCurrentContext()) return false;
    ImGui_ImplDX12_InitInfo info;
    info.Device = device.Get();
    info.CommandQueue = queue.Get();
    info.NumFramesInFlight = int(kBuffers);
    info.RTVFormat = kFormat;
    info.DSVFormat = DXGI_FORMAT_UNKNOWN;
    info.UserData = this;
    info.SrvDescriptorHeap = srv_heap.Get();
    info.SrvDescriptorAllocFn = &AllocSrv;
    info.SrvDescriptorFreeFn = &FreeSrv;
    // its pipeline is made in its NewFrame, which the SDK's frames don't call
    imgui_ready = ImGui_ImplDX12_Init(&info) && ImGui_ImplDX12_CreateDeviceObjects();
    if (!imgui_ready) {
      REXLOG_ERROR("gpu band3: Dear ImGui's DX12 renderer didn't start; no overlays");
      return false;
    }
    // textures made before this renderer (the fonts) carry another's ids:
    // made again, here
    int remade = 0;
    for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
      if (texture->BackendUserData || texture->Status == ImTextureStatus_Destroyed) continue;
      texture->SetTexID(ImTextureID_Invalid);
      texture->SetStatus(ImTextureStatus_WantCreate);
      remade++;
    }
    REXLOG_INFO("gpu band3: Dear ImGui's DX12 renderer up; {} texture(s) to upload again", remade);
    return imgui_ready;
  }
};

PresentD3D12::PresentD3D12() : impl_(std::make_unique<Impl>()) {}
PresentD3D12::~PresentD3D12() = default;

void* PresentD3D12::device() const { return impl_->device.Get(); }
void* PresentD3D12::queue() const { return impl_->queue.Get(); }
void* PresentD3D12::factory() const { return impl_->factory.Get(); }

void PresentD3D12::SetPictureHook(PictureHook hook) {
  std::lock_guard lock(impl_->hook_mutex);
  impl_->picture = std::move(hook);
}

bool PresentD3D12::ClientSize(uint32_t& width, uint32_t& height) const {
  RECT client{};
  if (!impl_->hwnd || !GetClientRect(impl_->hwnd, &client)) return false;
  width = uint32_t(std::max<LONG>(client.right, 0));
  height = uint32_t(std::max<LONG>(client.bottom, 0));
  return true;
}

bool PresentD3D12::Minimized() const { return impl_->hwnd && IsIconic(impl_->hwnd); }

bool PresentD3D12::Idle() {
  Impl& s = *impl_;
  // a Begin may wait up to 5 s for its buffer and 5 s more to resize
  std::unique_lock lock(s.present_mutex, std::chrono::seconds(12));
  if (!lock.owns_lock()) {
    REXLOG_WARN("gpu band3: a present didn't finish in 12 s; not waiting for the GPU");
    return false;
  }
  if (!s.queue || !s.fence) return true;
  if (s.WaitIdle()) return true;
  REXLOG_WARN("gpu band3: the GPU didn't finish its presents in 5 s");
  return false;
}

void PresentD3D12::Shutdown() {
  Idle();
  std::unique_lock lock(impl_->present_mutex, std::chrono::seconds(12));
  if (!lock.owns_lock()) return;
  impl_->ShutdownImGui();
}

bool PresentD3D12::Create(void* hwnd_ptr) {
  Impl& s = *impl_;
  s.hwnd = static_cast<HWND>(hwnd_ptr);
  if (!s.hwnd) return false;
  // DRED applies to devices made after it's on: here, before band3's, not
  // in OnInit (after SetSurface)
  if (REXCVAR_GET(dred)) band3::crash_trace::EnableDred();
  if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&s.factory))) ||
      FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&s.device)))) {
    REXLOG_ERROR("gpu band3: couldn't make a Direct3D 12 device");
    return false;
  }
  D3D12_COMMAND_QUEUE_DESC queue_desc{};
  queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  if (FAILED(s.device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&s.queue)))) return false;

  RECT client{};
  GetClientRect(s.hwnd, &client);
  s.width = std::max<LONG>(client.right, 1);
  s.height = std::max<LONG>(client.bottom, 1);
  DXGI_SWAP_CHAIN_DESC1 desc{};
  desc.Width = s.width;
  desc.Height = s.height;
  desc.Format = kFormat;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = kBuffers;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.Flags = kSwapChainFlags;
  ComPtr<IDXGISwapChain1> swap_chain1;
  if (FAILED(s.factory->CreateSwapChainForHwnd(s.queue.Get(), s.hwnd, &desc, nullptr, nullptr, &swap_chain1)) ||
      FAILED(swap_chain1.As(&s.swap_chain))) {
    REXLOG_ERROR("gpu band3: couldn't make the swap chain");
    return false;
  }
  if (FAILED(s.swap_chain->SetMaximumFrameLatency(kFrameLatency))) {
    REXLOG_WARN("gpu band3: couldn't set the swap chain's frame latency");
  }
  s.latency_waitable = s.swap_chain->GetFrameLatencyWaitableObject();
  s.factory->MakeWindowAssociation(s.hwnd, DXGI_MWA_NO_ALT_ENTER);

  D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{};
  rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  rtv_desc.NumDescriptors = kBuffers;
  D3D12_DESCRIPTOR_HEAP_DESC srv_desc{};
  srv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  srv_desc.NumDescriptors = kSrvDescriptors;
  srv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(s.device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&s.rtv_heap))) ||
      FAILED(s.device->CreateDescriptorHeap(&srv_desc, IID_PPV_ARGS(&s.srv_heap)))) {
    return false;
  }
  s.rtv_size = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  s.srv_size = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  for (UINT i = kSrvDescriptors; i > 0; i--) s.free_srvs.push_back(i - 1);
  for (auto& allocator : s.allocators) {
    if (FAILED(s.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)))) {
      return false;
    }
  }
  if (FAILED(s.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.allocators[0].Get(), nullptr,
                                         IID_PPV_ARGS(&s.list))) ||
      FAILED(s.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s.fence)))) {
    return false;
  }
  s.list->Close();
  s.fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  s.MakeTargets();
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
  REXLOG_INFO("gpu band3: presenting with its own Direct3D 12 swap chain ({}x{})", s.width, s.height);
  return true;
}

void PresentD3D12::Resize(uint32_t width, uint32_t height) {
  impl_->want_width.store(width);
  impl_->want_height.store(height);
}

bool PresentD3D12::Begin() {
  Impl& s = *impl_;
  if (!s.swap_chain) return false;
  if (IsIconic(s.hwnd)) return false;
  // the queued present done (kFrameLatency), before the mutex: Idle needn't
  // wait for it. Every Begin from here presents in End, keeping the waitable's
  // count with the presents.
  if (s.latency_waitable &&
      WaitForSingleObjectEx(s.latency_waitable, kLatencyWaitMs, TRUE) == WAIT_TIMEOUT &&
      !s.warned_latency) {
    s.warned_latency = true;
    REXLOG_WARN("gpu band3: a present didn't complete in {} ms; drawing the next anyway", kLatencyWaitMs);
  }
  // held to End: every fence signal and wait happens under it (Idle)
  s.present_mutex.lock();
  uint32_t want_w = s.want_width.exchange(0), want_h = s.want_height.exchange(0);
  // the window's own size too: a window made minimized (the harness's) is
  // restored without a resize reaching the driver
  RECT client{};
  if (GetClientRect(s.hwnd, &client) && client.right > 0 && client.bottom > 0) {
    want_w = uint32_t(client.right);
    want_h = uint32_t(client.bottom);
  }
  if (want_w && want_h && (want_w != s.width || want_h != s.height)) {
    s.WaitIdle();
    for (auto& buffer : s.buffers) buffer.Reset();
    // the creation's flags again: ResizeBuffers refuses others
    const HRESULT hr = s.swap_chain->ResizeBuffers(kBuffers, want_w, want_h, kFormat, kSwapChainFlags);
    if (Lost(hr)) DeviceLost(hr, "ResizeBuffers");
    if (SUCCEEDED(hr)) {
      s.width = want_w;
      s.height = want_h;
      REXLOG_INFO("gpu band3: swap chain now {}x{}", want_w, want_h);
    } else {
      // tried again each frame at the old size; told once for each size
      static std::pair<uint32_t, uint32_t> told{};
      if (told != std::pair<uint32_t, uint32_t>(want_w, want_h)) {
        told = {want_w, want_h};
        REXLOG_ERROR("gpu band3: couldn't resize the swap chain to {}x{} ({:#010x}); staying at {}x{}",
                     want_w, want_h, uint32_t(hr), s.width, s.height);
      }
    }
    s.MakeTargets();
  }
  s.frame = s.swap_chain->GetCurrentBackBufferIndex();
  // the buffer's last use is done
  const UINT64 wait = s.fence_values[s.frame];
  if (wait) s.WaitFor(wait);
  ID3D12CommandAllocator* allocator = s.allocators[s.frame].Get();
  allocator->Reset();
  s.list->Reset(allocator, nullptr);
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = s.buffers[s.frame].Get();
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  s.list->ResourceBarrier(1, &barrier);
  D3D12_CPU_DESCRIPTOR_HANDLE rtv{s.rtv_heap->GetCPUDescriptorHandleForHeapStart().ptr + SIZE_T(s.frame) * s.rtv_size};
  const float black[4] = {0, 0, 0, 1};
  s.list->ClearRenderTargetView(rtv, black, 0, nullptr);
  s.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  s.in_present = true;
  // the game's picture, under the overlays
  {
    std::lock_guard lock(s.hook_mutex);
    if (s.picture) {
      PresentFrame frame;
      frame.device = s.device.Get();
      frame.queue = s.queue.Get();
      frame.list = s.list.Get();
      frame.width = s.width;
      frame.height = s.height;
      frame.submission_current = s.next_fence;
      frame.submission_completed = s.fence->GetCompletedValue();
      s.picture(frame);
      // the hook may have bound its own state: the back buffer again
      s.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }
  }
  return true;
}

void PresentD3D12::Overlays(ImDrawData& draw_data) {
  Impl& s = *impl_;
  if (!s.in_present) return;
  // The SDK's ImGui context is current on the UI thread only; it built this
  // frame there and waits while the renderer draws it, so the backend (whose
  // state is the context's) runs under it here, and the context goes back
  rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem);
  ImGuiContext* context = ui ? ui->GetImGuiIO().Ctx : nullptr;
  if (!context) return;
  // the UI thread is free while this renders: its out-of-frame ImGui work
  // (band3::ui::ImGuiContextScope) waits for the render to end
  std::lock_guard render_lock(band3::ui::OverlayRenderMutex());
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(context);
  if (s.EnsureImGui()) {
    // ImGui works in the window's logical size (1024x576 at 125%); the back
    // buffer is its pixels
    if (draw_data.DisplaySize.x > 0 && draw_data.DisplaySize.y > 0) {
      draw_data.FramebufferScale =
          ImVec2(float(s.width) / draw_data.DisplaySize.x, float(s.height) / draw_data.DisplaySize.y);
    }
    // ImGui's core ages (UnusedFrames) only the textures it owns: a user
    // texture band3 let go (sdk_compat/ui_host.cpp) is old enough for the
    // backend to destroy once kBuffers presents have passed, when none in
    // flight can still read it
    s.overlay_presents++;
    if (draw_data.Textures) {
      for (ImTextureData* tex : *draw_data.Textures) {
        if (tex->Status != ImTextureStatus_WantDestroy) continue;
        const uint64_t since = s.dying.try_emplace(tex, s.overlay_presents).first->second;
        if (s.overlay_presents - since >= kBuffers) tex->UnusedFrames = std::max(tex->UnusedFrames, int(kBuffers));
      }
    }
    ID3D12DescriptorHeap* heaps[] = {s.srv_heap.Get()};
    s.list->SetDescriptorHeaps(1, heaps);
    ImGui_ImplDX12_RenderDrawData(&draw_data, s.list.Get());
    // destroyed now: forgotten before the UI thread frees them (it waits
    // while this draws)
    std::erase_if(s.dying, [](const auto& e) { return e.first->Status != ImTextureStatus_WantDestroy; });
    if (s.overlay_presents % 600 == 0) {
      size_t listed = draw_data.Textures ? size_t(draw_data.Textures->Size) : 0, free_srvs = 0;
      int by_status[8] = {};
      if (draw_data.Textures)
        for (ImTextureData* tex : *draw_data.Textures) by_status[std::clamp(int(tex->Status), 0, 7)]++;
      {
        std::lock_guard lock(s.srv_mutex);
        free_srvs = s.free_srvs.size();
      }
      REXLOG_DEBUG("gpu band3: overlay textures: {} listed (status 0..4: {} {} {} {} {}), {} dying, {} free "
                  "descriptors",
                  listed, by_status[0], by_status[1], by_status[2], by_status[3], by_status[4], s.dying.size(),
                  free_srvs);
    }
  }
  ImGui::SetCurrentContext(previous);
}

void PresentD3D12::End() {
  Impl& s = *impl_;
  if (!s.in_present) return;
  s.in_present = false;
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = s.buffers[s.frame].Get();
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  s.list->ResourceBarrier(1, &barrier);
  s.list->Close();
  ID3D12CommandList* lists[] = {s.list.Get()};
  s.queue->ExecuteCommandLists(1, lists);
  // gpu.vsync, looked up about once a second: off presents without waiting
  // for the vertical blank (the flip model still doesn't tear)
  if (s.vsync_checks++ % 64 == 0) {
    if (auto setting = REX_SETTINGS().Find("gpu.vsync"); setting && *setting)
      s.vsync = (*setting)->GetText() != "false";
  }
  const HRESULT hr = s.swap_chain->Present(s.vsync ? 1 : 0, 0);
  if (Lost(hr)) DeviceLost(hr, "Present");
  const UINT64 value = s.next_fence++;
  s.queue->Signal(s.fence.Get(), value);
  s.fence_values[s.frame] = value;
  s.present_mutex.unlock();
}

}  // namespace band3::render

#else

namespace band3::render {

struct PresentD3D12::Impl {};
PresentD3D12::PresentD3D12() = default;
PresentD3D12::~PresentD3D12() = default;
void* PresentD3D12::device() const { return nullptr; }
void* PresentD3D12::queue() const { return nullptr; }
void* PresentD3D12::factory() const { return nullptr; }
void PresentD3D12::SetPictureHook(PictureHook) {}
bool PresentD3D12::ClientSize(uint32_t&, uint32_t&) const { return false; }
bool PresentD3D12::Minimized() const { return false; }
bool PresentD3D12::Idle() { return true; }
void PresentD3D12::Shutdown() {}
bool PresentD3D12::Create(void*) { return false; }
void PresentD3D12::Resize(uint32_t, uint32_t) {}
bool PresentD3D12::Begin() { return false; }
void PresentD3D12::Overlays(ImDrawData&) {}
void PresentD3D12::End() {}

}  // namespace band3::render

#endif
