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
    std::puts("AudioKit MIR tests passed");
}
