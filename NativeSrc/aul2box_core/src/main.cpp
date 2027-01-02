#include "aul2box_common.hpp"
#include "numeric_batches.hpp"

namespace sgfx {

std::atomic<DWORD>          g_host_ver{AUL2BOX_REQ_HOST_VER};
std::atomic<LOG_HANDLE*>    g_logger{nullptr};
std::atomic<CONFIG_HANDLE*> g_config{nullptr};
std::atomic<CACHE_HANDLE*>  g_cache{nullptr};
std::atomic<size_t>         g_ram_budget_bytes{512ULL * 1024ULL * 1024ULL};
std::atomic<size_t>         g_total_ram_bytes{0};
std::atomic<uint64_t>       g_salt53{0x123456789ABCDULL};
std::atomic<bool>           g_force_sse2{false};

CpuFeatures                     g_cpu{};
SimdKernels                     g_simd_sse2{};
SimdKernels                     g_simd_avx2{};
std::atomic<const SimdKernels*> g_simd_ptr{&g_simd_sse2};
ShardedHandleManager            g_handles{};
ThreadPool                      g_pool{};

static CpuFeatures detect_cpu_features() noexcept {
    CpuFeatures f{};
    int regs[4] = {};
    __cpuid(regs, 0);
    int max_leaf = regs[0];
    if (max_leaf >= 1) {
        __cpuidex(regs, 1, 0);
        bool osxsave = (regs[2] & (1 << 27)) != 0;
        bool avx     = (regs[2] & (1 << 28)) != 0;
        bool fma     = (regs[2] & (1 << 12)) != 0;
        if (osxsave && avx) {
            uint64_t xcr0 = _xgetbv(0);
            bool ymm_os = (xcr0 & 0x6ULL) == 0x6ULL;
            if (ymm_os && max_leaf >= 7) {
                __cpuidex(regs, 7, 0);
                f.avx2 = (regs[1] & (1 << 5)) != 0;
                f.fma3 = fma;
                bool zmm_os = (xcr0 & 0xE6ULL) == 0xE6ULL;
                f.avx512 = zmm_os && ((regs[1] & (1 << 16)) != 0);
            }
        }
    }
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    f.hw_threads = std::clamp<uint32_t>(si.dwNumberOfProcessors, 1u, 64u);
    return f;
}

void refresh_simd_dispatch() noexcept {
    const SimdKernels* target = (!g_force_sse2.load(std::memory_order_acquire) && g_cpu.avx2 && g_cpu.fma3)
        ? &g_simd_avx2
        : &g_simd_sse2;
    g_simd_ptr.store(target, std::memory_order_release);
}

void init_simd_dispatch() noexcept {
    static std::once_flag s_simd_once;
    std::call_once(s_simd_once, []() noexcept {
        g_cpu = detect_cpu_features();
        register_sse2_kernels(g_simd_sse2);
        register_sse2_extra_kernels(g_simd_sse2);
        g_simd_avx2 = g_simd_sse2;
        if (g_cpu.avx2 && g_cpu.fma3) {
            register_avx2_kernels(g_simd_avx2);
        }
    });
    refresh_simd_dispatch();
}

ThreadPool::Job* ThreadPool::pick_job_locked() noexcept {
    while (!queue_.empty()) {
        Job* j = queue_.front();
        if (j->next.load(std::memory_order_relaxed) >= j->count) {
            j->in_queue = false;
            queue_.pop_front();
            continue;
        }
        ++j->active_workers;
        return j;
    }
    return nullptr;
}

void ThreadPool::run_job(Job* job) noexcept {
    if (!job || !job->fn) return;
    try {
        while (true) {
            int s = job->next.fetch_add(job->grain, std::memory_order_relaxed);
            if (s >= job->count) break;
            int e = std::min(job->count, s + job->grain);
            (*job->fn)(s, e);
        }
    } catch (...) {
        std::lock_guard elk(job->err_mtx);
        if (!job->err) job->err = std::current_exception();
        job->next.store(job->count, std::memory_order_relaxed);
    }
}

void ThreadPool::stop_locked() noexcept {
    std::vector<std::thread> to_join;
    {
        std::lock_guard lk(mtx_);
        stopping_ = true;
        worker_count_.store(0, std::memory_order_release);
        for (Job* j : queue_) {
            if (j) j->in_queue = false;
        }
        queue_.clear();
        to_join.swap(workers_);
    }
    cv_work_.notify_all();
    cv_done_.notify_all();
    for (auto& t : to_join) {
        if (t.joinable()) t.join();
    }
}

void ThreadPool::start(uint32_t num_threads) {
    std::lock_guard life_lk(lifecycle_mtx_);
    stop_locked();
    uint32_t n = std::clamp<uint32_t>(num_threads, 1u, 32u);
    uint32_t worker_cnt = (n > 1u) ? (n - 1u) : 0u;
    {
        std::lock_guard lk(mtx_);
        stopping_ = false;
        queue_.clear();
        workers_.reserve(worker_cnt);
    }
    try {
        std::vector<std::thread> spawned;
        spawned.reserve(worker_cnt);
        for (uint32_t i = 0; i < worker_cnt; ++i) {
            spawned.emplace_back([this]() {
                while (true) {
                    Job* job = nullptr;
                    {
                        std::unique_lock lk(mtx_);
                        cv_work_.wait(lk, [&]() {
                            if (stopping_) return true;
                            while (!queue_.empty() && queue_.front()->next.load(std::memory_order_relaxed) >= queue_.front()->count) {
                                queue_.front()->in_queue = false;
                                queue_.pop_front();
                            }
                            return !queue_.empty();
                        });
                        if (stopping_) return;
                        job = pick_job_locked();
                    }
                    if (!job) continue;
                    run_job(job);
                    {
                        std::lock_guard lk(mtx_);
                        if (job->in_queue) {
                            auto it = std::find(queue_.begin(), queue_.end(), job);
                            if (it != queue_.end()) queue_.erase(it);
                            job->in_queue = false;
                        }
                        if (--job->active_workers == 0) {
                            cv_done_.notify_all();
                        }
                    }
                }
            });
        }
        {
            std::lock_guard lk(mtx_);
            workers_.swap(spawned);
            worker_count_.store(static_cast<uint32_t>(workers_.size()), std::memory_order_release);
        }
    } catch (...) {
        stop_locked();
        throw;
    }
}

void ThreadPool::stop() noexcept {
    std::lock_guard life_lk(lifecycle_mtx_);
    stop_locked();
}

void ThreadPool::parallel_for(int count, int grain, const std::function<void(int, int)>& fn) {
    if (count <= 0) return;
    grain = std::max(1, grain);
    if (count <= grain || worker_count_.load(std::memory_order_acquire) == 0) {
        fn(0, count);
        return;
    }

    Job job;
    job.fn = &fn;
    job.count = count;
    job.grain = grain;
    job.next.store(0, std::memory_order_relaxed);
    job.active_workers = 1; // caller counts as active
    job.in_queue = true;

    bool fallback_serial = false;
    {
        std::lock_guard lk(mtx_);
        if (stopping_ || workers_.empty()) {
            fallback_serial = true;
        } else {
            queue_.push_back(&job);
            if (waiting_helpers_ > 0) cv_done_.notify_all();
        }
    }
    if (fallback_serial) {
        fn(0, count);
        return;
    }
    cv_work_.notify_all();

    // Caller participates lock-free in its own job first
    run_job(&job);

    {
        std::unique_lock lk(mtx_);
        if (job.in_queue) {
            auto it = std::find(queue_.begin(), queue_.end(), &job);
            if (it != queue_.end()) queue_.erase(it);
            job.in_queue = false;
        }
        --job.active_workers;

        // While waiting for workers on our job, help execute any other queued jobs
        // (eliminates deadlock on nested parallel_for AND maximizes multi-caller throughput!).
        // Never treat stopping_ as an unconditional wakeup while active_workers > 0, or
        // the caller would spin holding mtx_ and deadlock workers trying to decrement active_workers.
        while (job.active_workers > 0) {
            Job* helper = stopping_ ? nullptr : pick_job_locked();
            if (helper) {
                lk.unlock();
                run_job(helper);
                lk.lock();
                if (helper->in_queue) {
                    auto it = std::find(queue_.begin(), queue_.end(), helper);
                    if (it != queue_.end()) queue_.erase(it);
                    helper->in_queue = false;
                }
                if (--helper->active_workers == 0) {
                    cv_done_.notify_all();
                }
            } else {
                ++waiting_helpers_;
                cv_done_.wait(lk, [&]() {
                    return job.active_workers == 0 || (!stopping_ && !queue_.empty());
                });
                --waiting_helpers_;
            }
        }
    }

    if (job.err) {
        std::rethrow_exception(job.err);
    }
}

static void meta_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (!p || !p->userdata) return;
    uint64_t raw = reinterpret_cast<uintptr_t>(p->userdata);
    g_handles.release_wrap_ref(static_cast<double>(raw));
    AU2_ABI_END(p)
}

