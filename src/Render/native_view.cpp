#include "src/Render/native_view.h"

#include "src/Hooks/aspect.h"
#include "src/Hooks/aspect_model.h"
#include "src/Hooks/frame_pacing.h"
#include "src/Launcher/launcher_platform.h"
#include "src/Launcher/launcher_style.h"
#include "src/Launcher/ui/theme.h"
#include "src/Groovy/crt_picture.h"
#include "src/Groovy/groovy_sender.h"
#include "src/Render/camera_cut.h"
#include "src/Render/crt_layout.h"
#include "src/Render/crt_menu_layout.h"
#include "src/Render/capture_file.h"
#include "src/Render/deferred_decode.h"
#include "src/Render/frame_compose.h"
#include "src/Render/fsr_model.h"
#include "src/Render/gpu_skip.h"
#include "src/Render/gpu_view.h"
#include "src/Render/png_writer.h"
#include "src/Render/post_model.h"
#include "src/Render/present_model.h"
#include "src/Render/renderer_switch.h"
#include "src/Render/sync_gpu/native_only.h"
#include "src/Render/vr_pose.h"
#include "src/Render/xr_present.h"
#include "src/sdk_compat/ui_host.h"
#include "src/crash_trace.h"
#include "src/perf_log.h"
#include "src/settings.h"
#include "src/stall_watch.h"
#include "src/steam_deck.h"

#include <imgui.h>
#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#include <rex/module.h>
#include <rex/ui/ui_system.h>

#include "src/Render/v011/present.h"
#include "src/Render/v011/present_sdl.h"
#include "src/Render/vblank_clock.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include "src/Render/shaders/present_shaders.gen.h"
#endif

#ifdef __linux__
#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>

// See native_view.h.

namespace band3::render {
namespace {
// `drawn`: what drew it, the last line
std::string Describe(const FrameCapture& fc, const std::string& drawn) {
    std::map<std::string, int> blends;
    uint32_t skinned = 0, verts = 0, tris = 0;
    for (const DrawItem& d : fc.draws) {
        blends["blend " + std::to_string(d.blend) + " z " + std::to_string(d.z_mode)]++;
        if (!d.bones.empty()) skinned++;
        verts += uint32_t(d.geom->verts.size());
        tris += uint32_t(d.geom->indices.size() / 3);
    }
    char buf[1024];
    std::snprintf(buf, sizeof(buf),
                  "frame %llu: %zu draws (%u skinned, %u verts, %u tris) from %u cameras\n"
                  "skipped: %u render-target, %u velocity, %u shadow, %u other pass, "
                  "%u no geometry; %u mutable\n"
                  "%u multimesh instances, %u particles; material passes after a mesh's "
                  "first %u, without a material %u; DrawFaces outside a DrawShowing %u\n"
                  "textures: %u decoded, %u other formats; cache hits geom %u tex %u\n"
                  "texture passes: %u drawn, %u carried, %u empty, %u unbalanced; render "
                  "targets sampled %u, missing %u, their pass's draws left out %u; "
                  "snapshots %u\n",
                  static_cast<unsigned long long>(fc.frame), fc.draws.size(), skinned, verts,
                  tris, fc.cams, fc.skipped_target, fc.skipped_velocity, fc.skipped_shadow,
                  fc.skipped_draw_mode, fc.skipped_no_geom,
                  fc.mutable_meshes, fc.multimesh_instances, fc.particles, fc.later_passes,
                  fc.skipped_no_mat, fc.faces_elsewhere, fc.textured,
                  fc.untextured_format, fc.geom_cached, fc.tex_cached, fc.passes_own,
                  fc.passes_carried, fc.passes_empty, fc.passes_unbalanced, fc.rt_sampled,
                  fc.rt_missing, fc.rt_filtered, fc.rt_snapshots);
    std::string s = buf;
    // even/odd rendering: a post frame's capture has the world frame's world
    if (fc.composed) {
        std::snprintf(buf, sizeof(buf), "world from game frame %llu, overlay from %llu\n",
                      static_cast<unsigned long long>(fc.world_frame),
                      static_cast<unsigned long long>(fc.game_frame));
        s += buf;
    }
    s += drawn;
    for (auto& [k, n] : blends) s += "  " + k + ": " + std::to_string(n) + "\n";
    return s;
}

std::string DescribeRaster(const RasterStats& rs) {
    char buf[200];
    std::snprintf(buf, sizeof(buf),
                  "raster: %u draws (%u texture passes), %u tris on screen, %u pixels, %.1f ms; "
                  "%u sampled a render target nothing drew\n",
                  rs.draws, rs.passes, rs.triangles, rs.pixels, rs.ms, rs.rt_missing);
    return buf;
}

// `output`: RenderFrameToOutput's stats, where ms ends at submit
std::string DescribeGpu(const GpuStats& gs, bool output) {
    const char* format =
        output ? "gpu: %u draws (%u texture passes, %u not drawn yet), %u uploads, %.1f ms to "
                 "submit, then %.1f ms waiting for the GPU; %u sampled a render target nothing "
                 "drew\n"
               : "gpu: %u draws (%u texture passes, %u not drawn yet), %u uploads, %.1f ms "
                 "(%.1f ms after submit); %u sampled a render target nothing drew\n";
    char buf[240];
    std::snprintf(buf, sizeof(buf), format, gs.draws, gs.passes, gs.skipped, gs.uploads, gs.ms,
                  gs.wait_ms, gs.rt_missing);
    return buf;
}

// native_world_ahead's decision (WorldAheadWanted) for the log: what applied,
// why, and the GPU. `waits`: the pipeline keeping it off, as it waits
// differently; null if none.
std::string DescribeWorldAhead(bool setting_on, bool auto_on, const GpuKind& gpu,
                               bool steam_deck, const char* waits) {
    const bool integrated = gpu.integrated.value_or(false);
    std::string about_gpu = !gpu.integrated ? "GPU type unknown"
                            : integrated    ? "integrated GPU"
                                            : "discrete GPU";
    if (!gpu.name.empty()) about_gpu += ": " + gpu.name;
    if (!WorldAheadWanted(setting_on, auto_on, integrated, steam_deck)) {
        return auto_on ? "off (" + about_gpu + "; native_world_ahead_auto on)"
                       : "off (native_world_ahead_auto off; " + about_gpu + ")";
    }
    if (waits) return std::string("off (") + waits + " on; " + about_gpu + ")";
    if (setting_on) return "on (native_world_ahead; " + about_gpu + ")";
    return integrated ? "on by itself (" + about_gpu + ")"
                      : "on by itself (Steam Deck; " + about_gpu + ")";
}

int64_t Nanoseconds(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

// for present_stats' publish latency; defined with the paints below
void NotePublished(std::chrono::steady_clock::time_point presented);

// The calling thread's scheduling so far, for native_present_trace: CPU time
// and time waiting to run (Linux's schedstat), context switches it gave up
// and ones it was made to, and the CPU it's on. Zeros elsewhere.
struct ThreadSched {
    int64_t cpu_ns = 0, wait_ns = 0;
    int64_t voluntary = 0, involuntary = 0;
    int cpu = -1;
};
ThreadSched ReadThreadSched() {
    ThreadSched t;
#ifdef __linux__
    thread_local int fd = open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC);
    char buf[96];
    const ssize_t n = fd >= 0 ? pread(fd, buf, sizeof(buf) - 1, 0) : -1;
    if (n > 0) {
        buf[n] = 0;
        long long cpu = 0, wait = 0;
        if (std::sscanf(buf, "%lld %lld", &cpu, &wait) == 2) {
            t.cpu_ns = cpu;
            t.wait_ns = wait;
        }
    }
    rusage ru{};
    if (getrusage(RUSAGE_THREAD, &ru) == 0) {
        t.voluntary = ru.ru_nvcsw;
        t.involuntary = ru.ru_nivcsw;
    }
    t.cpu = sched_getcpu();
#endif
    return t;
}
// the display's period while native_phase_lock steers the cap, else 0;
// defined with the paints below
int64_t PhaseLockPeriodNs();

// A native_present_trace line, kept until present_stats reads the stretch
// (TakePresentTrace) rather than logged as it happens: a line a frame and a
// paint from the worker and the UI thread delayed the frames being timed.
// Steady-clock ns. Defined with the paints below.
struct PresentTraceEntry {
    bool paint = false;
    uint64_t frame = 0;  // capture frame, or the serial a paint shows
    int kind = 0;        // FrameKind, frames only
    // frames: the game's Present, the worker taking it, submission, the GPU
    // done, published (`at`); paints: the frame's Present and the paint (`at`)
    int64_t presented = 0, taken = 0, submitted = 0, done = 0, at = 0;
    float record_ms = 0, wait_ms = 0;
    // frames: FrameCapture::Cost's capture time on the game's thread and the
    // game's frame time, and what capture copied
    float capture_ms = 0, game_ms = 0;
    uint32_t draws = 0, new_shades = 0, copied_kb = 0;
    // frames: the worker from taking the capture to submitting it (ReadThreadSched)
    float run_ms = 0, runnable_ms = 0;
    uint32_t switches = 0, preempted = 0;
    int cpu_from = -1, cpu_to = -1;
};
void AddPresentTrace(const PresentTraceEntry& e);

void AddGpu(GpuStats& sum, const GpuStats& g) {
    sum.draws += g.draws;
    sum.instanced_draws += g.instanced_draws;
    sum.instances_merged += g.instances_merged;
    sum.skipped += g.skipped;
    sum.uploads += g.uploads;
    sum.passes += g.passes;
    sum.passes_kept += g.passes_kept;
    sum.passes_repeated += g.passes_repeated;
    sum.passes_spread += g.passes_spread;
    sum.passes_hoisted += g.passes_hoisted;
    sum.rt_layers += g.rt_layers;
    sum.rt_layers_mb += g.rt_layers_mb;
    sum.rt_missing += g.rt_missing;
    sum.ms += g.ms;
    sum.wait_ms += g.wait_ms;
    sum.decode_ms += g.decode_ms;
    sum.pre_ms += g.pre_ms;
    sum.plan_ms += g.plan_ms;
    sum.upload_ms += g.upload_ms;
    sum.record_ms += g.record_ms;
    sum.submit_ms += g.submit_ms;
    sum.evict_ms += g.evict_ms;
    sum.pre_passes += g.pre_passes;
    sum.submits += g.submits;
    sum.acquires += g.acquires;
    sum.acquire_ms += g.acquire_ms;
    sum.acquire_max_ms = std::max(sum.acquire_max_ms, g.acquire_max_ms);
    sum.first_draw_ms += g.first_draw_ms;
    sum.first_draw_max_ms = std::max(sum.first_draw_max_ms, g.first_draw_max_ms);
    sum.pre_first_draw_ms += g.pre_first_draw_ms;
    sum.submit_max_ms = std::max(sum.submit_max_ms, g.submit_max_ms);
    sum.draw_slow += g.draw_slow;
    sum.draw_slow_ms += g.draw_slow_ms;
    sum.pre_draw_slow_ms += g.pre_draw_slow_ms;
    sum.uniform_slow += g.uniform_slow;
    sum.uniform_slow_ms += g.uniform_slow_ms;
    sum.pre_uniform_slow += g.pre_uniform_slow;
    sum.pre_uniform_slow_ms += g.pre_uniform_slow_ms;
    sum.pre_plan_ms += g.pre_plan_ms;
    sum.pre_walk_ms += g.pre_walk_ms;
    sum.pre_targets_ms += g.pre_targets_ms;
    sum.pre_arrays_ms += g.pre_arrays_ms;
    sum.pre_upload_ms += g.pre_upload_ms;
    sum.pre_record_ms += g.pre_record_ms;
    sum.pre_acquire_ms += g.pre_acquire_ms;
    sum.pre_submit_ms += g.pre_submit_ms;
    sum.pre_wait_ms += g.pre_wait_ms;
    sum.pre_evict_ms += g.pre_evict_ms;
    sum.pre_targets_made += g.pre_targets_made;
    sum.pre_arrays_grown += g.pre_arrays_grown;
    sum.pre_submits += g.pre_submits;
    sum.pre_arrays_mb += g.pre_arrays_mb;
    sum.plan_setup_ms += g.plan_setup_ms;
    sum.plan_walk_ms += g.plan_walk_ms;
    sum.plan_arena_ms += g.plan_arena_ms;
    sum.plan_reserve_ms += g.plan_reserve_ms;
    sum.post_plan_ms += g.post_plan_ms;
    sum.targets_made += g.targets_made;
    sum.targets_new += g.targets_new;
    sum.targets_resized += g.targets_resized;
    sum.targets_returning += g.targets_returning;
    sum.targets_ms += g.targets_ms;
    sum.premade_used += g.premade_used;
    sum.targets_premade += g.targets_premade;
    sum.premake_ms += g.premake_ms;
    sum.arrays_premade += g.arrays_premade;
    sum.arrays_premade_used += g.arrays_premade_used;
    sum.premade_unused += g.premade_unused;
    sum.shared_depths += g.shared_depths;
    sum.textures_first += g.textures_first;
    sum.samples_hw += g.samples_hw;
    sum.variant_draws += g.variant_draws;
    sum.invisible_draws += g.invisible_draws;
    sum.samples_npot += g.samples_npot;
    sum.samples_small += g.samples_small;
    sum.samples_aspect += g.samples_aspect;
    sum.samples_mode += g.samples_mode;
    sum.meshes_first += g.meshes_first;
    sum.arrays_grown += g.arrays_grown;
    sum.arrays_ms += g.arrays_ms;
    sum.arrays_mb += g.arrays_mb;
    sum.arena_new_mb += g.arena_new_mb;
    sum.reserve_grew += g.reserve_grew;
    sum.world_draws += g.world_draws;
    sum.ahead_ms += g.ahead_ms;
    sum.ahead_used += g.ahead_used;
    sum.ahead_fallback_passes += g.ahead_fallback_passes;
    sum.ahead_gated += g.ahead_gated;
    sum.pool_meshes += g.pool_meshes;
    sum.arena_moved += g.arena_moved;
    sum.arena_sent += g.arena_sent;
    sum.arena_copied += g.arena_copied;
    sum.textures_pressured += g.textures_pressured;
    sum.meshes_pressured += g.meshes_pressured;
    sum.mesh_bytes += g.mesh_bytes;
    sum.textures_sent += g.textures_sent;
    sum.texture_bytes += g.texture_bytes;
    sum.bone_bytes += g.bone_bytes;
    sum.pipelines_made += g.pipelines_made;
    sum.buffers_made += g.buffers_made;
    sum.textures_made += g.textures_made;
    sum.evicted_meshes += g.evicted_meshes;
    sum.evicted_textures += g.evicted_textures;
    sum.evicted_rts += g.evicted_rts;
    sum.rts_released += g.rts_released;
    sum.resident_meshes += g.resident_meshes;
    sum.resident_textures += g.resident_textures;
    sum.resident_rts += g.resident_rts;
    sum.meshes_by_time += g.meshes_by_time;
    sum.textures_by_time += g.textures_by_time;
    sum.texture_array_mb += g.texture_array_mb;
    sum.arena_mb += g.arena_mb;
    sum.rts_mb += g.rts_mb;
    // only frames with gpu_timed have these
    for (int p = 0; p < gpu_timing::kParts; p++) sum.gpu_ms[p] += g.gpu_ms[p];
    sum.gpu_total_ms += g.gpu_total_ms;
    sum.gpu_marks_dropped += g.gpu_marks_dropped;
    sum.gpu_bad_spans += g.gpu_bad_spans;
}

// per-field max of plan_ms and its parts
void MostPlan(GpuStats& most, const GpuStats& g) {
    most.plan_ms = std::max(most.plan_ms, g.plan_ms);
    most.plan_setup_ms = std::max(most.plan_setup_ms, g.plan_setup_ms);
    most.plan_walk_ms = std::max(most.plan_walk_ms, g.plan_walk_ms);
    most.targets_ms = std::max(most.targets_ms, g.targets_ms);
    most.arrays_ms = std::max(most.arrays_ms, g.arrays_ms);
    most.plan_arena_ms = std::max(most.plan_arena_ms, g.plan_arena_ms);
    most.plan_reserve_ms = std::max(most.plan_reserve_ms, g.plan_reserve_ms);
    most.post_plan_ms = std::max(most.post_plan_ms, g.post_plan_ms);
}

void AddCost(FrameCapture::Cost& sum, const FrameCapture::Cost& c) {
    for (int i = 0; i < FrameCapture::Cost::kHooks; i++) sum.hook_ns[i] += c.hook_ns[i];
    sum.draws += c.draws;
    sum.new_shades += c.new_shades;
    sum.allocs += c.allocs;
    sum.bones += c.bones;
    sum.geom_copy_bytes += c.geom_copy_bytes;
    sum.tex_copy_bytes += c.tex_copy_bytes;
    sum.tex_decode_bytes += c.tex_decode_bytes;
    sum.game_ns += c.game_ns;
}

// native_slow_frame_ms's world passes before the frame (pre_ms), for
// DescribeSlow; "" without any
std::string DescribePre(const GpuStats& gs) {
    if (!gs.pre_passes) return "";
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "; pre: plan %.1f (walk %.1f: %u targets made in %.1f ms, %u texture arrays "
                  "grown in %.1f ms, %.1f MB), upload %.1f, record %.1f (%.1f of it acquiring, "
                  "%.1f first draws, %.1f later slow draws, %.1f in %u slow uniform pushes "
                  "and binds), submit %.1f (%u command buffers), waiting for the GPU %.1f, "
                  "evict %.1f ms",
                  gs.pre_plan_ms, gs.pre_walk_ms, gs.pre_targets_made, gs.pre_targets_ms,
                  gs.pre_arrays_grown, gs.pre_arrays_ms, gs.pre_arrays_mb, gs.pre_upload_ms,
                  gs.pre_record_ms, gs.pre_acquire_ms, gs.pre_first_draw_ms, gs.pre_draw_slow_ms,
                  gs.pre_uniform_slow_ms, gs.pre_uniform_slow, gs.pre_submit_ms, gs.pre_submits,
                  gs.pre_wait_ms, gs.pre_evict_ms);
    return buf;
}

// native_slow_frame_ms's plan parts and camera, for DescribeSlow
std::string DescribePlan(const GpuStats& gs, const CameraCuts::Step& cam) {
    std::string grew;
    auto grown = [&](const char* name, const uint32_t (&kb)[2]) {
        if (kb[0] == kb[1]) return;
        char b[64];
        std::snprintf(b, sizeof(b), "%s%s %u->%u KB", grew.empty() ? "" : ", ", name, kb[0], kb[1]);
        grew += b;
    };
    grown("pool vertices", gs.pool_verts_kb);
    grown("pool indices", gs.pool_indices_kb);
    grown("bones", gs.bones_kb);
    if (grew.empty()) grew = "nothing grew";
    char arena[128] = "";
    if (gs.arena_rebuilt)
        std::snprintf(arena, sizeof(arena),
                      " (rebuilt, %.1f MB, %u meshes kept copied on the GPU, %u let go for room)",
                      gs.arena_new_mb, gs.arena_copied, gs.meshes_pressured);
    char buf[720];
    std::snprintf(buf, sizeof(buf),
                  "; plan: setup %.1f, walk %.1f (%u targets made in %.1f ms, %u made ahead, "
                  "%u returning, %u resized; %u textures and %u meshes drawn for the first "
                  "time; %u texture arrays grown in %.1f ms, %.1f MB), arena %.1f%s, reserve "
                  "%.1f (%s) ms; record's post plan %.1f ms",
                  gs.plan_setup_ms, gs.plan_walk_ms, gs.targets_made, gs.targets_ms,
                  gs.premade_used, gs.targets_returning, gs.targets_resized, gs.textures_first,
                  gs.meshes_first, gs.arrays_grown,
                  gs.arrays_ms, gs.arrays_mb, gs.plan_arena_ms, arena, gs.plan_reserve_ms,
                  grew.c_str(), gs.post_plan_ms);
    std::string s = buf;
    if (gs.targets_premade || gs.premade_unused || gs.arrays_premade || gs.arrays_premade_used) {
        std::snprintf(buf, sizeof(buf),
                      "; made ahead: %u targets and %u texture arrays since the frame before, "
                      "in %.1f ms; %u arrays made ahead given their first texture; %u "
                      "targets unused, %u shared depths",
                      gs.targets_premade, gs.arrays_premade, gs.premake_ms,
                      gs.arrays_premade_used, gs.premade_unused, gs.shared_depths);
        s += buf;
    }
    if (!cam.world_frame) {
        s += "; camera: none in its world";
    } else if (!cam.new_world) {
        std::snprintf(buf, sizeof(buf), "; camera: game frame %llu's world, drawn before",
                      static_cast<unsigned long long>(cam.world_frame));
        s += buf;
    } else if (cam.jump >= 0 || cam.turn >= 0) {
        // -1 for whichever can't be told
        std::snprintf(buf, sizeof(buf),
                      "; camera: moved %.2f of the screen and turned %.1f degrees in %llu game "
                      "frames%s",
                      cam.jump, cam.turn, static_cast<unsigned long long>(cam.gap),
                      cam.cut ? ", a cut" : "");
        s += buf;
    } else {
        std::snprintf(buf, sizeof(buf), "; camera: not compared (%llu game frames since the last)",
                      static_cast<unsigned long long>(cam.gap));
        s += buf;
    }
    if (cam.vel_valid) {
        std::snprintf(buf, sizeof(buf), ", vel_frame %u%s", cam.vel_frame,
                      cam.confirmed ? " (reset, confirming the cut)"
                      : cam.vel_reset ? " (reset)"
                                      : "");
        s += buf;
    }
    if (cam.since_cut >= 0) {
        std::snprintf(buf, sizeof(buf), "; %lld game frames since the last cut",
                      static_cast<long long>(cam.since_cut));
        s += buf;
    } else {
        s += "; no cut seen yet";
    }
    return s;
}

// native_gpu_timestamps parts for DescribeSlow, largest first, under 0.05 ms
// left out; "" without timings
std::string DescribeGpuTimes(const GpuStats& gs) {
    if (!gs.gpu_timed) return "";
    int order[gpu_timing::kParts];
    for (int p = 0; p < gpu_timing::kParts; p++) order[p] = p;
    std::stable_sort(std::begin(order), std::end(order),
                     [&](int a, int b) { return gs.gpu_ms[a] > gs.gpu_ms[b]; });
    char buf[96];
    std::snprintf(buf, sizeof(buf), "; GPU %.1f ms busy:", gs.gpu_total_ms);
    std::string s = buf;
    bool first = true;
    for (int p : order) {
        if (gs.gpu_ms[p] < 0.05) break;
        std::snprintf(buf, sizeof(buf), "%s %s %.1f", first ? "" : ",",
                      gpu_timing::PartName(uint8_t(p)), gs.gpu_ms[p]);
        s += buf;
        first = false;
    }
    if (gs.gpu_marks_dropped || gs.gpu_bad_spans) {
        std::snprintf(buf, sizeof(buf), " (%u timestamps dropped, %u spans left out)",
                      gs.gpu_marks_dropped, gs.gpu_bad_spans);
        s += buf;
    }
    return s;
}

// native_slow_frame_ms's line; `skipped`: captures never drawn before it
std::string DescribeSlow(const FrameCapture& fc, const GpuStats& gs, uint64_t skipped,
                         const CameraCuts::Step& cam) {
    uint64_t hooks_ns = 0;
    for (uint64_t ns : fc.cost.hook_ns) hooks_ns += ns;
    const FrameKind kind = KindOf(fc);
    char world[64] = "";
    if (fc.composed)
        std::snprintf(world, sizeof(world), ", world from game frame %llu",
                      static_cast<unsigned long long>(fc.world_frame));
    char buf[2048];
    std::snprintf(
        buf, sizeof(buf),
        "native renderer: slow frame %llu (game frame %llu, %s, proc_cmds %u%s): %.1f ms, "
        "%.1f of it waiting for the GPU; decode %.1f, pre %.1f (%u passes), plan %.1f, upload "
        "%.1f, record %.1f (%.1f of it acquiring %u command buffers, the slowest %.1f; %.1f in "
        "their first draws, the slowest %.1f; %.1f in %u later slow draws; %.1f in %u slow "
        "uniform pushes and binds), submit %.1f (%u command buffers, the slowest %.1f), evict "
        "%.1f ms; %u draws (%u of the world%s), %u texture passes; "
        "sent %u meshes into the pool and %u into the arena (%.2f MB), %u textures (%.2f MB), "
        "%u KB of bones; moved %u meshes to the arena%s; made %u pipelines, %u buffers, %u "
        "textures; let go of %u meshes, %u textures, %u targets' pictures after, and released "
        "%u targets (%.1f MB of targets kept); kept %u meshes and %u textures by the clock, "
        "let %u textures go for room; its capture cost the game's thread %.2f ms "
        "(%u draws, %u new shades, %u allocations, %u bones, %llu KB of geometry and %llu KB "
        "of textures copied to decode later, %llu KB of textures decoded) in a %.1f ms game "
        "frame; %llu captures skipped before it",
        static_cast<unsigned long long>(fc.frame), static_cast<unsigned long long>(fc.game_frame),
        FrameKindName(kind), fc.proc_cmds, world, gs.ms, gs.wait_ms, gs.decode_ms, gs.pre_ms,
        gs.pre_passes,
        gs.plan_ms, gs.upload_ms, gs.record_ms, gs.acquire_ms, gs.acquires, gs.acquire_max_ms,
        gs.first_draw_ms, gs.first_draw_max_ms, gs.draw_slow_ms, gs.draw_slow, gs.uniform_slow_ms,
        gs.uniform_slow,
        gs.submit_ms, gs.submits, gs.submit_max_ms, gs.evict_ms, gs.draws,
        gs.world_draws, gs.shows_kept ? ", the kept post buffer shown" : "", gs.passes,
        gs.pool_meshes, gs.arena_sent, gs.mesh_bytes / 1048576.0, gs.textures_sent,
        gs.texture_bytes / 1048576.0, uint32_t(gs.bone_bytes >> 10), gs.arena_moved,
        gs.arena_rebuilt ? " (rebuilt it)" : "", gs.pipelines_made, gs.buffers_made,
        gs.textures_made, gs.evicted_meshes, gs.evicted_textures, gs.evicted_rts,
        gs.rts_released, gs.rts_mb, gs.meshes_by_time, gs.textures_by_time,
        gs.textures_pressured, hooks_ns / 1e6, fc.cost.draws, fc.cost.new_shades,
        fc.cost.allocs, fc.cost.bones,
        static_cast<unsigned long long>(fc.cost.geom_copy_bytes >> 10),
        static_cast<unsigned long long>(fc.cost.tex_copy_bytes >> 10),
        static_cast<unsigned long long>(fc.cost.tex_decode_bytes >> 10), fc.cost.game_ns / 1e6,
        static_cast<unsigned long long>(skipped));
    return buf + DescribePre(gs) + DescribePlan(gs, cam) + DescribeGpuTimes(gs);
}

// ---------------------------------------------------------------------------
// the worker that rasterizes the newest capture

// native_max_height: taller pictures are drawn at it, keeping aspect, and the
// presenter scales up (present.hlsl filters)
void CapHeight(RasterOptions& o) {
    const int32_t max_h = REXCVAR_GET(native_max_height);
    if (max_h <= 0 || o.height <= uint32_t(max_h)) return;
    o.width = std::max<uint32_t>(
        1, uint32_t((uint64_t(o.width) * uint32_t(max_h) + o.height / 2) / o.height));
    o.height = uint32_t(max_h);
}

// A 4:3 window's picture drawn at 16:9 on the CPU (or by RenderFrame), which
// isn't laid out: `w.src` of it scaled to the window's size, nearest pixels,
// as the GPU's output would be
void CutToWindow(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height,
                 const GpuRenderer::WindowRequest& w) {
    if (!width || !height || rgba.size() < size_t(width) * height || !w.width || !w.height) return;
    std::vector<uint32_t> out(size_t(w.width) * w.height);
    for (uint32_t y = 0; y < w.height; y++) {
        const double v = w.src[1] + (w.src[3] - w.src[1]) * (y + 0.5) / w.height;
        const uint32_t sy = std::min(height - 1, uint32_t(v * height));
        for (uint32_t x = 0; x < w.width; x++) {
            const double u = w.src[0] + (w.src[2] - w.src[0]) * (x + 0.5) / w.width;
            const uint32_t sx = std::min(width - 1, uint32_t(u * width));
            out[size_t(y) * w.width + x] = rgba[size_t(sy) * width + sx];
        }
    }
    rgba.swap(out);
    width = w.width;
    height = w.height;
}

// native_fsr: a picture CapHeight (or native_view_render_scale) made smaller
// than the window, `window_w` x `window_h`, is scaled up to it with FSR 1 in
// gpu_view.cpp rather than by the presenter. Only upward: a supersampled
// picture the window's size or larger is left to the presenter.
void UpscaleTo(RasterOptions& o, uint32_t window_w, uint32_t window_h) {
    o.upscale_width = o.upscale_height = 0;
    if (!REXCVAR_GET(native_fsr) || !fsr::Upscales(o.width, o.height, window_w, window_h))
        return;
    o.upscale_width = window_w;
    o.upscale_height = window_h;
    o.fsr_sharpness = fsr::SharpnessStops(REXCVAR_GET(native_fsr_sharpness));
}

// native_view_render_scale (debug): the picture drawn at that times its size,
// after CapHeight, which the presenter scales to the window (present.hlsl,
// bilinear, so a smaller picture is aliased), to measure the GPU at sizes the
// window can't reach. native_supersampling multiplies it: 2x down to the
// window is each window pixel's 2x2 average (one bilinear tap between four
// texels), 1.5x a bilinear tap of a 1.5x grid. Screen-sized passes follow
// (ScaleForPicture). Read each frame: a change remakes the targets and
// outputs as a resize does.
void ScaleRender(RasterOptions& o) {
    const int32_t ss = REXCVAR_GET(native_supersampling);
    const double s = REXCVAR_GET(native_view_render_scale) *
                     (ss == 150 ? 1.5 : ss == 200 ? 2.0 : 1.0);
    if (s == 1.0) return;
    // Direct3D 12's largest 2D texture
    constexpr double kMaxSide = 16384;
    auto scaled = [&](uint32_t v) {
        return uint32_t(std::clamp(std::lround(double(v) * s), 1L, long(kMaxSide)));
    };
    o.width = scaled(o.width);
    o.height = scaled(o.height);
}

// The CRT output's pictures (GpuRenderer::RequestCrt) read back as soon as the
// GPU finishes each, on a thread of its own: the worker sleeps between
// frames, and a picture found a frame late would miss the CRT's field it was
// drawn for. Polls the CRT slot's fence every kPoll (never waits on it), and
// gives a picture up after kGiveUp, as WaitFlight holds the worker, rather
// than wait on a GPU that may have hung. It ends by itself when the CRT
// output goes quiet for a second.
class CrtReadback {
 public:
    static CrtReadback& Get() {
        static CrtReadback r;
        return r;
    }
    // the last frame's RenderFrameToOutput submitted a CRT picture
    void Submitted() {
        std::lock_guard lock(mutex_);
        if (stop_) return;
        submitted_++;
        since_ = std::chrono::steady_clock::now();
        if (!running_) {
            if (thread_.joinable()) thread_.join();
            running_ = true;
            thread_ = std::thread([this] { Run(); });
        }
        wake_.notify_one();
    }
    void Stop() {
        std::thread t;
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
            t = std::move(thread_);
        }
        wake_.notify_all();
        if (t.joinable()) t.join();
    }

