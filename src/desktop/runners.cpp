#include "openxmb/desktop/runners.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwctype>
#include <limits>
#include <string_view>
#include <utility>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace openxmb::desktop {
namespace {
namespace fs = std::filesystem;
struct Definition {
  const char* id;
  const char* name;
  const char* environment;
  std::vector<fs::path> names;
};
std::string text(const fs::path& path) { const auto value = path.u8string(); return {value.begin(), value.end()}; }
std::string lower(std::string value) { std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); }); return value; }
void valid_path(const fs::path& path) {
  if (path.native().find(fs::path::value_type{}) != fs::path::string_type::npos || path.native().size() > 32768) throw std::runtime_error("A runner path contains NUL or exceeds 32768 characters");
}
void valid_arguments(const std::vector<std::string>& arguments) {
  if (arguments.size() > 256) throw std::runtime_error("Launch plans support at most 256 arguments including the executable");
  std::size_t bytes = 0;
  for (const auto& argument : arguments) {
    if (argument.find('\0') != std::string::npos || argument.size() > 32768) throw std::runtime_error("A launch argument contains NUL or exceeds 32768 bytes");
    bytes += argument.size(); (void)nlohmann::json(argument).dump();
  }
  if (bytes > 256 * 1024) throw std::runtime_error("Launch plan arguments exceed 256 KiB");
}
bool usable(const fs::path& path) {
  valid_path(path); std::error_code error;
  if (!fs::is_regular_file(path, error)) return false;
#ifdef _WIN32
  return true;
#else
  return access(path.c_str(), X_OK) == 0;
#endif
}
std::optional<fs::path> environment_path(const char* name) {
#ifdef _WIN32
  const std::string key(name); const std::wstring wide(key.begin(), key.end());
  if (const auto* value = _wgetenv(wide.c_str()); value && *value) return fs::path(value);
#else
  if (const auto* value = std::getenv(name); value && *value) return fs::path(value);
#endif
  return {};
}
#ifdef _WIN32
std::optional<std::wstring> registry_text(HKEY key, const wchar_t* subkey, const wchar_t* name) {
  std::wstring buffer(32768, L'\0'); DWORD bytes = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
  if (RegGetValueW(key, subkey, name, RRF_RT_REG_SZ, nullptr, buffer.data(), &bytes) != ERROR_SUCCESS || bytes < sizeof(wchar_t)) return {};
  buffer.resize(bytes / sizeof(wchar_t) - 1);
  return buffer.empty() ? std::nullopt : std::optional{buffer};
}
#endif
// Where the installer recorded an application, for installs outside the usual
// folders (Steam on D:\Games\Steam is the common case). Probes the registry only.
std::optional<fs::path> registered_executable(const std::string& id) {
#ifdef _WIN32
  if (id != "steam") return {};
  if (const auto exe = registry_text(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe")) return fs::path(*exe).lexically_normal();
  if (const auto dir = registry_text(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath")) return (fs::path(*dir) / L"steam.exe").lexically_normal();
  if (const auto dir = registry_text(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath")) return (fs::path(*dir) / L"steam.exe").lexically_normal();
#else
  (void)id;
#endif
  return {};
}
std::vector<Definition> definitions() {
#ifdef _WIN32
  return {
    {"rpcs3", "RPCS3", "RPCS3_EXECUTABLE", {"rpcs3.exe", "RPCS3.exe", "RPCS3/rpcs3.exe"}},
    {"pcsx2", "PCSX2", "PCSX2_EXECUTABLE", {"pcsx2-qt.exe", "pcsx2-qt64.exe", "pcsx2.exe", "PCSX2/pcsx2-qt.exe"}},
    {"steam", "Steam", "STEAM_EXECUTABLE", {"steam.exe", "Steam/steam.exe"}},
    {"retroarch", "RetroArch", "RETROARCH_EXECUTABLE", {"retroarch.exe", "RetroArch/retroarch.exe", "RetroArch-Win64/retroarch.exe"}},
    {"dolphin", "Dolphin", "DOLPHIN_EXECUTABLE", {"Dolphin.exe", "Dolphin-x64/Dolphin.exe", "Dolphin Emulator/Dolphin.exe"}},
    {"duckstation", "DuckStation", "DUCKSTATION_EXECUTABLE", {"duckstation-qt-x64-ReleaseLTCG.exe", "duckstation-qt.exe", "duckstation.exe", "DuckStation/duckstation-qt-x64-ReleaseLTCG.exe"}},
    {"ppsspp", "PPSSPP", "PPSSPP_EXECUTABLE", {"PPSSPPWindows64.exe", "PPSSPPWindows.exe", "PPSSPP/PPSSPPWindows64.exe"}}
  };
#elif defined(__APPLE__)
  return {
    {"rpcs3", "RPCS3", "RPCS3_EXECUTABLE", {"rpcs3", "RPCS3.app/Contents/MacOS/rpcs3"}},
    {"pcsx2", "PCSX2", "PCSX2_EXECUTABLE", {"pcsx2-qt", "PCSX2.app/Contents/MacOS/PCSX2", "PCSX2.app/Contents/MacOS/pcsx2-qt"}},
    {"steam", "Steam", "STEAM_EXECUTABLE", {"steam", "Steam.app/Contents/MacOS/steam_osx"}},
    {"retroarch", "RetroArch", "RETROARCH_EXECUTABLE", {"retroarch", "RetroArch.app/Contents/MacOS/RetroArch"}},
    {"dolphin", "Dolphin", "DOLPHIN_EXECUTABLE", {"dolphin-emu", "Dolphin.app/Contents/MacOS/Dolphin"}},
    {"duckstation", "DuckStation", "DUCKSTATION_EXECUTABLE", {"duckstation-qt", "DuckStation.app/Contents/MacOS/DuckStation"}},
    {"ppsspp", "PPSSPP", "PPSSPP_EXECUTABLE", {"PPSSPPSDL", "ppsspp", "PPSSPP.app/Contents/MacOS/PPSSPPSDL", "PPSSPP.app/Contents/MacOS/PPSSPP"}}
  };
#else
  return {
    {"rpcs3", "RPCS3", "RPCS3_EXECUTABLE", {"rpcs3", "rpcs3.AppImage", "net.rpcs3.RPCS3"}},
    {"pcsx2", "PCSX2", "PCSX2_EXECUTABLE", {"pcsx2-qt", "pcsx2", "PCSX2.AppImage", "net.pcsx2.PCSX2"}},
    {"steam", "Steam", "STEAM_EXECUTABLE", {"steam", "steam-runtime", "com.valvesoftware.Steam"}},
    {"retroarch", "RetroArch", "RETROARCH_EXECUTABLE", {"retroarch", "RetroArch.AppImage", "RetroArch-Linux-x86_64.AppImage", "org.libretro.RetroArch"}},
    {"dolphin", "Dolphin", "DOLPHIN_EXECUTABLE", {"dolphin-emu", "dolphin-emu-qt2", "org.DolphinEmu.dolphin-emu"}},
    {"duckstation", "DuckStation", "DUCKSTATION_EXECUTABLE", {"duckstation-qt", "duckstation", "DuckStation.AppImage", "org.duckstation.DuckStation"}},
    {"ppsspp", "PPSSPP", "PPSSPP_EXECUTABLE", {"PPSSPPSDL", "ppsspp", "PPSSPPQt", "org.ppsspp.PPSSPP"}}
  };
#endif
}
std::vector<fs::path> default_roots() {
  std::vector<fs::path> roots;
#ifdef _WIN32
  for (const char* variable : {"ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"}) if (const auto value = environment_path(variable)) {
    roots.push_back(*value); roots.push_back(*value / "Programs");
  }
  // Portable emulators are conventionally unpacked into the profile folder or
  // the drive root (for example C:\RetroArch-Win64); probe known names only.
  if (const auto value = environment_path("USERPROFILE")) roots.push_back(*value);
  if (const auto value = environment_path("SystemDrive")) roots.push_back(*value / fs::path("\\"));
#elif defined(__APPLE__)
  roots = {"/Applications", "/usr/local/bin", "/opt/homebrew/bin"};
  if (const auto home = environment_path("HOME")) roots.push_back(*home / "Applications");
#else
  roots = {"/usr/bin", "/usr/local/bin", "/opt/bin"};
  // Flatpak and Snap export launcher scripts here; they forward arguments.
  roots.push_back("/var/lib/flatpak/exports/bin"); roots.push_back("/snap/bin");
  if (const auto home = environment_path("HOME")) {
    roots.push_back(*home / ".local/bin"); roots.push_back(*home / "Applications");
    roots.push_back(*home / ".local/share/flatpak/exports/bin");
  }
#endif
  return roots;
}
void validate_options(const RunnerDiscoveryOptions& options, const std::vector<Definition>& known) {
  if (options.search_roots.size() > 128 || options.executable_overrides.size() > known.size()) throw std::runtime_error("Choose at most 128 runner search roots and seven executable overrides");
  for (const auto& root : options.search_roots) valid_path(root);
  for (const auto& [id, path] : options.executable_overrides) {
    if (std::ranges::none_of(known, [&](const auto& value) { return value.id == id; })) throw std::runtime_error("Unknown runner executable override: " + id);
    valid_path(path);
  }
}
std::optional<fs::path> find_requested(const fs::path& executable, const RunnerDiscoveryOptions& options) {
  if (executable.empty()) return {};
  if (executable.is_absolute() || executable.has_parent_path()) return usable(executable) ? std::optional{fs::weakly_canonical(executable)} : std::nullopt;
  for (const auto& root : options.search_roots) if (usable(root / executable)) return fs::weakly_canonical(root / executable);
  if (options.search_path) if (const auto found = integrations::find_executable(text(executable))) return fs::weakly_canonical(*found);
  if (options.search_defaults) for (const auto& root : default_roots()) if (usable(root / executable)) return fs::weakly_canonical(root / executable);
  return {};
}
TrackingQuality native_quality(const fs::path& executable) {
  const auto name = lower(text(executable.filename()));
  for (const auto* launcher : {"steam", "steam.exe", "steam-runtime", "steam_osx", "xdg-open", "open", "rundll32.exe", "explorer.exe", "firefox", "firefox.exe", "chromium", "google-chrome", "chrome.exe", "msedge.exe"})
    if (name == launcher) return TrackingQuality::launcher_only;
  for (const auto* shell : {"sh", "sh.exe", "bash", "bash.exe", "dash", "zsh", "fish", "cmd.exe", "powershell.exe", "pwsh", "pwsh.exe", "flatpak", "snap", "wine", "wine64", "python", "python.exe", "python3", "python3.exe", "py.exe", "node", "node.exe", "wscript.exe", "cscript.exe"})
    if (name == shell) return TrackingQuality::unknown;
  const auto extension = lower(text(executable.extension()));
  return extension == ".sh" || extension == ".bat" || extension == ".cmd" || extension == ".ps1" || extension == ".py" || extension == ".js" || extension == ".vbs" ? TrackingQuality::unknown : TrackingQuality::direct_child;
}
// An optical drive addressed the way PCSX2/DuckStation read it: a Linux/macOS
// block device, or a Windows \\.\D: path that really names a CD/DVD drive.
bool optical_device(const fs::path& value) {
#ifdef _WIN32
  const auto drive = value.wstring();
  if (drive.size() != 6 || drive.rfind(L"\\\\.\\", 0) != 0 || drive[5] != L':' || !std::iswalpha(drive[4])) return false;
  return GetDriveTypeW((drive.substr(4) + L"\\").c_str()) == DRIVE_CDROM;
#else
  std::error_code error;
  return fs::is_block_file(value, error);
#endif
}
fs::path content_path(const fs::path& value, const fs::path& cwd, bool directory_allowed, const char* label, bool device_allowed = false) {
  if (value.empty()) throw std::runtime_error(std::string("Choose the ") + label + " path before launching");
  valid_path(value);
  if (device_allowed && optical_device(value)) return value;
  const auto path = value.is_relative() && !cwd.empty() ? cwd / value : value;
  std::error_code error;
  if (!fs::is_regular_file(path, error) && !(directory_allowed && fs::is_directory(path, error))) throw std::runtime_error(std::string("The ") + label + " path does not exist or is not a supported file");
  return fs::weakly_canonical(fs::absolute(path));
}
std::string steam_id(const fs::path& content) {
  const auto value = text(content);
  if (value.empty() || value.size() > 10 || !std::ranges::all_of(value, [](char c) { return c >= '0' && c <= '9'; })) throw std::runtime_error("Steam content must be a positive numeric app id, for example 570");
  const auto id = std::stoull(value);
  if (!id || id > std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("Steam app id must be between 1 and 4294967295");
  return std::to_string(id);
}
// Templates verified against each upstream CLI parser. Dolphin's --config is
// a command-line-only layer whose Save() writes nothing to emulator settings.
std::vector<std::string> defaults(const std::string& id, const fs::path& content, const fs::path& core, bool fullscreen) {
  std::vector<std::string> result;
  if (id == "rpcs3") { result = {"--no-gui"}; if (fullscreen) result.push_back("--fullscreen"); }
  else if (id == "pcsx2" || id == "duckstation") { result = {"-batch"}; if (fullscreen) result.push_back("-fullscreen"); }
  else if (id == "retroarch") { if (fullscreen) result.push_back("-f"); result.push_back("-L"); result.push_back(text(core)); }
  else if (id == "dolphin") { result = {"--batch"}; if (fullscreen) { result.push_back("--config"); result.push_back("Dolphin.Display.Fullscreen=True"); } result.push_back("--exec"); }
  else if (id == "ppsspp") { result = {"--pause-menu-exit"}; if (fullscreen) result.push_back("--fullscreen"); }
  else if (id == "steam") return {"-silent", "-applaunch", steam_id(content)};
  result.push_back(text(content)); return result;
}
}
RunnerDiscoveryOptions runner_options_from_preferences(const std::map<std::string, std::string>& preferences) {
  RunnerDiscoveryOptions result;
  for (const auto& definition : definitions()) {
    const auto found = preferences.find(std::string("runner.") + definition.id + ".path");
    if (found != preferences.end() && !found->second.empty()) result.executable_overrides.emplace(definition.id, fs::path(std::u8string(found->second.begin(), found->second.end())));
  }
  return result;
}
std::vector<RunnerDescriptor> discover_runners(const RunnerDiscoveryOptions& options) {
  const auto known = definitions(); validate_options(options, known);
  const auto system_roots=options.search_defaults?default_roots():std::vector<fs::path>{};
  std::vector<RunnerDescriptor> result; result.reserve(known.size());
  for (const auto& definition : known) {
    RunnerDescriptor runner{definition.id, definition.name, {}, std::string(definition.id) == "steam" ? TrackingQuality::launcher_only : TrackingQuality::direct_child, true, std::string(definition.id) == "retroarch", {}};
    std::optional<fs::path> selected;
    if (const auto override = options.executable_overrides.find(runner.id); override != options.executable_overrides.end()) selected = override->second;
    else if (options.search_defaults) selected = environment_path(definition.environment);
    if (selected) {
      if (usable(*selected)) runner.executable = fs::weakly_canonical(fs::absolute(*selected));
      else runner.message = "The configured " + runner.name + " executable is missing or not executable; choose its installed executable";
    } else {
      auto roots=options.search_roots;
      if(options.search_defaults) {
        // Conventional portable installations only: never recursively crawl
        // a person's home or probe other emulators beneath an unrelated folder.
#ifdef _WIN32
        const auto home=environment_path("USERPROFILE");
#else
        const auto home=environment_path("HOME");
#endif
        if(home) {
          if(runner.id=="rpcs3") roots.push_back(*home/"Emulation/PS3/rpcs3");
          else if(runner.id=="pcsx2") {
            roots.push_back(*home/"Emulation/PS2/pcsx2");
            roots.push_back(*home/"Emulation/PS2/PCSX2");
          } else if(runner.id=="duckstation") {
            roots.push_back(*home/"Emulation/PS1/duckstation");
            roots.push_back(*home/"Emulation/PS1/DuckStation");
            roots.push_back(*home/"Emulation/PSX/duckstation");
          } else if(runner.id=="dolphin") {
            roots.push_back(*home/"Emulation/GCN, Wii/Dolphin-x64");
            roots.push_back(*home/"Emulation/Dolphin");
          } else if(runner.id=="ppsspp") {
            roots.push_back(*home/"Emulation/PSP/ppsspp");
            roots.push_back(*home/"Emulation/PSP/PPSSPP");
#ifdef _WIN32
            roots.emplace_back("D:/Emulation/PSP/PPSSPP");
            roots.emplace_back("C:/Emulation/PSP/PPSSPP");
#endif
          }
        }
      }
      roots.insert(roots.end(),system_roots.begin(),system_roots.end());
      for (const auto& root : roots) {
        for (const auto& name : definition.names) if (usable(root / name)) { runner.executable = fs::weakly_canonical(root / name); break; }
        if (runner) break;
      }
      if (!runner && options.search_path) for (const auto& name : definition.names) {
        if (name.has_parent_path()) continue;
        if (const auto path = integrations::find_executable(text(name))) { runner.executable = fs::weakly_canonical(*path); break; }
      }
      if (!runner && options.search_defaults)
        if (const auto registered = registered_executable(definition.id); registered && usable(*registered)) runner.executable = fs::weakly_canonical(*registered);
    }
    if (runner) {
      const auto quality = native_quality(runner.executable);
      if (quality != TrackingQuality::direct_child) runner.tracking = quality;
      runner.message = "Found installed executable: " + text(runner.executable);
    } else if (runner.message.empty()) runner.message = "Install " + runner.name + " or choose its executable path; OpenXMB does not install it automatically";
    result.push_back(std::move(runner));
  }
  return result;
}
std::optional<fs::path> find_libretro_core(const std::string& name, const fs::path& retroarch_executable) {
  auto wanted = lower(name);
  if (!wanted.ends_with("_libretro")) wanted += "_libretro";
  for (const auto& core : integrations::discover_libretro_cores(retroarch_executable))
    if (lower(text(core.stem())) == wanted) return fs::weakly_canonical(core);
  return std::nullopt;
}
std::vector<std::string> libretro_core_candidates(const fs::path& content) {
  // Only unambiguous content types. Disc images (.iso/.cue/.chd) can belong to
  // many systems and are never guessed from the extension alone.
  static const std::vector<std::pair<std::vector<std::string_view>, std::vector<std::string_view>>> table{
    {{".nes", ".fds", ".unf", ".unif"}, {"fceumm", "nestopia", "mesen"}},
    {{".sfc", ".smc", ".swc", ".fig", ".bs"}, {"snes9x", "bsnes", "bsnes_mercury_balanced", "mesen-s"}},
    {{".gb", ".gbc", ".dmg"}, {"gambatte", "mgba", "sameboy"}},
    {{".gba"}, {"mgba", "vba_next", "vbam", "gpsp"}},
    {{".md", ".gen", ".smd", ".sms", ".gg", ".sg"}, {"genesis_plus_gx", "picodrive", "smsplus"}},
    {{".32x"}, {"picodrive"}},
    {{".pce", ".sgx"}, {"mednafen_pce_fast", "mednafen_pce", "beetle_pce"}},
    {{".n64", ".z64", ".v64"}, {"mupen64plus_next", "parallel_n64"}},
    {{".nds"}, {"melonds", "desmume", "melondsds"}},
    {{".a26"}, {"stella", "stella2014"}},
    {{".a78"}, {"prosystem"}},
    {{".lnx"}, {"handy"}},
    {{".ngp", ".ngc"}, {"mednafen_ngp", "race"}},
    {{".ws", ".wsc"}, {"mednafen_wswan"}},
    {{".vb"}, {"mednafen_vb"}},
    {{".pbp"}, {"pcsx_rearmed", "swanstation", "mednafen_psx_hw"}},
  };
  const auto extension = lower(text(content.extension()));
  for (const auto& [extensions, cores] : table)
    if (std::ranges::find(extensions, extension) != extensions.end()) return {cores.begin(), cores.end()};
  return {};
}
std::optional<std::string> recommended_libretro_core(const fs::path& content) {
  const auto cores = libretro_core_candidates(content);
  return cores.empty() ? std::nullopt : std::optional<std::string>{cores.front()};
}
std::optional<fs::path> suggest_libretro_core(const fs::path& content, const fs::path& retroarch_executable) {
  for (const auto& core : libretro_core_candidates(content))
    if (const auto found = find_libretro_core(core, retroarch_executable)) return found;
  return std::nullopt;
}
LaunchPlan plan_game_launch(const Game& game, const RunnerDiscoveryOptions& options, bool fullscreen) {
  LaunchPlan plan; plan.runner = game.runner.empty() ? "native" : game.runner;
  try {
    validate_options(options, definitions()); valid_path(game.executable); valid_path(game.working_directory); valid_arguments(game.arguments);
    if (!game.working_directory.empty() && !fs::is_directory(game.working_directory)) throw std::runtime_error("The working directory does not exist; choose an existing directory");
    if (plan.runner == "native") {
      if (game.executable.empty()) throw std::runtime_error("Choose this game's executable before launching");
      const auto executable = find_requested(game.executable, options);
      if (!executable) throw std::runtime_error("The game's executable was not found; choose an installed executable or add it to PATH");
      plan.arguments = {text(game.executable.has_parent_path() ? game.executable : *executable)}; plan.arguments.insert(plan.arguments.end(), game.arguments.begin(), game.arguments.end());
      plan.working_directory = game.working_directory; plan.tracking = native_quality(game.executable);
    } else {
      const auto runners = discover_runners(options);
      const auto found = std::ranges::find_if(runners, [&](const auto& runner) { return runner.id == plan.runner; });
      if (found == runners.end()) throw std::runtime_error("Unknown runner; choose RPCS3, PCSX2, Steam, RetroArch, Dolphin, DuckStation or PPSSPP");
      auto runner = *found;
      const bool override = options.executable_overrides.contains(plan.runner);
      if (!game.executable.empty() && !override) {
        if (const auto selected = find_requested(game.executable, options)) { runner.executable = *selected; runner.message.clear(); }
        else if (game.executable.has_parent_path() || std::ranges::none_of(definitions(), [&](const auto& definition) { return definition.id == plan.runner && std::ranges::any_of(definition.names, [&](const auto& name) { return name == game.executable; }); }))
          throw std::runtime_error("The selected runner executable was not found; choose its installed executable");
      }
      if (!runner) throw std::runtime_error(runner.message);
      // PCSX2 and DuckStation can read a physical drive; RPCS3 and PPSSPP can boot a disc folder.
      const auto content = plan.runner == "steam" ? game.content : content_path(game.content, game.working_directory, plan.runner == "rpcs3" || plan.runner == "ppsspp", "content", plan.runner == "pcsx2" || plan.runner == "duckstation");
      fs::path core;
      if (runner.requires_core) {
        if (game.core.empty()) {
          // Without an explicit core, pick the installed one that is known to
          // run this content type rather than failing or guessing by emulator.
          const auto chosen = suggest_libretro_core(content, runner.executable);
          if (!chosen) plan.missing_core = recommended_libretro_core(content).value_or(std::string{});
          if (!chosen) throw std::runtime_error("No installed libretro core is known for " + (content.extension().empty() ? std::string("this content") : text(content.extension())) +
            " files. Choose a libretro core for this game, or install one in RetroArch's cores folder");
          core = *chosen;
        } else if (!game.core.has_parent_path() && game.core.extension().empty()) {
          // A bare core name such as "snes9x" resolves to an installed core.
          const auto resolved = find_libretro_core(text(game.core), runner.executable);
          if (!resolved) plan.missing_core = text(game.core);
          if (!resolved) throw std::runtime_error("The libretro core \"" + text(game.core) + "\" is not installed; choose its library file");
          core = *resolved;
        } else core = content_path(game.core, game.working_directory, false, "libretro core");
      }
      const auto automatic = defaults(plan.runner, content, core, fullscreen);
      bool imported_rpcs3=false;
      if(plan.runner=="rpcs3"&&game.arguments.size()==2&&game.arguments.front()=="--no-gui") {
        auto imported_path=fs::path(std::u8string(game.arguments.back().begin(),game.arguments.back().end()));
        if(imported_path.is_relative()&&!game.working_directory.empty())imported_path=game.working_directory/imported_path;
        std::error_code error;imported_rpcs3=fs::equivalent(imported_path,content,error)&&!error;
      }
      auto arguments = game.arguments.empty() ? automatic : game.arguments;
      if(imported_rpcs3&&fullscreen)arguments.insert(arguments.begin()+1,"--fullscreen");
      if (plan.runner == "steam" && !game.arguments.empty()) {
        const auto launch = std::ranges::find(game.arguments, "-applaunch");
        if (launch == game.arguments.end() || std::next(launch) == game.arguments.end() || *std::next(launch) != steam_id(content)) throw std::runtime_error("Explicit Steam arguments must launch the same validated app id with -applaunch");
      }
      plan.arguments = {text(runner.executable)}; plan.arguments.insert(plan.arguments.end(), arguments.begin(), arguments.end());
      if(plan.runner=="steam"&&std::ranges::find(plan.arguments,"-silent")==plan.arguments.end())
        plan.arguments.insert(plan.arguments.begin()+1,"-silent");
      plan.working_directory = game.working_directory.empty() ? runner.executable.parent_path() : game.working_directory;
      plan.tracking = plan.runner == "steam" ? TrackingQuality::launcher_only : runner.tracking;
      if (plan.runner != "steam" && !game.arguments.empty() && game.arguments != automatic && !imported_rpcs3) plan.tracking = TrackingQuality::unknown;
    }
    valid_arguments(plan.arguments); plan.success = true;
    plan.message = plan.tracking == TrackingQuality::launcher_only ? "Launcher-only observation; the game's process and playtime are not tracked" : plan.tracking == TrackingQuality::unknown ? "Literal launch plan ready; application lifetime is unverified" : "Literal launch plan ready; direct child process will be observed";
  } catch (const std::exception& error) { plan.success = false; plan.arguments.clear(); plan.message = error.what(); }
  return plan;
}
} // namespace openxmb::desktop