static void meta_tostring(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    uint64_t raw = p ? reinterpret_cast<uintptr_t>(p->userdata) : 0;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "aul2box_core.Handle<0x%014llx>", static_cast<unsigned long long>(raw));
    p->push_result_string(buf);
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_handle_meta[] = {
    { "__gc",       meta_gc },
    { "__tostring", meta_tostring },
    { nullptr,      nullptr }
};

void mod_wrap_handle(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double h = param_dbl(p, 0, -1.0);
    if (host_has_meta_table(p)) {
        if (!g_handles.add_wrap_ref(h)) {
            p->set_error("aul2box_core: cannot wrap invalid handle");
            return;
        }
        uint64_t raw = static_cast<uint64_t>(h);
        p->push_result_meta_table(g_handle_meta, reinterpret_cast<void*>(static_cast<uintptr_t>(raw)));
    } else {
        if (!g_handles.is_valid(h)) {
            p->set_error("aul2box_core: cannot wrap invalid handle");
            return;
        }
        p->push_result_double(h);
    }
    AU2_ABI_END(p)
}

void mod_info(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    bool avx2_active = (!g_force_sse2.load(std::memory_order_acquire) && g_cpu.avx2 && g_cpu.fma3);
    LPCSTR keys[] = {
        "version", "host_ver", "avx2_hw", "fma3_hw", "avx512_hw",
        "avx2_active", "threads", "ram_used", "ram_budget", "live_handles",
        "vm_states", "vm_batches", "vm_samples", "vm_fallbacks"
    };
    double vals[] = {
        static_cast<double>(AUL2BOX_VERSION_NUM),
        static_cast<double>(g_host_ver.load(std::memory_order_acquire)),
        g_cpu.avx2 ? 1.0 : 0.0,
        g_cpu.fma3 ? 1.0 : 0.0,
        g_cpu.avx512 ? 1.0 : 0.0,
        avx2_active ? 1.0 : 0.0,
        static_cast<double>(g_cpu.hw_threads),
        static_cast<double>(g_total_ram_bytes.load(std::memory_order_acquire)),
        static_cast<double>(g_ram_budget_bytes.load(std::memory_order_acquire)),
        static_cast<double>(g_handles.live_count()),
        0.0, // vm_states is reserved for older callers
        static_cast<double>(numeric::batches.load(std::memory_order_relaxed)),
        static_cast<double>(numeric::samples.load(std::memory_order_relaxed)),
        static_cast<double>(numeric::fallbacks.load(std::memory_order_relaxed))
    };
    static_assert(std::size(keys) == std::size(vals));
    p->push_result_table_double(keys, vals, static_cast<int>(std::size(keys)));
    AU2_ABI_END(p)
}

