#include "openxmb/integrations/desktop.hpp"
#include "openxmb/integrations/disc.hpp"
#include "openxmb/integrations/guide_takeover.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace openxmb::integrations;
namespace {
int checks{};
void require(bool okay, const char* message) { ++checks; if (!okay) throw std::runtime_error(message); }
void write(const std::filesystem::path& path, std::string_view value) { std::filesystem::create_directories(path.parent_path()); std::ofstream file(path, std::ios::binary); file << value; }
}
int main(int argc, char** argv) {
  const auto root = std::filesystem::temp_directory_path() / ("openxmb-integrations-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  try {
    std::filesystem::create_directories(root);
    require(static_cast<bool>(validate_browser_url("https://example.org/path?a=1&b=2")), "valid URL rejected");
    require(!validate_browser_url("javascript:alert(1)"), "unsafe browser scheme accepted");
    require(!validate_browser_url("https:///missing-host"), "missing host accepted");
    require(!validate_browser_url("https://example.org/\n--flag"), "control characters accepted");
    Preferences preferences;
    preferences.browser_url = "https://example.org/?q=a%20b";
    preferences.core = root / "core with spaces.so";
    preferences.content = root / "game's file.bin";
    require(static_cast<bool>(save_preferences(preferences, root / "preferences")), "preferences save failed");
    const auto loaded = load_preferences(root / "preferences");
    require(loaded.browser_url == preferences.browser_url && loaded.core == preferences.core && loaded.content == preferences.content, "preferences did not round-trip");
    write(root / "dvd/VIDEO_TS/VTS_01_1.VOB", "video");
    write(root / "dvd/VIDEO_TS/VTS_02_1.VOB", "larger video stream");
    write(root / "bluray/BDMV/STREAM/00001.m2ts", "bluray video");
    const auto dvd = probe_disc(root / "dvd");
    require(dvd.kind == DiscKind::dvd_video, "DVD structure was not detected");
    require(dvd.representative_stream.filename() == "VTS_02_1.VOB", "DVD representative stream selection failed");
    require(probe_disc(root / "bluray").kind == DiscKind::blu_ray, "Blu-ray structure was not detected");
    require(probe_disc(root / "absent").kind == DiscKind::absent, "missing disc reported as present");
    require(discover_discs({root}).size() == 2, "disc discovery missed fixtures");
    {
      const auto mounts = parse_mount_table("proc /proc proc rw 0 0\n/dev/sr0 /run/media/user/MY\\040DISC iso9660 ro 0 0\n/dev/sda1 / ext4 rw 0 0\nbroken\n");
      require(mounts.size() == 3 && mounts[1].device == "/dev/sr0" && mounts[1].mount_point == std::filesystem::path("/run/media/user/MY DISC"), "mount table octal escapes were not decoded");
      require(parse_mount_table("").empty() && parse_mount_table("single").empty(), "malformed mount table produced entries");
    }
    require(!eject_disc({}), "ejecting no disc succeeded");
#ifdef _WIN32
    require(!eject_disc(root), "a non-optical path was ejected");
#endif
#ifndef _WIN32
    const auto executable = root / "OpenXMB 100% \"quoted\"";
    write(executable, "executable fixture");
    require(static_cast<bool>(set_autostart(true, executable, root / "config")), "autostart creation failed");
    require(autostart_enabled(root / "config"), "autostart status was not persisted");
    require(static_cast<bool>(set_autostart(false, executable, root / "config")), "autostart removal failed");
    require(!autostart_enabled(root / "config"), "autostart status remains enabled");
    require(!set_autostart(true, root / "bad\npath", root / "config"), "autostart accepted a newline path");
#endif
    require(!launch_process({"/this-program-does-not-exist-openxmb"}), "missing executable launch was accepted");
    {
      const std::string cfg = "\"InstallConfigStore\"\n{\n\t\"Software\"\n\t{\n\t\t\"Valve\"\n\t\t{\n\t\t\t\"Steam\"\n\t\t\t{\n\t\t\t\t\"AutoUpdateWindowEnabled\"\t\t\"0\"\n\t\t\t}\n\t\t}\n\t}\n}\n";
      auto patched = patch_vdf_section_key(cfg, "InstallConfigStore", "Controller_CheckGuideButton", "0");
      patched = patch_vdf_section_key(patched, "InstallConfigStore", "SteamController_Enable_Chord", "0");
      patched = patch_vdf_section_key(patched, "Steam", "Controller_CheckGuideButton", "0");
      require(patched.find("\t\"Controller_CheckGuideButton\"\t\t\"0\"") != std::string::npos, "InstallConfigStore Controller_CheckGuideButton not inserted");
      require(patched.find("\t\"SteamController_Enable_Chord\"\t\t\"0\"") != std::string::npos, "InstallConfigStore SteamController_Enable_Chord not inserted");
      require(patched.find("\t\t\t\t\"Controller_CheckGuideButton\"\t\t\"0\"") != std::string::npos, "Steam Controller_CheckGuideButton not inserted");
      const auto idempotent = patch_vdf_section_key(patched, "InstallConfigStore", "Controller_CheckGuideButton", "0");
      require(idempotent == patched, "patch_vdf_section_key must be idempotent");
    }
#ifdef _WIN32
    {
      // Verify BackgroundGuideWatcher NEVER hijacks or removes SDL2's process-wide
      // RAWINPUT Gamepad (0x01/0x05) or Joystick (0x01/0x04) registrations!
      HWND sdl_sim = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
      require(sdl_sim != nullptr, "could not create SDL RawInput simulation window");
      RAWINPUTDEVICE sdl_rids[2]{{0x01, 0x05, RIDEV_INPUTSINK, sdl_sim}, {0x01, 0x04, RIDEV_INPUTSINK, sdl_sim}};
      require(RegisterRawInputDevices(sdl_rids, 2, sizeof(RAWINPUTDEVICE)) != FALSE, "could not register simulated SDL RawInput devices");
      auto check_sdl_intact = [sdl_sim]() -> bool {
        UINT count = 0;
        if (GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE)) != 0 || count == 0) return false;
        std::vector<RAWINPUTDEVICE> list(count);
        if (GetRegisteredRawInputDevices(list.data(), &count, sizeof(RAWINPUTDEVICE)) == static_cast<UINT>(-1)) return false;
        bool has_gamepad = false, has_joystick = false;
        for (UINT i = 0; i < count; ++i) {
          if (list[i].usUsagePage == 0x01 && list[i].usUsage == 0x05 && list[i].hwndTarget == sdl_sim) has_gamepad = true;
          if (list[i].usUsagePage == 0x01 && list[i].usUsage == 0x04 && list[i].hwndTarget == sdl_sim) has_joystick = true;
        }
        return has_gamepad && has_joystick;
      };
      require(check_sdl_intact(), "simulated SDL RawInput baseline missing");
      {
        BackgroundGuideWatcher watcher;
        require(watcher.start(), "BackgroundGuideWatcher failed to start");
        for (int i = 0; i < 100 && !watcher.running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        require(watcher.running(), "BackgroundGuideWatcher did not become active");
        require(check_sdl_intact(), "BackgroundGuideWatcher hijacked SDL2 RawInput Gamepad/Joystick target HWND!");
        watcher.stop();
        require(check_sdl_intact(), "BackgroundGuideWatcher::stop() removed SDL2 RawInput Gamepad/Joystick registration!");
      }
      RAWINPUTDEVICE remove_rids[2]{{0x01, 0x05, RIDEV_REMOVE, nullptr}, {0x01, 0x04, RIDEV_REMOVE, nullptr}};
      RegisterRawInputDevices(remove_rids, 2, sizeof(RAWINPUTDEVICE));
      DestroyWindow(sdl_sim);
    }
#endif
    if (argc > 1) {
      const auto helper = launch_process({argv[1], "probe", (root / "dvd").string()});
      require(static_cast<bool>(helper), "companion command did not launch");
      std::optional<int> status;
      for (int attempt = 0; attempt < 100 && !status; ++attempt) { status = process_exit_status(helper.process_id); if (!status) std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
      require(status && *status == 0, "companion probe command failed");
    }
    std::filesystem::remove_all(root);
    std::cout << "integrations_tests: " << checks << " checks passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::filesystem::remove_all(root);
    std::cerr << "integrations_tests: " << error.what() << '\n'; return 1;
  }
}
