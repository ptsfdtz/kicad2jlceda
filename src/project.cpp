#include "project.hpp"
#include <miniz.h>
#include <array>
#include <chrono>
#include <fstream>
#include <random>
#include <stdexcept>
#include <system_error>

namespace k2e {
namespace {
namespace fs = std::filesystem;
constexpr auto editor_version = "4.1.60";

void write_atomic(const fs::path& path, const char* bytes, std::size_t size) {
    if (!path.parent_path().empty()) fs::create_directories(path.parent_path());
    auto part = path;
    part += "." + new_id() + ".part";
    try {
        std::ofstream out(part,std::ios::binary | std::ios::trunc);
        out.write(bytes,static_cast<std::streamsize>(size));
        out.close();
        if (!out) throw std::runtime_error("cannot write " + utf8(path));
        fs::rename(part,path);
    } catch (...) {
        std::error_code ignored;
        fs::remove(part,ignored);
        throw;
    }
}
void write_atomic(const fs::path& path, const std::string& data) {
    write_atomic(path,data.data(),data.size());
}
class Zip {
    mz_zip_archive file{};
    void check(bool ok) {
        if (!ok) throw std::runtime_error(mz_zip_get_error_string(mz_zip_get_last_error(&file)));
    }
public:
    Zip() { check(mz_zip_writer_init_heap(&file,0,0)); }
    ~Zip() { mz_zip_writer_end(&file); }
    void add(const std::string& name, const std::string& content) {
        check(mz_zip_writer_add_mem(&file,name.c_str(),content.data(),content.size(),
                                    MZ_BEST_COMPRESSION));
    }
    std::vector<unsigned char> finish() {
        void* buffer = nullptr;
        std::size_t count = 0;
        check(mz_zip_writer_finalize_heap_archive(&file,&buffer,&count));
        std::unique_ptr<void,decltype(&mz_free)> memory(buffer,&mz_free);
        const auto* bytes = static_cast<unsigned char*>(buffer);
        return {bytes,bytes+count};
    }
};
}
std::string new_id() {
    static thread_local std::mt19937_64 engine([] {
        std::random_device random;
        std::seed_seq seeds{random(),random(),random(),random()};
        return std::mt19937_64(seeds);
    }());
    auto number = engine();
    std::string id(16,'0');
    for (auto& digit : id) {
        digit = "0123456789abcdef"[number & 15];
        number >>= 4;
    }
    return id;
}
void Document::add(std::string type, std::string id, Json body) {
    rows.push_back({std::move(type),std::move(id),std::move(body)});
}
void Document::key(std::string type, const Json& id, Json body) {
    add(std::move(type),id.dump(),std::move(body));
}
void Document::append(std::string type, Json body) {
    add(std::move(type),new_id(),std::move(body));
}
std::string Document::stream(const std::string& type, std::int64_t timestamp) const {
    std::string out = R"({"type":"DOCHEAD","ticket":0}||)";
    out += nlohmann::ordered_json{{"docType",type},{"client",id},{"uuid",id},{"updateTime",timestamp},
                {"version",std::to_string(timestamp)},{"editVersion",editor_version},
                {"user",Json::object()}}.dump() + "|\n";
    std::size_t ticket = 0;
    for (const auto& r : rows) {
        out += nlohmann::ordered_json{{"type",r.type},{"ticket",++ticket},{"id",r.id}}.dump();
        out += "||" + r.body.dump() + "|\n";
    }
    return out;
}
Project::Project(std::string title) : name(std::move(title)), pcb{new_id(),{}}, board{new_id(),{}},
    timestamp(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count()) {
    board.add("META","META",{{"title","Board1"},{"zIndex",1}});
    pcb.add("META","META",{{"title","PCB1"},{"parent",""},{"source",""},{"board",board.id},
                          {"zIndex",nullptr}});
}
Json Project::index() const {
    const Json empty = Json::object();
    const Json profile{
        {"boards",{{board.id,{{"uuid",board.id},{"title","Board1"},{"zIndex",1}}}}},
        {"pcbs",{{pcb.id,{{"uuid",pcb.id},{"title","PCB1"},{"board",board.id},
                         {"parent_uuid",""},{"source",""},{"version",std::to_string(timestamp)},
                         {"updateTime",timestamp}}}}},
        {"schematics",empty},{"sheets",empty},{"panels",empty},{"blockSymbols",empty},
        {"simSchematics",empty},{"simulations",empty},{"owner",{{"uuid",board.id}}}};
    return {{"name",name},{"owner_uuid",board.id},{"creator_uuid",board.id},
            {"created_at","2026-01-01 00:00:00"},{"updated_at","2026-01-01 00:00:00"},
            {"modifier_uuid",board.id},{"archive",false},{"cbb_project",0},{"content",""},
            {"thumb",""},{"ticket",1},{"g_ticket",1},{"boards",Json::array()},
            {"block_symbol_attrs_groups",empty},{"default_sheet",""},{"branch_uuid",""},
            {"pcb_count",1},{"format","folder"},{"profile",profile},
            {"config",{{"defaultSheet",""},{"settings",empty}}}};
}
std::string Project::pcb_stream() const {
    auto out = pcb.stream("PCB",timestamp);
    for (const auto& [type,doc] : libraries) out += doc.stream(type,timestamp);
    return out;
}
std::vector<unsigned char> Project::archive() const {
    Zip zip;
    const Json metadata{{"title",name},{"cbb_project",false},{"editorVersion",editor_version},
                        {"introduction",""},{"description",""},{"custom_tags","[]"}};
    zip.add("project2.json",metadata.dump(2));
    zip.add("IMAGE/","");
    zip.add(name+".epru",board.stream("BOARD",timestamp)+pcb_stream());
    return zip.finish();
}
void Project::save_archive(const fs::path& path) const {
    auto data = archive();
    write_atomic(path,reinterpret_cast<const char*>(data.data()),data.size());
}
void Project::save_folder(const fs::path& path) const {
    write_atomic(path.parent_path()/"pcb"/"PCB1.epcb2",pcb_stream());
    write_atomic(path,index().dump(2)+"\n");
}
} // namespace k2e
