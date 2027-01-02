#include "dsp_dynamics.hpp"
#include "audio_simd.hpp"
#include "dsp_pitch_vocal.hpp"
#include "dsp_denoise.hpp"
#include "dsp_eq.hpp"
#include "dsp_reverb.hpp"
#include "live_bus.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <thread>
#include <vector>

namespace saudio {
LOG_HANDLE* g_logger = nullptr;
}

namespace {

// Thread-local one-shot allocation failure injector for M10 testing
thread_local bool g_inject_oom_once = false;
thread_local size_t g_inject_oom_min_bytes = 0;

} // namespace

void* operator new(std::size_t sz) {
    if (g_inject_oom_once && sz >= g_inject_oom_min_bytes) {
        g_inject_oom_once = false;
        throw std::bad_alloc();
    }
    void* p = std::malloc(sz ? sz : 1);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

constexpr int kSr = 48000;

bool write_temp_ir_wav(const std::wstring& path, const std::vector<float>& l, const std::vector<float>& r, int sr) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const uint32_t n_frames   = static_cast<uint32_t>(std::min(l.size(), r.size()));
    const uint32_t data_bytes = n_frames * 8u; // 32-bit float stereo for exact precision
    const uint32_t riff_size  = 36u + data_bytes;

    uint8_t hdr[44] = {};
    std::memcpy(hdr + 0, "RIFF", 4);
    std::memcpy(hdr + 4, &riff_size, 4);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    uint32_t fmt_sz = 16;
    uint16_t fmt_tag = 3, ch = 2, block_align = 8, bps = 32;
    uint32_t sr32 = static_cast<uint32_t>(sr), byte_rate = sr32 * 8u;
    std::memcpy(hdr + 16, &fmt_sz, 4);
    std::memcpy(hdr + 20, &fmt_tag, 2);
    std::memcpy(hdr + 22, &ch, 2);
    std::memcpy(hdr + 24, &sr32, 4);
    std::memcpy(hdr + 28, &byte_rate, 4);
    std::memcpy(hdr + 32, &block_align, 2);
    std::memcpy(hdr + 34, &bps, 2);
    std::memcpy(hdr + 36, "data", 4);
    std::memcpy(hdr + 40, &data_bytes, 4);

    DWORD written = 0;
    WriteFile(h, hdr, 44, &written, nullptr);

    std::vector<float> pcm(static_cast<size_t>(n_frames) * 2u);
    for (uint32_t i = 0; i < n_frames; ++i) {
        pcm[i * 2 + 0] = l[i];
        pcm[i * 2 + 1] = r[i];
    }
    WriteFile(h, pcm.data(), data_bytes, &written, nullptr);
    CloseHandle(h);
    return written == data_bytes;
}

#define STREAM_CHECK(cond, msg) do { \
    if (!(cond)) { \
        std::printf("[FAIL] line %d: %s (%s)\n", __LINE__, msg, #cond); \
        ++failures; \
    } \
} while (false)

void test_baseline(int& failures) {
    using namespace saudio;
    for (double la : { 0.0, 3.0, 10.0 }) {
        for (double amp : { 1.0, 1.35, 2.0 }) {
            auto d = std::make_unique<DynamicsState>();
            d->reset(kSr);
            DynamicsParams p;
            p.lookahead_ms = la;
            p.ceiling_db   = -0.3;
            std::vector<float> a(kSr + 22), q(kSr + 11);
            for (int i = 0; i < kSr; ++i) {
                a[11 + i] = static_cast<float>(amp * std::sin(kTwoPi * i * 12000.0 / kSr + kPi / 4.0));
            }
            d->process_block(a.data() + 11, nullptr, kSr, kSr, p);
            const auto& t = get_bs1770_true_peak_table();
            simd_true_peak_4x_fir12_block(a.data(), kSr + 11, t.phase1, t.phase2, t.phase3, q.data());
            const double peak = lin_to_db(*std::max_element(q.begin(), q.begin() + kSr));
            STREAM_CHECK(peak <= -0.299 && std::abs(peak - d->last_telemetry().true_peak_dbtp) <= 1.0e-4,
                         "True-peak limiter ceiling and telemetry accuracy");
        }
    }

    for (double scale : { 1.0, 0.01 }) {
        auto d = std::make_unique<DynamicsState>();
        d->reset(kSr);
        DynamicsParams p;
        p.limiter_enable = false;
        std::vector<float> a(kSr * 10);
        for (int i = 0; i < static_cast<int>(a.size()); ++i) {
            a[i] = static_cast<float>(0.1 * (i < 2 * kSr ? 1.0 : scale) * std::sin(kTwoPi * i * 1000.0 / kSr));
        }
        for (int i = 0; i < static_cast<int>(a.size()); i += 480) {
            d->process_block(a.data() + i, nullptr, 480, kSr, p);
        }
        STREAM_CHECK(std::abs(d->last_integrated_lufs() - measure_lufs_mono(a.data(), a.size(), kSr)) <= 1.0e-4,
                     "Dynamics streaming BS.1770 LUFS matches offline");
    }

    std::vector<float> reference;
    for (int n : { 128, 480, 1600, 4800, 127 }) {
        auto ps = std::make_unique<PitchVocalState>();
        ps->reset(kSr);
        PitchVocalParams p;
        p.semitones = 12.0;
        std::vector<float> a(kSr * 2);
        for (int i = 0; i < static_cast<int>(a.size()); ++i) {
            a[i] = static_cast<float>(0.1 * std::sin(kTwoPi * i * 440.0 / kSr + 0.2));
        }
        for (int i = 0; i < static_cast<int>(a.size()); i += n) {
            ps->process_block(a.data() + i, nullptr, std::min(n, static_cast<int>(a.size()) - i), kSr, p);
        }
        if (reference.empty()) reference = a;
        STREAM_CHECK(a == reference && std::count(a.begin() + ps->latency_samples() + 1, a.end(), 0.0f) <= 10,
                     "WSOLA chunk-size invariance");
    }
}

