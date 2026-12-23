module;
#include "../../localization/ui_literal_text.hpp"
#include "openxmb/photos/photo_library.hpp"
#include "openxmb/xmb/boot_pack.hpp"
#include "openxmb/xmb/catalog.hpp"
#include "../../localization/shell_locale.hpp"
#include "../input_bindings.hpp"
#include "desktop_settings_catalog.hpp"
#include "openxmb/music/player.hpp"
#include "openxmb/desktop/api_secrets.hpp"
#include "openxmb/desktop/http.hpp"
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/runners.hpp"
#include "openxmb/desktop/remote_play.hpp"
#include "openxmb/desktop/trophy_sound.hpp"
#include "openxmb/integrations/guide_takeover.hpp"
#include "openxmb/themes/library.hpp"
#include "../../desktop/log_path.hpp"
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_image.h>
#include <cctype>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}
#include <nlohmann/json.hpp>
#include "openxmb/integrations/desktop.hpp"
#include "openxmb/integrations/system_controls.hpp"
#include <SDL2/SDL.h>
#undef main
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <cstdlib>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <winspool.h>
#endif
export module openxmb.app:desktop_settings;
import i18n;
import auroreengine;
import openxmb.config;
import :component;
import :main;
import :choice_overlay;
import :date_time_settings;
import :info_table_overlay;
import :message_overlay;
import :passcode_entry;
import :system_control_overlays;
import :text_entry;
import :wizard_overlay;
import :xmb_presentation;

namespace app {
export class binding_capture final : public component,public event_receiver {
public:
    explicit binding_capture(std::string key) : key_(std::move(key)) {}
    float typography_scale() const override {return 2.5F;}
    result on_event(const event& input) override {
        if(input.action==action::cancel) return result::close|result::back_sound;

        if(!armed_) return result::success;
        int code=-1;
        if(key_.starts_with("pad.")) {if(const auto* button=input.get<events::controller_button_down>())code=static_cast<int>(button->button);}
        else if(const auto* key=input.get<events::key_down>())code=static_cast<int>(key->keycode);
        if(code<0) return result::success;
        input_bindings::assign(config::CONFIG.preferences,key_,code);config::CONFIG.save_config();if(host_)host_->reload_button_icons();
        return result::close|result::confirm_sound;
    }
    result tick(shell* host) override {
        host_=host;
        if(!armed_) {
            int count{};const auto* keys=SDL_GetKeyboardState(&count);bool pressed=false;
            for(int i=0;i<count;++i)pressed=pressed||keys[i]!=0;
            for(const auto& [id,controller]:host->get_window()->controllers) {
                for(int i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i)pressed=pressed||SDL_GameControllerGetButton(controller.get(),static_cast<SDL_GameControllerButton>(i))!=0;
                for(const auto axis:{SDL_CONTROLLER_AXIS_TRIGGERLEFT,SDL_CONTROLLER_AXIS_TRIGGERRIGHT})
                    pressed=pressed||SDL_GameControllerGetAxis(controller.get(),axis)>8192;
            }
            armed_=!pressed;
        }
        return result::success;
    }
    void render(auroreengine::gui_renderer& r,shell* shell) override {
        xmb_canvas c(r);c.rect(0,0,1920,1080,{0,0,0,0.28F});
        c.rect(0,199,1920,1,{1,1,1,0.75F});c.rect(0,879,1920,1,{1,1,1,0.75F});
        c.text("Change Binding",960,350,36,{1,1,1,1},0,true);
        c.text("Release the controls, then press a "+std::string(key_.starts_with("pad.")?"controller button":"keyboard key")+" for "+key_.substr(4),960,500,28,{1,1,1,1},0,true);
        shell->render_controller_buttons(r,0.5F,0.81F,std::array{std::pair{action::cancel,"Cancel"}});
    }
private:
    std::string key_;bool armed_{};shell* host_{};
};
}