void mod_stats(SCRIPT_MODULE_PARAM* p) {
    mod_info(p);
}

void mod_set_force_sse2(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    bool force = param_bool(p, 0, false);
    g_force_sse2.store(force, std::memory_order_release);
    refresh_simd_dispatch();
    bool avx2_active = (!force && g_cpu.avx2 && g_cpu.fma3);
    p->push_result_boolean(avx2_active);
    AU2_ABI_END(p)
}

void mod_set_ram_budget(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double mb = safe_clamp(param_dbl(p, 0, 512.0), 64.0, 2048.0, 512.0);
    g_ram_budget_bytes.store(static_cast<size_t>(mb * 1024.0 * 1024.0), std::memory_order_release);
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_purge_cache(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    bool has_arg = (p != nullptr && p->get_param_num != nullptr && p->get_param_num() > 0);
    if (has_arg && host_has_param_type(p)) {
        PARAM_TYPE t = p->get_param_type(0);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) {
            has_arg = false;
        } else if (t != PARAM_TYPE::NUMBER) {
            p->push_result_double(0.0);
            return;
        }
    }
    size_t freed = 0;
    if (!has_arg) {
        freed = g_handles.purge();
    } else {
        double kind_d = (p->get_param_double != nullptr)
            ? p->get_param_double(0)
            : static_cast<double>(param_int(p, 0, -1));
        if (!std::isfinite(kind_d) || std::floor(kind_d) != kind_d) {
            freed = 0;
        } else if (kind_d == 0.0) {
            freed = g_handles.purge();
        } else if (kind_d >= 1.0 && kind_d <= static_cast<double>(HandleKind::MAX_KIND)) {
            freed = g_handles.purge(static_cast<HandleKind>(static_cast<int>(kind_d)));
        } else {
            freed = 0;
        }
    }
    p->push_result_double(static_cast<double>(freed));
    AU2_ABI_END(p)
}

