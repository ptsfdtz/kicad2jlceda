#include "eda.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace k2e {
namespace fs = std::filesystem;
#ifdef _WIN32
namespace {
using namespace std::chrono_literals;
struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    ~Handle() { if (value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0);
    if (n<=0) throw std::runtime_error("invalid UTF-8");
    std::wstring w(n,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),w.data(),n);
    return w;
}
std::wstring quote(std::wstring_view s) {
    std::wstring out=L"\"";
    std::size_t slashes=0;
    for (const auto c : s) {
        if (c==L'\\') { ++slashes; continue; }
        out.append(c==L'"'?2*slashes+1:slashes,L'\\');
        slashes=0;
        out.push_back(c);
    }
    out.append(2*slashes,L'\\');
    return out+L'"';
}
struct TempFile {
    fs::path path=fs::temp_directory_path()/("kicad2eda-"+new_id()+".tmp");
    ~TempFile() { std::error_code e; fs::remove(path,e); }
};
struct VerificationCopy {
    fs::path directory;
    fs::path make(const fs::path& index) {
        const auto path=fs::temp_directory_path()/("kicad2eda-verify-"+new_id());
        if (!fs::create_directory(path)) throw std::runtime_error("cannot create verification sandbox");
        directory=path;
        fs::create_directory(directory/"pcb");
        fs::copy_file(index,directory/index.filename());
        fs::copy_file(index.parent_path()/"pcb"/"PCB1.epcb2",directory/"pcb"/"PCB1.epcb2");
        return directory/index.filename();
    }
    ~VerificationCopy() {
        if (directory.empty()) return;
        std::error_code ignored;
        fs::remove_all(directory,ignored);
    }
};
class Client {
    fs::path exe;
public:
    explicit Client(fs::path binary) : exe(std::move(binary)) {}
    PROCESS_INFORMATION launch(std::wstring command, HANDLE output = nullptr) const {
        std::wstring arg=quote(exe.wstring())+L" "+command;
        STARTUPINFOW start{};
        start.cb=sizeof(start);
        if (output) {
            start.dwFlags=STARTF_USESTDHANDLES;
            start.hStdOutput=output;
            start.hStdError=output;
            start.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
        }
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(),arg.data(),nullptr,nullptr,output!=nullptr,
                            output?CREATE_NO_WINDOW:0,nullptr,nullptr,&start,&process))
            throw std::runtime_error("cannot start JLCEDA ("+std::to_string(GetLastError())+")");
        CloseHandle(process.hThread);
        return process;
    }
    Json call(const std::vector<std::wstring>& args, DWORD timeout=90000) const {
        std::wstring command;
        for (const auto& arg : args) command += L" "+quote(arg);
        TempFile output;
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        {
            Handle file(CreateFileW(output.path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,
                                    CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr));
            if (file.value==INVALID_HANDLE_VALUE) throw std::runtime_error("cannot create EDA output file");
            const auto process=launch(command,file.value);
            Handle child(process.hProcess);
            if (WaitForSingleObject(child.value,timeout)!=WAIT_OBJECT_0) {
                TerminateProcess(child.value,1);
                WaitForSingleObject(child.value,5000);
                throw std::runtime_error("JLCEDA command timed out");
            }
        }
        const auto data=read_file(output.path);
        const auto start=data.find('{');
        if (start==std::string::npos) throw std::runtime_error("JLCEDA returned no JSON: "+data.substr(0,400));
        const auto end=data.find_last_of('}');
        const auto reply=Json::parse(data.substr(start,end-start+1));
        if (!reply.value("ok",false))
            throw std::runtime_error("JLCEDA: "+reply.value("error",Json::object()).dump());
        return reply.at("value");
    }
};
bool editor_exists(const fs::path& exe) {
    Handle list(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    PROCESSENTRY32W p{};
    p.dwSize=sizeof(p);
    if (list.value==INVALID_HANDLE_VALUE || !Process32FirstW(list.value,&p))
        throw std::runtime_error("cannot inventory existing JLCEDA processes");
    do {
        if (_wcsicmp(p.szExeFile,exe.filename().c_str())==0) return true;
    } while (Process32NextW(list.value,&p));
    return false;
}
fs::path editor_path(const fs::path& override) {
    if (!override.empty()) {
        if (!fs::is_regular_file(override)) throw std::runtime_error("--eda-exe does not exist");
        return fs::absolute(override);
    }
    if (const auto* local=_wgetenv(L"LOCALAPPDATA")) {
        const auto p=fs::path(local)/"Programs"/"lceda-pro"/"lceda-pro.exe";
        if (fs::is_regular_file(p)) return p;
    }
    wchar_t buffer[32768];
    const auto n=SearchPathW(nullptr,L"lceda-pro.exe",nullptr,32768,buffer,nullptr);
    if (n>0 && n<32768) return fs::path(buffer);
    throw std::runtime_error("lceda-pro.exe not found; use --eda-exe");
}
BOOL CALLBACK close_owned_window(HWND window, LPARAM process_id) {
    DWORD pid=0;
    GetWindowThreadProcessId(window,&pid);
    if (pid==static_cast<DWORD>(process_id) && IsWindowVisible(window))
        PostMessageW(window,WM_CLOSE,0,0);
    return TRUE;
}
struct Bootstrap {
    Handle child;
    DWORD pid=0;
    bool keep=false;
    ~Bootstrap() {
        if (!pid || keep || WaitForSingleObject(child.value,0)==WAIT_OBJECT_0) return;
        EnumWindows(close_owned_window,pid);
        if (WaitForSingleObject(child.value,8000)==WAIT_TIMEOUT) {
            TerminateProcess(child.value,1);
            WaitForSingleObject(child.value,3000);
        }
    }
};
void ensure_bridge(const Client& cli, const fs::path& exe, Bootstrap& boot) {
    if (cli.call({L"doctor"},8000).value("connected",false)) return;
    for (int n=0;n<12 && editor_exists(exe);++n) {
        std::this_thread::sleep_for(300ms);
        if (cli.call({L"doctor"},8000).value("connected",false)) return;
    }
    if (editor_exists(exe)) throw std::runtime_error("existing JLCEDA editor has no CLI bridge");
    const auto process=cli.launch(L"");
    boot.pid=process.dwProcessId;
    boot.child.value=process.hProcess;
    for (int n=0;n<38;++n) {
        std::this_thread::sleep_for(750ms);
        if (cli.call({L"doctor"},8000).value("connected",false)) return;
        if (WaitForSingleObject(boot.child.value,0)==WAIT_OBJECT_0)
            throw std::runtime_error("the newly launched JLCEDA exited before its bridge was available");
    }
    throw std::runtime_error("visible JLCEDA did not start its CLI bridge");
}
struct Session {
    const Client& cli;
    const std::wstring id;
    bool keep=false, closed=false;
    void close() {
        cli.call({L"session",L"close",L"--session",id,L"--destroy"},35000);
        closed=true;
    }
    ~Session() {
        if (keep || closed) return;
        try { close(); } catch (...) { std::cerr << "Could not close the test EDA session.\n"; }
    }
};
constexpr auto open_js=R"js(
const input = __CLI__.args;
let pcb;
for (let i=0; i<60 && !pcb; ++i) {
    const boards = await eda.dmt_Pcb.getAllPcbsInfo().catch(() => undefined);
    pcb = boards?.find(p => p.uuid === input.pcb);
    if (!pcb) await new Promise(r => setTimeout(r,250));
}
if (!pcb) throw new Error("Expected PCB UUID was not found.");
await eda.dmt_EditorControl.openDocument(pcb.uuid);
let parts = [];
for (let i=0; i<55 && parts.length!==input.parts; ++i) {
    await new Promise(r => setTimeout(r,250));
    parts = await eda.pcb_PrimitiveComponent.getAll().catch(() => []) ?? [];
}
if (parts.length !== input.parts)
    throw new Error("PCB component count " + parts.length + " did not match " + input.parts);
return {pcb:pcb.uuid,components:parts.length};
)js";
constexpr auto drc_js=R"js(
const rules = await eda.pcb_Drc.getCurrentRuleConfiguration();
if (!rules?.config) throw new Error("PCB DRC rules are unavailable");
const pours=await eda.pcb_PrimitivePour.getAll();
for (const p of pours) await p.rebuildCopperRegion();
const issues = await eda.pcb_Drc.check(true,false,true);
if (!Array.isArray(issues)) throw new Error("The EDA DRC did not return a result");
return {passed:issues.length===0,pours:pours.length,issues:issues.map(i => ({
    name:i.name,count:i.count,list:i.list?.map(x => ({name:x.name,count:x.count}))
}))};
)js";
constexpr auto gerber_js=R"js(
const f = await eda.pcb_ManufactureData.getGerberFile(__CLI__.args.title);
if (!f) throw new Error("Gerber export did not return a file");
const bytes = new Uint8Array(await f.arrayBuffer());
let data = "";
for (let i=0;i<bytes.length;i+=32768) data += String.fromCharCode(...bytes.subarray(i,i+32768));
return btoa(data);
)js";
Json invoke(const Client& cli, const Session& session, std::string_view code, const Json& args) {
    return cli.call({L"invoke",L"--session",session.id,L"--code",widen(code),
                     L"--args",widen(args.dump()),L"--timeout",L"60000"},70000);
}

