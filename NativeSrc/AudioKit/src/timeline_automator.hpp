#pragma once

#include "common_audio.hpp"
#include "audio_mir.hpp"

namespace saudio {

inline constexpr UINT WM_AUDIOKIT_SOUNDREGISTER = WM_APP + 1;

bool init_ui_marshaler() noexcept;
void shutdown_ui_marshaler() noexcept;
bool is_ui_marshaler_ready() noexcept;

bool enqueue_soundregister_request(const std::wstring& wpath, int layer, int frame, int length) noexcept;

void menu_auto_detect_bpm_grid(EDIT_SECTION* edit);
void menu_auto_mark_beats(EDIT_SECTION* edit);
void menu_auto_mark_drums(EDIT_SECTION* edit);
void menu_auto_add_beat_midpoints(EDIT_SECTION* edit);
void menu_auto_mark_kick(EDIT_SECTION* edit);
void menu_auto_mark_snare(EDIT_SECTION* edit);
void menu_auto_mark_hat(EDIT_SECTION* edit);
void menu_auto_add_kick_midpoints(EDIT_SECTION* edit);
void menu_auto_add_snare_midpoints(EDIT_SECTION* edit);
void menu_auto_add_hat_midpoints(EDIT_SECTION* edit);

void clear_mir_cache() noexcept;

}
