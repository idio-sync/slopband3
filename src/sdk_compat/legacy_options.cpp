#include "legacy_options.h"

#include <algorithm>
#include <array>
#include <format>
#include <mutex>
#include <utility>

namespace band3::sdk_compat {

namespace {

// rexglue v0.10.1's SDK settings (REXCVAR_DEFINE in its source, the codegen
// tool's and samples' left out) that v0.11 doesn't take by that name on the
// command line: neither in its alias table (src/base/settings/aliases.cpp)
// nor band3's own, nor one of the folder options it reads itself. Some live on
// under a scope (vsync, async_shader_compilation), the rest are retired.
// Sorted, for the binary search.
constexpr std::array kV010SdkOptions = {
    "allow_game_relative_writes",
    "anisotropic_override",
    "async_shader_compilation",
    "clear_memory_page_state",
    "clock_source_raw",
    "d3d12_adapter",
    "d3d12_allow_variable_refresh_rate_and_tearing",
    "d3d12_bindless",
    "d3d12_break_on_error",
    "d3d12_break_on_warning",
    "d3d12_debug",
    "d3d12_dxbc_disasm",
    "d3d12_dxbc_disasm_dxilconv",
    "d3d12_pipeline_creation_threads",
    "d3d12_queue_priority",
    "d3d12_readback_memexport",
    "d3d12_readback_resolve",
    "d3d12_submit_on_primary_buffer_end",
    "d3d12_tessellation_wireframe",
    "d3d12_tiled_shared_memory",
    "depth_float24_convert_in_pixel_shader",
    "depth_float24_round",
    "depth_transfer_not_equal_test",
    "direct_host_resolve",
    "draw_resolution_scale_x",
    "draw_resolution_scale_y",
    "draw_resolution_scaled_texture_offsets",
    "dump_path",
    "dump_shaders",
    "dump_source",
    "dxbc_source_map",
    "dxbc_switch",
    "execute_unclipped_draw_vs_on_cpu",
    "execute_unclipped_draw_vs_on_cpu_for_psi_render_backend",
    "execute_unclipped_draw_vs_on_cpu_with_scissor",
    "force_convert_line_loops_to_strips",
    "force_convert_quad_lists_to_triangle_lists",
    "force_convert_triangle_fans_to_lists",
    "gamma_render_target_as_unorm16",
    "gpu_3d_to_2d_texture",
    "gpu_allow_invalid_fetch_constants",
    "gpu_debug_markers",
    "gpu_plugin",
    "half_pixel_offset",
    "headless",
    "hid_mappings_file",
    "host_present_from_non_ui_thread",
    "input_backend",
    "kernel_cert_monitor",
    "kernel_debug_monitor",
    "kernel_pix",
    "license_mask",
    "log_high_frequency_kernel_calls",
    "log_noisy",
    "log_verbose",
    "mrt_edram_used_range_clamp_to_min",
    "native_2x_msaa",
    "native_stencil_value_output",
    "native_stencil_value_output_d3d12_intel",
    "non_seamless_cube_map",
    "occlusion_query_enable",
    "perf_log_csv",
    "pre_mask_resolve_l2_block",
    "present_allow_overscan_cutoff",
    "present_cas_additional_sharpness",
    "present_dither",
    "present_effect",
    "present_fsr_max_upsampling_passes",
    "present_fsr_quality_mode",
    "present_fsr_sharpness_reduction",
    "present_letterbox",
    "present_render_pass_clear",
    "present_safe_area_x",
    "present_safe_area_y",
    "primitive_processor_cache_min_indices",
    "query_occlusion_fake_sample_count",
    "readback_memexport",
    "readback_memexport_fast",
    "readback_resolve",
    "readback_resolve_half_pixel_offset",
    "render_target_path_d3d12",
    "render_target_path_vulkan",
    // (resolution_scale is band3's again: src/Render/v011/resolution_scale.h)
    "resolve_resolution_scale_fill_half_pixel_offset",
    "rexcrt_heap_enable",
    "rexcrt_heap_size_mb",
    "snorm16_render_target_full_range",
    "store_shaders",
    "swap_post_effect",
    "texture_cache_memory_limit_hard",
    "texture_cache_memory_limit_render_to_texture",
    "texture_cache_memory_limit_soft",
    "texture_cache_memory_limit_soft_lifetime",
    "use_fuzzy_alpha_epsilon",
    "user_country",
    "user_language",
    "video_driver",
    "vsync",
    "vulkan_allow_present_mode_fifo_relaxed",
    "vulkan_allow_present_mode_immediate",
    "vulkan_allow_present_mode_mailbox",
    "vulkan_async_skip_incomplete_frames",
    "vulkan_device",
    "vulkan_dynamic_rendering",
    "vulkan_force_convert_quad_lists_to_triangle_lists",
    "vulkan_force_expand_point_sprites_in_vs",
    "vulkan_force_expand_rectangle_lists_in_vs",
    "vulkan_log_debug_messages",
    "vulkan_pipeline_creation_threads",
    "vulkan_prefer_fill_mode_non_solid",
    "vulkan_prefer_fragment_stores_and_atomics",
    "vulkan_prefer_geometry_shader",
    "vulkan_prefer_vertex_pipeline_stores_and_atomics",
    "vulkan_readback_memexport",
    "vulkan_readback_resolve",
    "vulkan_require_fill_mode_non_solid",
    "vulkan_require_fragment_stores_and_atomics",
    "vulkan_require_geometry_shader",
    "vulkan_require_vertex_pipeline_stores_and_atomics",
    "vulkan_sparse_shared_memory",
    "vulkan_submit_on_primary_buffer_end",
    "vulkan_tessellation_wireframe",
    "vulkan_validation_enabled",
};

std::mutex g_mutex;
std::vector<HeldOption> g_held;

}  // namespace

bool IsV010SdkOption(std::string_view name) {
    return std::binary_search(kV010SdkOptions.begin(), kV010SdkOptions.end(), name,
                              [](std::string_view a, std::string_view b) { return a < b; });
}

HeldCommandLine HoldV010Options(const std::vector<CommandLineOption>& options,
                                const std::vector<std::string>& positionals) {
    HeldCommandLine out;
    out.args = positionals;
    for (const CommandLineOption& option : options) {
        std::string_view name = option.name;
        const bool negated = name.starts_with("no-") && IsV010SdkOption(name.substr(3));
        if (negated) name.remove_prefix(3);
        if (IsV010SdkOption(name)) {
            out.held.push_back({std::string(name), negated ? "false" : option.value.value_or("true")});
            continue;
        }
        out.args.push_back(option.value ? std::format("--{}={}", option.name, *option.value)
                                        : std::format("--{}", option.name));
    }
    return out;
}

std::vector<std::string> ApplyHeldOptions(
    const std::vector<HeldOption>& held,
    const std::function<bool(std::string_view name, std::string_view value)>& set) {
    std::vector<std::string> lines;
    for (const HeldOption& option : held) {
        if (set(option.name, option.value)) {
            lines.push_back(std::format("command line: --{} (a rexglue 0.10 option) set to {}", option.name,
                                        option.value));
        } else {
            lines.push_back(std::format(
                "command line: --{} (a rexglue 0.10 option) isn't a setting in this run (retired in 0.11, "
                "or its graphics driver isn't the one running); ignored",
                option.name));
        }
    }
    return lines;
}

void SetHeldOptions(std::vector<HeldOption> held) {
    std::lock_guard lock(g_mutex);
    g_held = std::move(held);
}

std::vector<HeldOption> TakeHeldOptions() {
    std::lock_guard lock(g_mutex);
    return std::exchange(g_held, {});
}

}  // namespace band3::sdk_compat
