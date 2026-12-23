#pragma once

#include "vector_types.hpp"

namespace textvec {

struct LottieDocument;

std::shared_ptr<LottieDocument> load_lottie_file(const std::wstring& path);

// Parse a Lottie JSON UTF-8 string
std::shared_ptr<LottieDocument> parse_lottie_text(const std::string& json_utf8);

FileInfoSummary summarize_lottie(const LottieDocument& doc) noexcept;

bool evaluate_lottie_scene(
    const LottieDocument& doc,
    double                time_sec,
    float                 speed,
    int                   loop_mode,
    VectorScene&          out_scene);

}
