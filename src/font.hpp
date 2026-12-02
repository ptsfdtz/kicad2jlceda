#pragma once
#include "geometry.hpp"

namespace k2e {
struct Text {
    std::string value, face;
    Point position, size;
    double angle = 0, width = 0, line_spacing = 1;
    int horizontal = 0, vertical = 0;
    bool mirror = false, italic = false, bold = false, knockout = false;
};
Paths text_strokes(const Text& text);
} // namespace k2e