 private:
    static constexpr std::chrono::microseconds kPoll{250};
    static constexpr std::chrono::milliseconds kGiveUp{2000};
    static constexpr std::chrono::seconds kQuiet{1};

    void Run() {
        std::vector<uint32_t> rgba;
        uint64_t read = 0;
        std::unique_lock lock(mutex_);
        while (!stop_) {
            if (read == submitted_) {
                if (!wake_.wait_for(lock, kQuiet, [&] { return stop_ || read != submitted_; }))
                    break;
                continue;
            }
            const uint64_t taking = submitted_;
            const auto since = since_;
            lock.unlock();
            GpuRenderer& gpu = GpuRenderer::Get();
            bool done = false;
            if (gpu.OutputDone(GpuRenderer::CrtSlot())) {
                uint32_t w = 0, h = 0;
                if (gpu.ReadOutputBack(GpuRenderer::CrtSlot(), rgba, w, h) &&
                    w == groovy::kCrtWidth &&
                    (h == groovy::kCrtHeight || h == groovy::kCrtHeightPal))
                    groovy::SubmitCrtPicture(
                        rgba, Nanoseconds(std::chrono::steady_clock::now()));
                done = true;
            } else if (std::chrono::steady_clock::now() - since > kGiveUp) {
                if (!gave_up_logged_) {
                    gave_up_logged_ = true;
                    REXLOG_WARN("CRT output: the GPU hasn't finished a CRT picture in 2 s; "
                                "leaving it");
                }
                done = true;
            } else {
                pacing::SleepFor(std::chrono::nanoseconds(kPoll).count());
            }
            lock.lock();
            // a newer one submitted meanwhile is polled for next
            if (done) read = taking;
        }
        running_ = false;
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    bool running_ = false, stop_ = false, gave_up_logged_ = false;
    uint64_t submitted_ = 0;
    std::chrono::steady_clock::time_point since_{};
};

// the kind of screen up, as SetScreenForVr heard it, for the CRT's layout
std::atomic<crt::MenuScreen> g_menu_screen{crt::MenuScreen::kFit};

// A frame laid out for 4:3: in songs its HUD and tracks rearranged
// (crt_layout.h), the pieces held through the song, and in menus their pieces
// (crt_menu_layout.h). The CRT output's crt_aspect relayout has one (CrtFrames)
// and a 4:3 window another (WindowFrames). Worker thread.
class Relayout {
 public:
    // true if `cap` was laid out (vp() and whole() have it); a 16:9 frame's
    // only. `safe_area`: the share of the picture a song's pieces keep within.
    bool Lay(const FrameCapture& cap, const RasterOptions& o, bool song, crt::MenuScreen menu,
             float safe_area) {
        bool relaid = false;
        tracks_ = {};
        const double aspect = o.height ? double(o.width) / double(o.height) : 0;
        const bool relayout = std::abs(aspect - 16.0 / 9.0) < 0.02;
        if (relayout && !song) {
            crt::ApplyMenuLayout(cap, menu, vp_, whole_);
            relaid = true;
        } else if (relayout) {
            const double now_s =
                std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
                    .count();
            const vr::TrackCams tracks = vr::TrackCamerasOf(cap);
            const RasterOptions ho = crt::HudOptionsFor(cap, tracks);
            vr::HudPieces pieces = hud_hold_.Hold(vr::HudPiecesOf(cap, ho), now_s);
            // a frame that doesn't split (the pause menu, a dialog, a fade)
            // keeps the song's layout, what's over it the rest
            if (pieces.split) {
                split_ = pieces;
            } else if (split_.split) {
                const vr::PictureRect rest = pieces.rect[int(vr::HudPiece::kRest)];
                pieces = split_;
                pieces.rect[int(vr::HudPiece::kRest)] = rest;
            }
            const vr::PictureRect track_rect = track_hold_.Hold(crt::TracksRect(tracks), now_s);
            const crt::RelayoutPlan plan = crt::PlanRelayout(track_rect, pieces, safe_area);
            if (plan.ready) {
                crt::ApplyRelayout(cap, ho, plan, vp_, whole_);
                tracks_ = plan.tracks;
                relaid = true;
            }
        }
        if (!song) Forget();
        return relaid;
    }
    // what's held through a song
    void Forget() {
        hud_hold_.Reset();
        track_hold_.Reset();
        split_ = {};
    }
    const std::vector<Mat4>& vp() const { return vp_; }
    const std::vector<uint8_t>& whole() const { return whole_; }
    // how the last frame laid out moved a song's tracks (none: k 1)
    const crt::GroupMove& tracks() const { return tracks_; }

 private:
    crt::GroupMove tracks_;
    vr::HudPieceHold hud_hold_;
    crt::CrtLayoutHold track_hold_;
    vr::HudPieces split_;  // the song's pieces, as last split
    std::vector<Mat4> vp_;
    std::vector<uint8_t> whole_;
};

// The CRT output's request for a frame (GpuRenderer::RequestCrt): where its
// picture goes in the CRT's, laid out for 4:3 with crt_aspect relayout.
// Worker thread.
class CrtFrames {
 public:
    // false: no CRT picture for this frame
    bool Prepare(const FrameCapture& cap, const RasterOptions& o, const groovy::CrtWanted& want,
                 bool song, crt::MenuScreen menu, GpuRenderer::CrtRequest& out) {
        if (!want.on) return false;
        bool relaid = false;
        if (want.aspect == groovy::CrtAspect::kRelayout)
            relaid = layout_.Lay(cap, o, song, menu, float(want.safe_area) / 100.0f);
        else
            layout_.Forget();
        const groovy::CrtPlacement p =
            groovy::PlaceCrtPicture(want.aspect, want.geometry, o.width, o.height, want.height,
                                    song ? 4.0 / 3.0 : crt::MenuShape(menu));
        out.height = want.height;
        for (int k = 0; k < 4; k++) out.src[k] = p.src[k];
        out.dst[0] = p.dst.x;
        out.dst[1] = p.dst.y;
        out.dst[2] = p.dst.w;
        out.dst[3] = p.dst.h;
        out.relayout = relaid ? &layout_.vp() : nullptr;
        out.whole = relaid ? &layout_.whole() : nullptr;
        return true;
    }

 private:
    Relayout layout_;
};

// WindowTracksMove's: how the 4:3 window's last frame moved a song's tracks
std::mutex g_window_tracks_mutex;
crt::GroupMove g_window_tracks;

void PublishWindowTracks(const crt::GroupMove& move) {
    std::lock_guard lock(g_window_tracks_mutex);
    g_window_tracks = move;
}

// A 4:3 window's request for a frame (GpuRenderer::WindowRequest, its size
// set): the frame, drawn at 16:9, laid out as the CRT's is, and the slice of it
// the window shows: the middle at the window's shape, or for the title a wider
// one (crt_menu_layout.h's MenuShape) squeezed in. Worker thread.
class WindowFrames {
 public:
    // the share of the picture a song's pieces keep within: the CRT's
    // default, as the menus' layouts are made for it
    static constexpr float kSafeArea = 0.9f;

    void Prepare(const FrameCapture& cap, const RasterOptions& o, bool song, crt::MenuScreen menu,
                 GpuRenderer::WindowRequest& out) {
        const bool relaid = layout_.Lay(cap, o, song, menu, kSafeArea);
        out.relayout = relaid ? &layout_.vp() : nullptr;
        out.whole = relaid ? &layout_.whole() : nullptr;
        PublishWindowTracks(relaid ? layout_.tracks() : crt::GroupMove{});
        const float u = crt::WindowSlice(o.width, o.height, out.width, out.height,
                                         song ? 4.0 / 3.0 : crt::MenuShape(menu));
        out.src[0] = 0.5f - u / 2;
        out.src[1] = 0.0f;
        out.src[2] = 0.5f + u / 2;
        out.src[3] = 1.0f;
    }
    void Forget() {
        layout_.Forget();
        PublishWindowTracks({});
    }

 private:
    Relayout layout_;
};

class Renderer {
 public:
    static Renderer& Get() {
        static Renderer r;
        return r;
    }

    void AddUser() {
        std::lock_guard lock(mutex_);
        if (users_++ == 0) {
            AcquireCapture();
            stop_ = false;
            thread_ = std::thread([this] { Run(); });
        }
    }

    void RemoveUser() {
        std::thread t;
        {
            std::lock_guard lock(mutex_);
            if (users_ == 0 || --users_ > 0) return;
            ReleaseCapture();
            stop_ = true;
            t = std::move(thread_);
        }
        WakeCaptureWaiters();
        paint_cv_.notify_all();
        if (t.joinable()) t.join();
    }

    void SetOptions(const RasterOptions& o) {
        {
            std::lock_guard lock(mutex_);
            options_ = o;
            options_changed_ = true;
        }
        WakeCaptureWaiters();
    }

    // the GPU when the device is there, else the CPU
    void SetGpu(bool gpu) {
        {
            std::lock_guard lock(mutex_);
            if (gpu_ == gpu) return;
            options_changed_ = true;
            gpu_ = gpu;
        }
        WakeCaptureWaiters();
    }

    void SetDumpPath(std::string path) {
        std::lock_guard lock(mutex_);
        dump_path_ = std::move(path);
    }

    // F9's window needs RGBA, which zero-copy frames otherwise never have
    void SetDialogOpen(bool open) {
        std::lock_guard lock(mutex_);
        dialog_open_ = open;
    }