void test_m01_m19_concurrency(int& failures) {
    using namespace saudio;
    auto hub = std::make_unique<AudioLiveBusHub>();
    std::vector<float> blk_lo(256, 0.1f), blk_hi(256, 0.5f);
    std::atomic<bool> stop{ false };
    std::atomic<int> tear_errors{ 0 };

    std::thread writer([&]() {
        for (uint64_t iter = 1; iter <= 400; ++iter) {
            const bool hi = (iter & 1u) != 0;
            const auto& b = hi ? blk_hi : blk_lo;
            hub->ingest_block(b.data(), b.data(), 256, kSr, iter, nullptr, 1, 1, static_cast<int64_t>(iter * 256));
            if ((iter % 37) == 0) hub->reset_peak_hold();
        }
        stop.store(true, std::memory_order_release);
    });

    std::thread reader([&]() {
        while (!stop.load(std::memory_order_acquire)) {
            Aul2AudioLiveBus snap{};
            if (hub->read_snapshot(snap)) {
                if (snap.struct_size != sizeof(Aul2AudioLiveBus) ||
                    !std::isfinite(snap.rms) || !std::isfinite(snap.peak) ||
                    !std::isfinite(snap.lufs_momentary) || !std::isfinite(snap.reserved[0])) {
                    tear_errors.fetch_add(1, std::memory_order_relaxed);
                }
                if (snap.frame_id > 0) {
                    const float expect = ((snap.frame_id & 1u) != 0) ? 0.5f : 0.1f;
                    if (std::fabs(snap.rms - expect) > 0.02f || std::fabs(snap.peak - expect) > 0.02f) {
                        tear_errors.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
        }
    });

    writer.join();
    reader.join();
    STREAM_CHECK(tear_errors.load() == 0, "M01 concurrent LiveBus publish/reset/read has zero tearing");

    // M19: Simulate 8 consecutive read conflicts while publish lock is held -> read_snapshot returns false & preserves sentinel!
    Aul2AudioLiveBus sentinel{};
    STREAM_CHECK(hub->read_snapshot(sentinel), "M19 baseline snapshot read succeeds");
    const float saved_lufs = sentinel.lufs_momentary;
    const float saved_tp   = sentinel.reserved[1];
    {
        auto held = hub->lock_publish_for_test();
        bool ok_busy = hub->read_snapshot(sentinel);
        STREAM_CHECK(!ok_busy, "M19 read_snapshot fails cleanly when 8 try_lock attempts are contended");
        STREAM_CHECK(sentinel.lufs_momentary == saved_lufs && sentinel.reserved[1] == saved_tp,
                     "M19 failed snapshot read does NOT overwrite caller struct with bogus 0 LUFS / 0 dBTP");
    }
}

void test_m02_m03_m04_live_mir(int& failures) {
    using namespace saudio;
    // M02: Chained transparent filters (EQ+Dyn), interleaved tracks, backward seek, SR switch
    {
        auto hub_single = std::make_unique<AudioLiveBusHub>();
        auto hub_chain  = std::make_unique<AudioLiveBusHub>();
        constexpr int total = 48000;
        std::vector<float> sig(total);
        for (int i = 0; i < total; ++i) {
            sig[i] = 0.25f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / kSr));
        }

        for (int pos = 0; pos < total; pos += 1024) {
            const int cnt = std::min(1024, total - pos);
            hub_single->ingest_block(sig.data() + pos, sig.data() + pos, cnt, kSr, static_cast<uint64_t>(pos),
                                     nullptr, 10, 101, pos);
            hub_chain->ingest_block(sig.data() + pos, sig.data() + pos, cnt, kSr, static_cast<uint64_t>(pos),
                                    nullptr, 10, 101, pos);
            hub_chain->ingest_block(sig.data() + pos, sig.data() + pos, cnt, kSr, static_cast<uint64_t>(pos),
                                    nullptr, 10, 102, pos);
            hub_chain->ingest_block(sig.data() + pos, sig.data() + pos, cnt, kSr, static_cast<uint64_t>(pos + 5000),
                                    nullptr, 20, 201, pos + 5000);
        }

        STREAM_CHECK(std::fabs(hub_single->active_stream_time_sec(10) - 1.0) < 1.0e-6, "M02 single filter time == 1.0s");
        STREAM_CHECK(std::fabs(hub_chain->active_stream_time_sec(10)  - 1.0) < 1.0e-6, "M02 chained EQ+Dyn advances by n/sr, NOT 2n/sr");
        STREAM_CHECK(std::fabs(hub_chain->active_stream_time_sec(20)  - 1.0) < 1.0e-6, "M02 interleaved track 2 keeps independent 1.0s clock");

        hub_chain->ingest_block(sig.data(), sig.data(), 1024, kSr, 0, nullptr, 10, 101, 0);
        STREAM_CHECK(std::fabs(hub_chain->active_stream_time_sec(10) - (1024.0 / kSr)) < 1.0e-6,
                     "M02 backward seek resets stream clock cleanly");

        hub_chain->ingest_block(sig.data(), sig.data(), 1024, 96000, 1024, nullptr, 10, 101, 1024);
        STREAM_CHECK(std::fabs(hub_chain->active_stream_time_sec(10) - (1024.0 / 96000.0)) < 1.0e-6,
                     "M02 sample-rate change resets stream clock & history cleanly");
    }

    // M03: Exact 256-sample hop equivalence across 64, 256, 300, 2048 chunk sizes
    {
        constexpr int total = 48000;
        std::vector<float> clicks(total, 0.0f);
        for (int b = 0; b < 2; ++b) {
            const int st = b * 24000;
            for (int k = 0; k < 2000 && st + k < total; ++k) {
                clicks[st + k] = 0.8f * std::exp(-static_cast<float>(k) / 400.0f)
                               * static_cast<float>(std::sin(kTwoPi * 120.0 * k / kSr));
            }
        }

        Aul2AudioLiveBus ref_bus{};
        double ref_time = 0.0;
        bool has_ref = false;
        for (int chunk : { 64, 256, 300, 2048 }) {
            auto hub = std::make_unique<AudioLiveBusHub>();
            for (int pos = 0; pos < total; pos += chunk) {
                const int cnt = std::min(chunk, total - pos);
                hub->ingest_block(clicks.data() + pos, clicks.data() + pos, cnt, kSr,
                                  static_cast<uint64_t>(pos), nullptr, 1, 1, pos);
            }
            Aul2AudioLiveBus snap{};
            hub->read_snapshot(snap);
            const double t_sec = hub->active_stream_time_sec(1);
            if (!has_ref) {
                ref_bus = snap;
                ref_time = t_sec;
                has_ref = true;
            } else {
                STREAM_CHECK(std::fabs(t_sec - ref_time) < 1.0e-6, "M03 time invariant across chunk sizes");
                STREAM_CHECK(std::fabs(snap.beat   - ref_bus.beat)   < 1.0e-5f &&
                             std::fabs(snap.onset  - ref_bus.onset)  < 1.0e-5f &&
                             std::fabs(snap.bass   - ref_bus.bass)   < 1.0e-5f &&
                             std::fabs(snap.mid    - ref_bus.mid)    < 1.0e-5f &&
                             std::fabs(snap.treble - ref_bus.treble) < 1.0e-5f,
                             "M03 Live MIR beat/onset/bands identical across 64/256/300/2048 chunks");
            }
        }
    }

    // M04: YIN pitch tracker 65 / 80 / 150 / 440 Hz across 44.1 / 48 / 96 kHz
    {
        for (int test_sr : { 44100, 48000, 96000 }) {
            for (double hz : { 65.0, 80.0, 150.0, 440.0 }) {
                auto hub = std::make_unique<AudioLiveBusHub>();
                const int len = test_sr / 4;
                std::vector<float> tone(static_cast<size_t>(len));
                for (int i = 0; i < len; ++i) {
                    tone[static_cast<size_t>(i)] = 0.45f * static_cast<float>(std::sin(kTwoPi * hz * i / test_sr))
                                                 + 0.15f * static_cast<float>(std::sin(kTwoPi * 2.0 * hz * i / test_sr));
                }
                for (int pos = 0; pos < len; pos += 512) {
                    const int cnt = std::min(512, len - pos);
                    hub->ingest_block(tone.data() + pos, tone.data() + pos, cnt, test_sr,
                                      static_cast<uint64_t>(pos), nullptr, 1, 1, pos);
                }
                Aul2AudioLiveBus snap{};
                hub->read_snapshot(snap);
                const double rel_err = std::fabs(static_cast<double>(snap.pitch_hz) - hz) / hz;
                STREAM_CHECK(rel_err < 0.02, "M04 YIN pitch tracks 65/80/150/440Hz accurately at 44.1/48/96kHz");
            }
        }
    }
}

void test_m06_m07_m10_m11_m19_dynamics(int& failures) {
    using namespace saudio;
    // M06: LUFS gating alignment (2s loud + 8s quiet -40 dB) between LiveBus, Dynamics & Offline
    {
        constexpr int total = kSr * 10;
        std::vector<float> in_l(total), in_r(total);
        for (int i = 0; i < total; ++i) {
            const double amp = (i < 2 * kSr) ? 0.25 : 0.0025;
            const float s = static_cast<float>(amp * std::sin(kTwoPi * 1000.0 * i / kSr));
            in_l[i] = s;
            in_r[i] = s;
        }
        const double offline_in = measure_lufs_stereo(in_l.data(), in_r.data(), total, kSr);

        auto hub_eq = std::make_unique<AudioLiveBusHub>();
        for (int pos = 0; pos < total; pos += 480) {
            hub_eq->ingest_block(in_l.data() + pos, in_r.data() + pos, 480, kSr,
                                 static_cast<uint64_t>(pos), nullptr, 1, 1, pos);
        }
        Aul2AudioLiveBus bus_eq{};
        hub_eq->read_snapshot(bus_eq);
        STREAM_CHECK(std::fabs(static_cast<double>(bus_eq.reserved[0]) - offline_in) < 0.05,
                     "M06 LiveBus uses BS.1770 400ms overlapping + relative gating matching offline");

        auto dyn     = std::make_unique<DynamicsState>();
        auto hub_dyn = std::make_unique<AudioLiveBusHub>();
        dyn->reset(kSr);
        DynamicsParams dp{};
        dp.lufs_enable    = true;
        dp.lufs_target    = -14.0;
        dp.limiter_enable = true;
        dp.ceiling_db     = -0.3;
        std::vector<float> out_l = in_l, out_r = in_r;
        for (int pos = 0; pos < total; pos += 480) {
            dyn->process_block(out_l.data() + pos, out_r.data() + pos, 480, kSr, dp, 10, pos);
            DynamicsTelemetry dt = dyn->last_telemetry();
            hub_dyn->ingest_block(out_l.data() + pos, out_r.data() + pos, 480, kSr,
                                  static_cast<uint64_t>(pos), &dt, 1, 10, pos);
        }
        const double offline_out = measure_lufs_stereo(out_l.data(), out_r.data(), total, kSr);
        Aul2AudioLiveBus bus_dyn{};
        hub_dyn->read_snapshot(bus_dyn);
        STREAM_CHECK(std::fabs(dyn->last_integrated_lufs() - offline_out) < 0.05,
                     "M06 Dynamics integrated LUFS matches offline measurement of final post-norm/post-limiter output");
        STREAM_CHECK(std::fabs(static_cast<double>(bus_dyn.reserved[0]) - offline_out) < 0.05,
                     "M06 LiveBus integrated LUFS matches offline measurement of final post-norm/post-limiter output");
    }

    // M07: Sidechain bus expiration/release, receiver-first order, backward seek, multi-source
    {
        sidechain_bus_reset_all();
        auto sender1  = std::make_unique<DynamicsState>();
        auto sender2  = std::make_unique<DynamicsState>();
        auto receiver = std::make_unique<DynamicsState>();
        sender1->reset(kSr); sender2->reset(kSr); receiver->reset(kSr);

        DynamicsParams ps{}, pr{};
        ps.limiter_enable = false; ps.sc_mode = SidechainMode::SendToBus;   ps.sc_bus = 1;
        pr.limiter_enable = false; pr.sc_mode = SidechainMode::DuckFromBus; pr.sc_bus = 1;
        pr.sc_thresh_db = -24.0; pr.sc_depth_db = 12.0; pr.sc_attack_ms = 5.0; pr.sc_release_ms = 40.0;

        auto make_tone = [&](int n, float amp) {
            std::vector<float> v(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) v[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(kTwoPi * 400.0 * i / kSr));
            return v;
        };

        for (int b = 0; b < 4; ++b) {
            auto ks = make_tone(1024, 0.8f);
            auto rd = make_tone(1024, 0.5f);
            sender1->process_block(ks.data(), nullptr, 1024, kSr, ps, 101, b * 1024);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, b * 1024);
        }
        STREAM_CHECK(receiver->last_telemetry().gain_reduction_db > 6.0, "M07 sidechain ducks while sender is active");

        for (int b = 4; b < 24; ++b) {
            auto rd = make_tone(1024, 0.5f);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, b * 1024);
        }
        STREAM_CHECK(receiver->last_telemetry().gain_reduction_db < 0.5, "M07 sidechain releases back to 0 dB after sender stops");

        sidechain_bus_reset_all();
        sender1->reset(kSr); receiver->reset(kSr);
        for (int b = 0; b < 6; ++b) {
            auto rd = make_tone(1024, 0.5f);
            auto ks = make_tone(1024, 0.8f);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, b * 1024);
            sender1->process_block(ks.data(), nullptr, 1024, kSr, ps, 101, b * 1024);
        }
        STREAM_CHECK(receiver->last_telemetry().gain_reduction_db > 6.0, "M07 receiver-first execution ducks cleanly");
        for (int b = 6; b < 28; ++b) {
            auto rd = make_tone(1024, 0.5f);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, b * 1024);
        }
        STREAM_CHECK(receiver->last_telemetry().gain_reduction_db < 0.5, "M07 receiver-first releases when sender stops");

        sidechain_bus_reset_all();
        sender1->reset(kSr); receiver->reset(kSr);
        {
            auto ks = make_tone(1024, 0.9f);
            sender1->process_block(ks.data(), nullptr, 1024, kSr, ps, 101, 4096);
            auto rd = make_tone(1024, 0.5f);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, 0);
            STREAM_CHECK(receiver->last_telemetry().gain_reduction_db < 0.05, "M07 backward seek does not falsely duck");
        }

        sidechain_bus_reset_all();
        sender1->reset(kSr); sender2->reset(kSr); receiver->reset(kSr);
        for (int b = 0; b < 5; ++b) {
            auto k_hi = make_tone(1024, 0.8f);
            auto k_lo = make_tone(1024, 0.01f);
            auto rd   = make_tone(1024, 0.5f);
            sender1->process_block(k_hi.data(), nullptr, 1024, kSr, ps, 101, b * 1024);
            sender2->process_block(k_lo.data(), nullptr, 1024, kSr, ps, 102, b * 1024);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, b * 1024);
        }
        STREAM_CHECK(receiver->last_telemetry().gain_reduction_db > 6.0, "M07 multi-source bus takes loud source max");
        for (int b = 5; b < 28; ++b) {
            auto k_lo = make_tone(1024, 0.01f);
            auto rd   = make_tone(1024, 0.5f);
            sender2->process_block(k_lo.data(), nullptr, 1024, kSr, ps, 102, b * 1024);
            receiver->process_block(rd.data(), nullptr, 1024, kSr, pr, 201, b * 1024);
        }
        STREAM_CHECK(receiver->last_telemetry().gain_reduction_db < 0.5, "M07 multi-source releases when loud source stops");
        sidechain_bus_reset_all();
    }

    // M10: Allocation failure injection -> no std::terminate, preserves samples, next block recovers
    {
        auto d = std::make_unique<DynamicsState>();
        DynamicsParams p{};
        p.limiter_enable = true;

        std::vector<float> orig(1024);
        for (int i = 0; i < 1024; ++i) orig[static_cast<size_t>(i)] = 0.3f * static_cast<float>(std::sin(kTwoPi * 500.0 * i / kSr));
        std::vector<float> work = orig;

        g_inject_oom_min_bytes = 64000;
        g_inject_oom_once      = true;
        d->process_block(work.data(), nullptr, 1024, kSr, p);
        g_inject_oom_once = false;

        STREAM_CHECK(work == orig, "M10 bad_alloc during Dynamics preserves original audio samples untouched");
        STREAM_CHECK(!d->is_initialized() && d->alloc_failure_count() >= 1u,
                     "M10 bad_alloc marks uninitialized and records failure");

        d->process_block(work.data(), nullptr, 1024, kSr, p);
        STREAM_CHECK(d->is_initialized(), "M10 next block after OOM recovers and initializes cleanly");
    }

    // M11: Limiter lookahead parameter sweep in 64-sample blocks
    {
        auto d = std::make_unique<DynamicsState>();
        d->reset(kSr);
        DynamicsParams p{};
        p.limiter_enable = true;
        p.ceiling_db     = -0.3;
        p.lookahead_ms   = 3.0;

        constexpr int total = 4800;
        constexpr int blk   = 64;
        std::vector<float> sig(total);
        for (int i = 0; i < total; ++i) {
            sig[static_cast<size_t>(i)] = 0.5f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / kSr));
        }
        const int imp_pos[3] = { 1000, 2200, 3400 };
        for (int pos : imp_pos) sig[static_cast<size_t>(pos)] = 1.8f;

        const double la_seq[5] = { 3.0, 4.0, 2.0, 5.0, 3.5 };
        int step = 0;
        for (int pos = 0; pos < total; pos += blk) {
            p.lookahead_ms = la_seq[(step++) % 5];
            const int cnt = std::min(blk, total - pos);
            d->process_block(sig.data() + pos, nullptr, cnt, kSr, p);
        }

        int max_zero_run = 0, cur_zero_run = 0;
        float max_out = 0.0f;
        for (int i = 400; i < total; ++i) {
            const float a = std::fabs(sig[static_cast<size_t>(i)]);
            max_out = std::max(max_out, a);
            if (a < 1.0e-3f) {
                ++cur_zero_run;
                max_zero_run = std::max(max_zero_run, cur_zero_run);
            } else {
                cur_zero_run = 0;
            }
        }
        STREAM_CHECK(max_zero_run < 16 && max_out <= 0.97f && max_out > 0.45f,
                     "M11 lookahead sweep produces zero empty holes and respects ceiling");
    }

    // M19: Reset generation propagates from LiveBus reset_peak_hold() into DynamicsState
    {
        auto hub       = std::make_unique<AudioLiveBusHub>();
        auto dyn_reset = std::make_unique<DynamicsState>();
        auto dyn_fresh = std::make_unique<DynamicsState>();
        dyn_reset->reset(kSr);
        dyn_fresh->reset(kSr);
        DynamicsParams dp{};
        dp.limiter_enable = false;

        std::vector<float> loud(kSr), quiet(kSr);
        for (int i = 0; i < kSr; ++i) {
            loud[static_cast<size_t>(i)]  = 0.50f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / kSr));
            quiet[static_cast<size_t>(i)] = 0.05f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / kSr));
        }
        for (int pos = 0; pos < kSr; pos += 480) {
            dyn_reset->process_block(loud.data() + pos, nullptr, 480, kSr, dp, 1, pos);
            DynamicsTelemetry dt = dyn_reset->last_telemetry();
            hub->ingest_block(loud.data() + pos, nullptr, 480, kSr, static_cast<uint64_t>(pos), &dt, 1, 1, pos);
        }
        STREAM_CHECK(dyn_reset->last_integrated_lufs() > -12.0, "M19 pre-reset integrated LUFS is loud");

        hub->reset_peak_hold();

        std::vector<float> q1 = quiet, q2 = quiet;
        for (int pos = 0; pos < kSr; pos += 480) {
            dyn_reset->process_block(q1.data() + pos, nullptr, 480, kSr, dp, 1, kSr + pos);
            DynamicsTelemetry dt = dyn_reset->last_telemetry();
            hub->ingest_block(q1.data() + pos, nullptr, 480, kSr, static_cast<uint64_t>(kSr + pos), &dt, 1, 1, kSr + pos);
            dyn_fresh->process_block(q2.data() + pos, nullptr, 480, kSr, dp, 2, pos);
        }
        Aul2AudioLiveBus snap{};
        hub->read_snapshot(snap);
        STREAM_CHECK(std::fabs(dyn_reset->last_integrated_lufs() - dyn_fresh->last_integrated_lufs()) < 0.05,
                     "M19 Dynamics integrated LUFS matches fresh meter after LiveBus reset_peak_hold");
        STREAM_CHECK(std::fabs(static_cast<double>(snap.reserved[0]) - dyn_fresh->last_integrated_lufs()) < 0.05,
                     "M19 LiveBus integrated LUFS matches fresh meter after reset_peak_hold");
    }
}