void mod_destroy(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double h = param_dbl(p, 0, -1.0);
    bool ok = g_handles.destroy(h);
    p->push_result_boolean(ok);
    AU2_ABI_END(p)
}

void mod_is_valid(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double h = param_dbl(p, 0, -1.0);
    p->push_result_boolean(g_handles.is_valid(h));
    AU2_ABI_END(p)
}

void mod_handle_count(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    p->push_result_int(static_cast<int>(g_handles.live_count()));
    AU2_ABI_END(p)
}

static SCRIPT_MODULE_FUNCTION g_functions[] = {
    // Group A: Runtime, Safety, Handles & Diagnostics
    { L"info",                      mod_info },
    { L"stats",                     mod_stats },
    { L"vm_bezier_lut",             mod_vm_bezier_lut },
    { L"vm_nurbs_arclen",           mod_vm_nurbs_arclen },
    { L"vm_particle_flight",        mod_vm_particle_flight },
    { L"vm_motion_batch",           mod_vm_motion_batch },
    { L"vm_boids_step",             mod_vm_boids_step },
    { L"vm_particle_integrate",     mod_vm_particle_integrate },
    { L"set_force_sse2",            mod_set_force_sse2 },
    { L"set_ram_budget",            mod_set_ram_budget },
    { L"purge_cache",               mod_purge_cache },
    { L"destroy",                   mod_destroy },
    { L"is_valid",                  mod_is_valid },
    { L"handle_count",              mod_handle_count },
    { L"wrap_handle",               mod_wrap_handle },

    // Group B: PBR, Geometry & BVH
    { L"pbr_scene_create",          mod_pbr_scene_create },
    { L"pbr_set_camera",            mod_pbr_set_camera },
    { L"pbr_add_light",             mod_pbr_add_light },
    { L"pbr_set_ibl_sh",            mod_pbr_set_ibl_sh },
    { L"pbr_bake_sh_from_env",      mod_pbr_bake_sh_from_env },
    { L"pbr_add_primitive",         mod_pbr_add_primitive },
    { L"pbr_add_mesh",              mod_pbr_add_mesh },
    { L"pbr_load_obj",              mod_pbr_load_obj },
    { L"pbr_set_material",          mod_pbr_set_material },
    { L"pbr_skin_dq",               mod_pbr_skin_dq },
    { L"pbr_render",                mod_pbr_render },
    { L"geom_earcut",               mod_geom_earcut },
    { L"geom_extrude_bevel",        mod_geom_extrude_bevel },
    { L"geom_subdivide_loop",       mod_geom_subdivide_loop },
    { L"geom_marching_squares",     mod_geom_marching_squares },
    { L"geom_poisson_disk",         mod_geom_poisson_disk },
    { L"geom_fibonacci_sphere",     mod_geom_fibonacci_sphere },
    { L"bvh_build",                 mod_bvh_build },
    { L"bvh_raycast",               mod_bvh_raycast },

    // Group C: Particles, Fluid & XPBD
    { L"particle_create",           mod_particle_create },
    { L"particle_emit",             mod_particle_emit },
    { L"particle_add_field",        mod_particle_add_field },
    { L"particle_clear_fields",     mod_particle_clear_fields },
    { L"particle_set_sdf_collider", mod_particle_set_sdf_collider },
    { L"particle_step_frame",       mod_particle_step_frame },
    { L"particle_boids_step",       mod_particle_boids_step },
    { L"particle_sph_step",         mod_particle_sph_step },
    { L"particle_sort_depth",       mod_particle_sort_depth },
    { L"particle_build_ribbons",    mod_particle_build_ribbons },
    { L"particle_get_stats",        mod_particle_get_stats },
    { L"particle_state_hash",       mod_particle_state_hash },
    { L"particle_render_rgba",      mod_particle_render_rgba },
    { L"fluid_create",              mod_fluid_create },
    { L"fluid_inject",              mod_fluid_inject },
    { L"fluid_set_obstacle",        mod_fluid_set_obstacle },
    { L"fluid_step_frame",          mod_fluid_step_frame },
    { L"fluid_export_rgba",         mod_fluid_export_rgba },
    { L"fluid_get_stats",           mod_fluid_get_stats },
    { L"xpbd_create",               mod_xpbd_create },
    { L"xpbd_add_rigid",            mod_xpbd_add_rigid },
    { L"xpbd_add_cloth",            mod_xpbd_add_cloth },
    { L"xpbd_add_softbody",         mod_xpbd_add_softbody },
    { L"xpbd_fracture_voronoi",     mod_xpbd_fracture_voronoi },
    { L"xpbd_step_frame",           mod_xpbd_step_frame },
    { L"xpbd_get_rigid",            mod_xpbd_get_rigid },
    { L"xpbd_get_rigid_poly",       mod_xpbd_get_rigid_poly },
    { L"xpbd_get_cloth_verts",      mod_xpbd_get_cloth_verts },
    { L"xpbd_state_hash",           mod_xpbd_state_hash },

    // Group D: Color, LUT3D, OptFlow, Deform, EDT & Dither
    { L"srgb_to_linear",            mod_srgb_to_linear },
    { L"linear_to_srgb",            mod_linear_to_srgb },
    { L"rgb_to_oklab",              mod_rgb_to_oklab },
    { L"oklab_to_rgb",              mod_oklab_to_rgb },
    { L"rgb_to_oklch",              mod_rgb_to_oklch },
    { L"oklch_to_rgb",              mod_oklch_to_rgb },
    { L"rgb_to_jzazbz",             mod_rgb_to_jzazbz },
    { L"jzazbz_to_rgb",             mod_jzazbz_to_rgb },
    { L"ciede2000",                 mod_ciede2000 },
    { L"tonemap_agx",               mod_tonemap_agx },
    { L"tonemap_pbr_neutral",       mod_tonemap_pbr_neutral },
    { L"tonemap_aces",              mod_tonemap_aces },
    { L"tonemap_rgba_batch",        mod_tonemap_rgba_batch },
    { L"lut3d_load_cube",           mod_lut3d_load_cube },
    { L"lut3d_create_identity",     mod_lut3d_create_identity },
    { L"lut3d_eval",                mod_lut3d_eval },
    { L"lut3d_apply_rgba",          mod_lut3d_apply_rgba },
    { L"lut3d_export_strip",        mod_lut3d_export_strip },
    { L"lut3d_fill_strip",          mod_lut3d_fill_strip },
    { L"color_transfer_wasserstein",mod_color_transfer_wasserstein },
    { L"flow_dis_compute",          mod_flow_dis_compute },
    { L"flow_sample",               mod_flow_sample },
    { L"flow_stats",                mod_flow_stats },
    { L"flow_warp_rgba",            mod_flow_warp_rgba },
    { L"mls_deform_points",         mod_mls_deform_points },
    { L"mls_warp_rgba",             mod_mls_warp_rgba },
    { L"arap_create",               mod_arap_create },
    { L"arap_solve",                mod_arap_solve },
    { L"ewa_warp_rgba",             mod_ewa_warp_rgba },
    { L"lanczos3_resize_rgba",      mod_lanczos3_resize_rgba },
    { L"edt_exact",                 mod_edt_exact },
    { L"sdf_sample",                mod_sdf_sample },
    { L"dither_ostromoukhov",       mod_dither_ostromoukhov },

    // Group E-I: Noise, Motion, Math, MIR, Typo & Layout
    { L"simplex2s_2d",              mod_simplex2s_2d },
    { L"simplex2s_3d",              mod_simplex2s_3d },
    { L"simplex2s_4d",              mod_simplex2s_4d },
    { L"simplex2s_2d_batch",        mod_simplex2s_2d_batch },
    { L"simplex2s_3d_batch",        mod_simplex2s_3d_batch },
    { L"curl_noise_2d",             mod_curl_noise_2d },
    { L"curl_noise_3d",             mod_curl_noise_3d },
    { L"curl_noise_3d_batch",       mod_curl_noise_3d_batch },
    { L"perlin_worley",             mod_perlin_worley },
    { L"worley_smin",               mod_worley_smin },
    { L"gabor_noise",               mod_gabor_noise },
    { L"phasor_noise",              mod_phasor_noise },
    { L"turb_swiss",                mod_turb_swiss },
    { L"turb_jordan",               mod_turb_jordan },
    { L"vortex_biot_savart",        mod_vortex_biot_savart },
    { L"prng_philox",               mod_prng_philox },
    { L"prng_pcg32",                mod_prng_pcg32 },
    { L"ign",                       mod_ign },
    { L"r2_seq",                    mod_r2_seq },
    { L"cubic_bezier",              mod_cubic_bezier },
    { L"spline_create",             mod_spline_create },
    { L"spline_eval_arclen",        mod_spline_eval_arclen },
    { L"rmf_bishop_frames",         mod_rmf_bishop_frames },
    { L"dynamics2_create",          mod_dynamics2_create },
    { L"dynamics2_step",            mod_dynamics2_step },
    { L"one_euro_create",           mod_one_euro_create },
    { L"one_euro_step",             mod_one_euro_step },
    { L"fabrik_solve",              mod_fabrik_solve },
    { L"ot_sinkhorn",               mod_ot_sinkhorn },
    { L"morph_hilbert_match",       mod_morph_hilbert_match },
    { L"morton3d_encode",           mod_morton3d_encode },
    { L"hilbert3d_encode",          mod_hilbert3d_encode },
    { L"quat_slerp",                mod_quat_slerp },
    { L"quat_squad",                mod_quat_squad },
    { L"dual_quat_sclerp",          mod_dual_quat_sclerp },
    { L"dual_num_eval",             mod_dual_num_eval },
    { L"svd3x3",                    mod_svd3x3 },
    { L"eigen_sym3x3",              mod_eigen_sym3x3 },
    { L"homography_dlt",            mod_homography_dlt },
    { L"kabsch_align",              mod_kabsch_align },
    { L"kalman_create",             mod_kalman_create },
    { L"kalman_update",             mod_kalman_update },
    { L"savgol_filter",             mod_savgol_filter },
    { L"audio_fft",                 mod_audio_fft },
    { L"audio_mir_create",          mod_audio_mir_create },
    { L"audio_cqt",                 mod_audio_cqt },
    { L"audio_analyze",             mod_audio_analyze },
    { L"font_outline",              mod_font_outline },
    { L"font_msdf_generate",        mod_font_msdf_generate },
    { L"layout_circle_pack",        mod_layout_circle_pack },
    { L"layout_lloyd_voronoi",      mod_layout_lloyd_voronoi },
    { L"layout_graph_fr",           mod_layout_graph_fr },
    { L"proximity_links",           mod_proximity_links },

    // Group J: Consolidated Best-of-Breed
    { L"glyph_extract",             mod_glyph_extract },
    { L"earcut_triangulate",        mod_earcut_triangulate },
    { L"phys2d_create",             mod_phys2d_create },
    { L"phys2d_add_body",           mod_phys2d_add_body },
    { L"phys2d_add_plane",          mod_phys2d_add_plane },
    { L"phys2d_step",               mod_phys2d_step },
    { L"phys2d_get_bodies",         mod_phys2d_get_bodies },
    { L"phys2d_destroy",            mod_phys2d_destroy },
    { L"pixel_sort",                mod_pixel_sort },
    { L"resize_into",               mod_resize_into },
    { L"morph_2d",                  mod_morph_2d },
    { L"puppet_deform",             mod_puppet_deform },
    { L"extrude_3d",                mod_extrude_3d },
    { L"vmd_load",                  mod_vmd_load },
    { L"vmd_get_camera",            mod_vmd_get_camera },
    { L"vmd_free",                  mod_vmd_free },
    { L"dir_list",                  mod_dir_list },
    { L"save_png",                  mod_save_png },
    { L"load_image_wic",            mod_load_image_wic },
    { L"prime_sieve",               mod_prime_sieve },
    { L"clipboard_get",             mod_clipboard_get },
    { L"clipboard_set",             mod_clipboard_set },
    { L"ccl_label",                 mod_ccl_label },
    { L"palette_quantize",          mod_palette_quantize },
    { L"classic_filter",          mod_classic_filter },
    { L"kmeans_oklab",              mod_kmeans_oklab },

    // Group K: Frontier 2D MLS-MPM Continuum Physics
    { L"mpm_create",                mod_mpm_create },
    { L"mpm_clear",                 mod_mpm_clear },
    { L"mpm_add_rect",              mod_mpm_add_rect },
    { L"mpm_add_image",             mod_mpm_add_image },
    { L"mpm_step",                  mod_mpm_step },
    { L"mpm_render",                mod_mpm_render },
    { L"mpm_info",                  mod_mpm_info },
    { L"svd2x2",                    mod_svd2x2 },

    // Group L: Frontier 3D PGA, Shewchuk FMA, Topology & PDEs
    { L"pga_sclerp",                mod_pga_sclerp },
    { L"pga_batch_transform",       mod_pga_batch_transform },
    { L"orient2d",                  mod_orient2d },
    { L"incircle",                  mod_incircle },
    { L"winding_2d",                mod_winding_2d },
    { L"winding_3d",                mod_winding_3d },
    { L"persistence_filter_2d",     mod_persistence_filter_2d },
    { L"geodesic_heat_2d",          mod_geodesic_heat_2d },
    { L"helmholtz_decompose_2d",    mod_helmholtz_decompose_2d },
    { L"poisson_blend_2d",          mod_poisson_blend_2d },

    // Group M: Frontier 2D Vector, Polygons & Curves
    { L"poly2d_boolean",                mod_poly2d_boolean },
    { L"poly2d_offset",                 mod_poly2d_offset },
    { L"poly2d_simplify_rdp",           mod_poly2d_simplify_rdp },
    { L"poly2d_convex_hull",            mod_poly2d_convex_hull },
    { L"poly2d_clipped_voronoi",        mod_poly2d_clipped_voronoi },
    { L"poly2d_straight_skeleton_inset",mod_poly2d_straight_skeleton_inset },
    { L"svg_path_parse",                mod_svg_path_parse },
    { L"stroke_expand_2d",              mod_stroke_expand_2d },
    { L"shape_morph_match_2d",          mod_shape_morph_match_2d },
    { L"cdt_triangulate_2d",            mod_cdt_triangulate_2d },

    // Group N: Frontier 2D Image Processing & Computer Vision
    { L"fft2d_forward",                 mod_fft2d_forward },
    { L"fft2d_inverse",                 mod_fft2d_inverse },
    { L"phase_corr_2d",                 mod_phase_corr_2d },
    { L"guided_filter_2d",              mod_guided_filter_2d },
    { L"canny_edges_2d",                mod_canny_edges_2d },
    { L"detect_features_2d",            mod_detect_features_2d },
    { L"ransac_homography_2d",          mod_ransac_homography_2d },
    { L"inpaint_2d",                    mod_inpaint_2d },
    { L"skeleton_2d",                   mod_skeleton_2d },
    { L"seam_carve_2d",                 mod_seam_carve_2d },

    // Group O: Frontier 2D Physics, IK, Pathfinding & Generative
    { L"phys2d_add_joint",              mod_phys2d_add_joint },
    { L"phys2d_raycast",                mod_phys2d_raycast },
    { L"ik2d_two_bone",                 mod_ik2d_two_bone },
    { L"ik2d_fabrik_limited",           mod_ik2d_fabrik_limited },
    { L"path2d_astar",                  mod_path2d_astar },
    { L"crowd2d_orca_step",             mod_crowd2d_orca_step },
    { L"blue_noise_2d",                 mod_blue_noise_2d },
    { L"wfc_2d",                        mod_wfc_2d },

    { nullptr,                      nullptr }
};