    // While presenting, its size overrides the window's and live view's, and
    // zero-copy frames go into slots_ rather than RGBA. Each start shows only
    // captures published from then on (PresentSlots::Start).
    void StartPresent(uint32_t width, uint32_t height, bool zero_copy) {
        {
            std::lock_guard lock(mutex_);
            if (present_) return;
            present_ = true;
            present_w_ = width;
            present_h_ = height;
            present_zero_copy_ = zero_copy;
            slots_.Start(Nanoseconds(std::chrono::steady_clock::now()));
            options_changed_ = true;
        }
        AddUser();
        WakeCaptureWaiters();
    }
    void StopPresent() {
        {
            std::lock_guard lock(mutex_);
            if (!present_) return;
            present_ = false;
            slots_.Forget();
            settle_ = nullptr;
            options_changed_ = true;
        }
        WakeCaptureWaiters();
        paint_cv_.notify_all();
        RemoveUser();
    }
    bool Presenting() {
        std::lock_guard lock(mutex_);
        return present_;
    }
    bool PresentDrawSize(uint32_t& width, uint32_t& height) {
        std::lock_guard lock(mutex_);
        if (!present_) return false;
        RasterOptions o;
        o.width = present_w_;
        o.height = present_h_;
        CapHeight(o);
        ScaleRender(o);
        width = o.width;
        height = o.height;
        return true;
    }
    void SetPresentSize(uint32_t width, uint32_t height) {
        {
            std::lock_guard lock(mutex_);
            if (width == present_w_ && height == present_h_) return;
            present_w_ = width;
            present_h_ = height;
            options_changed_ = true;
        }
        WakeCaptureWaiters();
    }
    void SetPresentZeroCopy(bool zero_copy) {
        {
            std::lock_guard lock(mutex_);
            if (present_zero_copy_ == zero_copy) return;
            options_changed_ = true;
            present_zero_copy_ = zero_copy;
        }
        WakeCaptureWaiters();
    }
    // D3D12: tells the worker, once paints have stopped (minimized) and none
    // pass on a completed index, whether the GPU finished every paint so far
    void SetSettle(std::function<bool()> settle) {
        std::lock_guard lock(mutex_);
        settle_ = std::move(settle);
    }
    // Renderer native, minimized: draw nothing but screenshots, keep outputs.
    // Restored: keep showing the last frame (not a new stretch, which would
    // show black) until one from a newer capture (PresentSlots::Resume),
    // which must be a whole picture since the kept post buffer is stale.
    void SetPaused(bool paused) {
        const uint64_t frame = LatestCaptureFrame();
        const int64_t now = Nanoseconds(std::chrono::steady_clock::now());
        double last_ms = 0;
        uint64_t last_captures = 0;
        {
            std::lock_guard lock(mutex_);
            if (paused) {
                if (!pause_.Pause(now, frame)) return;
            } else {
                if (!pause_.Resume(now, frame)) return;
                if (present_) slots_.Resume(now);
                resumes_++;
                // captures meanwhile don't count as skipped_busy
                live_last_ = std::max(live_last_, frame);
                options_changed_ = true;
                last_ms = pause_.LastMs();
                last_captures = pause_.LastCaptures();
            }
        }
        if (paused) {
            REXLOG_INFO("native renderer: the window is minimized; drawing nothing until it's "
                        "restored");
        } else {
            REXLOG_INFO("native renderer: the window is restored; drawing again, after {:.0f} ms "
                        "paused and {} captures not drawn",
                        last_ms, last_captures);
        }
        WakeCaptureWaiters();
        paint_cv_.notify_all();
    }
    // called on the worker per frame published for the window; null to stop
    void SetPublished(std::function<void()> published) {
        std::lock_guard lock(mutex_);
        published_ = published ? std::make_shared<const std::function<void()>>(std::move(published))
                               : nullptr;
    }
    // For paint `submission` (GPU done through `completed`): the newest output,
    // marked sampled by it, with its serial and Present time; false before
    // the first
    bool ShowNewest(uint64_t submission, uint64_t completed, int& slot, GpuOutput& out,
                    uint64_t& serial, std::chrono::steady_clock::time_point& presented) {
        {
            std::lock_guard lock(mutex_);
            slots_.Completed(completed);
            if (live_measuring_ && submission > completed) {
                const uint64_t lag = submission - completed;
                live_.paint_lag_max =
                    std::max(live_.paint_lag_max, uint32_t(std::min<uint64_t>(lag, 1000)));
                if (lag >= 3) live_.paints_lag3++;
            }
            last_paint_ = std::chrono::steady_clock::now();
            paints_++;
            slot = slots_.Newest();
            if (slot >= 0) {
                slots_.Shown(slot, submission);
                out = outputs_[slot];
                serial = slot_serial_[slot];
                presented = slot_presented_[slot];
            }
        }
        // the worker may be waiting for a free slot (AcquireSlot)
        paint_cv_.notify_all();
        return slot >= 0;
    }
    // A screenshot: the next frame is read back for Take, on the zero-copy
    // path before publishing so SDL never copies an output the SDK's queue
    // may be sampling. Returns the serial for Take.
    uint64_t RequestImage() {
        uint64_t serial;
        {
            std::lock_guard lock(mutex_);
            image_wanted_ = true;
            // redraw even without a new game frame (paused)
            options_changed_ = true;
            serial = image_serial_;
        }
        WakeCaptureWaiters();
        // a paused worker waits on this instead
        paint_cv_.notify_all();
        return serial;
    }

    // restarts live stats from the next capture, kept while `measure`
    void ResetLiveStats(bool measure) {
        const uint64_t frame = LatestCaptureFrame();
        std::lock_guard lock(mutex_);
        live_measuring_ = measure;
        live_ = LiveViewStats{};
        live_base_ = live_last_ = frame;
        live_last_kind_ = -1;
        live_drew_gpu_.reset();
        pause_.Restart(Nanoseconds(std::chrono::steady_clock::now()), live_base_);
    }

    LiveViewStats LiveStats() {
        // number only; decoding is the worker's
        const uint64_t frame = LatestCaptureFrame();
        std::lock_guard lock(mutex_);
        LiveViewStats s = live_;
        s.gpu = live_drew_gpu_.value_or(gpu_);
        s.width = present_ ? present_w_ : options_.width;
        s.height = present_ ? present_h_ : options_.height;
        // presenting, the size native_view_render_scale draws it at
        if (present_) {
            RasterOptions drawn;
            drawn.width = s.width;
            drawn.height = s.height;
            ScaleRender(drawn);
            s.width = drawn.width;
            s.height = drawn.height;
        }
        s.post = options_.post;
        // capturing, and the frame number, stop with the last user
        if (users_ > 0 && frame > live_base_) s.captured = frame - live_base_;
        else s.captured = live_last_ - live_base_;
        s.paused = pause_.Paused();
        s.paused_ms = pause_.Ms(Nanoseconds(std::chrono::steady_clock::now()));
        s.paused_captures = pause_.Captures(frame);
        return s;
    }

    // The newest picture drawn for the window since presenting last started,
    // if newer than `frame`, handed to `use` (pixels, width, height) under the
    // lock rather than copied out: the drawer makes its texture from it
    template <typename Use>
    bool UseForWindow(uint64_t& frame, std::chrono::steady_clock::time_point& presented,
                      Use&& use) {
        std::lock_guard lock(mutex_);
        if (image_serial_ == frame || image_.empty() || !image_w_ || !image_h_) return false;
        if (!present_ || image_generation_ != slots_.Generation()) return false;
        frame = image_serial_;
        presented = image_presented_;
        use(image_.data(), image_w_, image_h_);
        return true;
    }

    // copies the newest picture if newer than `frame`; `for_present`: only
    // one drawn for the window since presenting last started
    bool Take(uint64_t& frame, std::vector<uint32_t>& rgba, uint32_t& w, uint32_t& h,
              std::string& stats, std::chrono::steady_clock::time_point* presented = nullptr,
              bool for_present = false) {
        std::lock_guard lock(mutex_);
        stats = stats_;
        if (image_serial_ == frame || image_.empty()) return false;
        if (for_present && (!present_ || image_generation_ != slots_.Generation())) return false;
        frame = image_serial_;
        rgba = image_;
        w = image_w_;
        h = image_h_;
        if (presented) *presented = image_presented_;
        return true;
    }

 private:
    // paints stopped this long: the worker settles their slots itself, as
    // their commands were long submitted
    static constexpr std::chrono::milliseconds kPaintsStopped{250};
    // idle poll; captures, settings and users leaving wake it sooner
    static constexpr std::chrono::milliseconds kIdleWait{100};
    static constexpr std::chrono::milliseconds kPremakeWait{2};
    // captures a presenting stretch waits through for a whole picture to
    // start with
    static constexpr uint32_t kStartWait = 8;
    // Fence polling, as SDL_gpu's wait has no timeout and a hung GPU would
    // hold the worker forever. After kGpuHung the worker is held (WaitFlight)
    // and polls every kHeldPoll.
    static constexpr std::chrono::microseconds kFencePoll{250};
    static constexpr std::chrono::milliseconds kHeldPoll{10};
    static constexpr std::chrono::milliseconds kGpuHung{2000};

    // A frame drawn, until published. On the zero-copy path it's submitted
    // (RenderFrameToOutput) and the worker moves on: `done` once PollFlight
    // finds its fence signalled; published once done and due.
    struct Drawn {
        std::shared_ptr<const FrameCapture> cap;
        std::chrono::steady_clock::time_point presented;  // by the game
        uint64_t generation = 0;  // the presenting stretch it's drawn for
        bool presenting = false;
        bool new_frame = false;  // not a redraw
        bool pace = false;       // published by PublishPacer
        int slot = -1;           // zero-copy output, or the upload pipeline's
        bool drew_output = false, drew_gpu = false, want_rgba = false;
        // native_upload_pipeline: drawn into `slot` and read back in the same
        // submission; read (PublishFlight) and published as RGBA once done
        bool upload = false;
        GpuOutput out;
        GpuStats gs;
        RasterStats rs;
        CameraCuts::Step camera;
        uint32_t width = 0, height = 0;
        bool done = true;
        // steady-clock ns; due_ns is -1 until done
        int64_t taken_ns = 0, submitted_ns = 0, done_ns = 0, due_ns = -1;
        // native_present_trace: the worker's scheduling, taken to submitted
        ThreadSched sched_taken, sched_submitted;
        // drawn minimized for the CRT output alone: never the window's
        bool crt_only = false;
    };

