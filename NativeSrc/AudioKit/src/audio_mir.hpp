#pragma once

#include "common_audio.hpp"

namespace saudio {

struct MirSettings {
    int  bpm_min          = 60;
    int  bpm_max          = 220;
    bool prefer_high_bpm  = false;
    int  beat_sensitivity = 100;
    int  cache_limit_mb   = 16;
};

void set_mir_settings(const MirSettings& s) noexcept;
MirSettings get_mir_settings() noexcept;

struct TempoSummary {
    double bpm = 0.0;
    double phase = 0.0;
    double duration = 0.0;
    double support = 0.0;
};

TempoSummary cached_tempo(const std::wstring& path, int track, CACHE_HANDLE* cache);
void clear_tempo_cache() noexcept;
void get_cache_stats(size_t& resident_bytes, size_t& entries, size_t& last_decode_bytes) noexcept;

struct BeatAnalysisResult {
    bool               ok                   = false;
    double             bpm                  = 0.0;
    double             phase_sec            = 0.0;
    double             duration_sec         = 0.0; // True media duration (M20)
    double             analyzed_duration_sec = 0.0; // Analyzed prefix duration (<= max analysis window)
    int                sample_rate          = 48000;
    std::vector<double> beat_times;
    std::vector<double> onset_times;
    std::vector<int>    beat_frames;
    std::vector<int>    onset_frames;
    std::vector<double> kick_times, snare_times, hat_times;
    std::vector<int>    kick_frames, snare_frames, hat_frames;
    double support = 0.0;
    int downbeat_offset = 0; // Estimated accent within a four-beat cycle.
    int key_root = -1;       // C = 0, unknown = -1
    bool key_minor = false;
    double key_confidence = 0.0;
};

struct MediaAudioPoint {
    bool ok = false;
    double rms = 0, bass = 0, mid = 0, treble = 0;
    double beat = 0, onset = 0, kick = 0, snare = 0, hat = 0, downbeat = 0;
    int beat_index = -1, beat_in_bar = 0;
    int key_root = -1;
    bool key_minor = false;
    double key_confidence = 0;
    TempoSummary tempo;
};

MediaAudioPoint media_audio_at(const std::wstring& path, double position_sec,
                               int track, double speed_ratio, CACHE_HANDLE* cache);

double estimate_pitch_hz(const std::vector<double>& pcm, int sr);

bool load_wav_mono_pcm(const std::wstring& path, std::vector<float>& out_mono, int& out_sample_rate);

bool decode_audio_media_mono(const std::wstring& path, int track, CACHE_HANDLE* cache,
                             std::vector<float>& out_mono, int& out_sample_rate);

BeatAnalysisResult analyze_pcm_beats(const float* mono, size_t count, int sample_rate, double fps);

BeatAnalysisResult analyze_media_beats(const std::wstring& path, int track, CACHE_HANDLE* cache, double fps);

}