namespace app::desktop_settings {
using namespace mfk::i18n::literals;

namespace {
#ifdef _WIN32
std::string narrow_wide(const wchar_t* text) {
    if(!text || !*text) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if(needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
    return out;
}
std::wstring widen_utf8(const std::string& text) {
    if(text.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if(needed <= 1) return {};
    std::wstring out(static_cast<std::size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), needed);
    return out;
}
struct PrinterInfoRow { std::string name, driver, port, status; };
std::vector<PrinterInfoRow> enumerate_printers() {
    std::vector<PrinterInfoRow> rows;
    HMODULE mod = LoadLibraryExW(L"winspool.drv", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!mod) return rows;
    using EnumFn = BOOL(WINAPI*)(DWORD, LPWSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD);
    auto fn = reinterpret_cast<EnumFn>(GetProcAddress(mod, "EnumPrintersW"));
    if(fn) {
        DWORD needed = 0, returned = 0;
        fn(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 2, nullptr, 0, &needed, &returned);
        if(needed > 0 && needed < 4 * 1024 * 1024) {
            std::vector<BYTE> buf(needed);
            if(fn(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 2, buf.data(), needed, &needed, &returned)) {
                const auto* info = reinterpret_cast<const PRINTER_INFO_2W*>(buf.data());
                for(DWORD i = 0; i < returned; ++i) {
                    const std::string st = (info[i].Status & PRINTER_STATUS_OFFLINE) ? "Offline"
                                         : (info[i].Status & PRINTER_STATUS_ERROR) ? "Error" : "Ready";
                    rows.push_back({narrow_wide(info[i].pPrinterName), narrow_wide(info[i].pDriverName),
                                    narrow_wide(info[i].pPortName), st});
                }
            }
        }
    }
    FreeLibrary(mod);
    return rows;
}
std::string current_default_printer() {
    HMODULE mod = LoadLibraryExW(L"winspool.drv", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!mod) return {};
    using GetDefFn = BOOL(WINAPI*)(LPWSTR, LPDWORD);
    auto fn = reinterpret_cast<GetDefFn>(GetProcAddress(mod, "GetDefaultPrinterW"));
    std::string out;
    if(fn) {
        DWORD chars = 0;
        fn(nullptr, &chars);
        if(chars > 1 && chars < 4096) {
            std::wstring buf(chars, L'\0');
            if(fn(buf.data(), &chars)) out = narrow_wide(buf.c_str());
        }
    }
    FreeLibrary(mod);
    return out;
}
bool set_default_printer(const std::string& name) {
    HMODULE mod = LoadLibraryExW(L"winspool.drv", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!mod) return false;
    using SetDefFn = BOOL(WINAPI*)(LPCWSTR);
    auto fn = reinterpret_cast<SetDefFn>(GetProcAddress(mod, "SetDefaultPrinterW"));
    const std::wstring wname = widen_utf8(name);
    const bool ok = fn && !wname.empty() && fn(wname.c_str()) != FALSE;
    FreeLibrary(mod);
    return ok;
}
#else
struct PrinterInfoRow { std::string name, driver, port, status; };
std::vector<PrinterInfoRow> enumerate_printers() { return {}; }
std::string current_default_printer() { return {}; }
bool set_default_printer(const std::string&) { return false; }
#endif
// Values that ask the system (processes, Steam, the print spooler, files)
// take milliseconds each, and the menu reads every value as it draws. They are
// found on a worker thread and kept for a few seconds; the menu shows the last
// answer meanwhile, and a changed setting asks again at once.
struct background_value {
    std::string text;
    std::chrono::steady_clock::time_point found{};
    std::future<std::string> pending;
};
std::map<std::string,background_value>& background_values() {static std::map<std::string,background_value> values;return values;}
std::string probe_value(const std::string& key,std::function<std::string()> probe) {
    auto& entry=background_values()[key];
    const auto now=std::chrono::steady_clock::now();
    if(entry.pending.valid()&&entry.pending.wait_for(std::chrono::seconds{0})==std::future_status::ready) {
        try {entry.text=entry.pending.get();} catch(const std::exception&) {}
        entry.found=now;
    }
    if(!entry.pending.valid()&&(entry.found==std::chrono::steady_clock::time_point{}||now-entry.found>std::chrono::seconds{4}))
        entry.pending=std::async(std::launch::async,std::move(probe));
    return entry.text;
}
unsigned& settings_changes() {static unsigned changes=0;return changes;}
void refresh_probed_values() {++settings_changes();for(auto& [key,entry]:background_values())entry.found={};}
} // namespace

// Counts settings chosen or opened, so a reader of the values knows to read
// them again at once.
export unsigned settings_generation() {return settings_changes();}

export std::string value(const std::string& key,shell* host=nullptr) {
    const auto& c=config::CONFIG;
    if(key=="audio.channels") {const auto v=c.preference(key,"Automatic");return v.empty()?"Automatic":v;}
    if(key=="audio.soundscape") return c.preference(key, "Original")=="Classic" ? "Classic" : "Original";
    if(key=="system.clock") return date_time::automatic_clock() ? "Automatic" : "Set Manually";
    if(key=="system.timezone") return date_time::current_zone().label();
    if(key=="system.timezone.daylight") return date_time::daylight_label();
    const auto hex=[](const auto& color) {std::string value="#000000";constexpr char digits[]="0123456789abcdef";for(int i=0;i<3;++i){const auto byte=std::clamp(static_cast<int>(color[i]*255+0.5F),0,255);value[1+i*2]=digits[byte>>4];value[2+i*2]=digits[byte&15];}return value;};
    if(key=="theme.icon.color")return c.iconColorAuto?"auto":hex(c.iconColor);
    if(key=="theme.text.color")return hex(c.textColor);
    if(host&&!host->get_window()->config.headless) {
        if(key=="display.mode") {const auto flags=SDL_GetWindowFlags(host->get_window()->win.get());return (flags&SDL_WINDOW_FULLSCREEN_DESKTOP)==SDL_WINDOW_FULLSCREEN_DESKTOP?"Borderless":(flags&SDL_WINDOW_FULLSCREEN)?"Fullscreen":"Windowed";}
        if(key=="display.monitor")return std::to_string(SDL_GetWindowDisplayIndex(host->get_window()->win.get()));
        if(key=="display.resolution") {int w{},h{};SDL_GetWindowSize(host->get_window()->win.get(),&w,&h);return std::to_string(w)+"x"+std::to_string(h);}
        if(key=="audio.device") {const auto name=host->audio_device_name();return name.empty()?"System Default":name;}
    }
    if(key=="language") return c.language;
    if(key=="text.scale") return std::to_string(c.textScale).substr(0,3);
    if(key=="vsync") return c.vsync?"On":"Off";
    if(key=="fps") return c.maxFPS>10000?"Unlimited":std::to_string(static_cast<int>(c.maxFPS));
    if(key=="samples") return std::to_string(c.sampleCount);
    if(key=="glass") return c.iconGlassRefraction?"On":"Off";
    if(key=="theme.icon.style") return c.iconStyle;
    if(key=="theme.font") return c.fontPath.string();
    if(key=="controller.type") return c.controllerType;
    if(key=="controller.rumble") return c.controllerRumble?"On":"Off";
    if(key=="controller.analog") return c.controllerAnalogStick?"On":"Off";
    if(key=="pictures.folder") return c.pictures_path().string();
    if(key=="music.folder") return c.music_path().string();
    if(key=="videos.folder") return c.videos_path().string();
    if(key=="debug.fps") return c.showFPS?"On":"Off";
    if(key=="debug.memory") return c.showMemory?"On":"Off";
    if(key=="about") return "OpenXMB " OPENXMB_VERSION_STRING;
    if(key=="system.update.internet") return "OpenXMB " OPENXMB_VERSION_STRING;
    if(key=="update.channel") return c.preference(key,"Default");
    if(key=="update.automatic") return c.preference(key,"Notify Only");
    if(key=="games.discovery.automatic") return c.preference(key,"On");
    if(key=="system.name") return c.preference(key,"OpenXMB system");
    if(key=="autostart") return c.autostart?"On":"Off";
    if(key=="audio.trophy.file")return trophy_sound_file_label(c.preference(key));
    if(key=="games.guide.takeover") return probe_value(key,[] {
        const auto st = openxmb::integrations::inspect_guide_takeover();
        if(!st.supported) return std::string{"Not Needed"};
        return std::string{st.needs_setup() ? "Not Configured" : "Active"};
    });
    if(key=="printer.default") return probe_value(key,[] {
        const auto def = current_default_printer();
        return def.empty() ? std::string{"None"} : def;
    });
    if(key=="chat.mic.device") {
        const auto saved_mic = c.preference(key);
        return saved_mic.empty() ? "System Default" : saved_mic;
    }
    if(key=="chat.mic.volume") { const auto v = c.preference(key); return v.empty() ? "100" : v; }
    if(key=="chat.ptt" || key=="security.browser.lock" || key=="security.signin.lock") { const auto v = c.preference(key); return v.empty() ? "Off" : v; }
    if(key=="security.pin") return passcode_set() ? "Set" : "Not Set";
    if(key=="music.crossfade") { const auto v = c.preference(key); return v.empty() ? "Off" : v; }
    if(key=="music.frequency") { const auto v = c.preference(key); return v.empty() ? "48 kHz" : v; }
    if((key=="startup.coldboot.logo"||key=="startup.gameboot.logo")&&!c.preference(key).empty()) {
        const auto name=std::filesystem::u8path(c.preference(key)).filename().u8string();return {name.begin(),name.end()};
    }
    const auto saved=c.preference(key);if(!saved.empty()) return saved;
    if(key=="startup.coldboot.text"||key=="startup.gameboot.text"||key=="startup.coldboot.logo"||key=="startup.gameboot.logo") return "Original";
    if(key=="audio.device") return "System Default";
    if(key=="audio.trophy.mode") return "Off";
    if(key=="browser.homepage") return "https://duckduckgo.com";
    if(key=="browser.downloads") return (openxmb::integrations::user_data_directory()/"downloads").string();
    if(key=="games.folder") return (openxmb::integrations::user_data_directory()/"games").string();
    if(key.starts_with("audio.") && key!="audio.startup" && key!="audio.background" && key!="audio.duck") return "100";
    if(key=="music.visualizer") return "Wave";
    if(key=="music.group") return "Folders";
    if(key=="music.sort") return "Name";
    if(key=="video.hardware") return "auto";
    if(key=="photo.duration") return "5";
    if(key=="photo.transition") return "Fade";
    if(key=="photo.fit"||key=="video.fit") return "Fit";
    if(key=="video.subtitle.size"||key=="display.brightness"||key=="browser.zoom") return "1.0";
    if(key=="video.audio.language") return "Default";
    if(key=="video.subtitle.language") return "Off";
    if(key=="time.format") return "24-hour";
    if(key=="date.format") return "DD/MM/YYYY";
    if(key=="input.repeat") return "180";
    if(key=="browser.search") return "DuckDuckGo";
    if(key=="display.mode") {
        if(host && !host->get_window()->config.headless) {
            const auto flags=SDL_GetWindowFlags(host->get_window()->win.get());
            if((flags&SDL_WINDOW_FULLSCREEN_DESKTOP)==SDL_WINDOW_FULLSCREEN_DESKTOP)return "Borderless";
            return (flags&SDL_WINDOW_FULLSCREEN)?"Fullscreen":"Windowed";
        }
        return "Borderless";
    }
    if(key=="games.launch") return "Minimise";
    if(key=="artwork.steamgriddb.automatic") return "On";
    if(key=="artwork.steamgriddb.key") {
        const auto env_name = c.preference("artwork.steamgriddb.key_env", "STEAMGRIDDB_API_KEY");
        if(openxmb::desktop::is_valid_env_var_name(env_name)) {
            if(const char* env_val = std::getenv(env_name.c_str()); env_val && *env_val) return "Set via Env";
        }
        return openxmb::desktop::load_api_secret("steamgriddb").empty() ? "Not Set" : "Saved";
    }
    if(key=="artwork.steamgriddb.key_env") return "STEAMGRIDDB_API_KEY";
    if(key.starts_with("kiosk.show.")) return "On";
    if(key=="social.notifications") return "All";
    if(key=="social.notifications.in_game"||key=="social.discord.presence") return "On";
    if(key=="social.steam.key_env") return "STEAM_WEB_API_KEY";
    if(key=="remoteplay.resolution") return "1080p";
    if(key=="remoteplay.fps") return "60 fps";
    if(key=="remoteplay.bitrate") return "20 Mbps";
    if(key=="remoteplay.codec") return "Auto";
    if(key=="remoteplay.controller") return "On";
    if(key=="remoteplay.sunshine.toggle") return probe_value(key,[exe=c.exe_directory / "XMS.bin.exe"] {
        const auto st = openxmb::desktop::remote_play::detect_sunshine(exe);
        if(!st.installed) return std::string{"Not Installed"};
        return std::string{st.running ? "Running" : "Stopped"};
    });
    if(key=="remoteplay.sunshine.add_app") return probe_value(key,[exe=c.exe_directory / "XMS.bin.exe"] {
        const auto st = openxmb::desktop::remote_play::detect_sunshine(exe);
        if(!st.installed) return std::string{"Sunshine Not Found"};
        return std::string{st.openxmb_registered ? "Registered" : "Not Added"};
    });
    if(key=="remoteplay.devices") return probe_value(key,[] {
        const auto saved = openxmb::desktop::remote_play::load_saved_hosts(openxmb::desktop::remote_play::default_hosts_store_path());
        return saved.empty() ? std::string{"None"} : std::to_string(saved.size());
    });
    if(key=="remoteplay.steam") return probe_value(key,[options=openxmb::desktop::runner_options_from_preferences(c.preferences)] {
        const auto runners = openxmb::desktop::discover_runners(options);
        const bool has_steam = std::ranges::any_of(runners, [](const auto& r){ return r.id == "steam" && bool(r); });
        return std::string{has_steam ? "Available" : "Not Found"};
    });
    if(key=="power.background.fps") return "30";
    if(key=="power.dim"||key=="music.shuffle"||key=="music.repeat"||key=="photo.shuffle"||key=="time.seconds"||key=="power.reduced.motion") return "Off";
    if(key=="startup.coldboot.style"||key=="startup.gameboot.style") return "Standard";
    if(key=="startup.intro"||key=="startup.warning"||key=="audio.startup"||key=="audio.background"||key=="audio.duck"||key=="music.background"||key=="music.artwork"||key=="video.resume"||key=="photo.repeat"||key=="input.osk"||key=="power.keep.awake") return "On";
    return {};
}
export std::string display_value(const std::string& key,shell* host=nullptr) {
    const auto raw=value(key,host);
    if(key=="artwork.steamgriddb.key_env") {
        const bool resolved = !openxmb::desktop::resolve_api_key("steamgriddb", raw).empty();
        return raw + (resolved ? " (Set)" : " (Not Set)");
    }
    if(key=="social.steam.key_env") {
        const char* env_val=!raw.empty()?std::getenv(raw.c_str()):nullptr;
        return raw + (env_val&&*env_val ? " (Set)" : " (Not Set)");
    }
    return key=="language" ? openxmb::localization::shell_locale::language_label(raw) :
        openxmb::localization::shell_locale::translate(raw);
}
void show_error(shell* shell,const std::string& message) {
    shell->emplace_overlay<message_overlay>("Settings",message);
}
void apply(shell* shell,const std::string& key,const std::string& selected) {
    refresh_probed_values();
    auto& c=config::CONFIG;auto* window=shell->get_window();
    if(key=="system.clock") {
        if(selected=="Set Manually") shell->emplace_overlay<date_time::date_time_entry_overlay>();
        else date_time::set_automatic_clock();
        return;
    }
    if(key=="system.timezone.daylight") {date_time::set_daylight(selected);return;}
    // The locks are changed only by someone who knows the passcode, as with
    // the PS3's Internet Browser Start Control. Turning one on with no
    // passcode yet sets one first.
    if(key=="security.signin.lock"||key=="security.browser.lock") {
        if(selected==value(key,shell))return;
        const auto store=[key,selected]{config::CONFIG.preferences[key]=selected;config::CONFIG.save_config();};
        if(!passcode_set()) {
            if(selected!="On") {store();return;}
            shell->emplace_overlay<message_overlay>("Security Settings","A passcode is needed first. Set one now?",
                std::vector<std::string>{"Yes","No"},[shell,store](unsigned i){if(i==0)choose_new_passcode(shell,store);});
            return;
        }
        require_passcode(shell,"Enter the passcode.",store);
        return;
    }
    if(key=="audio.trophy.mode") {
        if(selected!="Off"&&selected!="User-supplied") {show_error(shell,"Choose Off or User-supplied.");return;}
        if(selected=="User-supplied") {
            const auto checked=openxmb::desktop::TrophySound::inspect(c.preference("audio.trophy.file"));
            if(!checked.ok()){show_error(shell,openxmb::desktop::TrophySound::describe(checked.status));return;}
        }
    }
    if(key=="audio.trophy.file"&&!selected.empty()) {
        const auto checked=openxmb::desktop::TrophySound::inspect(selected);
        if(!checked.ok()){show_error(shell,openxmb::desktop::TrophySound::describe(checked.status));return;}
    }
    if(key=="theme.icon.color"||key=="theme.text.color") {
        const bool automatic=key=="theme.icon.color"&&(selected=="auto"||selected=="original");
        const bool hex=selected.size()==7&&selected.front()=='#'&&std::all_of(selected.begin()+1,selected.end(),[](unsigned char c){return std::isxdigit(c)!=0;});
        if(!automatic&&!hex){show_error(shell,"Use a six-digit hexadecimal colour such as #ffeefc.");return;}
    }
    if(key=="browser.homepage") {const auto checked=openxmb::integrations::validate_browser_url(selected);if(!checked){show_error(shell,checked.message);return;}}
    if(key=="system.name") SDL_SetWindowTitle(window->win.get(),selected.c_str());
    if(key=="display.brightness") {
        try {
            const float lvl = std::clamp(std::stof(selected) / 1.2F, 0.1F, 1.0F);
            static_cast<void>(openxmb::integrations::set_display_brightness(lvl));
        } catch(...) {}
    }
    if(key=="audio.master") {
        try {
            const float vol = std::clamp(std::stof(selected) / 100.0F, 0.0F, 1.0F);
            static_cast<void>(openxmb::integrations::set_system_master_volume(vol));
        } catch(...) {}
    }
    if(key=="language") {c.setLanguage(selected);c.save_config();return;}
    if(key=="text.scale") {c.textScale=std::stod(selected);shell->reload_fonts();}
    else if(key=="vsync") c.setVSync(selected=="On");
    else if(key=="fps") {c.setMaxFPS(selected=="Unlimited"?0:std::stod(selected));window->config.fpsLimit=selected=="Unlimited"?0:std::stod(selected);}
    else if(key=="samples") {
        const auto samples=auroreengine::rhi::sample_count_from_int(std::stoi(selected));
        if(!window->supports_sample_count(samples)) {show_error(shell,"This sample count is unavailable on the active GPU.");return;}
        c.setSampleCount(static_cast<int>(samples));shell->request_swapchain_rebuild(samples);
    }
    else if(key=="theme.icon.style") c.setIconStyle(selected);
    else if(key=="theme.icon.color") c.setIconColor(selected);
    else if(key=="theme.text.color") c.setTextColor(selected);
    else if(key=="theme.font") {if(!std::filesystem::is_regular_file(std::filesystem::u8path(selected))) {show_error(shell,"Font file not found.");return;}shell->set_font_file(selected);}
    else if(key=="theme.wallpaper") {if(!std::filesystem::is_regular_file(std::filesystem::u8path(selected))) {show_error(shell,"Background file not found.");return;}auto ext=std::filesystem::u8path(selected).extension().string();std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        const std::array<std::string_view,13> videos{".mp4",".mkv",".webm",".mov",".m4v",".avi",".wmv",".mpg",".mpeg",".ts",".m2ts",".vob",".ogv"};
        const bool video=std::find(videos.begin(),videos.end(),ext)!=videos.end();
        if(video) {AVFormatContext* context{};const bool opened=avformat_open_input(&context,selected.c_str(),nullptr,nullptr)>=0;const bool valid=opened&&avformat_find_stream_info(context,nullptr)>=0&&av_find_best_stream(context,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0)>=0;avformat_close_input(&context);if(!valid){show_error(shell,"This video cannot be opened.");return;}}
        else {auto* image=IMG_Load(selected.c_str());if(!image){show_error(shell,"This file is not a supported image or video.");return;}SDL_FreeSurface(image);}
        c.setBackgroundImage(selected);c.setBackgroundType(video?config::config::background_type::video:config::config::background_type::image);}
    else if(key=="theme.sounds") {const auto folder=std::filesystem::u8path(selected);if(!std::filesystem::is_directory(folder)) {show_error(shell,"Sound folder not found.");return;}for(const auto* name:{"ok.wav","confirm.wav","cancel.wav","back.wav"}) {auto* sound=Mix_LoadWAV((folder/name).string().c_str());if(!sound){show_error(shell,std::string("Sound set needs a playable ")+name);return;}Mix_FreeChunk(sound);}}
    else if(key=="glass") c.setIconGlassRefraction(selected=="On");
    else if(key=="controller.type") c.setControllerType(selected);
    else if(key=="controller.rumble") c.setControllerRumble(selected=="On");
    else if(key=="controller.analog") c.setControllerAnalogStick(selected=="On");
    else if(key=="debug.fps") c.setShowFPS(selected=="On");
    else if(key=="debug.memory") c.setShowMemory(selected=="On");
    else if(key=="pictures.folder"||key=="music.folder"||key=="videos.folder"||key=="games.folder"||key=="browser.downloads") {
        if(!std::filesystem::is_directory(std::filesystem::u8path(selected))) {show_error(shell,"Choose an existing folder.");return;}
        if(key=="pictures.folder") c.picturesPath=std::filesystem::u8path(selected);
        if(key=="music.folder") c.musicPath=std::filesystem::u8path(selected);
        if(key=="videos.folder") c.videosPath=std::filesystem::u8path(selected);
        if(key=="games.folder") {openxmb::desktop::Library library;library.add_game_root(std::filesystem::u8path(selected));}
    }
    else if(key=="display.mode") {
        const auto flags=selected=="Windowed"?0:selected=="Borderless"?SDL_WINDOW_FULLSCREEN_DESKTOP:SDL_WINDOW_FULLSCREEN;
        if(SDL_SetWindowFullscreen(window->win.get(),flags)!=0) {show_error(shell,SDL_GetError());return;}
        window->config.fullscreen=selected!="Windowed";
    }
    else if(key=="display.monitor") {const int index=std::stoi(selected);SDL_Rect bounds{};if(SDL_GetDisplayBounds(index,&bounds)==0) SDL_SetWindowPosition(window->win.get(),bounds.x,bounds.y);}
    else if(key=="display.resolution") {int w=0,h=0;const auto x=selected.find('x');if(x!=std::string::npos) {w=std::stoi(selected.substr(0,x));h=std::stoi(selected.substr(x+1));}if(w>0&&h>0) {SDL_DisplayMode mode{};mode.w=w;mode.h=h;SDL_SetWindowDisplayMode(window->win.get(),&mode);SDL_SetWindowSize(window->win.get(),w,h);}}
    else if(key=="autostart") {
#ifdef _WIN32
        HKEY handle{};if(RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0,nullptr,0,KEY_SET_VALUE,nullptr,&handle,nullptr)!=ERROR_SUCCESS) {show_error(shell,"Unable to update launch at login.");return;}
        const auto command=L"\""+(c.exe_directory/L"OpenXMB.exe").wstring()+L"\"";
        const auto result=selected=="On"?RegSetValueExW(handle,L"OpenXMB",0,REG_SZ,reinterpret_cast<const BYTE*>(command.c_str()),static_cast<DWORD>((command.size()+1)*sizeof(wchar_t))):RegDeleteValueW(handle,L"OpenXMB");RegCloseKey(handle);
        if(result!=ERROR_SUCCESS&&result!=ERROR_FILE_NOT_FOUND) {show_error(shell,"Unable to update launch at login.");return;}
#else
        const auto home=std::getenv("HOME");if(!home) {show_error(shell,"Home directory unavailable.");return;}
        const auto file=std::filesystem::path(home)/".config/autostart/openxmb.desktop";
        std::filesystem::create_directories(file.parent_path());
        if(selected=="On") {std::ofstream out(file);out<<"[Desktop Entry]\nType=Application\nName=OpenXMB\nExec=\""<<(c.exe_directory/"XMS.bin").string()<<"\"\n";}
        else std::filesystem::remove(file);
#endif
        c.autostart=selected=="On";
    }
    if((key=="startup.coldboot.text"||key=="startup.gameboot.text")&&selected.size()>128) {show_error(shell,"Use a shorter text.");return;}
    if((key=="startup.coldboot.logo"||key=="startup.gameboot.logo")&&!selected.empty()) {
        try {static_cast<void>(openxmb::photos::load_logo(std::filesystem::u8path(selected)));}
        catch(const std::exception&) {show_error(shell,"This file is not a supported image.");return;}
    }
    if(key=="youtube.executable" && !selected.empty() && !std::filesystem::is_regular_file(std::filesystem::u8path(selected)) && !std::filesystem::is_directory(std::filesystem::u8path(selected))) {show_error(shell,"Choose an installed executable or application bundle, or leave empty for automatic discovery.");return;}
    if(key=="audio.device"&&!shell->set_audio_device(selected=="System Default"?std::string{}:selected)) {show_error(shell,openxmb::music::service().snapshot().error);return;}
    if(key=="artwork.steamgriddb.key") {
        if(!openxmb::desktop::save_api_secret("steamgriddb", selected)) {
            show_error(shell, "Could not save the SteamGridDB API key.");
            return;
        }
        show_error(shell, selected.empty()
            ? "Saved SteamGridDB API key cleared."
            : "SteamGridDB API key saved. Automatic and manual artwork lookups are now active.");
        return;
    }
    if(key=="artwork.steamgriddb.key_env" && openxmb::desktop::looks_like_api_key(selected)) {
        if(!openxmb::desktop::save_api_secret("steamgriddb", selected)) {
            show_error(shell, "Could not save the SteamGridDB API key.");
            return;
        }
        show_error(shell, "Detected an API key and saved it securely. SteamGridDB artwork lookup is now active.");
        return;
    }
    c.preferences[key]=selected;c.save_config();
    if(key.starts_with("kiosk.show.")) shell->queue_menu_reload();
    if(key=="theme.sounds")shell->reload_theme_sounds();
    if(key=="audio.trophy.mode"||key=="audio.trophy.file")shell->reload_trophy_sound();
    if(key=="audio.soundscape")shell->reload_theme_sounds();
    if(key=="audio.channels"&&!shell->set_audio_device(shell->audio_device_name()))show_error(shell,openxmb::music::service().snapshot().error);
    if(key=="music.group"||key=="music.sort"||key.ends_with(".folder")) shell->reload_menu();
}
// Applies one setting chosen outside the Settings column (Initial Setup),
// with the same validation, side effects and save as choosing it there.
export void apply_setting(shell* shell,const std::string& key,const std::string& selected) {apply(shell,key,selected);}
export void activate(shell* shell,const openxmb::xmb::CatalogNode& node) {
    const auto key=node.action_id.substr(8);const auto title=key;
    refresh_probed_values();
    if(key=="system.update" || key=="system.update.internet") {shell->start_system_update();return;}
    if(key=="theme.install") {shell->emplace_overlay<text_entry_overlay>("Theme archive or folder","",[shell](std::string path){try {shell->theme_library()->import_theme(std::filesystem::u8path(path));shell->reload_menu();}catch(const std::exception& e){show_error(shell,e.what());}});return;}
    if(key=="theme.preset.save") {shell->emplace_overlay<text_entry_overlay>("Preset name","",[shell](std::string name){try {auto library=shell->theme_library();const auto theme=library->create_custom_theme(name,nlohmann::json::parse(config::CONFIG.shell_snapshot()));library->save_preset(name,theme.id,{});}catch(const std::exception& e){show_error(shell,e.what());}});return;}
    if(key=="theme.preset.load") {const auto names=shell->theme_library()->presets();if(names.empty()){show_error(shell,"No saved theme presets.");return;}shell->emplace_overlay<choice_overlay>(names,0,[shell,names](unsigned i){try{shell->apply_theme(shell->theme_library()->load_preset(names.at(i)));}catch(const std::exception& e){show_error(shell,e.what());}});return;}
    if(key=="theme.reset") {shell->emplace_overlay<message_overlay>("Restore Original Theme?","Restore the original theme appearance?",std::vector<std::string>{"No","Yes"},[shell](unsigned i){if(i)shell->apply_theme(shell->theme_library()->revert());});return;}
    if(key=="system.timezone") {date_time::open_time_zone_list(shell);return;}
    if(key=="about") {shell->open_panel("about");return;}
    if(key=="licenses") {shell->open_panel("licenses");return;}
    if(key=="browser.clear") {shell->emplace_overlay<message_overlay>("Clear Browsing Data?","Remove browser cookies, site storage and cached pages?",std::vector<std::string>{"No","Yes"},[](unsigned i){if(i) {config::CONFIG.preferences["browser.clear_site_data"]=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());config::CONFIG.save_config();}});return;}
    if(key=="reset") {shell->emplace_overlay<message_overlay>("Restore Default Settings?","Restore this profile's preferences? Your media files will be preserved.",std::vector<std::string>{"No","Yes"},[shell](unsigned i){if(i) shell->reset_settings();});return;}
    if(key=="music.rescan") {shell->reload_menu();return;}
    if(key=="games.rescan") {
        try {
            openxmb::desktop::Library library;
            openxmb::desktop::GameDiscoveryOptions options;
            options.rpcs3_executable=std::filesystem::u8path(config::CONFIG.preference("runner.rpcs3.path"));
            options.pcsx2_executable=std::filesystem::u8path(config::CONFIG.preference("runner.pcsx2.path"));
            options.duckstation_executable=std::filesystem::u8path(config::CONFIG.preference("runner.duckstation.path"));
            options.ppsspp_executable=std::filesystem::u8path(config::CONFIG.preference("runner.ppsspp.path"));
            const auto count=library.scan_games(options);
            shell->queue_menu_reload();
            show_error(shell,"Added "+std::to_string(count)+" games to the library.");
        } catch(const std::exception& error) {show_error(shell,error.what());}
        return;
    }
    if(key=="startup.coldboot.style"||key=="startup.gameboot.style") {
        const auto kind = key=="startup.coldboot.style"
            ? openxmb::xmb::BootPackKind::coldboot
            : openxmb::xmb::BootPackKind::gameboot;
        const std::vector<std::filesystem::path> roots{
            config::CONFIG.asset_directory,
            openxmb::integrations::user_data_directory(),
        };
        const auto labels = openxmb::xmb::boot_pack_labels(kind, roots);
        const auto current = value(key, shell);
        const auto it = std::find(labels.begin(), labels.end(), current);
        const unsigned sel = it == labels.end() ? 0u : static_cast<unsigned>(it - labels.begin());
        shell->emplace_overlay<choice_overlay>(labels, sel, [shell, key, labels](unsigned idx) {
            if(idx < labels.size()) apply(shell, key, labels[idx]);
        });
        return;
    }
    if(key=="games.emulation") {shell->open_panel("emulation");return;}
    if(key=="games.runners") {shell->open_panel("runners");return;}
    if(key=="artwork.steamgriddb.key") {
        shell->emplace_overlay<text_entry_overlay>("SteamGridDB API Key (leave blank to clear)", "", [shell](std::string text){
            try { apply(shell, "artwork.steamgriddb.key", text); }
            catch(const std::exception& e) { show_error(shell, e.what()); }
        });
        return;
    }
    if(key=="system.custom_sections") {shell->open_panel("custom");return;}
    if(key=="games.guide.takeover") {
        const auto st = openxmb::integrations::inspect_guide_takeover();
        if(!st.supported) { show_error(shell, "Automatic Guide takeover is only needed on Windows."); return; }
        shell->emplace_overlay<choice_overlay>(
            std::vector<std::string>{"Enable Takeover", "Restore Defaults"},
            st.needs_setup() ? 0u : 1u,
            [shell](unsigned idx) {
                const auto res = idx == 0 ? openxmb::integrations::apply_guide_takeover(true)
                                          : openxmb::integrations::restore_guide_takeover(true);
                config::CONFIG.preferences["guide.takeover.prompted"] = idx == 0 ? "enabled" : "restored";
                config::CONFIG.save_config();
                show_error(shell, res.message);
            });
        return;
    }
    if(key=="games.cores.download") {
        static const std::array<std::pair<const char*, const char*>, 10> cores{{
            {"SNES (Snes9x)", "snes9x"},
            {"Game Boy Advance (mGBA)", "mgba"},
            {"Game Boy / Color (Gambatte)", "gambatte"},
            {"NES (FCEUmm)", "fceumm"},
            {"Mega Drive / Genesis (Genesis Plus GX)", "genesis_plus_gx"},
            {"Nintendo 64 (Mupen64Plus-Next)", "mupen64plus_next"},
            {"Nintendo DS (melonDS)", "melonds"},
            {"PlayStation (SwanStation)", "swanstation"},
            {"Atari 2600 (Stella)", "stella"},
            {"Update All Installed Cores", ""}
        }};
        std::vector<std::string> labels;
        labels.reserve(cores.size());
        for(const auto& [label, id] : cores) labels.emplace_back(label);
        shell->emplace_overlay<choice_overlay>(labels, 0u, [shell](unsigned idx) {
            if(idx >= cores.size()) return;
            const std::string id(cores[idx].second);
            if(id.empty()) shell->update_libretro_cores();
            else shell->offer_libretro_cores({id}, "Install this libretro core into OpenXMB's managed cores folder.");
        });
        return;
    }
    if(key=="accessory.bluetooth") {
        shell->emplace_overlay<bluetooth_devices_overlay>();
        return;
    }
    if(key=="accessory.audio_device") {
        shell->emplace_overlay<audio_device_overlay>();
        return;
    }
    if(key=="audio.output_wizard") {
        std::vector<wizard_overlay::Step> steps;
        {
            wizard_overlay::Step s;
            s.kind = wizard_overlay::StepKind::choice;
            s.prompt = "Select the connector on the TV or AV amplifier (receiver).";
            s.bottom_hint = "Turn on the power of the connected device.";
            s.choices = {
                {"HDMI", "Turn on the power of the connected HDMI display or receiver.", "hdmi"},
                {"Optical Digital", "Use digital optical S/PDIF output to an AV receiver.", "optical"},
                {"Audio Input Connector / SCART / AV MULTI", "Use standard analog stereo speakers or headphones.", "analog"},
            };
            steps.push_back(std::move(s));
        }
        {
            wizard_overlay::Step s;
            s.kind = wizard_overlay::StepKind::choice;
            s.prompt = "Select the method for setting the output format.";
            s.choices = {
                {"Automatic", "Automatically match the channels supported by the selected output device."},
                {"Manual", "Manually select supported PCM and surround audio formats."},
            };
            s.on_advance = [](std::size_t, wizard_overlay::Step& self, std::vector<wizard_overlay::Step>& all) {
                const bool automatic = (self.selected == 0);
                if(all.size() >= 4) {
                    const std::string conn = all[0].selected == 0 ? "HDMI"
                                           : all[0].selected == 1 ? "Optical Digital" : "Analog Stereo";
                    all[3].summary_rows.clear();
                    all[3].summary_rows.push_back({"Connector Type", conn});
                    if(automatic) {
                        all[3].summary_rows.push_back({"Output Format", "Automatic (System Default)"});
                        all[3].summary_rows.push_back({"", "Linear PCM 2 Ch. 44.1 kHz"});
                        all[3].summary_rows.push_back({"", "Linear PCM 2 Ch. 48 kHz"});
                    }
                }
                return true;
            };
            steps.push_back(std::move(s));
        }
        {
            wizard_overlay::Step s;
            s.kind = wizard_overlay::StepKind::checklist;
            s.prompt = "Select an output format supported by the TV or AV amplifier (receiver) in use.";
            s.checks = {
                {"Dolby Digital 5.1 Ch.", false, false},
                {"Dolby Digital Plus", false, false},
                {"Dolby TrueHD", false, false},
                {"DTS 5.1 Ch.", false, false},
                {"Linear PCM 2 Ch. 44.1 kHz", true, true},
                {"Linear PCM 2 Ch. 48 kHz", true, true},
                {"Linear PCM 2 Ch. 96 kHz", true, false},
                {"Linear PCM 5.1 Ch. 48 kHz", false, false},
                {"Linear PCM 5.1 Ch. 96 kHz", false, false},
                {"Linear PCM 7.1 Ch. 48 kHz", false, false},
                {"Linear PCM 7.1 Ch. 96 kHz", false, false},
            };
            s.on_advance = [](std::size_t, wizard_overlay::Step& self, std::vector<wizard_overlay::Step>& all) {
                if(all.size() >= 4) {
                    const std::string conn = all[0].selected == 0 ? "HDMI"
                                           : all[0].selected == 1 ? "Optical Digital" : "Analog Stereo";
                    all[3].summary_rows.clear();
                    all[3].summary_rows.push_back({"Connector Type", conn});
                    bool first = true;
                    for(const auto& item : self.checks) {
                        if(!item.checked) continue;
                        all[3].summary_rows.push_back({first ? "Output Format" : "", item.label});
                        first = false;
                    }
                }
                return true;
            };
            steps.push_back(std::move(s));
        }
        {
            wizard_overlay::Step s;
            s.kind = wizard_overlay::StepKind::summary;
            s.prompt = "Press the Enter button to save settings.";
            steps.push_back(std::move(s));
        }
        shell->emplace_overlay<wizard_overlay>("Audio Output Settings", std::move(steps),
            [shell](const std::vector<wizard_overlay::Step>& done) {
                if(done.size() < 3) return;
                const bool automatic = (done[1].selected == 0);
                std::string channels = "Automatic";
                if(!automatic) {
                    bool has_71 = false, has_51 = false;
                    for(const auto& c : done[2].checks) {
                        if(!c.checked) continue;
                        if(c.label.find("7.1") != std::string::npos) has_71 = true;
                        if(c.label.find("5.1") != std::string::npos) has_51 = true;
                    }
                    channels = has_71 ? "7.1 Surround" : has_51 ? "5.1 Surround" : "Stereo";
                }
                apply(shell, "audio.channels", channels);
            }, "bar_sound");
        return;
    }
    if(key=="printer.default") {
        const auto printers = enumerate_printers();
        if(printers.empty()) { show_error(shell, "No installed system printers were found."); return; }
        std::vector<std::string> names;
        for(const auto& p : printers) names.push_back(p.name);
        const auto cur = current_default_printer();
        const auto it = std::find(names.begin(), names.end(), cur);
        const unsigned sel = it == names.end() ? 0u : static_cast<unsigned>(it - names.begin());
        shell->emplace_overlay<choice_overlay>(names, sel, [shell, names](unsigned idx) {
            if(idx < names.size()) {
                if(set_default_printer(names[idx])) {
                    config::CONFIG.preferences["printer.default"] = names[idx];
                    config::CONFIG.save_config();
                    show_error(shell, "Default printer set to " + names[idx] + ".");
                } else {
                    show_error(shell, "Could not change the system default printer.");
                }
            }
        });
        return;
    }
    if(key=="printer.status") {
        const auto printers = enumerate_printers();
        if(printers.empty()) { show_error(shell, "No installed system printers were detected on this computer."); return; }
        const auto def = current_default_printer();
        std::string info;
        for(const auto& p : printers) {
            if(!info.empty()) info += "\n";
            info += p.name + (p.name == def ? " [Default]" : "") + " — " + p.status;
            if(!p.driver.empty()) info += " (" + p.driver + ")";
        }
        shell->emplace_overlay<message_overlay>("Printer Status", info, std::vector<std::string>{"OK"});
        return;
    }
    if(key=="security.pin") {
        change_passcode(shell);
        return;
    }
    if(key=="remoteplay.register") {
        namespace rp = openxmb::desktop::remote_play;
        const auto st = rp::detect_sunshine(config::CONFIG.exe_directory / "XMS.bin.exe");
        if(!st.installed) {
            shell->emplace_overlay<message_overlay>(
                "Register Device",
                "Sunshine is not installed on this computer.\nInstall Sunshine to host Remote Play streams from this PC.",
                std::vector<std::string>{"OK"});
            return;
        }
        const auto port = st.web_port;
        shell->emplace_overlay<text_entry_overlay>("Enter the 4-digit PIN displayed on the remote device", "",
            [shell, port](const std::string& pin) {
                const auto res = rp::submit_sunshine_pin(pin, "OpenXMB Remote Device", port);
                if(res.ok) {
                    shell->emplace_overlay<message_overlay>("Register Device", "Registration completed.", std::vector<std::string>{"OK"});
                } else if(res.needs_auth) {
                    shell->emplace_overlay<message_overlay>(
                        "Register Device", res.message,
                        std::vector<std::string>{"Open Sunshine PIN Page", "Cancel"},
                        [shell, port](unsigned idx) {
                            if(idx == 0) shell->open_browser_url("https://127.0.0.1:" + std::to_string(port) + "/pin");
                        });
                } else {
                    shell->emplace_overlay<message_overlay>("Register Device", res.message, std::vector<std::string>{"OK"});
                }
            });
        return;
    }
    if(key=="remoteplay.sunshine.toggle") {
        namespace rp = openxmb::desktop::remote_play;
        const auto st = rp::detect_sunshine(config::CONFIG.exe_directory / "XMS.bin.exe");
        if(!st.installed) {
            shell->emplace_overlay<message_overlay>(
                "Sunshine Host",
                "Sunshine was not found on this PC. Install Sunshine to enable Remote Play hosting.",
                std::vector<std::string>{"OK"});
            return;
        }
        std::string err;
        if(st.running) {
            const bool ok = rp::stop_sunshine_host(err);
            shell->emplace_overlay<message_overlay>("Sunshine Host", ok ? "Sunshine host stopped." : err, std::vector<std::string>{"OK"});
        } else {
            const bool ok = rp::start_sunshine_host(st, err);
            shell->emplace_overlay<message_overlay>("Sunshine Host", ok ? "Sunshine host started." : err, std::vector<std::string>{"OK"});
        }
        return;
    }
    if(key=="remoteplay.sunshine.add_app") {
        namespace rp = openxmb::desktop::remote_play;
        const auto exe = config::CONFIG.exe_directory /
#ifdef _WIN32
            "OpenXMB.exe";
#else
            "OpenXMB";
#endif
        const auto fallback_exe = std::filesystem::exists(exe) ? exe : (config::CONFIG.exe_directory / "XMS.bin.exe");
        const auto st = rp::detect_sunshine(fallback_exe);
        if(!st.installed) {
            shell->emplace_overlay<message_overlay>(
                "Add OpenXMB to Sunshine",
                "Sunshine is not installed on this computer.",
                std::vector<std::string>{"OK"});
            return;
        }
        std::string err;
        if(rp::add_openxmb_to_sunshine_apps(st.apps_json, fallback_exe, err)) {
            shell->emplace_overlay<message_overlay>(
                "Add OpenXMB to Sunshine",
                "OpenXMB has been registered in Sunshine.\nRestart Sunshine if it is already running so Moonlight clients see OpenXMB.",
                std::vector<std::string>{"OK"});
        } else {
            shell->emplace_overlay<message_overlay>("Add OpenXMB to Sunshine", err, std::vector<std::string>{"OK"});
        }
        return;
    }
    if(key=="remoteplay.devices") {
        namespace rp = openxmb::desktop::remote_play;
        const auto store = rp::default_hosts_store_path();
        auto hosts = rp::load_saved_hosts(store);
        if(hosts.empty()) {
            shell->emplace_overlay<message_overlay>(
                "Registered Devices",
                "No Remote Play host PCs are registered yet.\nOpen Network > Remote Play to pair a host PC.",
                std::vector<std::string>{"OK"});
            return;
        }
        std::vector<std::string> labels;
        for(const auto& h : hosts) labels.push_back(h.name + " (" + h.address + ")");
        shell->emplace_overlay<choice_overlay>(std::move(labels), 0, [shell, store, hosts](unsigned idx) mutable {
            if(idx >= hosts.size()) return;
            const auto name = hosts[idx].name;
            shell->emplace_overlay<message_overlay>(
                "Delete Registered Device",
                "Registration with " + name + " will be deleted.\nAre you sure you want to continue?",
                std::vector<std::string>{"No", "Yes"},
                [store, hosts, idx](unsigned confirm) mutable {
                    if(confirm == 1 && idx < hosts.size()) {
                        hosts.erase(hosts.begin() + static_cast<std::ptrdiff_t>(idx));
                        static_cast<void>(rp::save_hosts(store, hosts));
                    }
                });
        });
        return;
    }
    if(key=="remoteplay.steam") {
        const auto runners = openxmb::desktop::discover_runners(openxmb::desktop::runner_options_from_preferences(config::CONFIG.preferences));
        const bool has_steam = std::ranges::any_of(runners, [](const auto& r){ return r.id == "steam" && bool(r); });
        if(!has_steam) {
            shell->emplace_overlay<message_overlay>(
                "Steam Remote Play",
                "Steam was not found on this computer. Install Steam to use Steam Remote Play and Remote Play Together.",
                std::vector<std::string>{"OK"});
            return;
        }
        shell->emplace_overlay<message_overlay>(
            "Steam Remote Play",
            "Steam Remote Play is available on this computer.\nYou can manage Steam Remote Play devices or invite friends via Remote Play Together from any Steam game's Options menu.",
            std::vector<std::string>{"Open Steam Settings", "Close"},
            [](unsigned idx) {
                if(idx == 0) static_cast<void>(openxmb::integrations::open_client_link("steam://settings/remoteplay"));
            });
        return;
    }
    if(key=="network.status") {
        auto* tbl = shell->emplace_overlay<info_table_overlay>("Settings and Connection Status List", std::vector<info_table_overlay::Row>{}, "bar_network");
        tbl->start_async("Reading network settings...", [](auto publish) {
            const auto st = openxmb::integrations::query_network_status();
            std::vector<info_table_overlay::Row> rows{
                {"Internet Connection", st.connected ? "Enabled" : "Disabled"},
                {"Connection Method", st.connection_method},
            };
            if(st.is_wireless) {
                rows.push_back({"SSID", st.ssid.empty() ? "-" : st.ssid});
                rows.push_back({"Signal Strength", st.signal_percent >= 0 ? (std::to_string(st.signal_percent) + "%") : "-"});
            }
            if(!st.interface_name.empty()) rows.push_back({"Adapter", st.interface_name});
            rows.push_back({"Speed and Duplex", st.speed_duplex});
            rows.push_back({"Address Settings", st.address_mode});
            rows.push_back({"IP Address", st.ip_address});
            rows.push_back({"Subnet Mask", st.subnet_mask});
            rows.push_back({"Default Router", st.default_router});
            rows.push_back({"Primary DNS", st.primary_dns});
            rows.push_back({"Secondary DNS", st.secondary_dns});
            rows.push_back({"MAC Address", st.mac_address});
            rows.push_back({"MTU", st.mtu});
            rows.push_back({"Proxy Server", st.proxy_server});
            publish(std::move(rows), true);
        });
        return;
    }
    if(key=="network.wifi") {
        shell->emplace_overlay<wifi_setup_overlay>();
        return;
    }
    if(key=="network.test") {
        auto* tbl = shell->emplace_overlay<info_table_overlay>("Internet Connection Test", std::vector<info_table_overlay::Row>{}, "bar_network");
        tbl->start_async("Please wait...", [](auto publish) {
            const auto final_res = openxmb::integrations::run_internet_connection_test(
                [&publish](const openxmb::integrations::ConnectionTestResult& partial) {
                    std::vector<info_table_overlay::Row> rows;
                    for(const auto& s : partial.rows) rows.push_back({s.label, s.value});
                    publish(std::move(rows), false);
                });
            std::vector<info_table_overlay::Row> rows;
            for(const auto& s : final_res.rows) rows.push_back({s.label, s.value});
            if(!final_res.error_detail.empty()) rows.push_back({"Detail", final_res.error_detail});
            publish(std::move(rows), true);
        });
        return;
    }
    if(key=="cache.clear") {shell->emplace_overlay<message_overlay>("Clear Thumbnail Cache?","Generated thumbnails will be recreated when needed. Original media is preserved.",std::vector<std::string>{"No","Yes"},[shell](unsigned i){if(i) {const auto root=openxmb::integrations::user_data_directory()/"thumbnails";std::error_code error;std::filesystem::remove_all(root,error);if(error)show_error(shell,error.message());}});return;}
    if(key=="debug.logs") {
#ifdef _WIN32
        const auto directory=openxmb::desktop::log_directory();std::filesystem::create_directories(directory);ShellExecuteW(nullptr,L"open",directory.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
#else
        show_error(shell,"File logging is unavailable on this platform.");
#endif
        return;
    }
    if(key=="debug.decoder") {const auto& m=openxmb::music::service().snapshot().metadata;show_error(shell,"Music codec: "+m.codec+"\nSample rate: "+std::to_string(m.sample_rate)+" Hz\nChannels: "+std::to_string(m.channels)+"\nVideo decoder details are available in the video player's information display.");return;}
    if(key=="input.keyboard"||key=="input.controller") {
        const bool controller=key=="input.controller";
        shell->emplace_overlay<choice_overlay>(::app::detail::localize_ui_choices(std::vector<std::string>{"Left","Right","Up","Down","Confirm","Back","Options","Extra","Restore Defaults"}),0,[shell,controller](unsigned i){
            static const std::array<std::string,8> actions{"left","right","up","down","ok","cancel","options","extra"};
            if(i==8) {for(const auto& action:actions) config::CONFIG.preferences.erase((controller?"pad.":"key.")+action);config::CONFIG.save_config();shell->reload_button_icons();return;}
            shell->queue_panel(std::string(controller?"bind.pad.":"bind.key.")+actions[i]);
        });return;
    }
    std::vector<std::string> values;for(const auto& choice:node.choices) values.push_back(choice.value);
    if(key=="display.monitor") for(int i=0;i<SDL_GetNumVideoDisplays();++i) values.push_back(std::to_string(i));
    if(key=="display.resolution") {
        const int disp = (shell->get_window() && shell->get_window()->win) ? std::max(0, SDL_GetWindowDisplayIndex(shell->get_window()->win.get())) : 0;
        for(int i=0;i<SDL_GetNumDisplayModes(disp);++i) {SDL_DisplayMode mode{};if(SDL_GetDisplayMode(disp,i,&mode)==0) {const auto item=std::to_string(mode.w)+"x"+std::to_string(mode.h);if(std::find(values.begin(),values.end(),item)==values.end())values.push_back(item);}}
    }
    if(key=="audio.device") {values.push_back("System Default");for(int i=0;i<SDL_GetNumAudioDevices(0);++i) if(auto* name=SDL_GetAudioDeviceName(i,0))values.emplace_back(name);}
    if(key=="chat.mic.device") {values.push_back("System Default");for(int i=0;i<SDL_GetNumAudioDevices(1);++i) if(auto* name=SDL_GetAudioDeviceName(i,1))values.emplace_back(name);}
    if(!values.empty()) {const auto current=value(key,shell);const auto it=std::find(values.begin(),values.end(),current);const auto selected=it==values.end()?0:static_cast<unsigned>(it-values.begin());auto labels=values;for(auto& label:labels)label=key=="audio.device"&&label!="System Default"?label:key=="language"?openxmb::localization::shell_locale::language_label(label):openxmb::localization::shell_locale::translate(label);shell->emplace_overlay<choice_overlay>(labels,selected,[shell,key,values](unsigned i){if(i<values.size())try{apply(shell,key,values[i]);}catch(const std::exception& e){show_error(shell,e.what());}});return;}
    if(key.starts_with("startup.coldboot.")||key.starts_with("startup.gameboot.")) {
        const auto& all=desktop_settings::entries();
        const auto entry=std::ranges::find_if(all,[&](const auto& e){return key==e.key;});
        shell->emplace_overlay<text_entry_overlay>(entry==all.end()?key:std::string(entry->label),config::CONFIG.preference(key),[shell,key](std::string text){try{apply(shell,key,text);}catch(const std::exception& e){show_error(shell,e.what());}});
        return;
    }
    shell->emplace_overlay<text_entry_overlay>(key=="audio.trophy.file"?"Trophy Sound File":node.id.substr(node.id.find_last_of('.')+1),key=="audio.trophy.file"?config::CONFIG.preference(key):value(key,shell),[shell,key](std::string text){try{apply(shell,key,text);}catch(const std::exception& e){show_error(shell,e.what());}});
}
}
