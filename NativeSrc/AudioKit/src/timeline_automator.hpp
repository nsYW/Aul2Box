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
void menu_auto_mark_kick_snare_onsets(EDIT_SECTION* edit);
void menu_auto_split_selected_on_beats(EDIT_SECTION* edit);

void clear_mir_cache() noexcept;

}