void test_m08_m09_m12_m13_dsp(int& failures) {
    using namespace saudio;
    // M08: Spectral De-Noise dry/wet impulse alignment (0%, 50%, 100% at 0 dB reduction)
    for (int blk : { 127, 512 }) {
        for (double mix : { 0.0, 0.5, 1.0 }) {
            auto dn = std::make_unique<SpectralDenoiseState>();
            dn->reset(kSr);
            SpectralDenoiseParams p{};
            p.reduction_db = 0.0;
            p.wet_mix      = mix;

            std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
            l[0] = 1.0f;
            r[0] = 1.0f;
            for (int pos = 0; pos < 4096; pos += blk) {
                const int cnt = std::min(blk, 4096 - pos);
                dn->process_block(l.data() + pos, r.data() + pos, cnt, kSr, p);
            }
            const int lag = dn->latency_samples();
            float max_other = 0.0f;
            for (int i = 0; i < 4096; ++i) {
                if (i != lag) max_other = std::max(max_other, std::fabs(l[static_cast<size_t>(i)]));
            }
            STREAM_CHECK(lag == 1024 && std::fabs(l[static_cast<size_t>(lag)] - 1.0f) < 1.0e-3f && max_other < 1.0e-3f,
                         "M08 denoise 0/50/100% wet/dry at 0 dB produces single coherent unit impulse at 1024");
        }
    }

    // M09: Spectral De-Noise minimum-statistics 180-frame window consumes valley before reset
    {
        auto dn = std::make_unique<SpectralDenoiseState>();
        dn->reset(kSr);
        SpectralDenoiseParams p{};
        p.reduction_db = 24.0;
        p.sensitivity  = 1.5;
        p.floor_db     = -40.0;
        p.smooth       = 0.85;
        p.wet_mix      = 1.0;

        constexpr int kHop = 256;
        int phase_idx = 0;
        auto run_frame = [&](float amp_1k, bool learn) {
            p.learn_noise = learn;
            std::vector<float> buf(kHop);
            for (int i = 0; i < kHop; ++i) {
                buf[static_cast<size_t>(i)] = amp_1k * static_cast<float>(std::sin(kTwoPi * 1000.0 * (phase_idx++) / kSr));
            }
            dn->process_block(buf.data(), nullptr, kHop, kSr, p);
            return buf;
        };

        for (int f = 0; f < 30; ++f) run_frame(0.5f, true);
        for (int f = 0; f < 120; ++f) run_frame(0.01f, false);
        std::vector<float> last_out;
        for (int f = 0; f < 65; ++f) last_out = run_frame(0.4f, false);
        float pk = 0.0f;
        for (float v : last_out) pk = std::max(pk, std::fabs(v));
        STREAM_CHECK(pk > 0.25f, "M09 minimum-statistics window consumes valley minimum before resetting");
    }

    // M12: EQ bypass clears biquad state (HPF 20 Hz, LPF 22 kHz, Tilt 0.0)
    {
        auto eq = std::make_unique<ParametricEqState>();
        eq->reset(kSr);
        ParametricEqParams p{};
        p.hpf_hz      = 250.0;
        p.lpf_hz      = 3000.0;
        p.tilt_db_oct = 4.0;

        std::vector<float> blk(512, 0.0f);
        blk[511] = 1.0f;
        eq->process_block(blk.data(), nullptr, 512, kSr, p);

        p.hpf_hz      = 20.0;
        p.lpf_hz      = 22000.0;
        p.tilt_db_oct = 0.0;
        std::vector<float> sil(48000, 0.0f);
        eq->process_block(sil.data(), nullptr, 48000, kSr, p);

        p.hpf_hz      = 250.0;
        p.lpf_hz      = 3000.0;
        p.tilt_db_oct = 4.0;
        std::vector<float> after(1024, 0.0f);
        eq->process_block(after.data(), nullptr, 1024, kSr, p);
        float max_pop = 0.0f;
        for (float v : after) max_pop = std::max(max_pop, std::fabs(v));
        STREAM_CHECK(max_pop < 1.0e-6f, "M12 EQ re-enabling HPF/LPF/Tilt after bypass silence emits zero stale tail");
    }

    // M13: WSOLA Pitch Shifter +12 -> 0 (long silence) -> +12 & reverse 0 -> 0(sil) -> +12
    {
        auto pv = std::make_unique<PitchVocalState>();
        pv->reset(kSr);
        PitchVocalParams p{};

        p.semitones = 12.0;
        std::vector<float> loud(24000);
        for (int i = 0; i < 24000; ++i) loud[static_cast<size_t>(i)] = 0.6f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / kSr));
        pv->process_block(loud.data(), nullptr, 24000, kSr, p);

        p.semitones = 0.0;
        std::vector<float> sil(48000, 0.0f);
        pv->process_block(sil.data(), nullptr, 48000, kSr, p);

        p.semitones = 12.0;
        std::vector<float> post(8192, 0.0f);
        pv->process_block(post.data(), nullptr, 8192, kSr, p);
        float max_leak = 0.0f;
        for (float v : post) max_leak = std::max(max_leak, std::fabs(v));
        STREAM_CHECK(max_leak < 1.0e-6f, "M13 pitch +12 -> 0(silence) -> +12 replays zero pre-silence audio");

        pv->reset(kSr);
        p.semitones = 0.0;
        for (int i = 0; i < 24000; ++i) loud[static_cast<size_t>(i)] = 0.6f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / kSr));
        pv->process_block(loud.data(), nullptr, 24000, kSr, p);
        std::fill(sil.begin(), sil.end(), 0.0f);
        pv->process_block(sil.data(), nullptr, 48000, kSr, p);
        p.semitones = 12.0;
        std::fill(post.begin(), post.end(), 0.0f);
        pv->process_block(post.data(), nullptr, 8192, kSr, p);
        max_leak = 0.0f;
        for (float v : post) max_leak = std::max(max_leak, std::fabs(v));
        STREAM_CHECK(max_leak < 1.0e-6f, "M13 reverse 0(loud) -> 0(silence) -> +12 replays zero pre-silence audio");
    }
}