    void Run() {
        // sampled in a game stall's log (stall_watch.h)
        stall_watch::SetWorkerThread();
#ifdef _WIN32
        // name decode helpers for profiles
        g_decode_thread_started.store(+[](unsigned index) {
            const std::wstring name = L"band3 decode " + std::to_wstring(index);
            SetThreadDescription(GetCurrentThread(), name.c_str());
        });
#endif
        uint64_t last_frame = 0;
        auto last_dump = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        std::vector<uint32_t> rgba;
        // as of the last settings read; if a capture or change moved it on,
        // the wait below doesn't sleep
        uint64_t epoch = CaptureEpoch();
        // reset per presenting stretch (pacer_generation)
        PublishPacer pacer;
        uint64_t pacer_generation = 0;
        // PacePublishing's last answer, for the log; -1 none yet
        int pace_logged = -1;
        // native_world_ahead's choice, measured per stretch and restore
        AheadChooser ahead_choice;
        uint64_t ahead_generation = 0, ahead_resumes = 0;
        // what native_world_ahead_auto goes by (WorldAheadWanted): the GPU,
        // known once it draws (GpuRenderer::Kind), and whether this is a
        // Steam Deck
        std::optional<GpuKind> gpu_kind;
        const bool steam_deck = band3::steam_deck::IsSteamDeck();
        // whether the world was drawn ahead, as last logged; -1 none yet
        int ahead_logged = -1;
        // the last frame's stretch and restores (SetPaused); for a starting
        // stretch, captures seen while waiting for its first
        uint64_t drawn_generation = 0, start_generation = 0, start_seen = 0;
        uint64_t drawn_resumes = 0, start_resumes = 0;
        uint32_t start_waited = 0;
        // LatestCapture's decode ms since the last frame (GpuStats::decode_ms)
        double decode_pending_ms = 0;
        gpu_held_ = false;
        // The zero-copy frame submitted but not published; at most one, so
        // with native_present_pipeline the GPU has at most two worker frames.
        std::optional<Drawn> flight;
        // Pacing: a new frame is due a steady delay after the game presented
        // it (PublishPacer); a redraw at once. The worker publishes sooner on
        // a new capture or a setting or user change.
        auto due_of = [&](const Drawn& d, int64_t done_ns) {
            if (!d.pace || !d.new_frame) return done_ns;
            if (d.generation != pacer_generation) {
                pacer.Reset();
                pacer_generation = d.generation;
            }
            // while the phase lock steers, the delay's changes go to the
            // cap's beat the other way (PublishPacer::SetSlew)
            const bool locked = PhaseLockPeriodNs() != 0;
            pacer.SetSlew(locked ? pacing::kNudgePerFrameNs : 0);
            const int64_t due = pacer.Due(d.cap->frame, Nanoseconds(d.presented), done_ns);
            const int64_t change = pacer.TakeDelayChange();
            if (locked && change) pacing::NudgeBeat(-change);
            return due;
        };
        while (true) {
            stall_watch::SetWorker(stall_watch::Worker::kWaiting);
            RasterOptions o;
            std::string dump;
            bool changed, gpu, zero_copy, want_rgba, presenting, pace, pipeline;
            // native_upload_pipeline on the upload path: frames go through
            // slots and flights as zero-copy's do, read back as they finish
            bool upload_pipe;
            // minimized and no screenshot wanted
            bool paused;
            // the CRT output's wants (groovy_sender.h); drawing only for it
            // (minimized: the window gets none of these frames)
            groovy::CrtWanted crt_want;
            bool crt_only;
            // a 4:3 window (aspect_model.h's RelaidWindow): its size, the
            // frame drawn at 16:9 and laid out for it (width 0: not one)
            GpuRenderer::WindowRequest window43;
            // presenting stretch (PresentSlots) and restores so far
            uint64_t generation, resumes;
            {
                std::lock_guard lock(mutex_);
                if (stop_) {
                    // a frame the GPU may still be drawing is nobody's
                    if (flight) slots_.Abandon(flight->slot);
                    stall_watch::SetWorker(stall_watch::Worker::kIdle);
                    return;
                }
                o = options_;
                if (present_) {
                    o.width = present_w_;
                    o.height = present_h_;
                    CapHeight(o);
                    ScaleRender(o);
                    if (band3::aspect::RelaidWindow(present_w_, present_h_,
                                                    REXCVAR_GET(native_fill_window))) {
                        window43.width = o.width;
                        window43.height = o.height;
                        o.width = std::max<uint32_t>(1, uint32_t(std::lround(o.height * 16.0 / 9.0)));
                    } else {
                        UpscaleTo(o, present_w_, present_h_);
                    }
                    band3::aspect::CurrentOverlayEdge(o.overlay_edge);
                    // the in-song HUD under the track runs past 16:9's bottom
                    // by design; show it whole rather than stretched
                    if (InSong()) o.overlay_edge[1] = 1.0f;
                    if (band3::aspect::SongListShowing()) {
                        o.overlay_cut[0] = band3::aspect::kSongListCut[0];
                        o.overlay_cut[1] = band3::aspect::kSongListCut[1];
                    }
                }
                ScaleForPicture(o);
                o.normal_maps = REXCVAR_GET(native_view_normal_maps);
                o.filtering = REXCVAR_GET(native_view_texture_filtering);
                o.hardware_sampling = REXCVAR_GET(native_view_hardware_sampling);
                o.wide_layers = REXCVAR_GET(native_view_wide_layers);
                o.shader_variants = REXCVAR_GET(native_view_shader_variants);
                o.instancing = REXCVAR_GET(native_view_instancing);
                o.hoist_passes = REXCVAR_GET(native_view_hoist_passes);
                o.msaa = uint32_t(REXCVAR_GET(native_view_msaa));
                o.fxaa = REXCVAR_GET(native_fxaa);
                o.flare_occlusion = REXCVAR_GET(native_flare_occlusion);
                o.less_banding = REXCVAR_GET(native_less_banding);
                o.soft_shadows = REXCVAR_GET(native_soft_shadows);
                o.all_per_pixel = REXCVAR_GET(native_per_pixel_lighting);
                // off: no bloom, DOF or motion blur (the velocity pass and
                // its object meshes too); each of them can be off alone
                CameraEffectsFor(o);
                // drawn frame after frame, so these have the frames before
                o.trails = true;
                o.post_history = &post_history_;
                o.post_buffer = true;
                o.pre_buffer = true;
#ifdef _WIN32
                o.gpu_labels = REXCVAR_GET(dred);
#else
                // only DRED's hang reports read them (crash_trace.cpp,
                // Direct3D 12): elsewhere the per-draw text just costs the
                // worker (~10% of it at 1080p on a Steam Deck)
                o.gpu_labels = false;
#endif
                o.gpu_timestamps = REXCVAR_GET(native_gpu_timestamps);
                o.gpu_draw_profile = o.gpu_timestamps && REXCVAR_GET(native_gpu_draw_profile);
                o.inline_mips = REXCVAR_GET(native_view_inline_mips);
                o.premake_targets = REXCVAR_GET(native_view_premake_targets);
                o.premake_arrays = REXCVAR_GET(native_view_premake_arrays);
                o.song_memory = REXCVAR_GET(native_view_song_memory);
                o.submit_points = uint32_t(REXCVAR_GET(native_view_submit_points));
                o.mip_submits = REXCVAR_GET(native_view_mip_submits);
                o.bc_textures = REXCVAR_GET(native_bc_textures);
                // and k_8's (movie planes) as R8
                o.r8_textures = REXCVAR_GET(native_r8_textures);
                o.keep_carried = REXCVAR_GET(native_keep_carried_passes);
                o.keep_repeats = REXCVAR_GET(native_keep_repeated_passes);
                gpu = gpu_;
                dump = dump_path_;
                zero_copy = present_ && present_zero_copy_ && gpu && dump.empty();
                upload_pipe = present_ && !present_zero_copy_ && gpu && dump.empty() &&
                              REXCVAR_GET(native_upload_pipeline);
                // RGBA for F9's window, a screenshot, the upload path and the
                // CPU; the upload pipeline reads every frame back itself
                want_rgba = (!zero_copy && !upload_pipe) || dialog_open_ || image_wanted_;
                changed = options_changed_;
                options_changed_ = false;
                presenting = present_;
                crt_want = groovy::CrtFrameWanted();
                paused = presenting && pause_.Paused() && !image_wanted_ && !crt_want.on;
                crt_only = presenting && pause_.Paused() && !image_wanted_ && crt_want.on;
                generation = slots_.Generation();
                resumes = resumes_;
                pace = presenting && REXCVAR_GET(native_present_pacing);
                pipeline = REXCVAR_GET(native_present_pipeline);
                o.gpu_no_wait = pipeline || upload_pipe;
                o.output_readback = upload_pipe;
                o.world_period = pacing::WorldPeriod();
                // not in menus: textures kept from them into a song kept the
                // texture arrays from ever emptying
                o.clock_keep = InSong();
            }
            // minimized, the window's size may be none: the CRT's frames are
            // drawn at the game's own
            if (crt_only && (o.width < 640 || o.height < 360)) {
                o.width = 1280;
                o.height = 720;
                ScaleForPicture(o);
            }
            // native_world_ahead, or by itself on an integrated GPU or a Steam
            // Deck (native_world_ahead_auto); not with either pipeline, which
            // wait differently. Logged once the GPU draws, and as it changes.
            // VR (xr_present.h): once the session runs, the runtime paces the
            // worker (xrWaitFrame) and each of its frames draws both eyes;
            // only on the zero-copy path, whose outputs it samples in place
            if (gpu && zero_copy && xr::Session::Get().Update(REXCVAR_GET(vr))) {
                if (flight) {
                    if (WaitFlight(*flight, nullptr)) PublishFlight(*flight, rgba);
                    flight.reset();
                }
                VrFrame(o, generation, presenting, decode_pending_ms, rgba);
                continue;
            }
            // the game back on frame_cap's rate once no VR frames run
            if (vr_cap_.period_ns > 0) {
                vr_cap_ = {};
                pacing::SetVrCap(vr_cap_);
            }
            if (gpu && !gpu_kind) gpu_kind = GpuRenderer::Get().Kind();
            const bool ahead_setting = REXCVAR_GET(native_world_ahead);
            const bool ahead_auto = REXCVAR_GET(native_world_ahead_auto);
            o.world_ahead = WorldAheadWanted(ahead_setting, ahead_auto,
                                             gpu_kind && gpu_kind->integrated.value_or(false),
                                             steam_deck) &&
                            !o.gpu_no_wait;
            if (gpu_kind && int(o.world_ahead) != ahead_logged) {
                ahead_logged = int(o.world_ahead);
                REXLOG_INFO("native_world_ahead: {}",
                            DescribeWorldAhead(ahead_setting, ahead_auto, *gpu_kind, steam_deck,
                                               pipeline      ? "native_present_pipeline"
                                               : upload_pipe ? "native_upload_pipeline"
                                                             : nullptr));
            }
            // only where holding frames keeps two from one paint and the
            // phase lock doesn't steer (frame_pacing.h's PacePublishing);
            // logged as that changes
            if (pace) {
                const pacing::FrameCapStats cap = pacing::GetFrameCapStats();
                const double game_hz = pacing::GameHz(), display_hz = pacing::DisplayHz();
                const bool locked = PhaseLockPeriodNs() != 0;
                pace = pacing::PacePublishing(cap.mode, game_hz, display_hz, locked);
                if (int(pace) != pace_logged) {
                    pace_logged = int(pace);
                    if (pace) {
                        REXLOG_INFO("native present: pacing frames (game {:.2f} Hz, display "
                                    "{:.2f} Hz)", game_hz, display_hz);
                    } else {
                        REXLOG_INFO("native present: not pacing frames, which would only add "
                                    "lag (frame cap {} {:.2f} Hz, display {:.2f} Hz{})",
                                    pacing::FrameCapModeName(cap.mode), game_hz, display_hz,
                                    locked ? ", phase locked" : "");
                    }
                    // what it measured before the stretch without it is stale
                    pacer.Reset();
                }
            }
            // a capture published after this is new (pacing wait, below)
            const uint64_t seen = CaptureEpoch();
            std::chrono::steady_clock::time_point presented;
            // decode left by the game's thread, charged to the next frame
            double decode_ms = 0;
            SetDecodeThreads(uint32_t(REXCVAR_GET(native_deferred_decode_threads)));
            auto cap = LatestCapture(presented, &decode_ms);
            decode_pending_ms += decode_ms;
            // A frame that shows the post buffer needs the post frame before
            // it drawn. If that one came while drawing the last and was
            // passed over, draw it first: a few game frames older, but with
            // the world the game shows. Otherwise, at game rates above what
            // the worker draws, every post frame can be passed over until the
            // buffer is too old (PostBufferFor), and frames show their world
            // without post-processing (DOF, bloom) in flickering runs.
            if (cap && ShowsPostBuffer(*cap)) {
                std::chrono::steady_clock::time_point post_presented;
                double post_decode_ms = 0;
                auto post = LatestPostCapture(post_presented, &post_decode_ms);
                decode_pending_ms += post_decode_ms;
                if (post && post->frame > last_frame && post->frame < cap->frame) {
                    cap = std::move(post);
                    presented = post_presented;
                }
            }
            bool fresh = true;
            if (cap && presenting) {
                std::lock_guard lock(mutex_);
                fresh = slots_.Fresh(Nanoseconds(presented));
            }
            // A new stretch (or a restore after a pause) starts with a fresh
            // capture that is a whole picture (StartsPicture), or else the
            // kStartWait-th; captures from before don't count.
            if (cap && fresh && presenting &&
                (drawn_generation != generation || drawn_resumes != resumes)) {
                if (start_generation != generation || start_resumes != resumes) {
                    start_generation = generation;
                    start_resumes = resumes;
                    start_waited = 0;
                }
                if (cap->frame != start_seen) {
                    start_seen = cap->frame;
                    start_waited++;
                }
                if (!StartsPicture(*cap) && start_waited < kStartWait) fresh = false;
            }
            const bool work = cap && fresh && (cap->frame != last_frame || changed) && !paused;
            int slot = -1;
            if (flight) {
                // Publish the flight once finished and due (or finished and
                // there's new work). Until then, with native_present_pipeline
                // and a free slot and the GPU not held, record the next one;
                // else wait.
                if (!flight->done) PollFlight(*flight);
                if (flight->done) {
                    if (flight->due_ns < 0) flight->due_ns = due_of(*flight, flight->done_ns);
                    const int64_t now = Nanoseconds(std::chrono::steady_clock::now());
                    if (!work && flight->due_ns > now) {
                        WaitForCapture(seen, std::chrono::nanoseconds(flight->due_ns - now));
                        continue;
                    }
                    PublishFlight(*flight, rgba);
                    flight.reset();
                } else {
                    // a flight left as the pipeline turned off is waited for
                    if (work && ((zero_copy && pipeline) || upload_pipe) && !gpu_held_) {
                        std::lock_guard lock(mutex_);
                        slot = slots_.Acquire();
                    }
                    if (slot < 0) {
                        WaitFlight(*flight, &seen);
                        if (changed) {
                            std::lock_guard lock(mutex_);
                            options_changed_ = true;
                        }
                        continue;
                    }
                }
            }
            if (!work && paused) {
                // Minimized: wake on restore, a screenshot or presenting
                // stopping, not on captures. Settings need no redraw: a
                // restore waits for a new capture anyway.
                std::unique_lock lock(mutex_);
                paint_cv_.wait_for(lock, kIdleWait, [&] {
                    return stop_ || !present_ || !pause_.Paused() || image_wanted_;
                });
                epoch = CaptureEpoch();
                // a decode meanwhile is no frame's
                decode_pending_ms = 0;
                continue;
            }
            if (!work) {
                // between frames: SDL's pools once, render targets and
                // texture arrays ahead (GpuRenderer::Idle), soon again while
                // some are left (a song's textures come 0.1 s before it)
                const bool more = gpu && GpuRenderer::Get().Idle(o);
                epoch = WaitForCapture(epoch, more ? kPremakeWait : kIdleWait);
                continue;
            }
            // an output no paint may still be sampling
            if ((zero_copy || upload_pipe) && slot < 0) {
                slot = AcquireSlot();
                if (slot < 0) {
                    std::lock_guard lock(mutex_);
                    options_changed_ |= changed;
                    continue;
                }
            }
            const bool new_frame = cap->frame != last_frame;
            // captures that came while the last one was drawn
            const uint64_t skipped =
                new_frame && last_frame && cap->frame > last_frame ? cap->frame - last_frame - 1 : 0;
            last_frame = cap->frame;
            if (!o.world_ahead || generation != ahead_generation || resumes != ahead_resumes) {
                ahead_choice.Reset();
                ahead_generation = generation;
                ahead_resumes = resumes;
            }
            if (o.world_ahead && presenting && new_frame)
                ahead_choice.Drawn(Nanoseconds(std::chrono::steady_clock::now()), skipped);
            if (presenting) {
                drawn_generation = generation;
                drawn_resumes = resumes;
            }
            // dumping only saves captures; native_view_replay draws them
            if (!dump.empty()) {
                const auto now = std::chrono::steady_clock::now();
                if (now - last_dump >= std::chrono::seconds(5) && !cap->draws.empty()) {
                    last_dump = now;
                    char name[32];
                    std::snprintf(name, sizeof(name), ".%03u.cap", dump_count_++ % 60);
                    SaveCapture(dump + name, *cap);
                    if (FILE* f = std::fopen((dump + name + ".txt").c_str(), "w")) {
                        std::fputs(Describe(*cap, {}).c_str(), f);
                        std::fclose(f);
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                decode_pending_ms = 0;
                continue;
            }
            stall_watch::SetWorker(stall_watch::Worker::kRecording);
            Drawn d;
            d.taken_ns = Nanoseconds(std::chrono::steady_clock::now());
            const bool trace = REXCVAR_GET(native_present_trace);
            if (trace) d.sched_taken = ReadThreadSched();
            d.cap = cap;
            d.presented = presented;
            d.generation = generation;
            d.presenting = presenting;
            d.new_frame = new_frame;
            d.pace = pace;
            d.slot = slot;
            d.want_rgba = want_rgba;
            d.upload = upload_pipe;
            d.width = o.width;
            d.height = o.height;
            d.camera = cuts_.Next(*cap);
            d.crt_only = crt_only;
            const bool song_now = InSong() && SongScreen();
            if (song_now && o.overlay_edge[0] < 1) {
                const vr::TrackCams tracks = vr::TrackCamerasOf(*cap);
                for (int i = 0; i < tracks.count && i < RasterOptions::kUnstretchedCams; i++)
                    o.unstretched_cams[i] = tracks.cams[i].cam;
            }
            const crt::MenuScreen menu_now = g_menu_screen.load(std::memory_order_relaxed);
            if (window43.width) window_frames_.Prepare(*cap, o, song_now, menu_now, window43);
            else window_frames_.Forget();
            // without a device RenderFrame fails (for good) and the CPU draws
            if (slot >= 0) {
                GpuRenderer::CrtRequest crt;
                if (crt_frames_.Prepare(*cap, o, crt_want, song_now, menu_now, crt))
                    GpuRenderer::Get().RequestCrt(crt);
                d.drew_output = GpuRenderer::Get().RenderFrameToOutput(
                    *cap, o, slot, d.out, d.gs, window43.width ? &window43 : nullptr);
                if (crt_want.on && GpuRenderer::Get().TakeCrtSubmitted())
                    CrtReadback::Get().Submitted();
                d.drew_gpu = d.drew_output;
                d.submitted_ns = Nanoseconds(std::chrono::steady_clock::now());
                if (trace) d.sched_submitted = ReadThreadSched();
                if (d.drew_output) {
                    std::lock_guard lock(mutex_);
                    slots_.Submitted(slot);
                    d.done = false;
                    if (live_measuring_)
                        live_.in_flight_max =
                            std::max(live_.in_flight_max, uint32_t(slots_.InFlight()));
                }
                if (d.drew_output && !pipeline && !d.upload) WaitFlight(d, nullptr);
                // an output that failed the zero-copy checks is read back (the
                // drawer then uploads); reading back waits for the GPU
                if (d.drew_output && !d.upload && (d.want_rgba || !d.out.InPlace())) {
                    uint32_t w = 0, h = 0;
                    d.drew_gpu = GpuRenderer::Get().DownloadOutput(slot, rgba, w, h);
                    d.want_rgba = true;
                    // a 4:3 window's output is the window's size
                    if (d.drew_gpu) {
                        d.width = w;
                        d.height = h;
                    }
                    WaitFlight(d, nullptr);
                }
            } else if (gpu) {
                d.drew_gpu = GpuRenderer::Get().RenderFrame(*cap, o, rgba, d.gs);
                if (d.drew_gpu && window43.width) CutToWindow(rgba, d.width, d.height, window43);
            }
            if (!d.drew_gpu) {
                d.rs = Rasterize(*cap, o, rgba);
                d.want_rgba = true;
                if (window43.width) CutToWindow(rgba, d.width, d.height, window43);
            }
            // the deferred decode counts toward the frame's time
            d.gs.decode_ms = decode_pending_ms;
            if (d.drew_gpu) d.gs.ms += decode_pending_ms;
            else d.rs.ms += decode_pending_ms;
            decode_pending_ms = 0;
            if (flight && slot >= 0 && !d.drew_output) {
                // the GPU failed and gpu_view released the device, the
                // previous output with it
                std::lock_guard lock(mutex_);
                slots_.Abandon(flight->slot);
                flight.reset();
            }
            if (flight) {
                // the previous frame: publish as soon as it finishes, in
                // order for the pacer, as this one is newer
                if (!WaitFlight(*flight, nullptr)) {
                    // stopping: both are nobody's
                    if (!d.done) {
                        std::lock_guard lock(mutex_);
                        slots_.Abandon(d.slot);
                    }
                    continue;
                }
                flight->due_ns = due_of(*flight, flight->done_ns);
                PublishFlight(*flight, rgba);
                flight.reset();
            }
            if (!d.done) {
                // in flight until the GPU finishes it, or stopping before a
                // read-back frame finished; the upload pipeline's are read
                // back as they finish, RGBA wanted or not
                if (!d.want_rgba || d.upload) {
                    flight = std::move(d);
                } else {
                    std::lock_guard lock(mutex_);
                    slots_.Abandon(d.slot);
                }
                continue;
            }
            const int64_t now = Nanoseconds(std::chrono::steady_clock::now());
            // native_world_ahead: draw a world frame's world now, while this
            // frame waits to publish. `now` is taken first so the pacer's
            // delay doesn't grow. Gated by AheadChooser (ahead_gated).
            if (o.world_ahead && d.drew_gpu && KindOf(*cap) == FrameKind::kWorld) {
                if (ahead_choice.On()) {
                    GpuStats ahead;
                    if (GpuRenderer::Get().RenderWorldAhead(*cap, o, ahead))
                        d.gs.ahead_ms = ahead.ms;
                } else {
                    d.gs.ahead_gated = 1;
                }
            }
            const int64_t due = due_of(d, now);
            const int64_t after = Nanoseconds(std::chrono::steady_clock::now());
            if (due > after) WaitForCapture(seen, std::chrono::nanoseconds(due - after));
            if (d.upload) PublishFlight(d, rgba);
            else PublishDrawn(d, d.want_rgba ? &rgba : nullptr);
        }
    }

    // One of the runtime's frames (the `vr` setting, xr_present.h): its
    // views, then both eyes into the headset
    //
    // Each eye is the newest capture re-posed (vr_pose.h's RePose) from where
    // that eye is (xr::LayoutFor): through the game camera's window, faded in
    // after a cut (the cut found first, for every capture seen), or with
    // LOCAL space placed in the venue by a fixed viewpoint (vr_venue.h),
    // which cuts don't move, faded in as it's placed, drawn at the swapchain's
    // size without the HUD's draws (BackBufferPart::kEyes), the world drawn
    // ahead, kept buffers, motion blur, DOF or the spotlights' haze. In
    // songs the eyes draw the tracks too (vr_track_3d: RasterOptions::
    // eye_cams), each from where it is in front of the head, held still
    // through the song (vr_track_hold_), over the eyes' own dark around the
    // window and the cut's fade (vr_pose.h's Eye::dark; unless
    // vr_window_quads). With vr_shared_eyes, eyes without that dark (a fixed
    // viewpoint) are drawn from the capture itself (vr::EyeOverride), both in
    // one go (GpuRenderer::RenderEyesToOutputs: one plan, the texture passes
    // neither sees drawn once); the window's take RePose's copies, the right
    // keeping the left's passes (RasterOptions::keep_eye_passes). The
    // left eye goes into one of the window's slots when one is free and is
    // published as the window's picture; else, and the right always, into
    // the eye slots. The HUD's draws go onto the HUD panel (vr_hud), the
    // capture itself drawn BackBufferPart::kHud into the HUD slot when it's
    // new, and xr_present.cpp's quad layer shows it over the eyes; in songs
    // with vr_hud_split, cut into pieces (vr_hud.h: found in each new picture,
    // held through the song in vr_hud_pieces_, hung each frame by
    // PlaceHudPieces), a quad layer each. The frame's timing (f.timing,
    // vr_timing.h) goes to Session::Record once the window has its picture,
    // the next xrWaitFrame waiting on that too.
    void VrFrame(const RasterOptions& o, uint64_t generation, bool presenting,
                 double& decode_pending_ms, std::vector<uint32_t>& rgba) {
        using Clock = std::chrono::steady_clock;
        xr::Session& xs = xr::Session::Get();
        xr::FrameViews f;
        stall_watch::SetWorker(stall_watch::Worker::kWaiting);
        if (!xs.WaitFrame(f)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            return;
        }
        const auto begin = Clock::now();
        auto since_begin = [&] {
            return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        };
        // the frame's timing (vr_timing.h): ms from xrWaitFrame's return
        vr::FrameTiming& t = f.timing;
        // the game at the headset's rate (vr_game_rate), so each refresh can
        // have a new capture; set again only as it changes
        const pacing::FrameCap game_cap =
            pacing::VrGameCap(REXCVAR_GET(vr_game_rate), t.refresh_ns);
        if (game_cap.period_ns != vr_cap_.period_ns) {
            vr_cap_ = game_cap;
            pacing::SetVrCap(game_cap);
        }
        auto at = [&] { return double(Nanoseconds(Clock::now()) - t.wake_ns) / 1e6; };
        stall_watch::SetWorker(stall_watch::Worker::kRecording);
        Clock::time_point presented;
        double decode_ms = 0;
        SetDecodeThreads(uint32_t(REXCVAR_GET(native_deferred_decode_threads)));
        std::shared_ptr<const FrameCapture> cap = LatestCapture(presented, &decode_ms);
        decode_pending_ms += decode_ms;
        void* eyes[2] = {nullptr, nullptr};
        if (!cap) {
            // nothing captured yet: black eyes
            vr::FrameLayout dark;
            dark.eyes_black = true;
            xs.Present(f, eyes, nullptr, dark, since_begin());
            xs.Record(t);
            return;
        }
        // every capture the eyes see goes by the cuts, whether or not this
        // frame reaches the window: a cut missed is a fade missed
        const CameraCuts::Step cut = cuts_.Next(*cap);
        t.capture = cap->frame;
        t.capture_age_ms =
            std::chrono::duration<double, std::milli>(Clock::now() - presented).count();
        t.game_ms = double(cap->cost.game_ns) / 1e6;
        t.repeat = cap->frame == vr_timed_frame_;
        t.captures_skipped = vr_timed_frame_ && cap->frame > vr_timed_frame_
                                 ? uint32_t(cap->frame - vr_timed_frame_ - 1)
                                 : 0;
        vr_timed_frame_ = cap->frame;
        // where the eyes are and what the quads show (xr::LayoutFor), and
        // the fade: from black at a cut through the window, as the eyes go
        // between the window, the anchor and black, or as the anchor moves (a
        // fixed viewpoint found in the venue, or another chosen: the game's
        // cuts don't move it), back to the picture over vr_cut_fade_ms of the
        // runtime's display time
        const bool in_song = InSong() && SongScreen();
        vr::FrameLayout layout = xr::LayoutFor(*cap, f, in_song, &vr_track_hold_);
        const int kind = layout.eyes_black ? 0 : layout.window ? 1 : 2;
        const vr::Anchor& a = layout.anchor;
        const bool moved = kind == 2 && vr_kind_ == 2 && !layout.anchor_follows &&
                           (std::fabs(a.pos[0] - vr_anchor_.pos[0]) +
                                std::fabs(a.pos[1] - vr_anchor_.pos[1]) +
                                std::fabs(a.pos[2] - vr_anchor_.pos[2]) >
                            1 ||
                            std::fabs(a.yaw - vr_anchor_.yaw) > 0.01f);
        if ((cut.cut && (kind == 1 || layout.anchor_follows)) || moved ||
            (vr_kind_ >= 0 && kind != vr_kind_)) {
            vr_fading_ = true;
            vr_fade_from_ = f.display_time;
        }
        vr_kind_ = kind;
        vr_anchor_ = a;
        if (vr_fading_) {
            layout.fade = vr::CutFade(f.display_time - vr_fade_from_,
                                      double(REXCVAR_GET(vr_cut_fade_ms)));
            vr_fading_ = layout.fade > 0;
        }
        // drawn by the eyes under the tracks, which don't cut (Present then
        // leaves the eyes as they are)
        if (layout.fade_drawn)
            for (vr::Eye& e : layout.eyes) e.fade = layout.fade;
        RasterOptions eo = o;
        // smaller than the headset's images where vr_eye_scale (a fixed
        // viewpoint) or vr_window_eye_scale says, stretched into them as
        // they're copied (xr_present.cpp's Present)
        const float eye_scale = vr::EyeScaleOf(layout, float(REXCVAR_GET(vr_eye_scale)),
                                               float(REXCVAR_GET(vr_window_eye_scale)));
        eo.width = vr::EyeDrawSize(xs.Width(), eye_scale);
        eo.height = vr::EyeDrawSize(xs.Height(), eye_scale);
        ScaleForPicture(eo);
        eo.world_ahead = false;
        eo.post_buffer = false;
        eo.pre_buffer = false;
        eo.trails = false;
        eo.post_history = nullptr;
        eo.msaa = 1;
        eo.velocity = false;
        // the game's flare tests are of the window's camera, not the eyes'
        eo.flare_occlusion = false;
        // bloom as set (native_post_effects, native_bloom)
        eo.post_only = post::kPostXfm;
        if (REXCVAR_GET(native_post_effects) && REXCVAR_GET(native_bloom))
            eo.post_only |= post::kPostBloom | post::kPostGlare;
        eo.part = BackBufferPart::kEyes;
        // the HUD panel's draws from post_boundary on, or all of them for a
        // frame the eyes can't see (no DoPostProcess, no world camera): the
        // panel is then the whole picture, the eyes drawn with nothing (the
        // window's picture) and black in the headset
        eo.hud_from = layout.hud_boundary;
        // in songs the tracks' draws are the eyes' too, each eye seeing them
        // from where it is (RePose); the panel leaves them out
        vr::EyeCamsOf(layout, eo.eye_cams, RasterOptions::kEyeCams);
        eo.gpu_no_wait = true;
        eo.output_readback = false;
        eo.gpu_draw_profile = false;
        eo.overlay_edge[0] = eo.overlay_edge[1] = 1.0f;
        eo.overlay_cut[0] = eo.overlay_cut[1] = 0.0f;
        int left_slot = -1;
        if (presenting) {
            std::lock_guard lock(mutex_);
            left_slot = slots_.Acquire();
        }
        const int slot[2] = {left_slot >= 0 ? left_slot : GpuRenderer::EyeSlot(0),
                             GpuRenderer::EyeSlot(1)};
        vr::Eye eye[2];
        std::shared_ptr<const FrameCapture> eye_cap[2];
        Drawn d[2];
        double repose_ms[2] = {0, 0};
        // vr_shared_eyes: each eye drawn from the capture itself
        // (RasterOptions::eye_override) rather than RePose's copy, where it
        // can be (not with the eyes' own dark: the window, a fade), and the
        // right keeping the left's drawing of the texture passes neither sees
        // itself (RasterOptions::keep_eye_passes)
        const bool shared = REXCVAR_GET(vr_shared_eyes);
        // and where both eyes can be drawn from the capture itself, both in
        // one go (GpuRenderer::RenderEyesToOutputs): one plan and upload,
        // the texture passes neither sees drawn once, the left eye's world
        // submitted before the right's is recorded
        bool together = false;
        if (shared && !layout.eyes_black) {
            const auto start = Clock::now();
            const bool made = vr::EyeOverrideOf(*cap, layout.eyes[0], vr_override_[0]) &&
                              vr::EyeOverrideOf(*cap, layout.eyes[1], vr_override_[1]);
            const double make_ms =
                std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            if (made && GpuRenderer::CanRenderEyes(*cap, eo)) {
                const vr::EyeOverride* const ov[2] = {&vr_override_[0], &vr_override_[1]};
                GpuOutput out[2];
                GpuStats gs[2];
                // the crowd's pictures redrawn over vr_impostor_frames
                // frames (RasterOptions::spread_passes): only here, where
                // both eyes share them
                RasterOptions both_o = eo;
                both_o.spread_passes = uint32_t(std::max(REXCVAR_GET(vr_impostor_frames), 1));
                together = GpuRenderer::Get().RenderEyesToOutputs(*cap, both_o, ov, slot, out, gs);
                for (int e = 0; together && e < 2; e++) {
                    eye[e] = layout.eyes[e];
                    eye_cap[e] = cap;
                    repose_ms[e] = make_ms / 2;
                    d[e].drew_output = true;
                    d[e].out = out[e];
                    d[e].gs = gs[e];
                    t.eye_submitted_ms[e] = at();
                }
                if (together && left_slot >= 0) {
                    std::lock_guard lock(mutex_);
                    slots_.Submitted(left_slot);
                }
            }
        }
        for (int e = 0; e < 2 && !together; e++) {
            eye[e] = layout.eyes[e];
            const auto repose_start = Clock::now();
            RasterOptions eye_o = eo;
            // the matrix the eye moves, as the frame it draws has it
            Mat4 moved{};
            if (shared && vr::EyeOverrideOf(*cap, eye[e], vr_override_[e])) {
                eye_cap[e] = cap;
                eye_o.eye_override = &vr_override_[e];
                if (vr_override_[e].ok) moved = vr_override_[e].swap[0].from;
            } else {
                auto copy = std::make_shared<FrameCapture>();
                moved = vr::RePose(*cap, eye[e], *copy).view_proj;
                eye_cap[e] = std::move(copy);
            }
            repose_ms[e] =
                std::chrono::duration<double, std::milli>(Clock::now() - repose_start).count();
            // (and the left's, which keep_repeats reads)
            eye_o.eye_view_proj = moved;
            if (e == 1 && shared && d[0].drew_output) eye_o.keep_eye_passes = true;
            d[e].drew_output = GpuRenderer::Get().RenderFrameToOutput(*eye_cap[e], eye_o, slot[e],
                                                                      d[e].out, d[e].gs);
            if (d[e].drew_output) t.eye_submitted_ms[e] = at();
            if (e == 0 && left_slot >= 0 && d[e].drew_output) {
                std::lock_guard lock(mutex_);
                slots_.Submitted(left_slot);
            }
        }
        xs.NoteFrame(f, layout.fade);
        // The HUD panel (vr_hud): the capture as it is, not re-posed (the
        // panel hangs flat in front of the head), its HUD draws alone
        // (BackBufferPart::kHud) at the eyes' size with the window's MSAA,
        // into the HUD slot. Only for a capture it hasn't drawn yet, and once
        // the SDK's queue has copied the last picture out of the slot; else
        // the panel's image stays as it is.
        Drawn hd;
        const int hud_slot = GpuRenderer::HudSlot();
        const bool want_hud = REXCVAR_GET(vr_hud);
        if (!want_hud) vr_hud_frame_ = -1;
        if (!in_song) {
            vr_hud_hold_.Reset();
            vr_hud_pieces_ = {};
            vr_hud_moved_ = false;
        }
        const vr::XrPose head = f.have_head ? f.head : vr::HeadPose(f.pose[0], f.pose[1]);
        const vr::HudSplitLayout split_layout = xr::HudSplitSettings();
        // the panel's capture with its pieces moved apart (ShiftHudPieces),
        // kept until the GPU's done with it, as the eyes' copies are
        std::shared_ptr<FrameCapture> hud_moved;
        if (want_hud && int64_t(cap->frame) != vr_hud_frame_ && xs.HudFree()) {
            RasterOptions ho = eo;
            ho.part = BackBufferPart::kHud;
            ho.msaa = o.msaa;
            // the panel's at the headset's size whatever the eyes'
            ho.width = xs.Width();
            ho.height = xs.Height();
            ScaleForPicture(ho);
            // its pieces, which its image is cut into in songs (vr_hud_split),
            // held through the song; where they overlap in the picture (four
            // parts' vocals) and they're shown, drawn apart in the image
            vr::HudPieces pieces;
            if (in_song) {
                uint32_t grew = 0;
                const double now_s =
                    std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
                pieces = vr_hud_hold_.Hold(vr::HudPiecesOf(*cap, ho), now_s, &grew);
                // a settled piece growing: what came, at most once a second
                if (grew && now_s - vr_hud_grew_logged_ >= 1) {
                    vr_hud_grew_logged_ = now_s;
                    std::string what;
                    for (int k = 0; k < vr::kHudPieces; k++) {
                        if (!(grew >> k & 1)) continue;
                        const vr::PictureRect& r = pieces.rect[k];
                        what += std::format("{}{} to u {:.3f}..{:.3f} v {:.3f}..{:.3f}",
                                            what.empty() ? "" : "; ",
                                            vr::HudPieceName(vr::HudPiece(k)), r.u0, r.u1, r.v0,
                                            r.v1);
                    }
                    REXLOG_INFO("vr: the HUD's pieces grew (capture {}): {}", cap->frame, what);
                }
            }
            if (vr::HudPiecesMoved(pieces) &&
                vr::PlaceHudPieces(layout, head, pieces, split_layout).count > 0) {
                hud_moved = std::make_shared<FrameCapture>();
                vr::ShiftHudPieces(*cap, ho, pieces, *hud_moved);
            }
            hd.drew_output = GpuRenderer::Get().RenderFrameToOutput(
                hud_moved ? *hud_moved : *cap, ho, hud_slot, hd.out, hd.gs);
            if (hd.drew_output) {
                vr_hud_frame_ = int64_t(cap->frame);
                t.hud = true;
                t.hud_submitted_ms = at();
                vr_hud_pieces_ = pieces;
                vr_hud_moved_ = hud_moved != nullptr;
            }
        }
        // where they hang this frame (none: the whole panel); an image whose
        // pieces were moved apart keeps the pieces last shown until the next
        // picture, as the whole panel it'd be wrong
        vr::HudSplit split = vr::PlaceHudPieces(layout, head, vr_hud_pieces_, split_layout);
        if (split.count == 0 && vr_hud_moved_) split = vr_hud_split_;
        vr_hud_split_ = split;
        // Each finished on SDL's queue before the SDK's samples it: the SDK's
        // queue waits for SDL_gpu's fences (GpuRenderer::OutputFence) before
        // its copies, so the images go to the runtime without the CPU waiting
        // for the GPU; where a fence can't be had, the CPU waits first
        // (OutputDone's loop), as it always did.
        stall_watch::SetWorker(stall_watch::Worker::kGpuWait);
        // the ms it waited
        auto finish = [&](Drawn& dr, int s, const char* what) {
            const auto from = Clock::now();
            while (!GpuRenderer::Get().OutputDone(s, &dr.gs)) {
                if (Clock::now() - from > kGpuHung) {
                    REXLOG_WARN("vr: {} wasn't finished after {} ms", what, kGpuHung.count());
                    dr.drew_output = false;
                    break;
                }
                std::this_thread::sleep_for(kFencePoll);
            }
            return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
        };
        xr::Session::QueueWait waits[xr::Session::kQueueWaits];
        bool queue_wait = REXCVAR_GET(vr_gpu_queue_wait);
        auto fence_of = [&](int s, xr::Session::QueueWait& w) {
            w.fence = GpuRenderer::Get().OutputFence(s, w.value);
            return w.fence != nullptr;
        };
        for (int e = 0; e < 2 && queue_wait; e++)
            if (d[e].drew_output) queue_wait = fence_of(slot[e], waits[e]);
        if (queue_wait && hd.drew_output) queue_wait = fence_of(hud_slot, waits[2]);
        if (!queue_wait && REXCVAR_GET(vr_gpu_queue_wait) && !vr_fence_logged_) {
            vr_fence_logged_ = true;
            REXLOG_WARN("vr: no Direct3D 12 fence for an output (GpuRenderer::OutputFence); the "
                        "CPU waits for the GPU before each frame goes to the headset");
        }
        if (!queue_wait) {
            for (auto& w : waits) w = {};
            for (int e = 0; e < 2; e++)
                if (d[e].drew_output) t.eyes_wait_ms += finish(d[e], slot[e], "an eye");
            if (hd.drew_output) t.hud_wait_ms = finish(hd, hud_slot, "the HUD panel");
            t.gpu_done_ms = at();
        }
        for (int e = 0; e < 2; e++)
            if (d[e].drew_output && d[e].out.d3d12_resource) eyes[e] = d[e].out.d3d12_resource;
        void* hud = hd.drew_output ? hd.out.d3d12_resource : nullptr;
        // game frames the eyes are behind as they go to the headset
        const uint64_t newest = LatestCaptureFrame();
        t.newer = newest > cap->frame ? uint32_t(newest - cap->frame) : 0;
        // a missing eye shows its colour rather than the other's picture
        xs.Present(f, eyes, hud, layout, since_begin(), waits, &split);
        // Off the frame's critical path now: the copies finished (and with
        // them the waits on SDL_gpu's fences, which OutputDone then lets go,
        // as SDL resets a fence it reuses), before the next frame draws into
        // these outputs again. A GPU that doesn't finish holds the worker, as
        // WaitFlight does.
        if (t.queue_wait) {
            const auto from = Clock::now();
            bool held = false;
            while (!xs.CopiesDone()) {
                {
                    std::lock_guard lock(mutex_);
                    if (stop_) break;
                }
                const auto waited = Clock::now() - from;
                if (!held && waited > kGpuHung) {
                    held = true;
                    REXLOG_WARN("vr: the GPU hasn't finished the eyes in {} ms; holding them",
                                std::chrono::duration_cast<std::chrono::milliseconds>(waited)
                                    .count());
                }
                pacing::SleepFor(held ? std::chrono::nanoseconds(kHeldPoll).count()
                                      : std::chrono::nanoseconds(kFencePoll).count());
            }
            if (held) REXLOG_INFO("vr: the GPU finished the eyes; drawing again");
            t.done_wait_ms =
                std::chrono::duration<double, std::milli>(Clock::now() - from).count();
            for (int e = 0; e < 2; e++)
                if (d[e].drew_output) finish(d[e], slot[e], "an eye");
            if (hd.drew_output) finish(hd, hud_slot, "the HUD panel");
            t.gpu_done_ms = at();
        } else if (queue_wait) {
            // Present queued nothing (no images): settled on the CPU
            for (int e = 0; e < 2; e++)
                if (d[e].drew_output) t.eyes_wait_ms += finish(d[e], slot[e], "an eye");
            if (hd.drew_output) t.hud_wait_ms = finish(hd, hud_slot, "the HUD panel");
            t.gpu_done_ms = at();
        }
        for (int e = 0; e < 2; e++) {
            if (!d[e].drew_output) continue;
            const double gpu_ms = d[e].gs.gpu_timed ? d[e].gs.gpu_total_ms : 0;
            xs.AddRenderMs(e, d[e].gs.ms, gpu_ms, repose_ms[e]);
            t.eye_cpu_ms[e] = d[e].gs.ms;
            t.eye_gpu_ms[e] = gpu_ms;
            t.repose_ms[e] = repose_ms[e];
            t.eye_passes += d[e].gs.passes;
            t.eye_passes_kept += d[e].gs.passes_repeated + d[e].gs.passes_spread;
        }
        if (hd.drew_output) {
            t.hud_cpu_ms = hd.gs.ms;
            t.hud_gpu_ms = hd.gs.gpu_timed ? hd.gs.gpu_total_ms : 0;
            xs.AddHudMs(t.hud_cpu_ms, t.hud_gpu_ms);
        }
        if (left_slot >= 0) {
            std::lock_guard lock(mutex_);
            slots_.Finished(left_slot);
        }
        // the left eye as the window's picture, and as RGBA for a screenshot
        // or F9's window
        bool want_rgba;
        {
            std::lock_guard lock(mutex_);
            want_rgba = image_wanted_ || dialog_open_;
        }
        Drawn& w = d[0];
        if (!w.drew_output || (left_slot < 0 && !want_rgba)) {
            if (left_slot >= 0) {
                std::lock_guard lock(mutex_);
                slots_.Abandon(left_slot);
            }
            xs.Record(t);
            return;
        }
        const auto window_start = Clock::now();
        if (want_rgba) {
            uint32_t rw = 0, rh = 0;
            w.want_rgba = GpuRenderer::Get().DownloadOutput(slot[0], rgba, rw, rh);
        }
        w.cap = eye_cap[0];
        w.presented = presented;
        w.generation = generation;
        w.presenting = presenting;
        w.new_frame = cap->frame != vr_last_frame_;
        vr_last_frame_ = cap->frame;
        w.slot = left_slot;
        w.drew_gpu = true;
        w.width = eo.width;
        w.height = eo.height;
        w.camera = cut;
        w.gs.decode_ms = decode_pending_ms;
        w.gs.ms += decode_pending_ms;
        decode_pending_ms = 0;
        PublishDrawn(w, w.want_rgba ? &rgba : nullptr);
        t.window = true;
        t.window_ms =
            std::chrono::duration<double, std::milli>(Clock::now() - window_start).count();
        xs.Record(t);
    }
    // the capture the last VR frame drew, for Drawn::new_frame
    uint64_t vr_last_frame_ = 0;
    // the capture the last VR frame's eyes drew, for FrameTiming::repeat
    uint64_t vr_timed_frame_ = 0;
    // the capture the HUD panel's picture is of (-1 none)
    int64_t vr_hud_frame_ = -1;
    // that picture's pieces (vr_hud.h's HudPiecesOf), held through the song
    // (vr_hud_hold_, Reset outside songs), which vr_hud_split cuts it into
    vr::HudPieces vr_hud_pieces_;
    vr::HudPieceHold vr_hud_hold_;
    // the CRT output's relayout, held through songs (CrtFrames), and a 4:3
    // window's (WindowFrames)
    CrtFrames crt_frames_;
    WindowFrames window_frames_;
    // the picture was drawn with its pieces moved apart (vr::ShiftHudPieces),
    // and the pieces last shown
    bool vr_hud_moved_ = false;
    vr::HudSplit vr_hud_split_;
    // when a piece's growing was last logged (steady seconds)
    double vr_hud_grew_logged_ = -1e9;
    // vr_gpu_queue_wait found no fence to wait on, logged once
    bool vr_fence_logged_ = false;
    // the game's cap for VR as last set (pacing::SetVrCap), none set
    pacing::FrameCap vr_cap_;
    // the last VR frame's eyes: 0 black, 1 the window, 2 the anchor (-1
    // none yet); and the fade's start, in the runtime's display time
    int vr_kind_ = -1;
    bool vr_fading_ = false;
    int64_t vr_fade_from_ = 0;
    // the last frame's anchor (FrameLayout::anchor), so a fixed viewpoint's
    // moves fade
    vr::Anchor vr_anchor_;
    // the song's track cameras held still (vr_pose.h's TrackHold)
    vr::TrackHold vr_track_hold_;
    // each eye's override of the capture (vr_shared_eyes), kept between
    // frames so its crowd list isn't allocated again each frame
    vr::EyeOverride vr_override_[2];

    // One fence check; when finished, marks the slot finished and un-holds
    // the worker.
    bool PollFlight(Drawn& f) {
        if (f.done) return true;
        // also fills its GPU timings
        if (!GpuRenderer::Get().OutputDone(f.slot, &f.gs)) return false;
        f.done = true;
        f.done_ns = Nanoseconds(std::chrono::steady_clock::now());
        if (gpu_held_) {
            gpu_held_ = false;
            REXLOG_INFO("native renderer: the GPU finished the frame after {} ms; drawing again",
                        (f.done_ns - f.submitted_ns) / 1000000);
        }
        std::lock_guard lock(mutex_);
        slots_.Finished(f.slot);
        return true;
    }

    // Waits for `f` (true), until stopping or, with `seen`, CaptureEpoch
    // moves on; adds to wait_ms. Past kGpuHung the worker is held, submitting
    // nothing more until the GPU finishes, rather than pile frames onto a GPU
    // that may have hung.
    bool WaitFlight(Drawn& f, const uint64_t* seen) {
        stall_watch::SetWorker(stall_watch::Worker::kGpuWait);
        const auto from = std::chrono::steady_clock::now();
        while (!PollFlight(f)) {
            {
                std::lock_guard lock(mutex_);
                if (stop_) break;
            }
            if (seen && CaptureEpoch() != *seen) break;
            const int64_t waited_ms =
                (Nanoseconds(std::chrono::steady_clock::now()) - f.submitted_ns) / 1000000;
            if (!gpu_held_ && waited_ms >= kGpuHung.count()) {
                gpu_held_ = true;
                REXLOG_WARN("native renderer: the GPU hasn't finished a frame in {} ms; holding "
                            "the last frame",
                            waited_ms);
            }
            pacing::SleepFor(gpu_held_ ? std::chrono::nanoseconds(kHeldPoll).count()
                                       : std::chrono::nanoseconds(kFencePoll).count());
        }
        f.gs.wait_ms += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - from)
                            .count();
        return f.done;
    }

    // A finished flight to the window: a zero-copy slot as it is; the upload
    // pipeline's read back into `rgba` and published as the upload path's,
    // its slot freed at once, as no paint samples it.
    void PublishFlight(Drawn& f, std::vector<uint32_t>& rgba) {
        if (!f.upload) {
            PublishDrawn(f, nullptr);
            return;
        }
        uint32_t w = 0, h = 0;
        const bool read = f.drew_output && GpuRenderer::Get().ReadOutputBack(f.slot, rgba, w, h);
        {
            std::lock_guard lock(mutex_);
            slots_.Abandon(f.slot);
        }
        f.slot = -1;
        f.drew_gpu = f.drew_gpu && read;
        // a 4:3 window's output is the window's size
        if (read) {
            f.width = w;
            f.height = h;
        }
        // ReadOutputBack fills rgba whole each time, so its pixels can be
        // swapped in rather than copied
        PublishDrawn(f, read ? &rgba : nullptr, read);
    }

    // Hands `d` to the window (if still its stretch), live stats, and RGBA
    // users. A slot's frame must be done.
    // `take_rgba`: rgba's pixels are swapped into the picture kept for RGBA
    // users rather than copied (8 MB at 1080p), leaving rgba the old one's
    void PublishDrawn(const Drawn& d, std::vector<uint32_t>* rgba, bool take_rgba = false) {
        // the description costs a string per draw; only F9's window reads it
        const bool describe = dialog_open_.load(std::memory_order_relaxed);
        const std::string stats =
            describe ? Describe(*d.cap, d.drew_gpu ? DescribeGpu(d.gs, d.slot >= 0)
                                                   : DescribeRaster(d.rs))
                     : std::string();
        if (d.new_frame) {
            const uint64_t skipped =
                published_frame_ && d.cap->frame > published_frame_
                    ? d.cap->frame - published_frame_ - 1
                    : 0;
            published_frame_ = std::max(published_frame_, d.cap->frame);
            const int32_t slow_ms = REXCVAR_GET(native_slow_frame_ms);
            if (slow_ms > 0 && d.drew_gpu && d.gs.ms > slow_ms) LogSlow(d, skipped);
        }
        std::unique_lock lock(mutex_);
        // Never a frame the GPU may still be drawing: Publish would refuse it,
        // and abandoning it would free a slot the GPU is still writing. Leave
        // it taken.
        if (d.slot >= 0 && (!d.done || slots_.Unfinished(d.slot))) {
            if (!unfinished_logged_) {
                unfinished_logged_ = true;
                REXLOG_WARN("native renderer: a frame was to be published before the GPU had "
                            "finished it; left unpublished");
            }
            return;
        }
        const bool current = d.presenting && d.generation == slots_.Generation();
        // called after unlocking (SetPublished)
        std::shared_ptr<const std::function<void()>> published;
        bool to_window = false;
        // drawn minimized for the CRT alone: the window keeps its last frame
        // for a restore (PresentSlots::Resume)
        if (d.crt_only && d.slot >= 0) {
            slots_.Abandon(d.slot);
        } else if (d.slot >= 0) {
            if (d.drew_output && slots_.Publish(d.slot, d.generation)) {
                outputs_[d.slot] = d.out;
                slot_serial_[d.slot] = slots_.Serial();
                slot_presented_[d.slot] = d.presented;
                published = published_;
                to_window = true;
            } else {
                slots_.Abandon(d.slot);
            }
        }
        if (d.drew_gpu && !d.gs.draw_times.empty()) ProfileDraws(d.gs.draw_times);
        // captures from before the stats restarted, or redraws, don't count
        if (live_measuring_ && d.cap->frame > live_last_) {
            const uint64_t skipped = d.cap->frame - live_last_ - 1;
            live_.skipped_busy += skipped;
            live_last_ = d.cap->frame;
            live_.rendered++;
            if (ProcKnown(*d.cap) && !DrawsWorld(*d.cap) && !d.cap->composed) live_.worldless++;
            const double ms = d.drew_gpu ? d.gs.ms : d.rs.ms;
            live_.ms.push_back(ms);
            if (d.drew_gpu) live_.wait_ms.push_back(d.gs.wait_ms);
            // skips are charged to the previous frame's kind, being drawn
            // when they came
            const int k = int(KindOf(*d.cap));
            LiveViewStats::Kind& kind = live_.by_kind[k];
            live_.by_kind[live_last_kind_ >= 0 ? live_last_kind_ : k].skipped_busy += skipped;
            live_last_kind_ = k;
            kind.rendered++;
            kind.ms.push_back(ms);
            if (d.cap->composed) kind.composed++;
            AddCost(kind.cost, d.cap->cost);
            if (d.camera.cut) live_.camera_cuts++;
            if (d.camera.vel_reset) live_.vel_resets++;
            if (d.camera.confirmed) live_.cuts_confirmed++;
            if (d.drew_gpu) {
                kind.wait_ms.push_back(d.gs.wait_ms);
                kind.gpu_frames++;
                if (d.gs.gpu_timed) {
                    kind.gpu_timed++;
                    kind.gpu_total_ms.push_back(d.gs.gpu_total_ms);
                }
                if (d.gs.shows_kept) kind.shows_kept++;
                if (d.gs.arena_rebuilt) kind.arena_rebuilt++;
                AddGpu(kind.gpu, d.gs);
                MostPlan(kind.plan_most, d.gs);
                if (d.gs.plan_ms > LiveViewStats::kPlanSpikeMs) {
                    kind.plan_spikes++;
                    if (d.camera.since_cut >= 0 &&
                        d.camera.since_cut <= LiveViewStats::kSpikeAfterCut)
                        kind.plan_spikes_at_cut++;
                }
                kind.peak_meshes = std::max(kind.peak_meshes, d.gs.resident_meshes);
                kind.peak_textures = std::max(kind.peak_textures, d.gs.resident_textures);
                kind.peak_rts = std::max(kind.peak_rts, d.gs.resident_rts);
                kind.peak_texture_array_mb =
                    std::max(kind.peak_texture_array_mb, d.gs.texture_array_mb);
                kind.peak_arena_mb = std::max(kind.peak_arena_mb, d.gs.arena_mb);
                kind.peak_rts_mb = std::max(kind.peak_rts_mb, d.gs.rts_mb);
                kind.peak_meshes_by_time =
                    std::max(kind.peak_meshes_by_time, d.gs.meshes_by_time);
                kind.peak_textures_by_time =
                    std::max(kind.peak_textures_by_time, d.gs.textures_by_time);
            }
        }
        live_drew_gpu_ = d.drew_gpu;
        if (rgba) {
            if (take_rgba) image_.swap(*rgba);
            else image_ = *rgba;
            image_w_ = d.width;
            image_h_ = d.height;
            image_presented_ = d.presented;
            image_serial_++;
            image_generation_ = current ? d.generation : 0;
            // while presenting, a screenshot must come from the window's
            // stretch (Take's `for_present`)
            if (current || !present_) image_wanted_ = false;
            // upload path
            if (current && d.slot < 0) {
                published = published_;
                to_window = true;
            }
        }
        if (describe) stats_ = stats;
        lock.unlock();
        // redraws aren't timed
        if (to_window && d.new_frame) {
            if (perf_log::On()) {
                perf_log::Frame f;
                f.frame = d.cap->frame;
                f.kind = int(KindOf(*d.cap));
                f.presented = Nanoseconds(d.presented);
                f.taken = d.taken_ns;
                f.submitted = d.submitted_ns;
                f.done = d.done_ns;
                f.published = Nanoseconds(std::chrono::steady_clock::now());
                f.worker_ms = float(d.gs.ms);
                f.plan_ms = float(d.gs.plan_ms);
                f.upload_ms = float(d.gs.upload_ms);
                f.record_ms = float(d.gs.record_ms);
                f.submit_ms = float(d.gs.submit_ms);
                f.wait_ms = float(d.gs.wait_ms);
                uint64_t hooks_ns = 0;
                for (uint64_t ns : d.cap->cost.hook_ns) hooks_ns += ns;
                f.capture_ms = float(hooks_ns / 1e6);
                f.game_ms = float(d.cap->cost.game_ns / 1e6);
                f.draws = d.cap->cost.draws;
                f.cut = d.camera.cut;
                f.decode_ms = float(d.gs.decode_ms);
                f.pre_ms = float(d.gs.pre_ms);
                f.walk_ms = float(d.gs.plan_walk_ms);
                f.passes = d.gs.passes;
                f.texture_kb = uint32_t(d.gs.texture_bytes >> 10);
                f.mesh_kb = uint32_t(d.gs.mesh_bytes >> 10);
                f.textures_first = d.gs.textures_first;
                f.meshes_first = d.gs.meshes_first;
                f.targets_made = d.gs.targets_made;
                f.arrays_grown = d.gs.arrays_grown;
                if (d.gs.gpu_timed) {
                    using namespace gpu_timing;
                    const double* g = d.gs.gpu_ms;
                    f.gpu_world = float(g[kWorld] + g[kPreWorld] + g[kWorldAhead]);
                    f.gpu_passes = float(g[kPassShadow] + g[kPassSpot] + g[kPassOther] +
                                         g[kPassBlur] + g[kMips]);
                    f.gpu_post = float(g[kCopies] + g[kVelocity] + g[kDof] + g[kBloom] +
                                       g[kComposite]);
                    f.gpu_overlay = float(g[kOverlayStart] + g[kOverlay] + g[kOverlayResolve] +
                                          g[kGamma] + g[kUpscale] + g[kReadback]);
                }
                perf_log::FrameDrawn(f);
            }
            if (REXCVAR_GET(native_present_trace)) {
                PresentTraceEntry e;
                e.frame = d.cap->frame;
                e.kind = int(KindOf(*d.cap));
                e.presented = Nanoseconds(d.presented);
                e.taken = d.taken_ns;
                e.submitted = d.submitted_ns;
                e.done = d.done_ns;
                e.at = Nanoseconds(std::chrono::steady_clock::now());
                e.record_ms = float(d.gs.record_ms);
                e.wait_ms = float(d.gs.wait_ms);
                uint64_t hooks_ns = 0;
                for (uint64_t ns : d.cap->cost.hook_ns) hooks_ns += ns;
                e.capture_ms = float(hooks_ns / 1e6);
                e.game_ms = float(d.cap->cost.game_ns / 1e6);
                e.draws = d.cap->cost.draws;
                e.new_shades = d.cap->cost.new_shades;
                e.copied_kb = uint32_t(
                    (d.cap->cost.geom_copy_bytes + d.cap->cost.tex_copy_bytes) >> 10);
                const ThreadSched& a = d.sched_taken;
                const ThreadSched& b = d.sched_submitted;
                e.run_ms = float((b.cpu_ns - a.cpu_ns) / 1e6);
                e.runnable_ms = float((b.wait_ns - a.wait_ns) / 1e6);
                e.switches = uint32_t(b.voluntary - a.voluntary);
                e.preempted = uint32_t(b.involuntary - a.involuntary);
                e.cpu_from = a.cpu;
                e.cpu_to = b.cpu;
                AddPresentTrace(e);
            }
            NotePublished(d.presented);
        }
        if (published) (*published)();
    }

    // at most kSlowPerSecond lines a second; the next one counts those left out
    static constexpr uint32_t kSlowPerSecond = 2;
    void LogSlow(const Drawn& d, uint64_t skipped) {
        const int64_t now = Nanoseconds(std::chrono::steady_clock::now());
        if (now - slow_since_ns_ >= 1'000'000'000) {
            slow_since_ns_ = now;
            slow_logged_ = 0;
        }
        if (slow_logged_ >= kSlowPerSecond) {
            slow_left_out_++;
            return;
        }
        slow_logged_++;
        std::string line = DescribeSlow(*d.cap, d.gs, skipped, d.camera);
        if (slow_left_out_) {
            line += " (" + std::to_string(slow_left_out_) + " more left out before it)";
            slow_left_out_ = 0;
        }
        REXLOG_INFO("{}", line);
    }

    // A free slot, or -1 after waiting for one. Once paints have stopped for
    // kPaintsStopped, settle_ asks the GPU whether it finished them all,
    // freeing every slot they sampled.
    int AcquireSlot() {
        std::function<bool()> settle;
        uint64_t last_used = 0, paints = 0;
        {
            std::lock_guard lock(mutex_);
            const int slot = slots_.Acquire();
            if (slot >= 0 || stop_ || !present_) return slot;
            if (live_measuring_) live_.slot_waits++;
            paints = paints_;
            if (settle_ && std::chrono::steady_clock::now() - last_paint_ >= kPaintsStopped &&
                slots_.LastUsed() > slots_.CompletedIndex()) {
                settle = settle_;
                last_used = slots_.LastUsed();
            }
        }
        if (settle && settle()) {
            std::lock_guard lock(mutex_);
            slots_.Completed(last_used);
            return -1;  // taken next time round
        }
        // Only a paint frees a slot (ShowNewest's completed index): wait for
        // one, or until settling can be tried. Without a working fence, poll
        // every kIdleWait rather than spin.
        std::unique_lock lock(mutex_);
        const auto now = std::chrono::steady_clock::now();
        auto until = now + kIdleWait;
        if (settle_ && !settle) until = std::min(until, std::max(now, last_paint_ + kPaintsStopped));
        paint_cv_.wait_until(lock, until, [&] { return stop_ || !present_ || paints_ != paints; });
        return -1;
    }

    std::mutex mutex_;
    std::thread thread_;
    // the CPU's post and pre-process buffers; worker only
    post::PostHistory post_history_;
    int users_ = 0;
    bool stop_ = false;
    RasterOptions options_;
    bool gpu_ = false;
    bool options_changed_ = false;
    // set under mutex_; atomic for PublishDrawn's read before locking
    std::atomic<bool> dialog_open_{false};
    std::string dump_path_;
    std::vector<uint32_t> image_;
    uint32_t image_w_ = 0, image_h_ = 0;
    uint64_t image_serial_ = 0;
    // PresentSlots::Generation it was drawn for, 0 none
    uint64_t image_generation_ = 0;
    std::chrono::steady_clock::time_point image_presented_{};
    bool image_wanted_ = false;
    uint32_t dump_count_ = 0;
    std::string stats_;
    bool present_ = false;
    uint32_t present_w_ = 1280, present_h_ = 720;
    bool present_zero_copy_ = false;
    PresentSlots slots_;
    DrawPause pause_;
    uint64_t resumes_ = 0;
    GpuOutput outputs_[PresentSlots::kCount];
    uint64_t slot_serial_[PresentSlots::kCount] = {};
    std::chrono::steady_clock::time_point slot_presented_[PresentSlots::kCount] = {};
    std::chrono::steady_clock::time_point last_paint_{};
    uint64_t paints_ = 0;
    std::condition_variable paint_cv_;
    std::function<bool()> settle_;
    std::shared_ptr<const std::function<void()>> published_;
    // worker only (WaitFlight)
    bool gpu_held_ = false;
    bool unfinished_logged_ = false;
    // captures up to live_base_ predate the stats; live_last_ is the newest
    // counted
    bool live_measuring_ = false;
    LiveViewStats live_;
    // native_gpu_draw_profile's sums since it last logged them
    static constexpr int64_t kDrawProfileNs = 10000000000;
    DrawProfile draw_profile_, heavy_profile_;
    int64_t draw_profile_since_ = 0;
    double world_ms_avg_ = 0;

    // native_gpu_draw_profile: adds a frame's world draws, and every
    // kDrawProfileNs logs the meshes and materials that took the most
    void ProfileDraws(const std::vector<DrawTime>& draws) {
        const int64_t now = Nanoseconds(std::chrono::steady_clock::now());
        if (!draw_profile_since_) draw_profile_since_ = now;
        draw_profile_.AddFrame(draws);
        // frames whose world took well over the recent run of them, profiled
        // apart too: what makes some views of a venue slower than the rest
        double world = 0;
        for (const DrawTime& d : draws)
            if (!d.tag.overlay) world += d.ms;
        if (world_ms_avg_ > 0 && world > 1.3 * world_ms_avg_) heavy_profile_.AddFrame(draws);
        world_ms_avg_ = world_ms_avg_ > 0 ? world_ms_avg_ * 0.98 + world * 0.02 : world;
        if (now - draw_profile_since_ < kDrawProfileNs) return;
        LogProfile(draw_profile_, now, "");
        if (heavy_profile_.Frames())
            LogProfile(heavy_profile_, now, " (heavy: world over 1.3 times the recent mean)");
        draw_profile_.Reset();
        heavy_profile_.Reset();
        draw_profile_since_ = now;
    }
    void LogProfile(const DrawProfile& profile, int64_t now, const char* what) {
        const double frames = double(profile.Frames());
        REXLOG_INFO("native renderer: draw profile{} over {:.1f} s, {} frames with world draws: "
                    "{:.2f} ms of GPU a frame in {} meshes and materials; the most, a frame:",
                    what, double(now - draw_profile_since_) / 1e9, profile.Frames(),
                    profile.TotalMs() / frames, profile.Groups());
        // by kind: shader type, blend, skinned
        std::map<std::tuple<bool, int32_t, int, bool>, DrawProfile::Row> kinds;
        for (const DrawProfile::Row& r : profile.Top(SIZE_MAX)) {
            DrawProfile::Row& k =
                kinds[{r.tag.overlay, r.tag.shader_type, r.tag.blend, r.tag.skinned}];
            k.ms += r.ms;
            k.draws += r.draws;
            k.tag.tris += uint32_t(std::min<uint64_t>(uint64_t(r.tag.tris) * r.draws, UINT32_MAX));
        }
        std::vector<std::pair<std::tuple<bool, int32_t, int, bool>, DrawProfile::Row>> by_kind(
            kinds.begin(), kinds.end());
        std::sort(by_kind.begin(), by_kind.end(),
                  [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
        for (const auto& [kind, k] : by_kind)
            REXLOG_INFO("  by kind: {:6.3f} ms {:6.1f} draws {:8.0f} tris, {} shader {} blend {}{}",
                        k.ms / frames, double(k.draws) / frames, double(k.tag.tris) / frames,
                        std::get<0>(kind) ? "overlay" : "world", std::get<1>(kind),
                        std::get<2>(kind), std::get<3>(kind) ? " skinned" : "");
        for (const DrawProfile::Row& r : profile.Top(40)) {
            const DrawTag& t = r.tag;
            REXLOG_INFO("  {:6.3f} ms {:5.1f} draws {:6} tris, {}{} tex {}x{}{} mesh '{}' material "
                        "'{}', shader {} options {:#x} blend {} z {}{}{} fits {} flags {:#x}",
                        r.ms / frames, double(r.draws) / frames, t.tris,
                        t.overlay ? "overlay" : "world", t.variant ? " variant" : "", t.tex_w,
                        t.tex_h, t.hw < 0 ? " unfiltered" : t.hw ? " hw" : " shader-filtered",
                        GuestObjectName(t.mesh), GuestObjectName(t.mat), t.shader_type,
                        t.options, t.blend, t.z_mode, t.skinned ? " skinned" : "",
                        t.draw_mode ? " draw mode " + std::to_string(t.draw_mode) : "", t.fits,
                        t.flags);
        }
    }
    uint64_t live_base_ = 0, live_last_ = 0;
    // -1 none yet
    int live_last_kind_ = -1;
    std::optional<bool> live_drew_gpu_;
    // worker only (LogSlow)
    uint64_t published_frame_ = 0;
    int64_t slow_since_ns_ = 0;
    uint32_t slow_logged_ = 0, slow_left_out_ = 0;
    // worker only
    CameraCuts cuts_;
};
static_assert(PresentSlots::kCount == GpuRenderer::kOutputs,
              "a presenter slot is a gpu_view output");

bool g_dumping = false;
std::mutex g_live_mutex;
bool g_live = false;

}  // namespace

TracksMove WindowTracksMove() {
    std::lock_guard lock(g_window_tracks_mutex);
    return {g_window_tracks.k, g_window_tracks.du, g_window_tracks.dv};
}

NativeViewDialog::NativeViewDialog(rex::ui::ImGuiDrawer* imgui_drawer, DrawerGetter drawer)
    : rex::ui::ImGuiDialog(imgui_drawer), drawer_(std::move(drawer)) {}

NativeViewDialog::~NativeViewDialog() {
    if (!visible_) return;
    Renderer::Get().SetDialogOpen(false);
    Renderer::Get().RemoveUser();
}

bool NativeViewDialog::WantsGpu() {
    // on the UI thread, where SDL wants its video started
    return REXCVAR_GET(native_view_backend) == "gpu" && GpuRenderer::Get().Init();
}

void NativeViewDialog::Toggle() {
    visible_ = !visible_;
    Renderer::Get().SetDialogOpen(visible_);
    if (visible_) {
        Renderer::Get().SetOptions(options_);
        Renderer::Get().SetGpu(WantsGpu());
        Renderer::Get().AddUser();
    } else {
        Renderer::Get().RemoveUser();
        texture_.reset();
    }
}

void NativeViewDialog::OnDraw(ImGuiIO& io) {
    if (!visible_) return;
    // in the menus' font, over the SDK's style in their colours (ui/sdk_theme.h)
    launcher::SetScale(launcher::ScaleFor(io.DisplaySize));
    launcher::ui::PushThemeFont(launcher::ui::kPlain(launcher::ui::text::kChip));
    ImGui::SetNextWindowSize(ImVec2(std::min(launcher::Px(900), io.DisplaySize.x),
                                    std::min(launcher::Px(660), io.DisplaySize.y)),
                             ImGuiCond_FirstUseEver);
    bool open = true;
    if (ImGui::Begin("Native view (experimental)", &open)) {
        bool changed = false;
        changed |= ImGui::Checkbox("Textures", &options_.textures);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Lighting", &options_.lighting);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Placeholder light", &options_.legacy_light);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Skinning", &options_.skinning);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Blending", &options_.blending);
        changed |= ImGui::Checkbox("Culling", &options_.culling);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Clear depth per camera", &options_.clear_depth_per_camera);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Post-processing", &options_.post);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Gamma ramp", &options_.gamma);
        // the native renderer owns the size while it draws the window
        const bool presenting = Renderer::Get().Presenting();
        ImGui::BeginDisabled(presenting);
        int size = options_.width >= 1280 ? 2 : options_.width >= 960 ? 1 : 0;
        if (ImGui::Combo("Size", &size, "640x360\0960x540\01280x720\0")) {
            const uint32_t widths[] = {640, 960, 1280};
            options_.width = widths[size];
            options_.height = options_.width * 9 / 16;
            changed = true;
        }
        ImGui::EndDisabled();
        if (presenting) {
            ImGui::SameLine();
            ImGui::TextUnformatted("(renderer is native: the size follows the window)");
        }
        if (changed) Renderer::Get().SetOptions(options_);
        // F4 can change it too
        int backend = REXCVAR_GET(native_view_backend) == "gpu" ? 1 : 0;
        if (ImGui::Combo("Backend", &backend, "CPU\0GPU\0"))
            rex::cvar::SetFlagByName("native_view_backend", backend ? "gpu" : "cpu");
        const bool gpu = WantsGpu();
        Renderer::Get().SetGpu(gpu);
        if (backend == 1 && !gpu) {
            ImGui::SameLine();
            ImGui::TextUnformatted("(no GPU device, drawing on the CPU; see the log)");
        }

