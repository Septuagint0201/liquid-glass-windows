// Local controller and command client. Only --run initializes diagnostics.
#define NOMINMAX
#include <windows.h>
#include <xamlom.h>
#include "control_channel.hpp"
#include "profile_report.hpp"
#include "admission.hpp"
#include "surface_families.hpp"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cwctype>
#include <vector>
#include <thread>
#include <dbghelp.h>
using namespace lg_runtime;
unsigned number(wchar_t const* value) {
    wchar_t* end{}; const auto n=std::wcstoul(value,&end,10);
    if(!value[0] || !end || *end) throw std::runtime_error("invalid number"); return unsigned(n);
}
// UTF-8 copy of the bounded wide fault string on the channel (may be empty).
static std::string narrow(wchar_t const (&value)[160]) {
    wchar_t copy[160]{}; wcsncpy_s(copy,value,_TRUNCATE);
    char out[480]{}; WideCharToMultiByte(CP_UTF8,0,copy,-1,out,int(sizeof(out)),nullptr,nullptr); return out;
}
static char const* const quality_names[]{"custom","visual-first","power-saver"};
static char const* const backdrop_names[]{"auto","live","still"};
// Glass style keys (glass-lab / profile-lab names, snake_case for the multiword ones).
static void print_style(std::ostream& out,lg_style::GlassStyle const& s) {
    static char const* profiles[]{"bevel","rounded","soft","hyperbolic"}; static char const* themes[]{"system","dark","light"};
    out<<"style ior="<<s.ior<<" thickness="<<s.thickness<<" roughness="<<s.roughness<<" dispersion="<<s.dispersion
       <<" tint="<<s.tint<<" tint_mode="<<(s.inverted_tint ? "inverted" : "follow-theme")<<" refraction="<<s.refraction
       <<" profile="<<profiles[unsigned(s.profile)]<<" shoulder="<<s.shoulder<<" edge="<<s.edge<<" bias="<<s.bias
       <<" exponent="<<s.exponent<<" front="<<s.front<<" scene_distance="<<s.scene_distance<<" radius="<<s.radius
       <<" reflection="<<s.reflection<<" light_x="<<s.light_x<<" light_y="<<s.light_y
       <<" compact_roughness="<<s.compact_roughness<<" compact_tint="<<s.compact_tint<<" light_tint="<<s.light_tint<<" fake_tint="<<s.fake_tint<<" compact_depth="<<s.compact_depth<<" theme="<<themes[unsigned(s.theme)]
       <<" island_merge="<<s.island_merge<<" pill_merge="<<s.pill_merge<<" island_padding="<<s.island_padding<<" hover_drop="<<s.hover_drop<<" edge_mirror="<<s.edge_mirror<<" backdrop_blur="<<s.backdrop_blur<<" follow="<<s.follow
       <<" quality="<<quality_names[std::min<unsigned>(unsigned(s.quality),2)]<<" battery_saver="<<s.battery_saver
       <<" backdrop="<<backdrop_names[std::min<unsigned>(unsigned(s.backdrop),2)]<<" backdrop_recording="<<(s.backdrop_recording ? "on" : "off")<<'\n';
}
static std::string printed(lg_style::GlassStyle const& s) { std::ostringstream text; print_style(text,lg_style::normalize(s)); return text.str(); }
// The fixed presets, offered as read-only style profiles. "default" is another name for taskbar.
static bool builtin_style(std::wstring_view name,lg_style::GlassStyle& out) {
    std::wstring lower(name); for(auto& c:lower) c=wchar_t(std::towlower(c));
    if(lower==L"taskbar" || lower==L"default") out=lg_style::GlassStyle{}; else if(lower==L"site") out=lg_style::site();
    else if(lower==L"crystal") out=lg_style::crystal(); else if(lower==L"silk") out=lg_style::silk();
    else if(lower==L"liquid") out=lg_style::liquid(); else if(lower==L"prism") out=lg_style::prism(); else return false;
    return true;
}
static constexpr wchar_t const* builtin_names[]{L"taskbar",L"site",L"crystal",L"silk",L"liquid",L"prism"};
static void apply_style_argument(lg_style::GlassStyle& s,std::wstring_view argument) {
    if(argument==L"reset") { s=lg_style::GlassStyle{}; return; }
    const auto split=argument.find(L'='); if(split==std::wstring_view::npos) throw std::runtime_error("style argument must be key=value");
    const auto key=argument.substr(0,split); const std::wstring value(argument.substr(split+1));
    if(key==L"preset") {
        // A preset is a look: quality, battery_saver, follow and backdrop stay as they are.
        lg_style::GlassStyle preset; if(!builtin_style(value,preset)) throw std::runtime_error("unknown preset");
        s=lg_style::with_look(s,preset); return;
    }
    if(key==L"backdrop") {
        if(value==L"auto") s.backdrop=lg_style::Backdrop::automatic; else if(value==L"live") s.backdrop=lg_style::Backdrop::live;
        else if(value==L"still") s.backdrop=lg_style::Backdrop::still; else throw std::runtime_error("unknown backdrop (auto, live, still)"); return;
    }
    // With backdrop auto: a screen recording by another application also keeps the still backdrop.
    if(key==L"backdrop_recording" && (value==L"on" || value==L"off")) { s.backdrop_recording=value==L"on"; return; }
    // Shape presets for the bar and the flyout: round (capsule, hover drop, round highlights) or
    // classic (the native 8 DIP corner, native-shaped hover and highlights).
    if(key==L"corners") {
        if(value==L"round") { s.radius=lg_style::GlassStyle{}.radius; s.hover_drop=1; } else if(value==L"classic") { s.radius=8.0F; s.hover_drop=2; } else throw std::runtime_error("unknown corners"); return;
    }
    // Glass presets for Task View: blurred or unblurred wallpaper behind the glass.
    if(key==L"blur") {
        if(value==L"on") s.backdrop_blur=1; else if(value==L"off") s.backdrop_blur=0; else throw std::runtime_error("unknown blur"); return;
    }
    // Task View trial: the glass follows the windows (on) or waits for the layout to rest (off).
    if(key==L"follow" && (value==L"on" || value==L"off")) { s.follow=value==L"on"; return; }
    // Quality profile (frame cap and Task View follow) and the opt-in switch to power-saver on battery.
    if(key==L"quality") {
        if(value==L"custom") s.quality=lg_style::Quality::custom; else if(value==L"visual-first") s.quality=lg_style::Quality::visual_first;
        // "balanced" is the former name of this profile; styles saved before 2026-11-17 hold it.
        else if(value==L"power-saver" || value==L"balanced") s.quality=lg_style::Quality::power_saver;
        else throw std::runtime_error("unknown quality (custom, visual-first, power-saver)"); return;
    }
    if(key==L"battery_saver" && (value==L"on" || value==L"off")) { s.battery_saver=value==L"on"; return; }
    if(key==L"profile") {
        if(value==L"bevel") s.profile=lg_style::Profile::bevel; else if(value==L"rounded") s.profile=lg_style::Profile::rounded;
        else if(value==L"soft") s.profile=lg_style::Profile::soft; else if(value==L"hyperbolic") s.profile=lg_style::Profile::hyperbolic;
        else throw std::runtime_error("unknown profile"); return;
    }
    if(key==L"tint_mode") {
        if(value==L"inverted") s.inverted_tint=1; else if(value==L"follow-theme") s.inverted_tint=0; else throw std::runtime_error("unknown tint_mode"); return;
    }
    if(key==L"theme") {
        if(value==L"system") s.theme=lg_style::Theme::system; else if(value==L"dark") s.theme=lg_style::Theme::dark;
        else if(value==L"light") s.theme=lg_style::Theme::light; else throw std::runtime_error("unknown theme"); return;
    }
    wchar_t* end{}; const float number=std::wcstof(value.c_str(),&end);
    if(value.empty() || !end || *end) throw std::runtime_error("style value must be a number");
    struct Field { wchar_t const* name; float lg_style::GlassStyle::* member; };
    static constexpr Field fields[]{{L"ior",&lg_style::GlassStyle::ior},{L"thickness",&lg_style::GlassStyle::thickness},
        {L"roughness",&lg_style::GlassStyle::roughness},{L"dispersion",&lg_style::GlassStyle::dispersion},{L"tint",&lg_style::GlassStyle::tint},
        {L"shoulder",&lg_style::GlassStyle::shoulder},{L"edge",&lg_style::GlassStyle::edge},{L"bias",&lg_style::GlassStyle::bias},
        {L"exponent",&lg_style::GlassStyle::exponent},{L"front",&lg_style::GlassStyle::front},{L"scene_distance",&lg_style::GlassStyle::scene_distance},
        {L"radius",&lg_style::GlassStyle::radius},{L"reflection",&lg_style::GlassStyle::reflection},{L"light_x",&lg_style::GlassStyle::light_x},
        {L"light_y",&lg_style::GlassStyle::light_y},{L"compact_roughness",&lg_style::GlassStyle::compact_roughness},
        {L"compact_tint",&lg_style::GlassStyle::compact_tint},{L"light_tint",&lg_style::GlassStyle::light_tint},{L"fake_tint",&lg_style::GlassStyle::fake_tint},{L"island_merge",&lg_style::GlassStyle::island_merge},
        {L"pill_merge",&lg_style::GlassStyle::pill_merge},{L"compact_depth",&lg_style::GlassStyle::compact_depth},{L"island_padding",&lg_style::GlassStyle::island_padding}};
    if(key==L"refraction") { s.refraction=number!=0; return; }
    if(key==L"hover_drop") { s.hover_drop=number>=2 ? 2 : number!=0; return; }
    if(key==L"edge_mirror") { s.edge_mirror=number!=0; return; }
    if(key==L"backdrop_blur") { s.backdrop_blur=number!=0; return; }
    if(key==L"follow") { s.follow=number!=0; return; }
    if(key==L"battery_saver") { s.battery_saver=number!=0; return; }
    if(key==L"backdrop_recording") { s.backdrop_recording=number!=0; return; }
    for(auto const& field:fields) if(key==field.name) { s.*field.member=number; return; }
    throw std::runtime_error("unknown style key");
}
// Saved style: %LOCALAPPDATA%\LiquidGlass\style.txt, one line of key=value tokens in the
// style-show format. Written by every style command; applied when a session starts.
// Style profiles (2026-11-20): named looks in %LOCALAPPDATA%\LiquidGlass\profiles,
// one NAME.txt each in the same format, and the name last applied or saved in profile.txt.
static std::filesystem::path data_path() {
    wchar_t base[MAX_PATH]{};
    const auto length=GetEnvironmentVariableW(L"LOCALAPPDATA",base,MAX_PATH);
    if(!length || length>=MAX_PATH) return {};
    return std::filesystem::path(base)/L"LiquidGlass";
}
static std::filesystem::path style_path() { const auto base=data_path(); return base.empty() ? base : base/L"style.txt"; }
// ---- A hang of the taskbar's thread (2026-12-04): the thread stopped as the Win+Space switcher opened, and Windows
// closed Explorer 15 s later ("stopped interacting with Windows") with no dump, so where it waited is unknown. When
// the runtime's watch reports the taskbar thread stalled for 5 s (dispatch_stall_ms), this host saves one minidump
// of Explorer, from outside it as a dump should be made: every thread's stack and context, the modules (unloaded
// ones too) and the handles; no heap. Once per session, and none while 5 are kept in %LOCALAPPDATA%\LiquidGlass\dumps
// (read dumps can be deleted manually). A line per dump goes to dumps.txt there. Written on a worker thread, so the
// heartbeat goes on meanwhile.
static constexpr unsigned hang_dumps_kept=5;
static std::wstring write_hang_dump(DWORD pid,uint64_t start,std::wstring const& why) {
    const auto folder=data_path(); if(folder.empty()) return L"no dump: LOCALAPPDATA unavailable";
    const auto dumps=folder/L"dumps";
    std::error_code error; std::filesystem::create_directories(dumps,error); if(error) return L"no dump: the dumps folder could not be made";
    unsigned kept=0; for(auto const& entry:std::filesystem::directory_iterator(dumps,error)) if(entry.path().extension()==L".dmp") ++kept;
    std::wstring result;
    if(kept>=hang_dumps_kept) result=L"no dump: "+std::to_wstring(kept)+L" kept already in "+dumps.wstring();
    else {
        SYSTEMTIME now{}; GetLocalTime(&now); wchar_t name[96]{};
        swprintf_s(name,L"explorer-%s-%04u%02u%02u-%02u%02u%02u-%lu.dmp",why==L"test" ? L"test" : L"hang",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,pid);
        const auto path=dumps/name;
        const HMODULE dbghelp=LoadLibraryExW(L"dbghelp.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto write=dbghelp ? reinterpret_cast<decltype(&MiniDumpWriteDump)>(reinterpret_cast<void*>(GetProcAddress(dbghelp,"MiniDumpWriteDump"))) : nullptr;
        const HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_DUP_HANDLE,FALSE,pid);
        if(!write) result=L"no dump: dbghelp unavailable";
        else if(!process || process_start(process)!=start) result=L"no dump: Explorer could not be opened, or is another process now";
        else {
            const HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file==INVALID_HANDLE_VALUE) result=L"no dump: the file could not be made";
            else {
                const auto type=MINIDUMP_TYPE(MiniDumpWithThreadInfo|MiniDumpWithUnloadedModules|MiniDumpWithHandleData|MiniDumpWithProcessThreadData);
                const auto began=GetTickCount64();
                const BOOL ok=write(process,pid,file,type,nullptr,nullptr,nullptr); const DWORD code=GetLastError();
                LARGE_INTEGER size{}; GetFileSizeEx(file,&size); CloseHandle(file);
                if(ok) result=path.wstring()+L" ("+std::to_wstring((size.QuadPart+1023)/1024)+L" KB in "+std::to_wstring(GetTickCount64()-began)+L" ms)";
                else { DeleteFileW(path.c_str()); result=L"no dump: MiniDumpWriteDump failed ("+std::to_wstring(code)+L")"; }
            }
        }
        if(process) CloseHandle(process);
        if(dbghelp) FreeLibrary(dbghelp);
    }
    try { SYSTEMTIME now{}; GetLocalTime(&now); wchar_t stamp[48]{};
        swprintf_s(stamp,L"%04u-%02u-%02u %02u:%02u:%02u",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
        const std::wstring line=std::wstring(stamp)+L" explorer "+std::to_wstring(pid)+L", "+why+L": "+result+L"\r\n";
        char out[1200]{}; WideCharToMultiByte(CP_UTF8,0,line.c_str(),-1,out,int(sizeof(out)),nullptr,nullptr);
        std::ofstream(dumps/L"dumps.txt",std::ios::binary|std::ios::app)<<out; } catch(...) {}
    return result;
}
// Written whole to a new file, then moved over the old one.
static void write_text(std::filesystem::path const& path,std::string const& text) {
    if(path.empty()) throw std::runtime_error("LOCALAPPDATA unavailable");
    std::filesystem::create_directories(path.parent_path());
    auto temporary=path; temporary+=L".tmp";
    { std::ofstream file(temporary,std::ios::binary|std::ios::trunc); file<<text; if(!file.flush()) throw std::runtime_error("style file write failed"); }
    std::filesystem::rename(temporary,path);
}
static void save_style_file(std::filesystem::path const& path,lg_style::GlassStyle const& style) { write_text(path,printed(style)); }
static void save_style(lg_style::GlassStyle const& style) { try { save_style_file(style_path(),style); } catch(...) { std::cout<<"style_saved=0\n"; } }
static bool load_style_file(std::filesystem::path const& path,lg_style::GlassStyle& style) {
    if(path.empty() || !std::filesystem::exists(path) || std::filesystem::file_size(path)>8192) return false;
    std::ifstream file(path); std::string line; std::getline(file,line);
    std::istringstream tokens(line); std::string token; lg_style::GlassStyle loaded;
    try {
        while(tokens>>token) {
            if(token=="style") continue;
            apply_style_argument(loaded,std::wstring(token.begin(),token.end()));
        }
    } catch(...) { return false; }
    style=lg_style::normalize(loaded); return true;
}
static bool load_style(lg_style::GlassStyle& style) {
    if(load_style_file(style_path(),style)) return true;
    if(std::filesystem::exists(style_path())) std::cout<<"style_file_ignored=1\n"; // A damaged file never blocks a session.
    return false;
}
// ---- The Explorer surfaces' switches (M5 S5): %LOCALAPPDATA%\LiquidGlass\surfaces.txt, one line
// "surfaces KEY=on|off ...". Written by every surfaces command; put on the channel when a session
// starts. A key this build does not know is skipped (a newer build's file), a family missing from
// the file is on.
static std::filesystem::path surfaces_path() { const auto base=data_path(); return base.empty() ? base : base/L"surfaces.txt"; }
// M6 S4b: explorer_windows also takes fake (lg_surfaces::fake_capable): on, with its fake mode.
static void apply_surface_argument(LONG& off,LONG& fake,std::wstring_view argument) {
    const auto split=argument.find(L'='); if(split==std::wstring_view::npos) throw std::runtime_error("surfaces argument must be KEY=on|off|fake");
    const auto key=argument.substr(0,split),value=argument.substr(split+1);
    if(value!=L"on" && value!=L"off" && value!=L"fake") throw std::runtime_error("a surface is switched on or off (explorer_windows also fake)");
    LONG bits=0; unsigned family{};
    if(key==L"all") bits=lg_surfaces::all_bits; else if(lg_surfaces::family_of(key,family)) bits=lg_surfaces::bit(family);
    else throw std::runtime_error("unknown surface (winx, osd, snap_layouts, snap_assist, tooltips, context_menus, explorer_tooltips, explorer_windows, all)");
    if(value==L"fake") { if(key==L"all" || !(bits&lg_surfaces::fake_capable)) throw std::runtime_error("only explorer_windows has a fake mode"); off&=~bits; fake|=bits; return; }
    if(value==L"off") off|=bits; else off&=~bits;
    fake&=~bits;
}
static std::string printed_surfaces(LONG off,LONG fake) {
    std::string text="surfaces";
    for(unsigned f=0;f<lg_surfaces::family_count;++f) text+=std::string(" ")+lg_surfaces::narrow_keys[f]+((off&lg_surfaces::bit(f)) ? "=off" : (fake&lg_surfaces::bit(f)) ? "=fake" : "=on");
    return text+"\n";
}
static void print_families(std::ostream& out,char const* label,LONG bits) {
    out<<label<<'='; bool any=false;
    for(unsigned f=0;f<lg_surfaces::family_count;++f) if(bits&lg_surfaces::bit(f)) { out<<(any ? "," : "")<<lg_surfaces::narrow_keys[f]; any=true; }
    if(!any) out<<"none";
}
static bool load_surfaces(LONG& off,LONG& fake) {
    const auto path=surfaces_path();
    if(path.empty() || !std::filesystem::exists(path) || std::filesystem::file_size(path)>4096) return false;
    std::ifstream file(path); std::string line; std::getline(file,line);
    std::istringstream tokens(line); std::string token; LONG loaded=0,faked=0;
    while(tokens>>token) {
        if(token=="surfaces") continue;
        const std::wstring wide(token.begin(),token.end()); const auto split=wide.find(L'='); unsigned family{};
        if(split==std::wstring::npos || !lg_surfaces::family_of(std::wstring_view(wide).substr(0,split),family)) continue;
        if(wide.substr(split+1)==L"off") loaded|=lg_surfaces::bit(family);
        else if(wide.substr(split+1)==L"fake" && (lg_surfaces::bit(family)&lg_surfaces::fake_capable)) faked|=lg_surfaces::bit(family);
    }
    off=loaded; fake=faked; return true;
}
static void save_surfaces(LONG off,LONG fake) { try { write_text(surfaces_path(),printed_surfaces(off,fake)); std::cout<<"surfaces_saved=1\n"; } catch(...) { std::cout<<"surfaces_saved=0\n"; } }
// ---- Style profiles
static std::wstring profile_name(std::wstring_view name) {
    if(name.empty() || name.size()>32) throw std::runtime_error("profile name must be 1 to 32 characters");
    for(auto c:name) if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'-'||c==L'_'))
        throw std::runtime_error("profile name may hold letters, digits, - and _ only");
    return std::wstring(name);
}
static bool same_name(std::wstring_view a,std::wstring_view b) { return a.size()==b.size() && _wcsnicmp(a.data(),b.data(),a.size())==0; }
static std::filesystem::path profiles_path() { const auto base=data_path(); return base.empty() ? base : base/L"profiles"; }
static std::filesystem::path profile_path(std::wstring const& name) { return profiles_path()/(name+L".txt"); }
static std::wstring active_profile() {
    const auto base=data_path(); if(base.empty()) return {};
    std::wifstream file(base/L"profile.txt"); std::wstring name; std::getline(file,name);
    try { return profile_name(name); } catch(...) { return {}; }
}
static void set_active_profile(std::wstring const& name) {
    const auto base=data_path(); if(base.empty()) return;
    if(name.empty()) { std::error_code ignored; std::filesystem::remove(base/L"profile.txt",ignored); return; }
    write_text(base/L"profile.txt",std::string(name.begin(),name.end()));
}
// Saved profile names as stored (file names without .txt), sorted case-insensitively.
static std::vector<std::wstring> saved_profiles() {
    std::vector<std::wstring> names; std::error_code error;
    const auto folder=profiles_path(); if(folder.empty() || !std::filesystem::is_directory(folder,error)) return names;
    for(auto const& entry:std::filesystem::directory_iterator(folder,error)) {
        if(!entry.is_regular_file() || entry.path().extension()!=L".txt") continue;
        try { names.push_back(profile_name(entry.path().stem().wstring())); } catch(...) {}
    }
    std::sort(names.begin(),names.end(),[](auto const& a,auto const& b){ return _wcsicmp(a.c_str(),b.c_str())<0; });
    return names;
}
static bool find_profile(std::wstring const& name,lg_style::GlassStyle& out,bool& builtin) {
    builtin=builtin_style(name,out); if(builtin) return true;
    return load_style_file(profile_path(profile_name(name)),out);
}
static std::string narrow_name(std::wstring const& name) { return std::string(name.begin(),name.end()); } // ASCII by profile_name().
// style-profile list | show NAME | save NAME | use NAME | delete NAME | rename OLD NEW
// With a live session (channel) the current style is the session's and use applies at once;
// without one it is the saved style, which the next session starts with.
static int profile_command(Channel* channel,int argc,wchar_t** argv,int first) {
    if(argc<=first) throw std::runtime_error("style-profile list|show|save|use|delete|rename");
    const std::wstring_view verb=argv[first];
    auto argument=[&](int i)->std::wstring { if(first+i>=argc) throw std::runtime_error("profile name missing"); return argv[first+i]; };
    const bool live=channel && channel->owner_alive();
    lg_style::GlassStyle current; if(live) current=channel->current_style(); else if(!load_style(current)) current=lg_style::GlassStyle{};
    const auto active=active_profile();
    if(verb==L"list") {
        auto row=[&](std::wstring const& name,bool builtin) {
            lg_style::GlassStyle look; bool unused{}; const bool found=find_profile(name,look,unused);
            const bool is_active=!active.empty() && same_name(active,name);
            std::cout<<"profile "<<narrow_name(name)<<(builtin ? " builtin" : " saved")<<(found ? "" : " unreadable")
                <<(is_active ? (found && printed(lg_style::with_look(current,look))==printed(current) ? " active" : " active-modified") : "")<<'\n';
        };
        for(auto name:builtin_names) row(name,true);
        for(auto const& name:saved_profiles()) row(name,false);
        std::cout<<"profile_active="<<narrow_name(active)<<" session_live="<<live<<'\n'; return 0;
    }
    if(verb==L"show") {
        lg_style::GlassStyle look; bool builtin{}; const auto name=argument(1);
        if(!find_profile(name,look,builtin)) throw std::runtime_error("no such profile");
        print_style(std::cout,lg_style::normalize(look)); return 0;
    }
    if(verb==L"save") {
        const auto name=profile_name(argument(1)); lg_style::GlassStyle ignored;
        if(builtin_style(name,ignored)) throw std::runtime_error("a built-in profile cannot be overwritten; choose another name");
        // A saved name that differs only in case is the same file: keep its stored spelling.
        std::wstring stored=name; for(auto const& old:saved_profiles()) if(same_name(old,name)) stored=old;
        save_style_file(profile_path(stored),current); set_active_profile(stored);
        std::cout<<"profile_saved="<<narrow_name(stored)<<'\n'; return 0;
    }
    if(verb==L"use") {
        const auto name=argument(1); lg_style::GlassStyle look; bool builtin{};
        if(!find_profile(name,look,builtin)) throw std::runtime_error("no such profile");
        std::wstring stored=profile_name(name);
        if(builtin) { stored=L"taskbar"; for(auto b:builtin_names) if(same_name(b,name)) stored=b; } // "default" is taskbar.
        else for(auto const& old:saved_profiles()) if(same_name(old,name)) stored=old;
        const auto style=lg_style::normalize(lg_style::with_look(current,look));
        if(live) channel->write_style(style);
        save_style(style); set_active_profile(stored); print_style(std::cout,style);
        std::cout<<"profile_applied="<<narrow_name(stored)<<" style_committed="<<live<<" style_saved=1\n"; return 0;
    }
    if(verb==L"delete") {
        const auto name=profile_name(argument(1)); lg_style::GlassStyle ignored;
        if(builtin_style(name,ignored)) throw std::runtime_error("a built-in profile cannot be deleted");
        if(!std::filesystem::remove(profile_path(name))) throw std::runtime_error("no such profile");
        if(same_name(active,name)) set_active_profile({});
        std::cout<<"profile_deleted="<<narrow_name(name)<<'\n'; return 0;
    }
    if(verb==L"rename") {
        const auto from=profile_name(argument(1)),to=profile_name(argument(2)); lg_style::GlassStyle ignored;
        if(builtin_style(from,ignored) || builtin_style(to,ignored)) throw std::runtime_error("built-in profiles cannot be renamed or replaced");
        if(!std::filesystem::exists(profile_path(from))) throw std::runtime_error("no such profile");
        if(!same_name(from,to) && std::filesystem::exists(profile_path(to))) throw std::runtime_error("a profile with the new name exists");
        std::filesystem::rename(profile_path(from),profile_path(to));
        if(same_name(active,from)) set_active_profile(to);
        std::cout<<"profile_renamed="<<narrow_name(to)<<'\n'; return 0;
    }
    throw std::runtime_error("style-profile list|show|save|use|delete|rename");
}
int wmain(int argc,wchar_t** argv) {
    try {
        std::cout<<std::unitbuf;
        if(native_credit && argc>1 && (std::wstring_view(argv[1])==L"--run" || std::wstring_view(argv[1])==L"--preflight")) {
            const bool run=std::wstring_view(argv[1])==L"--run";
            if(argc!=(run ? 8 : 4) || std::wstring_view(argv[argc-1])!=L"--credit-native-experiment")
                throw std::runtime_error("native credit requires explicit experiment before admission");
        }
        if(high_credit && !native_credit && argc>1 && (std::wstring_view(argv[1])==L"--run" || std::wstring_view(argv[1])==L"--preflight"))
            throw std::runtime_error("live credit is owned-only; native entry refused before admission");
        if(argc==4 && std::wstring_view(argv[1])==L"--watch") {
            const auto seconds=number(argv[3]); if(seconds<1 || seconds>60) return 2;
            Channel channel(argv[2],false); auto& data=channel.data(); std::cout<<"watch_ready=1\n";
            const auto deadline=GetTickCount64()+uint64_t(seconds)*1000;
            while(!read32(data.unsubscribed) && !read32(data.abandoned) && GetTickCount64()<deadline) Sleep(50);
            std::cout<<"session_finished cleanup="<<read32(data.cleanup)<<" unsubscribed="<<read32(data.unsubscribed)
                <<" presents="<<read32(data.presents)<<" debug_issues="<<read32(data.debug_issues)<<" error="<<read32(data.error)<<'\n'<<"session_faults="<<read32(data.faults)<<'\n'<<"session_first_fault="<<narrow(data.first_fault)<<'\n'<<"session_relayouts="<<read32(data.relayouts)<<'\n';
            print_inventory(std::cout,data);
            print_profile(std::cout,data);
            return read32(data.cleanup)==1 && read32(data.unsubscribed)==1 && !read32(data.error) && !read32(data.debug_issues) ? 0 : 1;
        }
        // Style profiles without a session: the saved style and the profile files only.
        if(argc>=3 && std::wstring_view(argv[1])==L"--style-profile") return profile_command(nullptr,argc,argv,2);
        // The surfaces' switches without a session: the saved file, which the next session starts with.
        if(argc>=2 && std::wstring_view(argv[1])==L"--surfaces") {
            LONG off=0,fake=0; const bool saved=load_surfaces(off,fake);
            if(argc>2) { for(int i=2;i<argc;++i) apply_surface_argument(off,fake,argv[i]); save_surfaces(off,fake); }
            else if(!saved) std::cout<<"no saved switches: all on\n";
            std::cout<<printed_surfaces(off,fake); return 0;
        }
        // The saved style without a session (0.2.1, the tray panel's P1): style.txt, which the next session starts with.
        // --style prints it; --style [preset=NAME] [reset] [key=value ...] changes it as the live style command does.
        // A live session keeps its own style and saves it at its next change: with one running, use --command.
        if(argc>=2 && std::wstring_view(argv[1])==L"--style") {
            lg_style::GlassStyle style; if(!load_style(style)) style=lg_style::GlassStyle{};
            for(int i=2;i<argc;++i) apply_style_argument(style,argv[i]);
            style=lg_style::normalize(style);
            if(argc>2) { try { save_style_file(style_path(),style); } catch(...) { std::cout<<"style_saved=0\n"; return 1; } }
            print_style(std::cout,style); if(argc>2) std::cout<<"style_saved=1\n";
            return 0;
        }
        if(argc>=3 && std::wstring_view(argv[1])==L"--command") {
            if(argc<4) return 2; Channel channel(argv[2],false); auto& data=channel.data();
            const std::wstring_view action=argv[3]; Command old;
            if(action==L"profile") { print_profile(std::cout,data); return 0; }
            if(action==L"status") {
                std::cout<<"state="<<read32(data.state)<<" ready="<<read32(data.ready)<<" presents="<<read32(data.presents)
                    <<" cleanup="<<read32(data.cleanup)<<" unsubscribed="<<read32(data.unsubscribed)<<" error="<<read32(data.error)
                    <<" debug_issues="<<read32(data.debug_issues)
                    <<" slot0_state="<<read32(data.slot_state[0])<<" slot0_presents="<<read32(data.slot_presents[0])
                    <<" slot1_state="<<read32(data.slot_state[1])<<" slot1_presents="<<read32(data.slot_presents[1])<<'\n'; return 0;
            }
            if(action==L"quality") {
                // Requested and active profile, the cap in force, and the cost of the runtime's
                // ticks on the taskbar's UI thread (cycles / rate = CPU seconds; see the channel).
                const auto rate=read64(data.cycles_per_second); const auto cycles=read64(data.tick_cycles);
                std::cout<<"quality_requested="<<quality_names[std::min<unsigned>(unsigned(read32(data.quality_requested)),2)]
                    <<" quality_active="<<quality_names[std::min<unsigned>(unsigned(read32(data.quality_active)),2)]
                    <<" fps_active="<<read32(data.fps_active)<<" on_battery="<<read32(data.on_battery)
                    <<" presents="<<read32(data.presents)<<" idle_skips="<<read32(data.idle_skips)<<" ticks="<<read64(data.tick_count)<<" ticks_held="<<read32(data.ticks_held)<<" tick_cycles="<<cycles<<" cycles_per_second="<<rate
                    <<" tick_cpu_ms="<<(rate>0 ? double(cycles)*1000.0/double(rate) : -1.0)
                    <<" taskview_ticks="<<read64(data.taskview_ticks)<<" taskview_cycles="<<read64(data.taskview_cycles)
                    <<" dispatch_revives="<<read32(data.dispatch_revives)
                    <<" backdrop_requested="<<backdrop_names[std::min<unsigned>(unsigned(read32(data.backdrop_requested)),2)]
                    <<" backdrop="<<(read32(data.backdrop_still) ? "still" : "live")<<" display_virtual="<<read32(data.display_virtual)
                    <<" remote_session="<<read32(data.remote_session)<<" screen_capture="<<read32(data.screen_capture)<<" fullscreen_app="<<read32(data.fullscreen_app)
                    <<" backdrop_swaps="<<read32(data.backdrop_swaps)<<" still_retakes="<<read32(data.still_retakes)<<" unlocks_seen="<<read32(data.unlocks_seen)<<'\n'; return 0;
            }
            if(action==L"style-profile") return profile_command(&channel,argc,argv,4);
            if(action==L"backdrop-refresh") {
                // The still picture taken again now, as after an unlock; waits up to 4 s for it.
                if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                if(!read32(data.backdrop_still)) { std::cout<<"backdrop=live still_retakes="<<read32(data.still_retakes)<<" (nothing to retake)\n"; return 0; }
                const LONG before=read32(data.still_retakes); InterlockedIncrement(&data.still_refresh_request);
                for(int i=0;i<80 && read32(data.still_retakes)==before;++i) Sleep(50);
                const LONG after=read32(data.still_retakes);
                std::cout<<"still_retakes="<<after<<(after==before ? " (not taken within 4 s)" : "")<<'\n'; return after==before ? 1 : 0;
            }
            if(action==L"backdrop") {
                // backdrop: what is requested and in force; backdrop auto|live|still: the style key, saved.
                if(argc==4) {
                    std::cout<<"backdrop_requested="<<backdrop_names[std::min<unsigned>(unsigned(read32(data.backdrop_requested)),2)]
                        <<" backdrop="<<(read32(data.backdrop_still) ? "still" : "live")<<" display_virtual="<<read32(data.display_virtual)
                        <<" remote_session="<<read32(data.remote_session)<<" screen_capture="<<read32(data.screen_capture)<<" fullscreen_app="<<read32(data.fullscreen_app)
                        <<" backdrop_swaps="<<read32(data.backdrop_swaps)<<" still_retakes="<<read32(data.still_retakes)<<" unlocks_seen="<<read32(data.unlocks_seen)<<'\n'; return 0;
                }
                if(argc!=5 || !channel.owner_alive()) throw std::runtime_error("backdrop auto|live|still|recording-on|recording-off needs a live controller");
                // recording-on / recording-off: the backdrop_recording key (auto also takes a screen recording for a reason to stay still).
                const std::wstring choice(argv[4]); auto style=channel.current_style();
                if(choice==L"recording-on" || choice==L"recording-off") apply_style_argument(style,choice==L"recording-on" ? L"backdrop_recording=on" : L"backdrop_recording=off");
                else apply_style_argument(style,L"backdrop="+choice);
                channel.write_style(style); save_style(style);
                std::cout<<"backdrop_committed="<<backdrop_names[unsigned(style.backdrop)]<<" backdrop_recording="<<(style.backdrop_recording ? "on" : "off")<<" style_saved=1\n"; return 0;
            }
            if(action==L"stall-test") {
                // Stops the runtime's dispatch on the taskbar thread as the stall of 2026-11-19 did;
                // the worker's watch must revive it within a few seconds (dispatch_revives).
                // stall-test [seconds]: with seconds above 1 the revive is held back that long.
                if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                const LONG seconds=argc>=5 ? std::clamp(_wtoi(argv[4]),1,30) : 1;
                InterlockedExchange(&data.stall_test,seconds); std::cout<<"stall_test_committed="<<seconds<<"\n"; return 0;
            }
            if(action==L"hang-dump-test") {
                // The session's host saves a minidump of Explorer at once, as it does when the taskbar
                // thread stalls 5 s (write_hang_dump), and this prints where it went or why not.
                if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                const LONG before=read32(data.hang_dump_done); InterlockedExchange(&data.hang_dump_request,1);
                for(int i=0;i<300 && read32(data.hang_dump_done)==before;++i) Sleep(50);
                if(read32(data.hang_dump_done)==before) throw std::runtime_error("the host made no dump within 15 s");
                wchar_t result[260]{}; wcsncpy_s(result,const_cast<wchar_t const(&)[260]>(data.hang_dump_result),_TRUNCATE);
                char out[800]{}; WideCharToMultiByte(CP_UTF8,0,result,-1,out,int(sizeof(out)),nullptr,nullptr);
                std::cout<<"hang_dump="<<out<<'\n'; return std::wstring_view(result).starts_with(L"no dump") ? 1 : 0;
            }
            if(action==L"snapshot") {
                // Diagnostic image of the glass on request; written by the runtime to %TEMP%.
                if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                const auto request=InterlockedIncrement(&data.snapshot_request);
                for(int i=0;i<60 && read32(data.snapshot_done)!=request;++i) Sleep(50);
                if(read32(data.snapshot_done)!=request) throw std::runtime_error("snapshot not written");
                wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
                std::wcout<<L"snapshot="<<temp<<L"LiquidGlass-snapshot-"<<request<<L".bmp\n"; return 0;
            }
            if(action==L"rebind-test") {
                if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                if(!read32(data.diagnostics_released)) throw std::runtime_error("diagnostics not released yet");
                InterlockedExchange(&data.rebind_test,1); std::cout<<"rebind_test_committed=1\n"; return 0;
            }
            if(action==L"surfaces") {
                // surfaces: each Explorer surface's switch, and the families whose modules were
                // refused or which stopped at their fault limit (M5 S5). surfaces KEY=on|off ...
                // (KEY all for the five): switched in the running session and saved for the next.
                LONG off=read32(data.surfaces_off),fake=read32(data.surfaces_fake);
                if(argc>4) {
                    if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                    for(int i=4;i<argc;++i) apply_surface_argument(off,fake,argv[i]);
                    InterlockedExchange(&data.surfaces_fake,fake); InterlockedExchange(&data.surfaces_off,off); save_surfaces(off,fake);
                }
                std::cout<<printed_surfaces(off,fake); print_families(std::cout,"refused",read32(data.surfaces_refused)); std::cout<<' ';
                print_families(std::cout,"faulted",read32(data.surfaces_faulted)); std::cout<<'\n';
                if(argc>4) std::cout<<"surfaces_committed=1\n";
                return 0;
            }
            if(action==L"style-show") { print_style(std::cout,channel.current_style()); return 0; }
            if(action==L"style") {
                // style [preset=NAME] [reset] [key=value ...]: merged onto the current style, then normalized.
                if(!channel.owner_alive()) throw std::runtime_error("no live controller");
                auto style=channel.current_style();
                for(int i=4;i<argc;++i) apply_style_argument(style,argv[i]);
                channel.write_style(style); save_style(style); print_style(std::cout,lg_style::normalize(style)); std::cout<<"style_committed=1 style_saved=1\n"; return 0;
            }
            if(!channel.owner_alive() || !channel.read(old)) throw std::runtime_error("no live committed controller");
            bool enabled=old.enabled,consent=old.consent,retry=false,stop=false; unsigned fps=old.fps;
            if(action==L"enable") {
                if(argc!=5 || std::wstring_view(argv[4])!=L"--allow-whole-taskbar-capture-exclusion") {
                    throw std::runtime_error("enable requires whole Taskbar capture exclusion consent");
                }
                enabled=true; consent=true;
            }
            else if(action==L"disable") enabled=false;
            else if(action==L"revoke-consent") consent=false;
            else if(action==L"retry") retry=true;
            else if(action==L"stop") stop=true;
            else if(action==L"fps" && argc==5) fps=number(argv[4]);
            else throw std::runtime_error("unknown command");
            channel.write(enabled,consent,fps,retry,stop); std::cout<<"command_committed=1\n"; return 0;
        }
        // Experiment: --locate PID DLL N makes a second diagnostics connection (VisualDiagConnectionN)
        // to a DLL built with -Locator; the locator TAP reports to %TEMP%\LiquidGlass-tree.txt.
        if(argc==5 && std::wstring_view(argv[1])==L"--locate") {
            auto xaml=LoadLibraryExW(L"Windows.UI.Xaml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            auto initialize=xaml ? reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(GetProcAddress(xaml,"InitializeXamlDiagnosticsEx")) : nullptr;
            if(!initialize) throw std::runtime_error("documented diagnostics export unavailable");
            const auto connection=L"VisualDiagConnection"+std::to_wstring(number(argv[4]));
            const auto result=initialize(connection.c_str(),number(argv[2]),L"",argv[3],locator_clsid,L"locate");
            std::cout<<"locate_result="<<result<<'\n'; return FAILED(result) ? 1 : 0;
        }
        if(argc==(native_credit ? 4 : 3) && std::wstring_view(argv[1])==L"--preflight") {
            admit_native(number(argv[2])); std::cout<<"NO_KNOWN_CONSUMER; exclusivity still requires owner attestation; native_connections=0\n"; return 0;
        }
        const bool owned=argc==5 && std::wstring_view(argv[1])==L"--owned-lease";
        const bool native=argc==(native_credit ? 8 : 7) && std::wstring_view(argv[1])==L"--run";
        if(!owned && !native) {
            std::cerr<<"usage: --run PID DLL SESSION SECONDS --exclusive-diagnostics-owner | --owned-lease SESSION TARGET_PID SECONDS | --command SESSION status|enable|disable|revoke-consent|retry|fps|stop|style|style-show|quality|backdrop|style-profile|surfaces|stall-test|hang-dump-test | --style-profile list|show|save|use|delete|rename | --surfaces [KEY=on|off ...] | --style [key=value ...]\n"; return 2;
        }
        const auto pid=number(argv[owned ? 3 : 2]); const auto seconds=number(argv[owned ? 4 : 5]);
        // SECONDS 0: no time limit (always-on, docs/m2-quality-and-always-on-2026-11-17.md). The
        // session then ends on a stop command, on the target's exit, or when the runtime
        // unsubscribes; the owner-heartbeat rule is unchanged. Production native sessions only.
        const bool unbounded=native && !native_credit && seconds==0;
        if(!unbounded && (seconds<5 || seconds>14400)) throw std::runtime_error("session bound must be 5..14400 seconds, or 0 for no limit");
        const std::wstring id=argv[owned ? 2 : 4];
        if(native) {
            if(native_credit && (seconds<30 || seconds>120)) throw std::runtime_error("native credit pilot bound is30..120 seconds");
            admit_native(pid);
            admit_runtime_image(pid,std::filesystem::path(argv[3]));
            DWORD shell{}; GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd",nullptr),&shell);
            if(shell!=pid || std::wstring_view(argv[6])!=L"--exclusive-diagnostics-owner"
                || !std::filesystem::path(argv[3]).is_absolute() || !std::filesystem::exists(argv[3]))
                throw std::runtime_error("native target/path/ownership validation failed");
        }
        Channel channel(id,true,pid); channel.write(false,false,30,false,false); auto& data=channel.data();
        { lg_style::GlassStyle saved; if(load_style(saved)) { channel.write_style(saved); std::cout<<"style_loaded=1\n"; } }
        { LONG off=0,fake=0; if(load_surfaces(off,fake)) { InterlockedExchange(&data.surfaces_fake,fake); InterlockedExchange(&data.surfaces_off,off); std::cout<<"surfaces_loaded=1 "<<printed_surfaces(off,fake); } }
        struct TargetHandle { HANDLE value{}; ~TargetHandle(){if(value) CloseHandle(value);} } target;
        target.value=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(!target.value || process_start(target.value)!=data.target_start) throw std::runtime_error("target lifetime changed");
        std::cout<<"session_created=1 target="<<pid<<" native_connections="<<(native ? 1 : 0)<<" unbounded="<<unbounded<<'\n';
        if(native) {
            auto xaml=LoadLibraryExW(L"Windows.UI.Xaml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            auto initialize=xaml ? reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(GetProcAddress(xaml,"InitializeXamlDiagnosticsEx")) : nullptr;
            if(!initialize) throw std::runtime_error("documented diagnostics export unavailable");
            InterlockedIncrement(&data.connections);
            const auto result=initialize(L"VisualDiagConnection1",pid,L"",argv[3],runtime_clsid,id.c_str());
            if(FAILED(result)) { std::cout<<"initialize_failed="<<result<<'\n'; return 1; }
        }
        // Flyout builds ask for a short-lived locator connection by signalling this event.
        const HANDLE locate=native ? CreateEventW(nullptr,FALSE,FALSE,(L"Local\\LiquidGlassLocate-"+std::to_wstring(pid)).c_str()) : nullptr;
        const auto deadline=GetTickCount64()+uint64_t(seconds)*1000;
        bool stop_sent{}; uint64_t stop_deadline{};
        // The hang dump's thread (write_hang_dump), joined before the channel goes: a session ended by Explorer's
        // end (Windows closes a hung one about 15 s in) waits for a dump begun at 5 s.
        struct Dumper { std::thread thread; ~Dumper() { if(thread.joinable()) thread.join(); } } dumper;
        bool stall_dumped{};
        // The longest time between this host's heartbeats, and from the last one to the session's end (2026-12-06):
        // Modern Standby pauses desktop apps, this host too, while Explorer runs on for a moment; the runtime then lets
        // go when the heartbeat is more than 2 s old (Channel::owner_alive). Reported with whether a stop was asked,
        // so the keeper starts a new session after an end nobody asked for (run.ps1: ENDED, not PASS).
        uint64_t beat_at{},longest_pause{};
        auto dump=[&](std::wstring why) {
            if(dumper.thread.joinable()) dumper.thread.join();
            dumper.thread=std::thread([&data,pid,start=data.target_start,why=std::move(why)] {
                std::wstring result; try { result=write_hang_dump(pid,start,why); } catch(...) { result=L"no dump: an error"; }
                wcsncpy_s(const_cast<wchar_t(&)[260]>(data.hang_dump_result),result.c_str(),_TRUNCATE);
                InterlockedIncrement(&data.hang_dump_done);
                char out[800]{}; WideCharToMultiByte(CP_UTF8,0,result.c_str(),-1,out,int(sizeof(out)),nullptr,nullptr);
                std::cout<<"hang_dump="<<out<<'\n'; });
        };
        while(!read32(data.unsubscribed) && !read32(data.abandoned)) {
            if(native) {
                if(InterlockedExchange(&data.hang_dump_request,0)) dump(L"test");
                else if(const LONG stall=read32(data.dispatch_stall_ms); stall>=5000 && !stall_dumped) {
                    stall_dumped=true; dump(L"taskbar thread stalled "+std::to_wstring(stall)+L" ms"); }
            }
            if(WaitForSingleObject(target.value,0)==WAIT_OBJECT_0){
                std::cout<<"target_exited=1 cleanup="<<read32(data.cleanup)<<" unsubscribed="<<read32(data.unsubscribed)<<'\n';
                return owned ? 0 : 3; // Host destruction, not a fabricated Unadvise acknowledgement.
            }
            { const auto now=GetTickCount64(); if(beat_at && now-beat_at>longest_pause) longest_pause=now-beat_at; beat_at=now; }
            channel.heartbeat();
            if(locate && WaitForSingleObject(locate,0)==WAIT_OBJECT_0) {
                auto xaml=GetModuleHandleW(L"Windows.UI.Xaml.dll");
                auto initialize=xaml ? reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(GetProcAddress(xaml,"InitializeXamlDiagnosticsEx")) : nullptr;
                // The name addresses an existing endpoint in the target and can be used again:
                // measured 2026-11-11, name 1 answered S_OK three times in one Explorer, while
                // names 2+ answered ERROR_NOT_FOUND until Task View had been opened once.
                const HRESULT located=initialize ? initialize(L"VisualDiagConnection1",pid,L"",argv[3],locator_clsid,L"locate") : E_FAIL;
                std::cout<<"locate_result="<<located<<'\n';
            }
            Command command; const bool requested=channel.read(command) && command.stop;
            if(((!unbounded && GetTickCount64()>=deadline) || requested) && !stop_sent) {
                if(!requested) channel.write(false,false,30,false,true);
                stop_sent=true; stop_deadline=GetTickCount64()+10000;
            }
            if(stop_sent && (owned || GetTickCount64()>=stop_deadline)) break;
            Sleep(100);
        }
        if(beat_at && GetTickCount64()-beat_at>longest_pause) longest_pause=GetTickCount64()-beat_at;
        std::cout<<"session_finished cleanup="<<read32(data.cleanup)<<" unsubscribed="<<read32(data.unsubscribed)
            <<" presents="<<read32(data.presents)<<" debug_issues="<<read32(data.debug_issues)<<" error="<<read32(data.error)<<'\n'<<"session_faults="<<read32(data.faults)<<'\n'<<"session_first_fault="<<narrow(data.first_fault)<<'\n'<<"session_relayouts="<<read32(data.relayouts)<<'\n'
            <<"session_diagnostics_released="<<read32(data.diagnostics_released)<<" rebind_required="<<read32(data.rebind_required)<<'\n'
            <<"session_idle_skips="<<read32(data.idle_skips)<<'\n'
            <<"session_stop_commanded="<<((stop_sent || read32(data.stop)) ? 1 : 0)<<'\n'
            <<"session_longest_pause_ms="<<longest_pause<<'\n';
        print_inventory(std::cout,data);
        print_profile(std::cout,data);
        return owned || (read32(data.cleanup)==1 && read32(data.unsubscribed)==1 && !read32(data.error) && !read32(data.debug_issues)) ? 0 : 1;
    } catch(std::exception const& e) { std::cerr<<"FAIL "<<e.what()<<'\n'; return 1; }
}
