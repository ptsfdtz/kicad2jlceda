#pragma once
#include "project.hpp"
#include <set>

namespace k2e {
enum class PourMode { exact, editable };
enum class SilkMode { vector, text };
struct Options {
    PourMode pour = PourMode::exact;
    SilkMode silk = SilkMode::vector;
};
struct Summary {
    int version = 0;
    std::size_t components = 0, footprints = 0, bindings = 0;
    std::size_t tracks = 0, vias = 0, zones = 0, fills = 0, outlines = 0;
    std::size_t silk_texts = 0, stencil_windows = 0;
    std::set<std::string> warnings;
};
struct Conversion { Project project; Summary summary; };
Conversion convert(const Node& board, std::string title, Options options = {},
                   const Json& project_settings = Json::object());
} // namespace k2e