        std::vector<uint32_t> rgba;
        uint32_t w = 0, h = 0;
        std::string stats;
        if (Renderer::Get().Take(texture_frame_, rgba, w, h, stats)) {
            if (auto* drawer = drawer_ ? drawer_() : nullptr) {
                texture_ = drawer->CreateTexture(w, h, rex::ui::ImmediateTextureFilter::kLinear,
                                                 false,
                                                 reinterpret_cast<const uint8_t*>(rgba.data()));
            }
        }
        ImGui::TextUnformatted(stats.c_str());
        if (texture_) {
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const float aspect = float(texture_->height) / float(texture_->width);
            ImVec2 size_px(avail.x, avail.x * aspect);
            if (size_px.y > avail.y && avail.y > 0) size_px = ImVec2(avail.y / aspect, avail.y);
            // D's ImGui user texture (ImGui 1.92): the renderer looks it up
            ImGui::Image(rex::ui::TextureRef(texture_.get()), size_px);
        }
    }
    ImGui::End();
    ImGui::PopFont();
    if (!open) Toggle();
}

void StartDumpIfRequested() {
    const char* path = std::getenv("BAND3_NATIVE_VIEW_DUMP");
    if (!path || !*path || g_dumping) return;
    g_dumping = true;
    REXLOG_INFO("native view: writing {} every two seconds", path);
    Renderer::Get().SetDumpPath(path);
    Renderer::Get().SetOptions(RasterOptions{});
    Renderer::Get().AddUser();
}

