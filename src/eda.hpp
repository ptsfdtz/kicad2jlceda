#pragma once
#include "project.hpp"

namespace k2e {
void open_in_eda(const std::filesystem::path& folder_index, std::string_view pcb_id,
                 bool verify, const std::filesystem::path& eda_executable = {},
                 bool export_gerber = false);
} // namespace k2e
