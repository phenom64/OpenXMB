#include "desktop/log_path.hpp"
/* This file is a part of the OpenXMB desktop experience project.
 * Copyright (C) 2025-2026 Syndromatic Ltd. All rights reserved
 * Designed by Kavish Krishnakumar in Manchester.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <thread>
#include <cstdlib>
#include <cstdio>
#include <clocale>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#ifdef __APPLE__
#include <dlfcn.h>
#endif
#ifndef _WIN32
#include <signal.h>
#include <unistd.h>
#endif

#include <libintl.h>
#include "localization/shell_locale.hpp"
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/remote_play.hpp"
#include "openxmb/desktop/runners.hpp"
#include "openxmb/desktop/steam.hpp"
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

static_assert(FMT_VERSION == 110200, "OpenXMB requires its pinned fmt headers");

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <spdlog/sinks/msvc_sink.h>
#endif

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>

import sdl2;
import spdlog;
import vulkan_hpp;
import auroreengine;
import argparse;
import openxmb.app;
import openxmb.config;
import openxmb.constants;

namespace {
void startup_trace(const char* phase)
{
    if(std::getenv("OPENXMB_STARTUP_TRACE")) {
        std::fprintf(stderr, "OpenXMB startup: %s\n", phase);
        std::fflush(stderr);
    }
}

void set_environment(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

std::string lower(std::string_view text)
{
    std::string result(text);
    for(auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

// --open-panel names main_menu/shell::open_panel understand. bind.* is
// internal (key capture) and deliberately not offered on the command line.
constexpr std::array<std::string_view, 16> panel_names{
    "settings", "themes", "trophies", "youtube", "remoteplay", "browser", "licenses", "about",
    "games", "runners", "emulation", "libretro", "discs", "disc", "account", "memcards"};

std::string panel_list()
{
    std::string result;
    for(const auto name : panel_names) result += (result.empty() ? "" : ", ") + std::string(name);
    return result;
}

bool process_alive(unsigned long pid)
{
#ifdef _WIN32
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if(!process) return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
#else
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

unsigned long current_pid()
{
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(::getpid());
#endif
}

// --fresh: a throwaway first-boot session. Config and data live in a private
// temporary folder that is deleted when OpenXMB exits. A folder left behind by
// a crash (or one VacuumTube still held open) is removed by the next start once
// the process that owned it has gone.
class fresh_session {
public:
    static constexpr std::string_view marker = ".openxmb-fresh-session";

    static std::filesystem::path base()
    {
        std::error_code error;
        const auto temp = std::filesystem::temp_directory_path(error);
        return error ? std::filesystem::path{} : temp / "OpenXMB-fresh";
    }

    static void sweep_stale()
    {
        const auto parent = base();
        std::error_code error;
        if(parent.empty() || !std::filesystem::is_directory(parent, error)) return;
        for(const auto& entry : std::filesystem::directory_iterator(parent, error)) {
            const auto name = entry.path().filename().string();
            if(!name.starts_with("session-")) continue;
            unsigned long pid = 0;
            try { pid = std::stoul(name.substr(8)); } catch(const std::exception&) { continue; }
            if(pid == current_pid() || process_alive(pid)) continue;
            remove(entry.path());
        }
    }

    void start()
    {
        const auto parent = base();
        if(parent.empty()) throw std::runtime_error("--fresh needs a writable temporary directory");
        std::random_device random;
        root = parent / ("session-" + std::to_string(current_pid()) + "-" + std::to_string(random() % 1000000));
        std::filesystem::create_directories(root / "data");
        std::FILE* file = std::fopen((root / std::string(marker)).string().c_str(), "wb");
        if(!file) throw std::runtime_error("--fresh could not prepare " + root.string());
        std::fclose(file);
        set_environment("OPENXMB_CONFIG", (root / "config.json").string());
        set_environment("OPENXMB_DATA_DIR", (root / "data").string());
        std::cout << "OpenXMB fresh session: " << root.string() << " (deleted on exit)\n";
    }

    void finish()
    {
        if(root.empty()) return;
        if(remove(root)) spdlog::info("Removed fresh session {}", root.string());
        else spdlog::warn("Fresh session {} is still in use; it will be removed on a later start", root.string());
        root.clear();
    }

    ~fresh_session() { finish(); }

private:
    std::filesystem::path root;

    // Only folders carrying our marker, directly under base(), are deleted.
    static bool remove(const std::filesystem::path& path)
    {
        std::error_code error;
        if(path.parent_path() != base() || !std::filesystem::is_regular_file(path / std::string(marker), error)) return false;
        std::filesystem::remove_all(path, error);
        return !error && !std::filesystem::exists(path, error);
    }
};

std::string text(const argparse::ArgumentParser& program, std::string_view name)
{
    return program.present<std::string>(name).value_or(std::string{});
}

std::string driver_version(std::uint32_t vendor, std::uint32_t version)
{
    if(vendor == 0x10DE) // NVIDIA
        return std::to_string(version >> 22) + "." + std::to_string((version >> 14) & 0xFF) + "." + std::to_string((version >> 6) & 0xFF);
#ifdef _WIN32
    if(vendor == 0x8086) // Intel on Windows
        return std::to_string(version >> 14) + "." + std::to_string(version & 0x3FFF);
#endif
    return std::to_string(vk::apiVersionMajor(version)) + "." + std::to_string(vk::apiVersionMinor(version)) + "." + std::to_string(vk::apiVersionPatch(version));
}

struct display_info {
    int index{};
    std::string name;
    SDL_Rect bounds{};
    SDL_DisplayMode mode{};
    int modes{};
};

std::vector<display_info> displays()
{
    std::vector<display_info> result;
    for(int i = 0; i < SDL_GetNumVideoDisplays(); ++i) {
        display_info display;
        display.index = i;
        const char* name = SDL_GetDisplayName(i);
        display.name = name ? name : "Display " + std::to_string(i + 1);
        SDL_GetDisplayBounds(i, &display.bounds);
        SDL_GetDesktopDisplayMode(i, &display.mode);
        display.modes = SDL_GetNumDisplayModes(i);
        result.push_back(std::move(display));
    }
    return result;
}

void print_displays(const std::vector<display_info>& list)
{
    if(list.empty()) {
        std::cout << "  No displays detected (" << SDL_GetError() << ")\n";
        return;
    }
    for(const auto& display : list) {
        std::cout << "  [" << display.index << "] " << display.name << " - "
                  << display.mode.w << "x" << display.mode.h << " @ " << display.mode.refresh_rate << " Hz, at "
                  << display.bounds.x << "," << display.bounds.y << ", " << display.modes << " modes"
                  << (display.bounds.x == 0 && display.bounds.y == 0 ? " (primary)" : "") << '\n';
    }
}

// --display accepts an index or part of a monitor's name.
std::optional<int> resolve_display(const std::string& value, std::string& error)
{
    const auto list = displays();
    if(!value.empty() && std::ranges::all_of(value, [](unsigned char c) { return std::isdigit(c); })) {
        const int index = std::stoi(value);
        if(!list.empty() && index >= static_cast<int>(list.size())) {
            error = "--display " + value + ": only " + std::to_string(list.size()) + " display(s) are connected";
            return std::nullopt;
        }
        return index;
    }
    std::vector<int> matches;
    for(const auto& display : list) if(lower(display.name).find(lower(value)) != std::string::npos) matches.push_back(display.index);
    if(matches.size() == 1) return matches.front();
    error = matches.empty() ? "--display \"" + value + "\" matches no connected display"
                            : "--display \"" + value + "\" matches more than one display; use its index";
    return std::nullopt;
}

void print_gpus()
{
    if(SDL_Vulkan_LoadLibrary(nullptr) != 0) {
        std::cout << "  Vulkan is unavailable: " << SDL_GetError() << '\n';
        return;
    }
    try {
        const auto proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
        if(!proc) throw std::runtime_error("vkGetInstanceProcAddr is missing");
        vk::detail::defaultDispatchLoaderDynamic.init(proc);
        const std::uint32_t loader = vk::enumerateInstanceVersion();
        std::cout << "  Vulkan loader " << vk::apiVersionMajor(loader) << "." << vk::apiVersionMinor(loader) << "." << vk::apiVersionPatch(loader) << '\n';
        const auto app = vk::ApplicationInfo().setPApplicationName("OpenXMB").setApiVersion(vk::makeApiVersion(0, 1, 2, 0));
        const auto instance = vk::createInstanceUnique(vk::InstanceCreateInfo().setPApplicationInfo(&app));
        vk::detail::defaultDispatchLoaderDynamic.init(*instance);
        for(const auto& device : instance->enumeratePhysicalDevices()) {
            const auto properties = device.getProperties();
            const auto samples = static_cast<std::uint32_t>(properties.limits.framebufferColorSampleCounts);
            std::string msaa;
            for(std::uint32_t count = 1; count <= 64; count <<= 1) if(samples & count) msaa += (msaa.empty() ? "" : "/") + std::to_string(count) + "x";
            std::cout << "  " << properties.deviceName.data() << " - Vulkan " << vk::apiVersionMajor(properties.apiVersion) << "."
                      << vk::apiVersionMinor(properties.apiVersion) << "." << vk::apiVersionPatch(properties.apiVersion)
                      << ", driver " << driver_version(properties.vendorID, properties.driverVersion) << ", MSAA " << msaa << '\n';
        }
    } catch(const std::exception& error) {
        std::cout << "  Vulkan query failed: " << error.what() << '\n';
    }
    SDL_Vulkan_UnloadLibrary();
}

void print_system_info()
{
    namespace desktop = openxmb::desktop;
    std::cout << "OpenXMB " << OPENXMB_VERSION_STRING
#ifdef NDEBUG
              << " (release build)"
#else
              << " (debug build)"
#endif
              << "\n\nPaths\n";
    const char* config_env = std::getenv("OPENXMB_CONFIG");
    const auto config_path = !config::CONFIG.profileConfigPath.empty() ? config::CONFIG.profileConfigPath
                           : std::filesystem::path(config_env ? config_env : "");
    std::cout << "  Config: " << (config_path.empty() ? std::string("(default)") : config_path.string()) << '\n';
    try { std::cout << "  Data:   " << desktop::default_data_root().string() << '\n'; } catch(const std::exception& error) { std::cout << "  Data:   " << error.what() << '\n'; }
    std::cout << "  Logs:   " << desktop::log_directory().string() << '\n'
              << "  Assets: " << config::CONFIG.asset_directory.lexically_normal().string() << '\n';

    std::cout << "\nDisplays\n";
    print_displays(displays());
    std::cout << "\nGraphics\n";
    print_gpus();

    std::cout << "\nAudio outputs\n  [System Default] " << (SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "no driver") << '\n';
    for(int i = 0; i < SDL_GetNumAudioDevices(0); ++i) if(const char* name = SDL_GetAudioDeviceName(i, 0)) std::cout << "  " << name << '\n';

    std::cout << "\nControllers\n";
    if(SDL_NumJoysticks() <= 0) std::cout << "  None connected (keyboard only)\n";
    for(int i = 0; i < SDL_NumJoysticks(); ++i) {
        const bool pad = SDL_IsGameController(i);
        const char* name = pad ? SDL_GameControllerNameForIndex(i) : SDL_JoystickNameForIndex(i);
        std::cout << "  " << (name ? name : "Unknown controller") << (pad ? "" : " (not a recognised game controller)") << '\n';
    }

    std::cout << "\nGames\n";
    std::map<std::string, std::size_t> counts;
    try {
        desktop::Library library;
        desktop::GameDiscoveryOptions options;
        options.rpcs3_executable = std::filesystem::u8path(config::CONFIG.preference("runner.rpcs3.path"));
        options.pcsx2_executable = std::filesystem::u8path(config::CONFIG.preference("runner.pcsx2.path"));
        options.duckstation_executable = std::filesystem::u8path(config::CONFIG.preference("runner.duckstation.path"));
        for(const auto& found : desktop::discover_games(library.game_roots(), options)) ++counts[found.game.runner];
    } catch(const std::exception& error) { std::cout << "  Game scan failed: " << error.what() << '\n'; }
    try {
        for(const auto& runner : desktop::discover_runners(desktop::runner_options_from_preferences(config::CONFIG.preferences))) {
            std::cout << "  " << (runner.name.empty() ? runner.id : runner.name) << ": ";
            if(runner) std::cout << counts[runner.id] << " game(s), " << runner.executable.string() << '\n';
            else std::cout << "not found\n";
        }
    } catch(const std::exception& error) { std::cout << "  Runner scan failed: " << error.what() << '\n'; }

    std::cout << "\nOnline\n";
    try { std::cout << "  Steam: " << (desktop::steam_signed_in_account() ? "signed in" : "not signed in") << '\n'; } catch(const std::exception&) { std::cout << "  Steam: not found\n"; }
    try {
        const auto sunshine = desktop::remote_play::detect_sunshine(config::CONFIG.exe_directory /
#ifdef _WIN32
            "OpenXMB.exe");
#else
            "OpenXMB");
#endif
        std::cout << "  Sunshine: " << (!sunshine.installed ? "not installed" : sunshine.running ? "running" : "installed")
                  << (sunshine.openxmb_registered ? ", OpenXMB added" : "") << '\n';
    } catch(const std::exception&) { std::cout << "  Sunshine: unknown\n"; }
    try { std::cout << "  Moonlight: " << (desktop::remote_play::detect_moonlight().installed ? "installed" : "not installed") << '\n'; } catch(const std::exception&) { std::cout << "  Moonlight: unknown\n"; }
}
}

#ifdef _WIN32
namespace {
std::filesystem::path openxmb_log_path()
{
    auto dir=openxmb::desktop::log_directory();
    std::filesystem::create_directories(dir);
    return dir / "openxmb.log";
}

void initialize_windows_logging()
{
    try {
        std::vector<spdlog::sink_ptr> sinks;
        sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
        sinks.push_back(std::make_shared<spdlog::sinks::basic_file_sink_mt>(openxmb_log_path().string(), true));
        sinks.push_back(std::make_shared<spdlog::sinks::msvc_sink_mt>());

        auto logger = std::make_shared<spdlog::logger>("OpenXMB", sinks.begin(), sinks.end());
        logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
        spdlog::set_default_logger(logger);
    } catch(const std::exception& e) {
        OutputDebugStringA(("OpenXMB failed to initialize file logging: " + std::string(e.what()) + "\n").c_str());
    }
}

LONG WINAPI log_windows_exception(EXCEPTION_POINTERS* exception_info)
{
    if(exception_info && exception_info->ExceptionRecord) {
        char buffer[256]{};
        std::snprintf(buffer, sizeof(buffer),
            "Unhandled Windows exception 0x%08lX at %p\n",
            static_cast<unsigned long>(exception_info->ExceptionRecord->ExceptionCode),
            exception_info->ExceptionRecord->ExceptionAddress);
        OutputDebugStringA(buffer);
        spdlog::critical(
            "Unhandled Windows exception 0x{:08X} at {}",
            exception_info->ExceptionRecord->ExceptionCode,
            exception_info->ExceptionRecord->ExceptionAddress
        );
    } else {
        OutputDebugStringA("Unhandled Windows exception\n");
        spdlog::critical("Unhandled Windows exception");
    }
    spdlog::default_logger()->flush();
    return EXCEPTION_CONTINUE_SEARCH;
}
}
#endif

#undef main
int main(int argc, char *argv[]) try {
    startup_trace("entered main");
    std::set_terminate([]() {
        std::fputs("OpenXMB terminated with an uncaught exception\n", stderr);
        if(const auto exception = std::current_exception()) {
            try {
                std::rethrow_exception(exception);
            } catch(const std::exception& error) {
                std::fprintf(stderr, "%s\n", error.what());
            } catch(...) {
                std::fputs("Unknown exception\n", stderr);
            }
        }
        std::fflush(stderr);
        std::abort();
    });
#if defined(__APPLE__) || defined(_WIN32)
    const auto binary_directory=config::CONFIG.exe_directory;
    const char* previous_path=std::getenv("PATH");
#ifdef _WIN32
    const auto tools=(binary_directory/"tools/poppler/bin").string()+";"+binary_directory.string()+";"+(previous_path?previous_path:"");
    _putenv_s("PATH",tools.c_str());
#else
    const auto tools=binary_directory.string()+":"+(previous_path?previous_path:"");
    setenv("PATH",tools.c_str(),1);
    const auto contents=binary_directory.parent_path();
    const auto icd=contents/"Resources/vulkan/icd.d/MoltenVK_icd.json";
    if(!std::getenv("VK_ICD_FILENAMES")&&std::filesystem::is_regular_file(icd))
        setenv("VK_ICD_FILENAMES",icd.c_str(),1);
    const auto loader=contents/"Frameworks/libvulkan.1.dylib";
    if(std::filesystem::is_regular_file(loader)) {
        if(!std::getenv("SDL_VULKAN_LIBRARY")) setenv("SDL_VULKAN_LIBRARY",loader.c_str(),1);
        if(!std::getenv("AUROREENGINE_VULKAN_LIBRARY")) setenv("AUROREENGINE_VULKAN_LIBRARY",loader.c_str(),1);
        static_cast<void>(dlopen(loader.c_str(),RTLD_NOW|RTLD_GLOBAL));
    }
    const auto fontconfig=contents/"Resources/fonts/fonts.conf";
    if(!std::getenv("FONTCONFIG_FILE")&&std::filesystem::is_regular_file(fontconfig))
        setenv("FONTCONFIG_FILE",fontconfig.c_str(),1);
    const auto certificates=contents/"Resources/certs/cert.pem";
    if(std::filesystem::is_regular_file(certificates)) {
        if(!std::getenv("CURL_CA_BUNDLE")) setenv("CURL_CA_BUNDLE",certificates.c_str(),1);
        if(!std::getenv("SSL_CERT_FILE")) setenv("SSL_CERT_FILE",certificates.c_str(),1);
    }
#endif
#endif
    SDL_SetMainReady();
    // Allow SDL to keep receiving controller Guide/Home button events while a game or
    // YouTube app owns foreground focus (cross-platform: Windows, Linux, macOS).
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    startup_trace("runtime paths configured");
#ifndef NDEBUG
    spdlog::set_level(spdlog::level::trace);
#endif
    spdlog::cfg::load_env_levels();
#ifdef _WIN32
    initialize_windows_logging();
    SetUnhandledExceptionFilter(log_windows_exception);
#endif
    spdlog::flush_on(spdlog::level::warn);
    spdlog::cfg::load_env_levels();
    startup_trace("logging initialized");

    argparse::ArgumentParser program("OpenXMB", OPENXMB_VERSION_STRING);
    program.add_description("The XrossMediaBar desktop shell.");

    program.add_group("Display");
    program.add_argument("--display")
        .help("Monitor to open on, by index or part of its name (see --list-displays). Overrides the saved monitor for this run")
        .metavar("MONITOR")
        ;
    auto& mode = program.add_mutually_exclusive_group();
    mode.add_argument("--fullscreen").flag().help("Exclusive fullscreen for this run");
    mode.add_argument("--borderless").flag().help("Borderless fullscreen for this run");
    mode.add_argument("--windowed").flag().help("Open in a window for this run");
    mode.add_argument("--no-fullscreen").flag().help("Same as --windowed");
    program.add_argument("--width")
        .help("Window width with --windowed")
        .metavar("WIDTH")
        .scan<'i', int>()
        .default_value(1280);
    program.add_argument("--height")
        .help("Window height with --windowed")
        .metavar("HEIGHT")
        .scan<'i', int>()
        .default_value(800);

    program.add_group("Startup");
    program.add_argument("--fresh").flag()
        .help("Start as a brand new system: Initial Setup, no saved settings, no media folders (unless --force-dir), "
              "no VacuumTube outside OpenXMB. Everything is kept in a temporary folder deleted on exit");
    program.add_argument("--force-dir").metavar("DIRECTORY")
        .help("Use media folders inside this home directory (Music, Pictures/Photos, Videos/Movies), or a flat library, for this run only");
    program.add_argument("--open-panel").metavar("PANEL")
        .help("Open a panel after startup: " + panel_list());
    program.add_argument("--open-media").metavar("FILE")
        .help("Open a media file in its native viewer after startup");
    program.add_argument("--background-only").flag()
        .help("Only render the background");

    program.add_group("Diagnostics");
    program.add_argument("--list-displays").flag()
        .help("List connected monitors and exit");
    program.add_argument("--system-info").flag()
        .help("Print version, paths, monitors, GPUs, audio outputs, controllers, game runners and online services, then exit");
    program.add_argument("--log-level").metavar("LEVEL")
        .help("Log verbosity: trace, debug, info, warn, error, critical or off");
    try {
        startup_trace("parsing arguments");
        program.parse_args(argc, argv);
    }
    catch (const std::exception& err) {
        std::cerr << err.what() << std::endl;
        std::cerr << program;
        std::exit(1);
    }

    if(const auto level = text(program, "--log-level"); !level.empty()) {
        constexpr std::array<std::string_view, 7> levels{"trace", "debug", "info", "warn", "error", "critical", "off"};
        if(std::ranges::find(levels, level) == levels.end()) {
            std::cerr << "Unknown --log-level " << level << ". Choose trace, debug, info, warn, error, critical or off\n";
            return 1;
        }
        spdlog::set_level(spdlog::level::from_str(level));
    }

    const auto panel = text(program, "--open-panel");
    if(!panel.empty() && std::ranges::find(panel_names, panel) == panel_names.end()) {
        std::cerr << "Unknown --open-panel " << panel << ". Choose one of: " << panel_list() << '\n';
        return 1;
    }

    std::filesystem::path forced_media_directory;
    if(const auto directory=text(program, "--force-dir");!directory.empty()) {
        std::error_code error;
        forced_media_directory=std::filesystem::absolute(std::filesystem::u8path(directory),error).lexically_normal();
        if(error||!std::filesystem::is_directory(forced_media_directory,error)||error) {
            std::cerr<<"--force-dir must name an existing directory: "<<directory<<'\n';
            return 1;
        }
    }

    const bool list_only = program.get<bool>("--list-displays");
    const bool system_info = program.get<bool>("--system-info");
    if(list_only || system_info || !text(program, "--display").empty()) {
        if(SDL_InitSubSystem(SDL_INIT_VIDEO | (system_info ? SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER : 0)) != 0)
            std::cerr << "SDL could not start: " << SDL_GetError() << '\n';
    }
    if(list_only) {
        std::cout << "Displays\n";
        print_displays(displays());
        SDL_Quit();
        return 0;
    }
    std::optional<int> forced_display;
    if(const auto monitor = text(program, "--display"); !monitor.empty()) {
        std::string error;
        forced_display = resolve_display(monitor, error);
        if(!forced_display) {
            std::cerr << error << "\nDisplays\n";
            print_displays(displays());
            return 1;
        }
    }

    fresh_session fresh;
    fresh_session::sweep_stale();
    const bool fresh_run = program.get<bool>("--fresh") && !system_info;
    if(fresh_run) fresh.start();

    spdlog::info("Welcome to OpenXMB!");
    setlocale(LC_ALL, "");

    config::CONFIG.freshSession = fresh_run;
    config::CONFIG.load();
    if(std::getenv("OPENXMB_CONFIG") == nullptr) {
        try {
            openxmb::desktop::Library library;
            const auto path=library.config_path(library.active_profile().id);
            if(!std::filesystem::exists(path) || std::filesystem::file_size(path)<32) {
                if(!system_info) {
                    config::CONFIG.profileConfigPath=path;
                    config::CONFIG.save_config();
                }
            } else config::CONFIG.switch_profile(path);
        } catch(const std::exception& error) { spdlog::warn("Could not restore local profile: {}",error.what()); }
    }
    // Initialize gettext/i18n: bind domain to our locale directory and use UTF-8
    config::CONFIG.forcedMediaDirectory=std::move(forced_media_directory);
    // Note: even without compiled translations, gettext will fall back to the
    // original strings, so text should still render in English.
    openxmb::localization::shell_locale::apply(config::CONFIG.language, config::CONFIG.locale_directory);
    spdlog::debug("Config loaded");

    if(system_info) {
        print_system_info();
        SDL_Quit();
        return 0;
    }

    if(forced_display) config::CONFIG.forcedDisplayIndex = *forced_display;
    const bool windowed = program.get<bool>("--windowed") || program.get<bool>("--no-fullscreen");
    if(windowed) config::CONFIG.forcedDisplayMode = "Windowed";
    else if(program.get<bool>("--borderless")) config::CONFIG.forcedDisplayMode = "Borderless";
    else if(program.get<bool>("--fullscreen")) config::CONFIG.forcedDisplayMode = "Fullscreen";

    auroreengine::window_config window_config;
    window_config.name = "OpenXMB";
    window_config.title = "OpenXMB";
    window_config.preferredPresentMode = config::CONFIG.preferredPresentMode;
    window_config.sampleCount = config::CONFIG.sampleCount;
    window_config.fpsLimit = config::CONFIG.maxFPS;
    window_config.width = program.get<int>("--width");
    window_config.height = program.get<int>("--height");
    window_config.fullscreen = !windowed;
    window_config.display_index = static_cast<unsigned int>(forced_display.value_or(0));
    if(!window_config.fullscreen) {
        window_config.x = window_config.y = SDL_WINDOWPOS_CENTERED_DISPLAY(window_config.display_index);
    }

    auroreengine::window window{window_config};
    window.init();

    spdlog::debug("Creating OpenXMB shell phase");
    auto* shell = new app::shell(&window);
    if(program.get<bool>("--background-only")) {
        shell->set_background_only(true);
    }
    spdlog::debug("Installing OpenXMB shell phase");
    window.set_phase(shell, shell, shell);
    shell->queue_panel(panel);
    shell->queue_media(text(program, "--open-media"));

    spdlog::debug("Entering OpenXMB main loop");
    window.loop();
    spdlog::debug("OpenXMB main loop exited");

    return 0;
} catch(const std::exception& error) {
    std::fprintf(stderr, "OpenXMB startup or rendering failed: %s\n", error.what());
    return 1;
} catch(...) {
    std::fputs("OpenXMB startup or rendering failed with an unknown exception\n", stderr);
    return 1;
}