void StartLiveView(uint32_t width, uint32_t height, bool post) {
    std::lock_guard lock(g_live_mutex);
    RasterOptions o;
    o.width = width;
    o.height = height;
    o.post = post;
    Renderer::Get().SetOptions(o);
    // on the UI thread, where SDL wants its video started
    Renderer::Get().SetGpu(REXCVAR_GET(native_view_backend) == "gpu" &&
                           GpuRenderer::Get().Init());
    Renderer::Get().ResetLiveStats(true);
    if (!g_live) Renderer::Get().AddUser();
    g_live = true;
}

void StopLiveView() {
    std::lock_guard lock(g_live_mutex);
    if (!g_live) return;
    g_live = false;
    Renderer::Get().ResetLiveStats(false);
    Renderer::Get().RemoveUser();
}

bool LiveViewOn() {
    std::lock_guard lock(g_live_mutex);
    return g_live;
}

LiveViewStats GetLiveViewStats() { return Renderer::Get().LiveStats(); }

void StopNativeView() {
    if (g_dumping) {
        g_dumping = false;
        Renderer::Get().RemoveUser();
    }
    StopLiveView();
}

// ---------------------------------------------------------------------------
// the native renderer on the window

namespace {

// For present_stats: the drawer's Draw notes every paint, either renderer, on
// the UI thread.
std::mutex g_paints_mutex;
PaintRecorder g_paints;
std::chrono::steady_clock::time_point g_paints_since = std::chrono::steady_clock::now();
std::string g_present_path;

// native_phase_lock's, under g_paints_mutex
pacing::PhaseLock g_phase;

// native_present_trace's, under g_paints_mutex; about 18 minutes at 120 a
// second, after which lines are dropped
constexpr size_t kPresentTraceMax = size_t(1) << 17;
std::vector<PresentTraceEntry> g_present_trace;

// Whether the window's present paints as soon as a frame is published, never
// waiting for the display (SDL_gpu's, present_sdl.h): a paint's own time then
// says nothing of when the display shows it, and steering by it ran the cap
// 0.8% fast for ever. The lock goes by the display's refreshes instead
// (vblank_clock.h), and doesn't steer where those can't be told.
std::atomic<bool> g_paints_at_once{false};

// The display's period while native_phase_lock can steer the cap: the cap at
// a fixed rate within 0.5% of the display's; else 0
int64_t PhaseLockPeriodNs() {
    const pacing::FrameCapStats cap = pacing::GetFrameCapStats();
    const double display = g_paints_at_once ? vblank::Hz() : pacing::DisplayHz();
    if (!pacing::PhaseLockSteers(REXCVAR_GET(native_phase_lock), cap.mode, cap.hz, display))
        return 0;
    return int64_t(1e9 / display);
}

// with `native`: showing frame `serial` (0 none) of `source`'s numbering
void NotePaint(std::chrono::steady_clock::time_point now, bool native, int source = 0,
               uint64_t serial = 0, std::chrono::steady_clock::time_point presented = {}) {
    const int64_t presented_ns = presented.time_since_epoch().count() ? Nanoseconds(presented) : 0;
    int64_t period = native && serial && presented_ns ? PhaseLockPeriodNs() : 0;
    // when it has to be there for the refresh that shows it
    int64_t shown_ns = Nanoseconds(now);
    if (period && g_paints_at_once) {
        const std::optional<int64_t> taken = vblank::NextTaken(shown_ns);
        if (taken) shown_ns = *taken;
        else period = 0;
    }
    int64_t nudge = 0;
    {
        std::lock_guard lock(g_paints_mutex);
        g_paints.Paint(Nanoseconds(now), native, source, serial, presented_ns);
        if (period)
            nudge = g_phase.Shown(serial, presented_ns, shown_ns, period,
                                  period *
                                      pacing::PhaseLockSlackPercent(
                                          REXCVAR_GET(native_phase_lock_slack), 1e9 / period) /
                                      100);
    }
    perf_log::Paint(Nanoseconds(now), native, serial, presented_ns);
    stall_watch::Painted();
    if (native && REXCVAR_GET(native_present_trace)) {
        PresentTraceEntry e;
        e.paint = true;
        e.frame = serial;
        e.presented = presented_ns;
        e.at = Nanoseconds(now);
        AddPresentTrace(e);
    }
    if (nudge) pacing::NudgeBeat(nudge);
}

void AddPresentTrace(const PresentTraceEntry& e) {
    std::lock_guard lock(g_paints_mutex);
    if (g_present_trace.size() < kPresentTraceMax) g_present_trace.push_back(e);
}

// the lines kept since the last call, in the order they were added
void LogPresentTrace(const std::vector<PresentTraceEntry>& trace) {
    static constexpr const char* kKinds[] = {"world", "post", "between", "full"};
    for (const PresentTraceEntry& e : trace) {
        if (e.paint)
            REXLOG_INFO("present trace: paint at {} shows {} presented {}", e.at, e.frame,
                        e.presented);
        else
            REXLOG_INFO("present trace: frame {} {} presented {} submitted {} done {} "
                        "published {} record {:.2f} wait {:.2f} taken {} capture {:.2f} game "
                        "{:.2f} draws {} new_shades {} copied_kb {} run {:.2f} runnable {:.2f} "
                        "switches {} preempted {} cpus {}-{}",
                        e.frame, kKinds[e.kind & 3], e.presented, e.submitted, e.done, e.at,
                        e.record_ms, e.wait_ms, e.taken, e.capture_ms, e.game_ms, e.draws,
                        e.new_shades, e.copied_kb, e.run_ms, e.runnable_ms, e.switches,
                        e.preempted, e.cpu_from, e.cpu_to);
    }
}

void NotePublished(std::chrono::steady_clock::time_point presented) {
    const int64_t now = Nanoseconds(std::chrono::steady_clock::now());
    const int64_t presented_ns = presented.time_since_epoch().count() ? Nanoseconds(presented) : 0;
    std::lock_guard lock(g_paints_mutex);
    g_paints.Published(now, presented_ns);
    if (presented_ns) g_phase.Published(presented_ns, now);
}

// PaintRecorder sources
constexpr int kZeroCopyFrames = 0;
constexpr int kUploadedFrames = 1;

// the SDK's present_letterbox (on if absent); off under native_fill_window
bool PresentLetterbox() {
    if (REXCVAR_GET(native_fill_window)) return false;
    return !rex::cvar::GetFlagInfo("present_letterbox") ||
           rex::cvar::Query<bool>("present_letterbox");
}

#ifdef _WIN32
using Microsoft::WRL::ComPtr;

// Whether the GPU finished every paint so far: band3's own fence signalled on
// the present's queue (present_d3d12.h). Shared because the worker
// (SetSettle) may still call it while the drawer stops.
class PaintFence {
 public:
    static std::shared_ptr<PaintFence> Create(ID3D12Device* device, ID3D12CommandQueue* queue) {
        auto f = std::make_shared<PaintFence>();
        f->queue_ = queue;
        f->event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!f->event_ || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                                     IID_PPV_ARGS(&f->fence_))))
            return nullptr;
        return f;
    }
    ~PaintFence() {
        if (event_) CloseHandle(event_);
    }

    // true if everything submitted before the call finished within the timeout
    bool Settle(DWORD timeout_ms) {
        std::lock_guard lock(mutex_);
        const UINT64 value = ++value_;
        if (FAILED(queue_->Signal(fence_.Get(), value))) return false;
        if (fence_->GetCompletedValue() < value &&
            SUCCEEDED(fence_->SetEventOnCompletion(value, event_)))
            WaitForSingleObject(event_, timeout_ms);
        // check the fence: a timed-out wait leaves the event set
        return fence_->GetCompletedValue() >= value;
    }

 private:
    std::mutex mutex_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Fence> fence_;
    HANDLE event_ = nullptr;
    UINT64 value_ = 0;
};