std::string base64(std::string_view text) {
    constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(text.size()/4*3);
    unsigned carry=0;
    int bits=0;
    for (const auto c : text) {
        if (c=='=') break;
        const auto value=alphabet.find(c);
        if (value==alphabet.npos) throw std::runtime_error("invalid Gerber response encoding");
        carry=(carry<<6)|static_cast<unsigned>(value);
        bits+=6;
        if (bits>=8) {
            bits-=8;
            out+=static_cast<char>((carry>>bits)&255);
        }
    }
    return out;
}
void write_result(const fs::path& path,const std::string& bytes) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if (!out) throw std::runtime_error("cannot write "+utf8(path));
}
}
#endif
void open_in_eda(const fs::path& folder_index,std::string_view pcb_id,bool verify,
                 const fs::path& eda_executable,bool export_gerber) {
#ifdef _WIN32
    VerificationCopy copy;
    const auto input=verify?copy.make(folder_index):folder_index;
    const auto exe=editor_path(eda_executable);
    const Client cli(exe);
    Bootstrap bootstrap;
    ensure_bridge(cli,exe,bootstrap);
    const auto before=cli.call({L"session",L"list"});
    const auto opened=cli.call({L"open",L"--path",input.generic_wstring(),L"--headless",L"false"});
    const auto sid=opened.at("sessionId").get<std::string>();
    for (const auto& s : before)
        if (s.value("sessionId","")==sid)
            throw std::runtime_error("JLCEDA reused an existing session; close that copy before verification");
    Session session{cli,widen(sid)};
    if (opened.value("headless",false)) throw std::runtime_error("unexpected hidden JLCEDA session");
    const auto stream=read_file(folder_index.parent_path()/"pcb"/"PCB1.epcb2");
    int parts=0;
    for (auto at=stream.find("\"type\":\"COMPONENT\""); at!=std::string::npos;
         at=stream.find("\"type\":\"COMPONENT\"",at+1)) ++parts;
    std::cout << "  JLCEDA visible test session " << sid << std::endl;
    if (!verify) {
        session.keep=true;
        bootstrap.keep=true;
        std::cout << "  JLCEDA window open (session " << sid << ")\n";
        return;
    }
    std::cout << "  If the client shows the startup preferences dialog, dismiss it to continue." << std::endl;
    std::this_thread::sleep_for(12s);
    auto result=invoke(cli,session,open_js,Json{{"pcb",pcb_id},{"parts",parts}});
    result.update(invoke(cli,session,drc_js,Json::object()));
    const auto destination=folder_index.parent_path().parent_path();
    const auto drc_path=destination/(folder_index.stem().wstring()+L"-drc.json");
    write_result(drc_path,result.dump(2)+"\n");
    if (export_gerber) {
        const auto bytes=invoke(cli,session,gerber_js,Json{{"title",utf8(folder_index.stem())}});
        const auto output=destination/(folder_index.stem().wstring()+L"-gerber.zip");
        write_result(output,base64(bytes.get<std::string>()));
        std::cout << "  Gerber " << utf8(output) << '\n';
    }
    session.close();
    if (!result.value("passed",false))
        throw std::runtime_error("JLCEDA DRC reported findings; see "+utf8(drc_path));
    std::cout << "  JLCEDA DRC PASS | 0 errors, 0 warnings\n";

#else
    (void)folder_index; (void)pcb_id; (void)verify; (void)eda_executable; (void)export_gerber;
    throw std::runtime_error("JLCEDA integration is available on Windows");
#endif
}
} // namespace k2e