static SCRIPT_MODULE_TABLE g_module_table = {
    L"aul2box_core v1.0.0 — Unified Frontier x64 C++20/AVX2+SSE2 Graphics, MLS-MPM, PGA, Topology, Physics & Audio Core",
    g_functions
};

}

extern "C" {

DWORD RequiredVersion() {
    return sgfx::AUL2BOX_REQ_HOST_VER;
}

void InitializeLogger(LOG_HANDLE* logger) {
    try {
        sgfx::g_logger.store(logger, std::memory_order_release);
    } catch (...) {}
}

void InitializeConfig(CONFIG_HANDLE* config) {
    try {
        sgfx::g_config.store(config, std::memory_order_release);
    } catch (...) {}
}

void InitializeCache(CACHE_HANDLE* cache) {
    try {
        sgfx::g_cache.store(cache, std::memory_order_release);
        sgfx::g_handles.purge();
    } catch (...) {}
}

bool InitializePlugin(DWORD version) {
    try {
        sgfx::g_host_ver.store(version, std::memory_order_release);

        uint64_t rnd = 0;
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&rnd), sizeof(rnd),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0 || (rnd & sgfx::OpaqueHandle::MASK_53) == 0) {
            LARGE_INTEGER qpc{};
            QueryPerformanceCounter(&qpc);
            rnd = sgfx::splitmix64(static_cast<uint64_t>(qpc.QuadPart) ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 32));
        }
        uint64_t salt = (rnd & sgfx::OpaqueHandle::MASK_53);
        if (salt == 0) salt = 0x15A5A5A5A5A5AULL;
        sgfx::g_salt53.store(salt, std::memory_order_release);

        sgfx::init_simd_dispatch();

        uint32_t workers = std::clamp<uint32_t>(sgfx::g_cpu.hw_threads, 1u, 16u);
        sgfx::g_pool.start(workers);
        sgfx::numeric::reset();

        sgfx::log_info(sgfx::g_cpu.avx2 && sgfx::g_cpu.fma3
            ? L"[aul2box_core] Initialized (Runtime SIMD: AVX2+FMA3 active, SSE2 fallback ready)"
            : L"[aul2box_core] Initialized (Runtime SIMD: SSE2 baseline active)");
        return true;
    } catch (...) {
        return false;
    }
}

void UninitializePlugin() {
    try {
        sgfx::g_pool.stop();
        sgfx::g_handles.purge();
        sgfx::shutdown_typo_subsystem();
        sgfx::g_total_ram_bytes.store(0, std::memory_order_release);
        sgfx::g_cache.store(nullptr, std::memory_order_release);
        sgfx::g_config.store(nullptr, std::memory_order_release);
        sgfx::g_logger.store(nullptr, std::memory_order_release);
    } catch (...) {}
}

SCRIPT_MODULE_TABLE* GetScriptModuleTable() {
    return &sgfx::g_module_table;
}

}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}
