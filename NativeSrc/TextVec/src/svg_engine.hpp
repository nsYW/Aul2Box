#pragma once

#include "vector_types.hpp"

namespace textvec {

// Parse SVG UTF-8 XML text into a VectorScene
bool parse_svg_text(const std::string& xml_utf8, VectorScene& out_scene);

bool load_svg_file(const std::wstring& path, VectorScene& out_scene);

}
