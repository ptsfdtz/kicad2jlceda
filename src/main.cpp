#include "converter.hpp"
#include "eda.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace k2e;
struct Command {
    Options options;
    fs::path destination, eda;
    std::vector<fs::path> inputs;
    bool folder=false, open=false, verify=false, gerber=false, help=false;
};
void help() {
    std::cout << "kicad2eda 0.1.0 - KiCad PCB to JLCEDA Pro\n"
              << "Usage: kicad2eda [options] <board.kicad_pcb | directory> ...\n"
              << "  -o, --output DIR      Output directory (default: next to each PCB)\n"
              << "  --mode exact|editable (default: exact)\n"
              << "  --silk vector|text    (default: vector)\n"
              << "  --emit-eprj3          Also write a folder project\n"
              << "  --open                Open output in a visible JLCEDA session\n"
              << "  --verify              Run JLCEDA DRC in a new visible session and close it\n"
              << "  --gerber              Export an additional Gerber ZIP during --verify\n"
              << "  --eda-exe PATH        Override JLCEDA executable discovery\n"
              << "  -h, --help            Show usage\n";
}
Command arguments(const std::vector<fs::path>& argv) {
    Command c;
    bool positional=false;
    for (std::size_t i=0;i<argv.size();++i) {
        const auto arg = utf8(argv[i]);
        auto take = [&]() -> fs::path {
            if (++i==argv.size()) throw std::runtime_error("missing value for "+arg);
            return argv[i];
        };
        if (positional) c.inputs.push_back(argv[i]);
        else if (arg=="--") positional=true;
        else if (arg=="--help" || arg=="-h") c.help=true;
        else if (arg=="-o" || arg=="--output") c.destination=take();
        else if (arg=="--eda-exe") c.eda=take();
        else if (arg=="--emit-eprj3") c.folder=true;
        else if (arg=="--open") c.open=true;
        else if (arg=="--verify") c.verify=true;
        else if (arg=="--gerber") c.gerber=true;
        else if (arg=="--mode") {
            const auto m=utf8(take());
            if (m=="editable") c.options.pour=PourMode::editable;
            else if (m!="exact") throw std::runtime_error("invalid --mode: "+m);
        } else if (arg=="--silk") {
            const auto m=utf8(take());
            if (m=="text") c.options.silk=SilkMode::text;
            else if (m!="vector") throw std::runtime_error("invalid --silk: "+m);
        } else if (arg.starts_with("-")) throw std::runtime_error("unknown option: "+arg);
        else c.inputs.push_back(argv[i]);
    }
    if (c.gerber && !c.verify) throw std::runtime_error("--gerber requires --verify");
    return c;
}
bool pcb_path(const fs::path& path) {
    auto ext = utf8(path.extension());
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){
        return static_cast<char>(std::tolower(c));
    });
    return ext==".kicad_pcb";
}
struct Job { fs::path board, directory; };
std::vector<Job> jobs(const Command& command) {
    std::vector<Job> result;
    std::set<fs::path> seen;
    for (const auto& input : command.inputs) {
        auto collect=[&](const fs::path& board, const fs::path& relative) {
            const auto path=fs::canonical(board);
            if (!seen.insert(path).second) return;
            const auto folder=command.destination.empty()?path.parent_path():command.destination/relative;
            result.push_back({path,fs::absolute(folder).lexically_normal()});
        };
        if (fs::is_directory(input)) {
            for (const auto& entry : fs::recursive_directory_iterator(input,fs::directory_options::skip_permission_denied))
                if (entry.is_regular_file() && pcb_path(entry.path()))
                    collect(entry.path(),entry.path().parent_path().lexically_relative(input));
        } else if (fs::is_regular_file(input) && pcb_path(input)) collect(input,{});
        else throw std::runtime_error("expected a .kicad_pcb file or directory: "+utf8(input));
    }
    std::sort(result.begin(),result.end(),[](const Job& a,const Job& b){return a.board<b.board;});
    std::set<fs::path> targets;
    for (const auto& j : result) {
        auto name = j.board.stem();
#ifdef _WIN32
        auto stem = (j.directory/name).wstring();
        std::transform(stem.begin(),stem.end(),stem.begin(),::towlower);
        name = stem;
#else
        name = j.directory/name;
#endif
        if (!targets.insert(name).second)
            throw std::runtime_error("multiple inputs map to output "+utf8(name));
    }
    return result;
}

int run(const std::vector<fs::path>& argv) {
    try {
        const auto command=arguments(argv);
        if (command.help || command.inputs.empty()) {
            help();
            return command.help?0:2;
        }
        const auto inputs=jobs(command);
        if (inputs.empty()) throw std::runtime_error("no .kicad_pcb files found");
        int failures=0;
        for (const auto& job : inputs) {
            try {
                const auto stem=job.board.stem();
                auto pro=job.board;
                pro.replace_extension(".kicad_pro");
                auto settings=Json::object();
                if (fs::is_regular_file(pro)) settings=Json::parse(read_file(pro));
                const auto data=convert(parse(read_file(job.board)),utf8(stem),command.options,settings);
                auto archive=job.directory/stem, folder=stem, index_name=stem;
                archive+=".epro2";
                folder+="_eprj3";
                index_name+=".eprj3";
                const auto index=job.directory/folder/index_name;
                data.project.save_archive(archive);
                if (command.folder || command.open || command.verify) data.project.save_folder(index);
                const auto& s=data.summary;
                std::cout << utf8(archive) << '\n';
                if (command.folder || command.open || command.verify) std::cout << utf8(index) << '\n';
                std::cout << "  Offline self-check PASS | KiCad " << s.version << " | "
                          << s.components << " components, " << s.footprints << " footprints, "
                          << s.bindings << " pad nets, " << s.tracks << " tracks, " << s.vias
                          << " vias, " << s.zones << " zones, " << s.fills << " copper fills, "
                          << s.outlines << " closed outlines, " << s.silk_texts << " silk texts, "
                          << s.stencil_windows << " explicit stencil windows\n";
                for (const auto& warning : s.warnings) std::cout << "  Notice: " << warning << '\n';
                std::cout << std::flush;
                if (command.verify || command.open)
                    open_in_eda(index,data.project.pcb.id,command.verify,command.eda,command.gerber);
            } catch (const std::exception& e) {
                std::cerr << utf8(job.board) << ": " << e.what() << '\n';
                ++failures;
            }
        }
        return failures?1:0;
    } catch (const std::exception& e) {
        std::cerr << "kicad2eda: " << e.what() << '\n';
        return 2;
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::vector<fs::path> args;
    for (int i=1;i<argc;++i) args.emplace_back(argv[i]);
    return run(args);
}
#else
int main(int argc,char** argv) {
    std::vector<fs::path> args;
    for (int i=1;i<argc;++i) args.emplace_back(argv[i]);
    return run(args);
}
#endif
