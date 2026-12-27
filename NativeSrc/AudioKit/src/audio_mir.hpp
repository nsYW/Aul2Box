#pragma once

#include "common_audio.hpp"

namespace saudio {

struct TempoSummary {
    double bpm = 0.0;
    double phase = 0.0;
    double duration = 0.0;
    double support = 0.0;
};

TempoSummary cached_tempo(const std::wstring& path, int track, CACHE_HANDLE* cache);
void clear_tempo_cache() noexcept;

struct BeatAnalysisResult {
    bool               ok           = false;
    double             bpm          = 120.0;
    double             phase_sec    = 0.0;
    double             duration_sec = 0.0;
    int                sample_rate  = 48000;
    std::vector<double> beat_times;
    std::vector<double> onset_times;
    std::vector<int>    beat_frames;
    std::vector<int>    onset_frames;
};

bool load_wav_mono_pcm(const std::wstring& path, std::vector<float>& out_mono, int& out_sample_rate);

bool decode_audio_media_mono(const std::wstring& path, int track, CACHE_HANDLE* cache,
                             std::vector<float>& out_mono, int& out_sample_rate);

BeatAnalysisResult analyze_pcm_beats(const float* mono, size_t count, int sample_rate, double fps);

BeatAnalysisResult analyze_media_beats(const std::wstring& path, int track, CACHE_HANDLE* cache, double fps);

}
