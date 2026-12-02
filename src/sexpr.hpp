#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace k2e {
struct Node {
    std::string atom;
    std::vector<Node> items;
    bool list = false;

    std::string_view at(std::size_t index) const;
    std::string_view tag() const { return at(0); }
    const Node& get(std::string_view key) const;
    std::vector<const Node*> all(std::string_view key) const;
    std::string_view value(std::string_view key, std::string_view fallback = {}) const;
    double number(std::string_view key, double fallback = 0) const;
    bool has(std::string_view key) const;
};
double decimal(std::string_view value, double fallback = 0);
Node parse(std::string_view source);
std::string read_file(const std::filesystem::path& path);
std::string utf8(const std::filesystem::path& path);
} // namespace k2e