// present_d3d12's swap chain format
constexpr DXGI_FORMAT kPresentFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

// The picture on band3's back buffer: present.hlsl's triangle on the
// present's command list (its picture hook, before the overlays), sampling
// gpu_view's outputs zero-copy, or on the upload path one of its own
// textures, through band3's own shader-visible heap (a descriptor per output,
// then one per upload texture). The overlays set their own state after.
class D3D12Present {
 public:
    static constexpr int kUploads = 3;

    bool Init(ID3D12Device* device) {
        device_ = device;
        HRESULT hr;
        {
            // b0: PresentConstants (8); t0: the frame via the heap; s0: linear
            // clamp
            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0;
            params[0].Constants.Num32BitValues = 8;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_DESCRIPTOR_RANGE range{};
            range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            range.NumDescriptors = 1;
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1;
            params[1].DescriptorTable.pDescriptorRanges = &range;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_STATIC_SAMPLER_DESC sampler{};
            sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU = sampler.AddressV = sampler.AddressW =
                D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.MaxLOD = D3D12_FLOAT32_MAX;
            sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_ROOT_SIGNATURE_DESC rsd{};
            rsd.NumParameters = 2;
            rsd.pParameters = params;
            rsd.NumStaticSamplers = 1;
            rsd.pStaticSamplers = &sampler;
            ComPtr<ID3DBlob> blob, errors;
            hr = D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
            if (SUCCEEDED(hr))
                hr = device_->CreateRootSignature(0, blob->GetBufferPointer(),
                                                  blob->GetBufferSize(), IID_PPV_ARGS(&root_));
            if (FAILED(hr)) {
                REXLOG_WARN("native present: no root signature ({:#x}) {}", uint32_t(hr),
                            errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
                return false;
            }
        }
        using namespace shaders;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = root_.Get();
        pd.VS = {kPresentVertexDxbc, sizeof(kPresentVertexDxbc)};
        pd.PS = {kPresentPixelDxbc, sizeof(kPresentPixelDxbc)};
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.SampleMask = UINT_MAX;
        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable = TRUE;
        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.NumRenderTargets = 1;
        pd.RTVFormats[0] = kPresentFormat;
        pd.SampleDesc.Count = 1;
        hr = device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pipeline_));
        if (FAILED(hr)) {
            REXLOG_WARN("native present: no pipeline ({:#x})", uint32_t(hr));
            return false;
        }
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.NumDescriptors = GpuRenderer::kOutputs + kUploads;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap_));
        if (FAILED(hr)) {
            REXLOG_WARN("native present: no descriptor heap ({:#x})", uint32_t(hr));
            return false;
        }
        descriptor_size_ =
            device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return true;
    }

    // zero-copy: output `slot` as the picture
    void Draw(const PresentFrame& frame, const ImageRect& rect, int slot, const GpuOutput& out) {
        // A new texture in the slot: overwrite the view. Safe because the
        // worker only reuses slots no unfinished paint sampled (PresentSlots).
        View& view = views_[slot];
        if (view.generation != out.generation || !view.resource) {
            view.resource = static_cast<ID3D12Resource*>(out.d3d12_resource);
            view.generation = out.generation;
            View2D(view.resource.Get(), slot);
        }
        DrawDescriptor(frame, rect, slot, out.width, out.height);
    }

    // the upload path: `rgba` (w x h) into a texture the GPU is done with,
    // copied on the frame's command list; false if none is free (the newest
    // upload stays the picture)
    bool Upload(const PresentFrame& frame, const uint32_t* rgba, uint32_t w, uint32_t h) {
        if (!w || !h) return false;
        auto* cl = static_cast<ID3D12GraphicsCommandList*>(frame.list);
        int pick = -1;
        for (int i = 1; i <= kUploads && pick < 0; i++) {
            const int c = (current_ + i + kUploads) % kUploads;
            if (c != current_ && uploads_[c].used <= frame.submission_completed) pick = c;
        }
        if (pick < 0) return false;
        UploadTexture& u = uploads_[pick];
        if (!u.texture || u.w != w || u.h != h) {
            u = UploadTexture{};
            D3D12_RESOURCE_DESC td{};
            td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            td.Width = w;
            td.Height = h;
            td.DepthOrArraySize = 1;
            td.MipLevels = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            D3D12_HEAP_PROPERTIES gpu_heap{};
            gpu_heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            UINT64 total = 0;
            device_->GetCopyableFootprints(&td, 0, 1, 0, &u.footprint, nullptr, nullptr, &total);
            D3D12_RESOURCE_DESC bd{};
            bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bd.Width = total;
            bd.Height = 1;
            bd.DepthOrArraySize = 1;
            bd.MipLevels = 1;
            bd.SampleDesc.Count = 1;
            bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            D3D12_HEAP_PROPERTIES cpu_heap{};
            cpu_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            if (FAILED(device_->CreateCommittedResource(&gpu_heap, D3D12_HEAP_FLAG_NONE, &td,
                                                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                        IID_PPV_ARGS(&u.texture))) ||
                FAILED(device_->CreateCommittedResource(&cpu_heap, D3D12_HEAP_FLAG_NONE, &bd,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        IID_PPV_ARGS(&u.buffer))) ||
                FAILED(u.buffer->Map(0, nullptr, reinterpret_cast<void**>(&u.mapped)))) {
                REXLOG_WARN("native present: no {}x{} upload texture", w, h);
                u = UploadTexture{};
                return false;
            }
            u.w = w;
            u.h = h;
            View2D(u.texture.Get(), GpuRenderer::kOutputs + pick);
        } else {
            Barrier(cl, u.texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_DEST);
        }
        const uint32_t pitch = u.footprint.Footprint.RowPitch;
        for (uint32_t y = 0; y < h; y++)
            std::memcpy(u.mapped + u.footprint.Offset + size_t(y) * pitch, rgba + size_t(y) * w,
                        size_t(w) * 4);
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = u.texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = u.buffer.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = u.footprint;
        cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        Barrier(cl, u.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        u.used = frame.submission_current;
        current_ = pick;
        return true;
    }

    // the newest upload as the picture; false if there is none
    bool DrawUploaded(const PresentFrame& frame, const ImageRect& rect) {
        if (current_ < 0 || !uploads_[current_].texture) return false;
        UploadTexture& u = uploads_[current_];
        u.used = frame.submission_current;
        DrawDescriptor(frame, rect, GpuRenderer::kOutputs + current_, u.w, u.h);
        return true;
    }

 private:
    static void Barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* resource,
                        D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = resource;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter = after;
        cl->ResourceBarrier(1, &b);
    }

    void View2D(ID3D12Resource* resource, int descriptor) {
        D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        sd.Texture2D.MipLevels = 1;
        D3D12_CPU_DESCRIPTOR_HANDLE cpu = heap_->GetCPUDescriptorHandleForHeapStart();
        cpu.ptr += SIZE_T(descriptor) * descriptor_size_;
        device_->CreateShaderResourceView(resource, &sd, cpu);
    }

    void DrawDescriptor(const PresentFrame& frame, const ImageRect& rect, int descriptor,
                        uint32_t source_w, uint32_t source_h) {
        auto* cl = static_cast<ID3D12GraphicsCommandList*>(frame.list);
        const uint32_t w = frame.width, h = frame.height;
        if (!cl || !w || !h || !rect.w || !rect.h) return;
        D3D12_GPU_DESCRIPTOR_HANDLE gpu = heap_->GetGPUDescriptorHandleForHeapStart();
        gpu.ptr += UINT64(descriptor) * descriptor_size_;
        ID3D12DescriptorHeap* heaps[] = {heap_.Get()};
        cl->SetDescriptorHeaps(1, heaps);
        cl->SetGraphicsRootSignature(root_.Get());
        cl->SetPipelineState(pipeline_.Get());
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, float(w), float(h), 0.0f, 1.0f};
        cl->RSSetViewports(1, &viewport);
        const D3D12_RECT scissor{0, 0, LONG(w), LONG(h)};
        cl->RSSetScissorRects(1, &scissor);
        // present.hlsl's PresentConstants
        const float constants[8] = {float(rect.x),
                                    float(rect.y),
                                    float(rect.w),
                                    float(rect.h),
                                    float(source_w),
                                    float(source_h),
                                    source_w == rect.w && source_h == rect.h ? 1.0f : 0.0f,
                                    0.0f};
        cl->SetGraphicsRoot32BitConstants(0, 8, constants, 0);
        cl->SetGraphicsRootDescriptorTable(1, gpu);
        cl->DrawInstanced(3, 1, 0, 0);
    }

    ID3D12Device* device_ = nullptr;
    ComPtr<ID3D12RootSignature> root_;
    ComPtr<ID3D12PipelineState> pipeline_;
    ComPtr<ID3D12DescriptorHeap> heap_;
    UINT descriptor_size_ = 0;
    // holds each output's texture while paints may sample it (SDL drops its
    // own reference when it remakes the slot)
    struct View {
        ComPtr<ID3D12Resource> resource;
        uint64_t generation = 0;
    };
    View views_[GpuRenderer::kOutputs];
    // the upload path's textures; `used`: the last present that read it
    struct UploadTexture {
        ComPtr<ID3D12Resource> texture, buffer;
        uint8_t* mapped = nullptr;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        uint32_t w = 0, h = 0;
        uint64_t used = 0;
    };
    UploadTexture uploads_[kUploads];
    int current_ = -1;
};

// The present's GPU, for native_world_ahead_auto (GpuRenderer::Kind):
// integrated if Direct3D 12 says its memory is the system's (UMA), named as
// DXGI names its adapter (as crash_trace.cpp's AdapterName does). `warp`:
// Microsoft's software rasterizer.
GpuKind PresentGpuKind(ID3D12Device* device, IDXGIFactory4* factory, bool& warp) {
    GpuKind kind;
    warp = false;
    if (!device) return kind;
    D3D12_FEATURE_DATA_ARCHITECTURE architecture{};  // node 0
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &architecture,
                                              sizeof(architecture))))
        kind.integrated = architecture.UMA != FALSE;
    ComPtr<IDXGIAdapter1> adapter;
    DXGI_ADAPTER_DESC1 desc{};
    char name[512];
    if (factory &&
        SUCCEEDED(factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter))) &&
        SUCCEEDED(adapter->GetDesc1(&desc))) {
        warp = desc.VendorId == 0x1414;  // Microsoft
        if (WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr,
                                nullptr) > 0)
            kind.name = name;
    }
    return kind;
}
#endif

// UI thread: re-Follow once the emulated picture is fresh, if the drawer
// still exists
void FollowRendererLater();

// The game's picture on band3's own present (present.h): its picture
// hook, run each present on the SDK's present thread under the overlays.
// Draws nothing while emulated. While native it sets the worker's size
// (LetterboxRect) and draws the newest frame: zero-copy where the present's
// device is the native renderer's too, else uploaded into its own texture. mutex_ covers Follow and Draw: the picture
// listener follows on the UI thread, Draw runs on the present thread.
class NativePresentDrawer {
 public:
    explicit NativePresentDrawer(Present* present) : present_(present) {}

