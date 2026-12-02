#pragma once
#include "geometry.hpp"
#include <string>
#include <vector>

namespace k2e {
struct Record { std::string type; std::string id; Json body; };
struct Document {
    std::string id;
    std::vector<Record> rows;
    void add(std::string type, std::string id, Json body);
    void key(std::string type, const Json& id, Json body);
    void append(std::string type, Json body);
    std::string stream(const std::string& type, std::int64_t timestamp) const;
};
std::string new_id();
struct Project {
    std::string name;
    Document pcb, board;
    std::vector<std::pair<std::string,Document>> libraries;
    std::int64_t timestamp;
    explicit Project(std::string title);
    Json index() const;
    std::string pcb_stream() const;
    std::vector<unsigned char> archive() const;
    void save_archive(const std::filesystem::path& path) const;
    void save_folder(const std::filesystem::path& path) const;
};
} // namespace k2e
