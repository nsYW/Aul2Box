// Standalone test. Link audio_mir.obj and the isolated audio_simd_avx2.obj.
#include "../src/audio_mir.hpp"
#include <cassert>
#include <random>

namespace saudio { std::atomic<DWORD> g_host_ver{kVerCacheAudioFile}; }

namespace {
using namespace saudio;
constexpr int sr = 48000;
std::vector<float> samples(8 * sr);
int decodes = 0;

void generate(int pattern) {
    std::fill(samples.begin(), samples.end(), 0.f);
    std::mt19937 eng(5);
    std::uniform_real_distribution<double> noise(-1.,1.);
    for (int b=0; b<16; ++b) {
        const int kind = pattern==3 ? b%3 : pattern;
        double phase=0., prev=0.;
        for (int i=0; i<16000; ++i) {
            const double t=double(i)/sr, w=noise(eng);
            phase += kTwoPi*(52.+130.*std::exp(-45.*t))/sr;
            double value=0.;
            if (kind==0 || kind==4) {
                value += .85*std::exp(-22*t)*std::sin(phase);
                if (i<144) value += .35*std::exp(-t*600)*std::sin(kTwoPi*1800*t);
            }
            if (kind==1) value += .55*std::exp(-30*t)*(w+std::sin(kTwoPi*205*t));
            if (kind==2 || kind==4) value += .3*std::exp(-65*t)*(w-prev);
            if (kind==5) {
                for (double f : {261.626,329.63,392.}) value += .3*std::sin(kTwoPi*f*t);
            }
            samples[b*sr/2+i] = static_cast<float>(value);
            prev=w;
        }
    }
}
}