void test_m14_m15_m16_reverb(int& failures) {
    using namespace saudio;
    auto render_impulse = [&](double room_size, ReverbIrPreset preset, const std::wstring& wav_path, HadamardReverbState& st) {
        ReverbParams rp{};
        rp.engine       = ReverbEngine::FftConvolution;
        rp.ir_preset    = preset;
        rp.ir_wav_path  = wav_path;
        rp.pre_delay_ms = 0.0;
        rp.room_size    = room_size;
        rp.rt60_sec     = 1.5;
        rp.hf_damping   = 0.30;
        rp.wet_mix      = 1.0;
        rp.stereo_width = 1.0;
        rp.haas_ms      = 0.0;
        std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
        l[0] = 1.0f; r[0] = 1.0f;
        st.process_block(l.data(), r.data(), 4096, kSr, rp);
        return l;
    };

    // M14: Reverb cache key consistency & failed file fallback
    {
        clear_reverb_ir_cache();
        auto st_ab   = std::make_unique<HadamardReverbState>();
        auto st_ba   = std::make_unique<HadamardReverbState>();
        auto st_cold = std::make_unique<HadamardReverbState>();

        auto a1 = render_impulse(1.00, ReverbIrPreset::ConcertHall, L"", *st_ab);
        st_ab->reset(kSr);
        auto b_from_ab = render_impulse(1.01, ReverbIrPreset::ConcertHall, L"", *st_ab);

        clear_reverb_ir_cache();
        auto b_from_ba = render_impulse(1.01, ReverbIrPreset::ConcertHall, L"", *st_ba);
        st_ba->reset(kSr);
        auto a2 = render_impulse(1.00, ReverbIrPreset::ConcertHall, L"", *st_ba);

        clear_reverb_ir_cache();
        auto b_cold = render_impulse(1.01, ReverbIrPreset::ConcertHall, L"", *st_cold);

        STREAM_CHECK(b_from_ab == b_cold && b_from_ba == b_cold, "M14 A->B, B->A, and cold-start B produce bit-identical output");
        STREAM_CHECK(a1 == a2 && a1 != b_cold, "M14 room_size 1.00 vs 1.01 do NOT collide in IR cache");

        clear_reverb_ir_cache();
        auto st_fb = std::make_unique<HadamardReverbState>();
        const std::wstring missing = L"Z:\\nonexistent_audiokit_m14_ir.wav";
        auto hall_fb = render_impulse(1.0, ReverbIrPreset::ConcertHall, missing, *st_fb);
        st_fb->reset(kSr);
        auto cath_fb = render_impulse(1.0, ReverbIrPreset::Cathedral, missing, *st_fb);
        STREAM_CHECK(hall_fb != cath_fb, "M14 broken IR path fallback does NOT lock cache key across preset switch");
    }

    // M15 & M16: IR switch tail reset, Haas silence sync, 48/96/192/384 kHz pre-delay & Haas
    {
        wchar_t tmp_dir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_dir);
        const DWORD pid = GetCurrentProcessId();
        wchar_t f1[MAX_PATH]{}, f2[MAX_PATH]{};
        swprintf_s(f1, L"%lsaul2_m15_tail_%lu.wav", tmp_dir, static_cast<unsigned long>(pid));
        swprintf_s(f2, L"%lsaul2_m15_notail_%lu.wav", tmp_dir, static_cast<unsigned long>(pid));

        std::vector<float> ir1(512, 0.0f), ir2(512, 0.0f);
        ir1[0] = 0.5f; ir1[256] = 1.0f;
        ir2[0] = 0.5f;
        STREAM_CHECK(write_temp_ir_wav(f1, ir1, ir1, kSr), "M15 wrote IR1");
        STREAM_CHECK(write_temp_ir_wav(f2, ir2, ir2, kSr), "M15 wrote IR2");

        clear_reverb_ir_cache();
        auto rev = std::make_unique<HadamardReverbState>();
        rev->reset(kSr);
        ReverbParams rp{};
        rp.engine       = ReverbEngine::FftConvolution;
        rp.ir_wav_path  = f1;
        rp.pre_delay_ms = 0.0;
        rp.wet_mix      = 1.0;
        rp.stereo_width = 1.0;
        rp.haas_ms      = 0.0;

        std::vector<float> b0(256, 0.0f), b0r(256, 0.0f);
        b0[0] = 1.0f; b0r[0] = 1.0f;
        rev->process_block(b0.data(), b0r.data(), 256, kSr, rp);

        rp.ir_wav_path = f2;
        std::vector<float> b1(256, 0.0f), b1r(256, 0.0f);
        rev->process_block(b1.data(), b1r.data(), 256, kSr, rp);
        float bleed = 0.0f;
        for (float v : b1) bleed = std::max(bleed, std::fabs(v));
        STREAM_CHECK(bleed < 1.0e-5f, "M15 switching IR at sample 256 resets tail_out with zero bleed");

        for (ReverbEngine eng : { ReverbEngine::FftConvolution, ReverbEngine::HadamardFdn }) {
            rev->reset(kSr);
            rp.engine      = eng;
            rp.ir_wav_path = f2;
            rp.rt60_sec    = 0.15;
            rp.haas_ms     = 10.0;
            std::vector<float> hl(4096, 0.0f), hr(4096, 0.0f);
            hl[0] = 1.0f; hr[0] = 1.0f;
            rev->process_block(hl.data(), hr.data(), 4096, kSr, rp);

            rp.haas_ms = 0.0;
            std::vector<float> sl(kSr * 3, 0.0f), sr_v(kSr * 3, 0.0f);
            rev->process_block(sl.data(), sr_v.data(), kSr * 3, kSr, rp);

            rp.haas_ms = 10.0;
            std::vector<float> pl(2048, 0.0f), pr(2048, 0.0f);
            rev->process_block(pl.data(), pr.data(), 2048, kSr, rp);
            float max_haas_leak = 0.0f;
            for (int i = 0; i < 2048; ++i) {
                max_haas_leak = std::max({ max_haas_leak, std::fabs(pl[static_cast<size_t>(i)]), std::fabs(pr[static_cast<size_t>(i)]) });
            }
            STREAM_CHECK(max_haas_leak < 1.0e-5f, "M15 Haas 10ms->0ms(silence)->10ms replays zero stale wet audio");
        }

        for (int test_sr : { 48000, 96000, 192000, 384000 }) {
            std::vector<float> unit_ir(256, 0.0f);
            unit_ir[0] = 1.0f;
            wchar_t fu[MAX_PATH]{};
            swprintf_s(fu, L"%lsaul2_m16_unit_%lu_%d.wav", tmp_dir, static_cast<unsigned long>(pid), test_sr);
            STREAM_CHECK(write_temp_ir_wav(fu, unit_ir, unit_ir, test_sr), "M16 wrote unit IR");

            clear_reverb_ir_cache();
            auto r16 = std::make_unique<HadamardReverbState>();
            r16->reset(test_sr);
            ReverbParams rp16{};
            rp16.engine       = ReverbEngine::FftConvolution;
            rp16.ir_wav_path  = fu;
            rp16.pre_delay_ms = 200.0;
            rp16.haas_ms      = 30.0;
            rp16.wet_mix      = 1.0;
            rp16.stereo_width = 1.0;

            const int expect_l = static_cast<int>(std::lround(0.200 * test_sr));
            const int expect_r = expect_l + static_cast<int>(std::lround(0.030 * test_sr));
            const int total16  = expect_r + 128;
            std::vector<float> l16(static_cast<size_t>(total16), 0.0f), r16_buf(static_cast<size_t>(total16), 0.0f);
            l16[0] = 1.0f; r16_buf[0] = 1.0f;
            r16->process_block(l16.data(), r16_buf.data(), total16, test_sr, rp16);

            int peak_l_idx = static_cast<int>(std::max_element(l16.begin(), l16.end()) - l16.begin());
            int peak_r_idx = static_cast<int>(std::max_element(r16_buf.begin(), r16_buf.end()) - r16_buf.begin());
            STREAM_CHECK(peak_l_idx == expect_l && std::fabs(l16[static_cast<size_t>(peak_l_idx)] - 1.0f) < 1.0e-3f,
                         "M16 200ms pre-delay exact at 48/96/192/384 kHz");
            STREAM_CHECK(peak_r_idx == expect_r && std::fabs(r16_buf[static_cast<size_t>(peak_r_idx)] - 1.0f) < 1.0e-3f,
                         "M16 30ms Haas delay exact at 48/96/192/384 kHz");
            DeleteFileW(fu);
        }

        DeleteFileW(f1);
        DeleteFileW(f2);
        clear_reverb_ir_cache();
    }
}

} // namespace

int main() {
    int failures = 0;
    test_baseline(failures);
    test_m01_m19_concurrency(failures);
    test_m02_m03_m04_live_mir(failures);
    test_m06_m07_m10_m11_m19_dynamics(failures);
    test_m08_m09_m12_m13_dsp(failures);
    test_m14_m15_m16_reverb(failures);

    if (failures == 0) {
        std::puts("AudioKit stream & M01-M19 DSP regression checks passed");
    } else {
        std::printf("AudioKit stream tests FAILED: %d failures\n", failures);
    }
    return failures;
}