    // UI thread (the driver's SetSurface): the GPU device starts here, as
    // SDL's video subsystem wants
    void Start(std::function<void()> on_frame) {
        if (void* sdl = present_->sdl_device()) {
            GpuRenderer::Get().ShareDevice(sdl);
            sdl_ = std::make_unique<SdlPicture>(static_cast<SDL_GPUDevice*>(sdl));
            g_paints_at_once = true;
        }
#ifdef _WIN32
        auto* device = static_cast<ID3D12Device*>(present_->device());
        auto* queue = static_cast<ID3D12CommandQueue*>(present_->queue());
        if (device && queue) {
            bool warp = false;
            GpuKind kind =
                PresentGpuKind(device, static_cast<IDXGIFactory4*>(present_->factory()), warp);
            // WARP (and the Basic Render Driver): sharing a device with SDL's
            // GPU drawing faulted inside WARP on v0.10; hardware is fine
            if (warp)
                GpuRenderer::Get().RefuseDevice(
                    "the present's GPU is Microsoft's software rasterizer (WARP), whose Direct3D "
                    "12 device band3's GPU drawing would share, and that crashes there");
            // timestamp ticks per second, for native_gpu_timestamps
            UINT64 frequency = 0;
            if (FAILED(queue->GetTimestampFrequency(&frequency))) frequency = 0;
            GpuRenderer::Get().SetPresentDevice(device, frequency, std::move(kind));
            // DRED on device removal
            crash_trace::WatchD3D12Device(device, queue);
            // the `vr` setting's OpenXR session binds to them (xr_present.h)
            xr::SetDevice(device, queue);
            // RasterOptions::gpu_labels
            crash_trace::SetIndexedDrawNamer([](uint32_t before, uint32_t total) {
                return GpuRenderer::Get().DescribeIndexedDraw(before, total);
            });
            auto d3d12 = std::make_unique<D3D12Present>();
            if (d3d12->Init(device)) d3d12_ = std::move(d3d12);
            else why_no_copy_ = "its Direct3D 12 pipeline couldn't be made (see the log)";
            fence_ = PaintFence::Create(device, queue);
        } else {
            why_no_copy_ = "band3's present has no Direct3D 12 device";
        }
#endif
        if (REXCVAR_GET(native_view_backend) == "gpu") GpuRenderer::Get().Init();
        gpu_init_asked_ = true;
        // F8 back to emulated waits for a fresh emulated picture; signalled
        // on the game's thread, handled on the UI thread
        SetEmulatedFreshCallback([] {
            if (rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem))
                ui->PostTask([] { FollowRendererLater(); });
        });
        // F8, the pause menu and the harness's `set` change the picture on the
        // UI thread
        picture_listener_ = AddShownPictureListener([this](bool native) {
            std::lock_guard lock(mutex_);
            Follow(native);
        });
        {
            std::lock_guard lock(mutex_);
            Follow(ShowsNativePicture());
        }
        // each published frame wakes the present (the driver's WaitForFrame)
        if (on_frame) Renderer::Get().SetPublished(std::move(on_frame));
        present_->SetPictureHook([this](const PresentFrame& frame) { Draw(frame); });
        stall_watch::PaintsWanted(sync_gpu::NativeOnly());
    }

    // true once the GPU has finished every present that read what this drew
    // with; false (timed out) leaves those objects unreleased on purpose
    bool Stop() {
        Renderer::Get().SetPublished(nullptr);
        // waits out a Draw in progress
        present_->SetPictureHook(nullptr);
        SetEmulatedFreshCallback(nullptr);
        RemoveShownPictureListener(picture_listener_);
        {
            std::lock_guard lock(mutex_);
            Follow(false, true);
        }
        // the GPU finishes the presents that sampled outputs and uploads
        // (recorded ones too) before they're released
        const bool settled = present_->Idle();
        // a present may still read them: leaked, as band3 is quitting
        if (!settled)
            REXLOG_WARN("native present: the GPU may still read its pictures; keeping them");
        if (settled) sdl_.reset();
        else (void)sdl_.release();
#ifdef _WIN32
        if (settled) d3d12_.reset();
        else (void)d3d12_.release();
        crash_trace::SetIndexedDrawNamer(nullptr);
#endif
        return settled;
    }

    // Renderer native pauses the worker while minimized; the driver calls it
    // when that changes
    void SetMinimized(bool minimized) {
        if (sync_gpu::NativeOnly()) Renderer::Get().SetPaused(minimized);
        // the port's driver presents by itself while the window shows (nothing asks
        // for paints), so the paint watchdog speaks unless it's minimized
        stall_watch::PaintsWanted(sync_gpu::NativeOnly() && !minimized);
    }

    void FollowShown() {
        std::lock_guard lock(mutex_);
        Follow(ShowsNativePicture());
    }

 private:
    // Tracks the shown picture (renderer_switch.h); mutex_ held. Turning
    // native starts the worker. Turning emulated keeps drawing until the
    // emulated GPU, which skipped draws (gpu_skip.h), has whole frames again
    // (SkipLatch::Fresh; gpu_skip.cpp calls back) or kMaxDrain passes.
    // `at_once`: shutdown, no wait. With renderer native, always native.
    void Follow(bool native, bool at_once = false) {
        if (!at_once && sync_gpu::NativeOnly()) native = true;
        if (native) draining_ = false;
        if (native == active_) return;
        if (!native) {
            const auto now = std::chrono::steady_clock::now();
            if (!at_once && !EmulatedPictureFresh()) {
                if (!draining_) {
                    draining_ = true;
                    drain_start_ = now;
                    REXLOG_INFO("native present: drawing on until the emulated GPU has drawn "
                                "whole frames again");
                }
                if (now - drain_start_ < kMaxDrain) return;
                REXLOG_WARN("native present: the emulated GPU drew no whole frames in {} ms; "
                            "its picture may be stale for a moment",
                            kMaxDrain.count());
            }
            const double waited =
                draining_ ? std::chrono::duration<double, std::milli>(now - drain_start_).count()
                          : 0.0;
            draining_ = false;
            active_ = false;
            Renderer::Get().StopPresent();
            // the emulated picture is 16:9
            band3::aspect::SetWindow(0, 0, false);
            REXLOG_INFO("native present: off, the emulated GPU's picture shows (after {:.0f} ms)",
                        waited);
            // whole frames don't bring back what RB3 drew once (gpu_skip.h)
            const uint64_t dropped = GetGpuSkipStats().passes_dropped - passes_dropped_on_;
            if (dropped && !at_once) {
                REXLOG_WARN("native present: {} texture passes RB3 draws once were skipped "
                            "(swap_only): outfits/portraits may be wrong until RB3 draws them "
                            "again",
                            dropped);
            }
            return;
        }
        active_ = true;
        passes_dropped_on_ = GetGpuSkipStats().passes_dropped;
        // start making pipelines now, before the worker's first frame
        if (UpdateGpu())
            GpuRenderer::Get().Prewarm(uint32_t(REXCVAR_GET(native_view_msaa)), REXCVAR_GET(vr),
                                       REXCVAR_GET(native_less_banding));
        const bool zero_copy = ChoosePath();
        // size from the window, as a present may be long in coming (minimized)
        uint32_t w = 0, h = 0;
        if (!present_->ClientSize(w, h)) w = h = 0;
        band3::aspect::SetWindow(w, h, REXCVAR_GET(native_fill_window));
        ImageRect rect = rect_;
        if (!rect.w || !rect.h)
            rect = w && h ? LetterboxRect(w, h, PresentLetterbox()) : ImageRect{0, 0, 1280, 720};
        Renderer::Get().StartPresent(rect.w, rect.h, zero_copy);
        // the upload path's last picture is stale
        upload_shown_ = false;
#ifdef _WIN32
        if (fence_) {
            std::shared_ptr<PaintFence> fence = fence_;
            Renderer::Get().SetSettle([fence] { return fence->Settle(50); });
        }
#endif
        REXLOG_INFO("native present: on, drawing at {}x{}", rect.w, rect.h);
    }

    // present thread, each present
    void Draw(const PresentFrame& frame) {
        std::lock_guard lock(mutex_);
        // every paint is timed, either renderer (present_stats)
        const auto now = std::chrono::steady_clock::now();
        // also polled each paint, besides the listener
        Follow(ShowsNativePicture());
        if (!active_) {
            NotePaint(now, false);
            return;
        }
        if (!frame.width || !frame.height) {
            NotePaint(now, true);
            return;
        }
        band3::aspect::SetWindow(frame.width, frame.height, REXCVAR_GET(native_fill_window));
        rect_ = LetterboxRect(frame.width, frame.height, PresentLetterbox());
        Renderer::Get().SetPresentSize(rect_.w, rect_.h);
        UpdateGpu();
        if (ChoosePath()) {
            int slot = -1;
            GpuOutput out;
            uint64_t serial = 0;
            std::chrono::steady_clock::time_point presented;
            if (Renderer::Get().ShowNewest(frame.submission_current, frame.submission_completed,
                                           slot, out, serial, presented) &&
                DrawOutput(frame, slot, out)) {
                NotePaint(now, true, kZeroCopyFrames, serial, presented);
            } else {
                NotePaint(now, true);
            }
            return;
        }
        DrawUploaded(frame, now);
    }

    // one of gpu_view's outputs, read where it was drawn
    bool DrawOutput(const PresentFrame& frame, [[maybe_unused]] int slot, const GpuOutput& out) {
        if (sdl_ && out.sdl_texture) {
            sdl_->Draw(frame, rect_, out.sdl_texture, out.width, out.height);
            return true;
        }
#ifdef _WIN32
        if (d3d12_ && out.d3d12_resource) {
            d3d12_->Draw(frame, rect_, slot, out);
            return true;
        }
#endif
        return false;
    }

    // native_view_backend; the device starts on the UI thread (Start, or
    // asked for there once the setting turns gpu)
    bool UpdateGpu() {
        const bool want = REXCVAR_GET(native_view_backend) == "gpu";
        if (want && !GpuRenderer::Get().Ready() && !gpu_init_asked_) {
            gpu_init_asked_ = true;
            if (rex::ui::IUISystem* ui = REX_INTERFACE(rex::ui::IUISystem))
                ui->PostTask([] { GpuRenderer::Get().Init(); });
        }
        if (!want) gpu_init_asked_ = false;
        const bool gpu = want && GpuRenderer::Get().Ready();
        Renderer::Get().SetGpu(gpu);
        return gpu;
    }

    // logged when it changes
    bool ChoosePath() {
        std::string why;
        bool zero_copy = false;
        if (!CanDraw()) why = why_no_copy_;
        else if (!REXCVAR_GET(native_present_zero_copy)) why = "native_present_zero_copy is off";
        else if (REXCVAR_GET(native_view_backend) != "gpu") why = "native_view_backend is cpu";
        else zero_copy = GpuRenderer::Get().CheckZeroCopy(why);
        if (!path_logged_ || zero_copy != zero_copy_ || why != why_) {
            if (zero_copy) REXLOG_INFO("native present: zero-copy");
            else REXLOG_INFO("native present: uploading each frame ({})", why);
            path_logged_ = true;
        }
        zero_copy_ = zero_copy;
        why_ = why;
        Renderer::Get().SetPresentZeroCopy(zero_copy);
        {
            std::lock_guard lock(g_paints_mutex);
            g_present_path = zero_copy ? "zero-copy" : "upload";
        }
        return zero_copy;
    }

    // whether the present's own drawing of the picture is up
    bool CanDraw() const {
#ifdef _WIN32
        if (d3d12_) return true;
#endif
        return sdl_ != nullptr;
    }
    bool UploadPicture(const PresentFrame& frame, const uint32_t* rgba, uint32_t w, uint32_t h) {
#ifdef _WIN32
        if (d3d12_) return d3d12_->Upload(frame, rgba, w, h);
#endif
        return sdl_ && sdl_->Upload(frame, rgba, w, h);
    }
    bool DrawUploadedPicture(const PresentFrame& frame) {
#ifdef _WIN32
        if (d3d12_) return d3d12_->DrawUploaded(frame, rect_);
#endif
        return sdl_ && sdl_->DrawUploaded(frame, rect_);
    }

    // made straight from the renderer's picture into an upload texture
    void DrawUploaded(const PresentFrame& frame, std::chrono::steady_clock::time_point now) {
        if (!CanDraw()) {
            NotePaint(now, true);
            return;
        }
        Renderer::Get().UseForWindow(
            upload_frame_, upload_presented_, [&](const uint32_t* rgba, uint32_t w, uint32_t h) {
                if (UploadPicture(frame, rgba, w, h)) upload_shown_ = true;
            });
        if (!upload_shown_ || !DrawUploadedPicture(frame)) {
            NotePaint(now, true);
            return;
        }
        NotePaint(now, true, kUploadedFrames, upload_frame_, upload_presented_);
    }

    Present* present_;
    std::mutex mutex_;
    bool active_ = false;
    // turned emulated; drawing on until the emulated picture is fresh (Follow)
    bool draining_ = false;
    std::chrono::steady_clock::time_point drain_start_;
    static constexpr std::chrono::milliseconds kMaxDrain{3000};
    // GpuSkipStats::passes_dropped when it last turned native
    uint64_t passes_dropped_on_ = 0;
    // at the last paint
    ImageRect rect_;
    bool path_logged_ = false;
    bool zero_copy_ = false;
    std::string why_;
    // GpuRenderer::Init was called or posted for native_view_backend gpu
    bool gpu_init_asked_ = false;
    // upload path
    uint64_t upload_frame_ = 0;
    // a picture taken since native last started
    bool upload_shown_ = false;
    std::chrono::steady_clock::time_point upload_presented_{};
    int picture_listener_ = 0;
    // the picture's drawing with SDL_gpu's present (present_sdl.h), or D3D12's
    std::unique_ptr<SdlPicture> sdl_;
    // why neither is up
    std::string why_no_copy_ = "band3's present can't draw it";
#ifdef _WIN32
    std::unique_ptr<D3D12Present> d3d12_;
    std::shared_ptr<PaintFence> fence_;
#endif
};

std::mutex g_present_mutex;
std::unique_ptr<NativePresentDrawer> g_present;

void FollowRendererLater() {
    std::lock_guard lock(g_present_mutex);
    if (g_present) g_present->FollowShown();
}

}  // namespace

void StartNativePresent(Present* present, std::function<void()> on_frame) {
    std::lock_guard lock(g_present_mutex);
    if (g_present || !present) return;
    g_present = std::make_unique<NativePresentDrawer>(present);
    g_present->Start(std::move(on_frame));
}

bool StopNativePresent() {
    // its pictures' reads, before the GPU device goes
    CrtReadback::Get().Stop();
    std::unique_ptr<NativePresentDrawer> present;
    {
        std::lock_guard lock(g_present_mutex);
        present = std::move(g_present);
    }
    return !present || present->Stop();
}

void NativePresentMinimized(bool minimized) {
    std::lock_guard lock(g_present_mutex);
    if (g_present) g_present->SetMinimized(minimized);
}

// ---------------------------------------------------------------------------
// the native picture over the SDK's present (renderer both under the SDK's
// emulated GPU), as v0.10's native present drew over the SDK's presenter

namespace {

// UI thread only, inside the overlay frames (DrawNativeOverlayPicture). The
// worker draws for the window (StartPresent, the upload path: there's no
// device to share with the SDK's GPU) at the window's letterboxed size, and
// each new picture replaces one ImGui texture's pixels, drawn on the
// background draw list: over the emulated picture, under band3's dialogs.
class OverlayPicture {
 public:
    void Draw(ImGuiIO& io) {
        Follow(!sync_gpu::NativeOnly() && ShowsNativePicture());
        if (!active_) return;
        const float sx = io.DisplayFramebufferScale.x > 0 ? io.DisplayFramebufferScale.x : 1.0f;
        const float sy = io.DisplayFramebufferScale.y > 0 ? io.DisplayFramebufferScale.y : 1.0f;
        const uint32_t w = uint32_t(io.DisplaySize.x * sx + 0.5f);
        const uint32_t h = uint32_t(io.DisplaySize.y * sy + 0.5f);
        if (!w || !h) return;
        band3::aspect::SetWindow(w, h, REXCVAR_GET(native_fill_window));
        const ImageRect rect = LetterboxRect(w, h, PresentLetterbox());
        Renderer::Get().SetPresentSize(rect.w, rect.h);
        UpdateGpu();
        Renderer::Get().UseForWindow(
            frame_, presented_, [this](const uint32_t* rgba, uint32_t pw, uint32_t ph) {
                const auto* pixels = reinterpret_cast<const uint8_t*>(rgba);
                if (texture_ && texture_->width == pw && texture_->height == ph &&
                    ui::ReplaceTexturePixels(texture_.get(), pixels))
                    return;
                if (rex::ui::ImmediateDrawer* drawer = ui::TextureDrawer())
                    texture_ = drawer->CreateTexture(pw, ph, rex::ui::ImmediateTextureFilter::kLinear,
                                                     false, pixels);
            });
        // the bars, and black until the first picture
        ImDrawList* list = ImGui::GetBackgroundDrawList();
        list->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 255));
        if (texture_) {
            list->AddImage(rex::ui::TextureRef(texture_.get()),
                           ImVec2(float(rect.x) / sx, float(rect.y) / sy),
                           ImVec2(float(rect.x + rect.w) / sx, float(rect.y + rect.h) / sy));
        }
    }

    // band3 quits: off at once
    void Stop() {
        Follow(false, true);
        texture_.reset();
    }

 private:
    // As NativePresentDrawer::Follow: turning native starts the worker for the
    // window; turning emulated keeps drawing until the emulated GPU, which
    // skipped draws (gpu_skip.h), has whole frames again or kMaxDrain passes.
    void Follow(bool native, bool at_once = false) {
        if (native) draining_ = false;
        if (native == active_) return;
        const auto now = std::chrono::steady_clock::now();
        if (!native) {
            if (!at_once && !EmulatedPictureFresh()) {
                if (!draining_) {
                    draining_ = true;
                    drain_start_ = now;
                    REXLOG_INFO("native picture: drawing on until the emulated GPU has drawn whole "
                                "frames again");
                }
                if (now - drain_start_ < kMaxDrain) return;
                REXLOG_WARN("native picture: the emulated GPU drew no whole frames in {} ms; its "
                            "picture may be stale for a moment",
                            kMaxDrain.count());
            }
            draining_ = false;
            active_ = false;
            Renderer::Get().StopPresent();
            band3::aspect::SetWindow(0, 0, false);
            texture_.reset();
            REXLOG_INFO("native picture: off, the emulated GPU's picture shows");
            return;
        }
        active_ = true;
        UpdateGpu();
        // the size follows the window from the next Draw
        Renderer::Get().StartPresent(1280, 720, false);
        frame_ = 0;
        REXLOG_INFO("native picture: on, drawn over the emulated GPU's (uploaded each frame)");
    }

    // native_view_backend; on the UI thread, where SDL wants its device made
    void UpdateGpu() {
        const bool gpu = REXCVAR_GET(native_view_backend) == "gpu" && GpuRenderer::Get().Init();
        Renderer::Get().SetGpu(gpu);
    }

    static constexpr std::chrono::milliseconds kMaxDrain{3000};
    bool active_ = false;
    bool draining_ = false;
    std::chrono::steady_clock::time_point drain_start_;
    uint64_t frame_ = 0;
    std::chrono::steady_clock::time_point presented_{};
    std::unique_ptr<rex::ui::ImmediateTexture> texture_;
};

OverlayPicture& TheOverlayPicture() {
    static OverlayPicture picture;
    return picture;
}

}  // namespace

void DrawNativeOverlayPicture(ImGuiIO& io) { TheOverlayPicture().Draw(io); }

void StopNativeOverlayPicture() { TheOverlayPicture().Stop(); }

bool NativePresenting() { return Renderer::Get().Presenting(); }

bool NativePresentSizeForTest(uint32_t width, uint32_t height) {
    if (!Renderer::Get().Presenting()) return false;
    band3::aspect::SetWindow(width, height, REXCVAR_GET(native_fill_window));
    Renderer::Get().SetPresentSize(width, height);
    return true;
}

namespace {
std::atomic<bool> g_in_song{false};
}  // namespace
void SetInSong(bool in_song) { g_in_song.store(in_song, std::memory_order_relaxed); }
bool InSong() { return g_in_song.load(std::memory_order_relaxed); }

std::atomic<bool> g_song_screen{false};

void SetScreenForVr(const char* name) {
    const std::string_view n = name ? name : "";
    g_song_screen.store(n == "game_screen" || n == "practice_game_screen",
                        std::memory_order_relaxed);
    g_menu_screen.store(crt::MenuScreenOf(n), std::memory_order_relaxed);
    perf_log::SetScreen(name);
}
bool SongScreen() { return g_song_screen.load(std::memory_order_relaxed); }

PresentPaintStats GetPresentPaintStats(bool reset) {
    const bool presenting = Renderer::Get().Presenting();
    PresentPaintStats out;
    std::vector<PresentTraceEntry> trace;
    {
        std::lock_guard lock(g_paints_mutex);
        out.log = g_paints.Log();
        out.since = g_paints_since;
        if (presenting) out.path = g_present_path;
        if (reset) {
            g_paints.Reset();
            g_paints_since = std::chrono::steady_clock::now();
        }
        trace.swap(g_present_trace);
    }
    // the stretch's trace goes to the log once it's over; a reset's is
    // what came before, not asked for
    if (!reset) LogPresentTrace(trace);
    return out;
}

double RecentPaintLatencyMs() {
    if (!Renderer::Get().Presenting()) return 0;
    std::lock_guard lock(g_paints_mutex);
    return g_paints.RecentLatencyMs();
}

bool NativePresentDrawSize(uint32_t& width, uint32_t& height) {
    return Renderer::Get().PresentDrawSize(width, height);
}

void ScaleForPicture(RasterOptions& o) {
    // see PassTargetSize
    o.target_scale = REXCVAR_GET(native_view_target_scale)
                         ? float(o.height) / float(post::kGameHeight)
                         : 1.0f;
    o.shadow_scale = float(REXCVAR_GET(native_view_shadow_scale));
    o.crowd_scale = REXCVAR_GET(native_sharper_crowd) ? 2.0f : 1.0f;
}

void CameraEffectsFor(RasterOptions& o) {
    const bool on = REXCVAR_GET(native_post_effects);
    const bool motion_blur = REXCVAR_GET(native_motion_blur);
    o.post_only = post::PostOnlyFor(on, REXCVAR_GET(native_bloom),
                                    REXCVAR_GET(native_depth_of_field), motion_blur);
    // no motion blur, no velocity pass (and its object meshes)
    o.velocity = on && motion_blur;
}

std::string NativePresentedPicture(std::vector<uint32_t>& rgba, uint32_t& width,
                                   uint32_t& height, std::chrono::milliseconds wait) {
    if (!Renderer::Get().Presenting())
        return "the native renderer isn't drawing the window (renderer is emulated)";
    const auto deadline = std::chrono::steady_clock::now() + wait;
    uint64_t frame = Renderer::Get().RequestImage();
    std::string stats;
    while (!Renderer::Get().Take(frame, rgba, width, height, stats, nullptr, true)) {
        if (std::chrono::steady_clock::now() >= deadline)
            return "the native renderer hasn't drawn a frame in " +
                   std::to_string(wait.count()) + " ms";
        if (!Renderer::Get().Presenting()) return "the native renderer stopped (renderer is emulated)";
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return {};
}

}  // namespace band3::render