int main() {
    using namespace saudio;
    const auto saved = get_mir_settings();
    set_mir_settings({45, 260, true, 150, 8});
    const auto applied = get_mir_settings();
    assert(applied.bpm_min == 45 && applied.bpm_max == 260 && applied.prefer_high_bpm);
    assert(applied.beat_sensitivity == 150 && applied.cache_limit_mb == 8);
    set_mir_settings(saved);
    std::vector<double> y(2048);
    assert(estimate_pitch_hz(y,sr)==0.);
    for (int i=0; i<2048; ++i) y[i]=std::sin(kTwoPi*440*i/sr);
    assert(std::abs(estimate_pitch_hz(y,sr)-440.)<1.);
    constexpr size_t expected[][3] = {{16,0,0},{0,16,0},{0,0,16},{6,5,5},{16,0,16},{0,0,0},{0,0,0}};
    for (int pattern=0; pattern<7; ++pattern) {
        generate(pattern);
        const auto r=analyze_pcm_beats(samples.data(),samples.size(),sr,60.);
        assert(r.kick_times.size()==expected[pattern][0]);
        assert(r.snare_times.size()==expected[pattern][1]);
        assert(r.hat_times.size()==expected[pattern][2]);
        if (pattern<5) {
            assert(r.support>.9 && std::abs(r.bpm-120.)<.5 && r.onset_times.size()==16);
        } else if (pattern==5) {
            assert(r.key_root==0 && !r.key_minor);
        } else {
            assert(r.onset_times.empty() && r.beat_times.empty() && r.bpm==0.);
        }
    }

    generate(0);
    CACHE_HANDLE cache{};
    cache.get_audio_file_info=[](LPCWSTR,AUDIO_INFO* ai,int) {
        ++decodes;
        ai->sample_num=8*sr;
        ai->rate=sr;
        ai->channel=1;
        return true;
    };
    cache.get_audio_file_data=[](LPCWSTR,int,int64_t start,int n,float* left,float*) {
        std::copy_n(samples.data()+start,n,left);
        return n;
    };
    // Use this executable as an existing file for the cache key. PCM always
    // comes from the mock decoder. No project or temporary WAV is required.
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr,path,MAX_PATH);
    assert(cached_tempo(path,0,&cache).support>.9);
    const auto result=analyze_media_beats(path,0,&cache,30.);
    assert(result.kick_frames.size()==16 && result.kick_frames[2]==30);
    const double event=result.kick_times[2];
    assert(media_audio_at(path,event+.04,0,1.,&cache).kick>.7);
    assert(media_audio_at(path,event-.04,0,-1.,&cache).kick>.7);
    assert(media_audio_at(path,event+.20,0,1.,&cache).kick==0.);
    assert(media_audio_at(path,event+.20,0,2.,&cache).kick>.3);
    assert(!media_audio_at(path,8.,0,1.,&cache).ok);
    assert(decodes==1);
    clear_tempo_cache();
    assert(media_audio_at(path,.02,0,1.,&cache).bass>.1 && decodes==2);

    // Real-world loud (-6 LUFS) dense synth + 8th-note hi-hat + kick/snare BPM accuracy suite
    const double test_bpms[] = { 92.0, 128.0, 140.0, 174.0, 186.0 };
    for (double target_bpm : test_bpms) {
        std::vector<float> pop(12 * sr, 0.f);
        std::mt19937 rng(42);
        std::uniform_real_distribution<double> u(-1.0, 1.0);
        const double beat_sec = 60.0 / target_bpm;
        const double half_beat = 0.5 * beat_sec;
        double prev_w = 0.0;
        for (size_t i = 0; i < pop.size(); ++i) {
            const double t = static_cast<double>(i) / sr;
            // Loud continuous wall-of-sound pad/chords (simulates brickwall-limited -6 LUFS anime pop)
            double pad = 0.24 * std::sin(kTwoPi * 220.0 * t)
                       + 0.20 * std::sin(kTwoPi * 329.63 * t)
                       + 0.16 * std::sin(kTwoPi * 440.0 * t)
                       + 0.12 * std::sin(kTwoPi * 659.25 * t);
            const double b_pos = t / beat_sec;
            const int b_idx = static_cast<int>(std::floor(b_pos));
            const double dt_b = (b_pos - b_idx) * beat_sec;
            const double dt_8 = std::fmod(t, half_beat);
            const double w = u(rng);
            // Four-on-the-floor / pop kick on beats 0, 2 and snare on beats 1, 3
            double drum = 0.0;
            if ((b_idx % 2) == 0) {
                const double ph_k = kTwoPi * (55.0 * dt_b + 3.0 * (1.0 - std::exp(-45.0 * dt_b)));
                drum += 0.95 * std::exp(-20.0 * dt_b) * std::sin(ph_k);
            } else {
                drum += 0.55 * std::exp(-24.0 * dt_b) * (w + 0.7 * std::sin(kTwoPi * 195.0 * dt_b));
                drum += 0.40 * std::exp(-22.0 * dt_b) * std::sin(kTwoPi * 60.0 * dt_b);
            }
            // Loud 8th-note hi-hats (stress-tests off-beat immunity!)
            drum += 0.26 * std::exp(-60.0 * dt_8) * (w - prev_w);
            prev_w = w;
            // Soft brickwall limiter pushing track toward -6 LUFS
            pop[i] = static_cast<float>(std::tanh(1.5 * (pad + drum)));
        }
        const auto pr = analyze_pcm_beats(pop.data(), pop.size(), sr, 30.0);
        if (!(pr.ok && std::abs(pr.bpm - target_bpm) < 0.75)) {
            std::fprintf(stderr, "BPM mismatch: target=%.2f got=%.2f ok=%d support=%.3f\n",
                         target_bpm, pr.bpm, pr.ok ? 1 : 0, pr.support);
            assert(false);
        }
    }

    // Verify enabled=false clean behavior (zero decodes, empty/idle return)
    {
        clear_tempo_cache();
        const int decodes_before = decodes;
        set_audiokit_enabled(false);
        assert(!is_audiokit_enabled());
        const auto t_dis = cached_tempo(path, 0, &cache);
        assert(t_dis.bpm == 0.0 && t_dis.duration == 0.0 && t_dis.support == 0.0);
        const auto pt_dis = media_audio_at(path, 0.5, 0, 1.0, &cache);
        assert(!pt_dis.ok && pt_dis.rms == 0.0 && pt_dis.beat == 0.0);
        const auto b_dis = analyze_media_beats(path, 0, &cache, 30.0);
        assert(!b_dis.ok && b_dis.beat_times.empty());
        assert(decodes == decodes_before);
        set_audiokit_enabled(true);
        assert(is_audiokit_enabled());
    }

    // Verify real resident-byte cache budget eviction, shrinking cache_limit_mb,
    // oversized-entry non-pinning, and transient decode byte tracking.
    {
        clear_tempo_cache();
        wchar_t tmp_dir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_dir);
        const DWORD pid = GetCurrentProcessId();
        std::vector<std::wstring> temp_files;
        for (int idx = 0; idx < 5; ++idx) {
            wchar_t fbuf[MAX_PATH]{};
            swprintf_s(fbuf, L"%lsaul2_mir_budget_%lu_%d.tmp", tmp_dir, static_cast<unsigned long>(pid), idx);
            HANDLE fh = CreateFileW(fbuf, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(fh != INVALID_HANDLE_VALUE);
            const char tag = static_cast<char>('A' + idx);
            DWORD wr = 0;
            WriteFile(fh, &tag, 1, &wr, nullptr);
            CloseHandle(fh);
            temp_files.emplace_back(fbuf);
        }

        // 15360 Hz => fft_size=512, hop=128, 120 hops/sec.
        // 260s => 31,200 BandPower frames (~500 KB resident each).
        // 600s => 72,000 BandPower frames (~1.15 MB resident, exceeds 1 MB budget alone!).
        static constexpr int kBudgetSr = 15360;
        static size_t g_mock_budget_samples = 260u * kBudgetSr;
        static int    g_budget_decodes      = 0;

        CACHE_HANDLE bcache{};
        bcache.get_audio_file_info = [](LPCWSTR, AUDIO_INFO* ai, int) {
            ++g_budget_decodes;
            ai->sample_num = static_cast<int64_t>(g_mock_budget_samples);
            ai->rate       = kBudgetSr;
            ai->channel    = 1;
            return true;
        };
        bcache.get_audio_file_data = [](LPCWSTR, int, int64_t start, int n, float* left, float*) {
            const int64_t total = static_cast<int64_t>(g_mock_budget_samples);
            const int avail = static_cast<int>(std::min<int64_t>(n, total - start));
            std::fill_n(left, avail, 0.0f);
            // Two isolated impulses (< 3 onsets) keep BandPower frames at full budget size
            // while skipping O(N*lag) long-track ACF sweeps so the budget unit test finishes in <1s.
            for (int64_t hit : { int64_t(kBudgetSr / 2), int64_t(kBudgetSr) }) {
                const int64_t lo = std::max(start, hit);
                const int64_t hi = std::min(start + avail, hit + 64);
                for (int64_t idx = lo; idx < hi; ++idx) {
                    left[idx - start] = 0.8f;
                }
            }
            return avail;
        };

        MirSettings ms = get_mir_settings();
        ms.cache_limit_mb = 2; // 2 MiB budget (~2,097,152 bytes)
        set_mir_settings(ms);

        g_mock_budget_samples = 260u * kBudgetSr; // ~500 KB resident each
        for (int idx = 0; idx < 5; ++idx) {
            auto pt = media_audio_at(temp_files[static_cast<size_t>(idx)], 1.0, 0, 1.0, &bcache);
            assert(pt.ok);
        }

        size_t res_bytes = 0, res_entries = 0, last_dec = 0;
        get_cache_stats(res_bytes, res_entries, last_dec);
        assert(res_entries >= 1 && res_entries < 5);
        assert(res_bytes > 0 && res_bytes <= 2u * 1024u * 1024u);
        assert(last_dec >= g_mock_budget_samples * sizeof(float));

        // Shrink budget 2 MB -> 1 MB: must immediately evict older entries below 1 MiB
        ms.cache_limit_mb = 1;
        set_mir_settings(ms);
        get_cache_stats(res_bytes, res_entries, last_dec);
        assert(res_entries >= 1 && res_entries <= 2);
        assert(res_bytes <= 1u * 1024u * 1024u);

        // Single entry exceeding 1 MiB (~1.15 MiB): must still succeed for caller,
        // evict all other entries, and NOT remain pinned in cache!
        clear_tempo_cache();
        g_mock_budget_samples = 260u * kBudgetSr;
        assert(media_audio_at(temp_files[0], 1.0, 0, 1.0, &bcache).ok);
        get_cache_stats(res_bytes, res_entries, last_dec);
        assert(res_entries == 1);

        g_mock_budget_samples = 600u * kBudgetSr; // ~1.15 MiB > 1 MiB budget
        const auto huge_pt = media_audio_at(temp_files[4], 1.0, 0, 1.0, &bcache);
        assert(huge_pt.ok && huge_pt.tempo.duration > 590.0);
        get_cache_stats(res_bytes, res_entries, last_dec);
        assert(res_entries == 0 && res_bytes == 0);
        assert(last_dec >= g_mock_budget_samples * sizeof(float));

        for (const auto& f : temp_files) {
            DeleteFileW(f.c_str());
        }
        clear_tempo_cache();
        set_mir_settings(saved);
    }

    // M20: (a) Mid-stream decode returning 0 before declared sample_num must NOT be cached as complete,
    //      and must succeed on retry once the decoder recovers.
    {
        clear_tempo_cache();
        static int g_m20_info_calls = 0;
        static bool g_m20_fail_second_chunk = true;
        g_m20_info_calls = 0;
        g_m20_fail_second_chunk = true;

        CACHE_HANDLE pcache{};
        pcache.get_audio_file_info = [](LPCWSTR, AUDIO_INFO* ai, int) {
            ++g_m20_info_calls;
            ai->sample_num = 96000;
            ai->rate       = 48000;
            ai->channel    = 1;
            return true;
        };
        pcache.get_audio_file_data = [](LPCWSTR, int, int64_t start, int n, float* left, float*) {
            if (g_m20_fail_second_chunk && start >= 32768) {
                return 0; // Transient mid-stream failure on chunk #2
            }
            const int avail = static_cast<int>(std::min<int64_t>(n, 96000 - start));
            for (int i = 0; i < avail; ++i) {
                left[i] = 0.25f * static_cast<float>(std::sin(kTwoPi * 440.0 * static_cast<double>(start + i) / 48000.0));
            }
            return avail;
        };

        // Attempt 1: mid-stream failure -> must fail cleanly and NOT cache partial prefix!
        const auto fail_pt = media_audio_at(path, 0.5, 0, 1.0, &pcache);
        assert(!fail_pt.ok);
        size_t rb = 0, re = 0, ld = 0;
        get_cache_stats(rb, re, ld);
        assert(re == 0);
        assert(g_m20_info_calls == 1);

        // Attempt 2: decoder recovers -> must retry (not hit stale empty/partial cache) and succeed!
        g_m20_fail_second_chunk = false;
        const auto ok_pt = media_audio_at(path, 1.5, 0, 1.0, &pcache);
        assert(ok_pt.ok && std::abs(ok_pt.tempo.duration - 2.0) < 1.0e-3);
        assert(g_m20_info_calls == 2);
        get_cache_stats(rb, re, ld);
        assert(re == 1);
        clear_tempo_cache();
    }

    // M20: (b) 96 kHz long clip beyond 43,200,000-sample (450s) analysis window must separate
    //      true media duration (460s) from analyzed window (450s) so t=451s is NOT falsely media-ended!
    {
        clear_tempo_cache();
        static constexpr int     kSr96      = 96000;
        static constexpr int64_t kLong96Len = 460LL * kSr96; // 44,160,000 > 43,200,000 (450s)

        CACHE_HANDLE lcache{};
        lcache.get_audio_file_info = [](LPCWSTR, AUDIO_INFO* ai, int) {
            ai->sample_num = kLong96Len;
            ai->rate       = kSr96;
            ai->channel    = 1;
            ai->total_time = 460.0;
            return true;
        };
        lcache.get_audio_file_data = [](LPCWSTR, int, int64_t start, int n, float* left, float*) {
            const int avail = static_cast<int>(std::min<int64_t>(n, kLong96Len - start));
            std::fill_n(left, avail, 0.0f);
            // Two isolated hits so BandPower is populated while skipping long ACF search
            for (int64_t hit : { int64_t(kSr96), int64_t(2 * kSr96) }) {
                const int64_t lo = std::max(start, hit);
                const int64_t hi = std::min(start + avail, hit + 64);
                for (int64_t idx = lo; idx < hi; ++idx) left[idx - start] = 0.7f;
            }
            return avail;
        };

        const auto res96 = analyze_media_beats(path, 0, &lcache, 60.0);
        assert(std::abs(res96.duration_sec - 460.0) < 1.0e-3);
        assert(std::abs(res96.analyzed_duration_sec - 450.0) < 1.0e-3);

        const auto pt_in = media_audio_at(path, 1.0, 0, 1.0, &lcache);
        assert(pt_in.ok && std::abs(pt_in.tempo.duration - 460.0) < 1.0e-3);

        // At 451s (past 450s analysis window, before 460s true end): still ok == true!
        const auto pt_tail = media_audio_at(path, 451.0, 0, 1.0, &lcache);
        assert(pt_tail.ok && std::abs(pt_tail.tempo.duration - 460.0) < 1.0e-3);

        // At 460.5s (past true media end): ok == false!
        const auto pt_past = media_audio_at(path, 460.5, 0, 1.0, &lcache);
        assert(!pt_past.ok);

        clear_tempo_cache();
    }

    std::puts("AudioKit MIR tests passed");
}
