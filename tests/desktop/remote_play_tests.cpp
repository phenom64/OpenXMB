#include "openxmb/desktop/remote_play.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace openxmb::desktop;
using namespace openxmb::desktop::remote_play;

namespace {
void require(bool condition, const char* message) {
  if(!condition) {
    std::cerr << "FAIL: " << message << "\n";
    std::exit(1);
  }
}
} // namespace

int main() {
  const auto tmp = std::filesystem::temp_directory_path() / "openxmb_remote_play_tests";
  std::error_code ec;
  std::filesystem::remove_all(tmp, ec);
  std::filesystem::create_directories(tmp, ec);

  // 1. Sunshine apps.json creation + idempotent update
  {
    const auto apps_path = tmp / "sunshine" / "apps.json";
    const auto fake_exe = tmp / "OpenXMB" / "OpenXMB.exe";
    std::string err;
    require(!is_openxmb_in_sunshine_apps(apps_path, fake_exe), "apps.json should not contain OpenXMB initially");
    require(add_openxmb_to_sunshine_apps(apps_path, fake_exe, err), "add_openxmb_to_sunshine_apps failed");
    require(is_openxmb_in_sunshine_apps(apps_path, fake_exe), "OpenXMB not detected in apps.json");
    require(add_openxmb_to_sunshine_apps(apps_path, fake_exe, err), "second add_openxmb_to_sunshine_apps failed");
    std::ifstream in(apps_path);
    const auto doc = nlohmann::json::parse(in);
    require(doc["apps"].size() == 1, "OpenXMB entry duplicated in apps.json");
    require(doc["apps"][0]["name"] == "OpenXMB", "unexpected Sunshine app name");
  }

  // 2. Sunshine PIN validation & submission (success + 401 needs_auth + invalid PIN)
  {
    const auto bad = submit_sunshine_pin("12a4", "Deck", 47990);
    require(!bad.ok && !bad.needs_auth, "non-numeric PIN should be rejected");

    const auto ok = submit_sunshine_pin("4829", "Living Room TV", 47990, {},
        [](const HttpRequest& req, const std::string& body) {
          require(req.url == "https://127.0.0.1:47990/api/pin", "wrong Sunshine PIN URL");
          const auto j = nlohmann::json::parse(body);
          require(j["pin"] == "4829", "wrong PIN payload");
          require(j["name"] == "Living Room TV", "wrong device name payload");
          HttpResponse r;
          r.success = true;
          r.status = 200;
          r.body = R"({"status": true})";
          return r;
        });
    require(ok.ok && !ok.needs_auth, "valid PIN submission should succeed");

    const auto auth = submit_sunshine_pin("1234", "Phone", 47990, {},
        [](const HttpRequest&, const std::string&) {
          HttpResponse r;
          r.success = false;
          r.status = 401;
          return r;
        });
    require(!auth.ok && auth.needs_auth, "401 response should set needs_auth");
  }

  // 3. Moonlight release asset selection across Windows, Linux, macOS
  {
    const std::string release_json = R"({
      "tag_name": "v6.1.0",
      "assets": [
        {"name": "MoonlightPortable-x64-6.1.0.zip", "browser_download_url": "https://example.invalid/win.zip", "size": 52000000},
        {"name": "Moonlight-6.1.0-x86_64.AppImage", "browser_download_url": "https://example.invalid/linux.AppImage", "size": 61000000},
        {"name": "Moonlight-6.1.0.dmg", "browser_download_url": "https://example.invalid/mac.dmg", "size": 48000000}
      ]
    })";
    std::string err;
    const auto win = parse_moonlight_release_json(release_json, "windows", "x64", err);
    require(win && win->asset_name == "MoonlightPortable-x64-6.1.0.zip", "Windows Moonlight asset mismatch");
    const auto lin = parse_moonlight_release_json(release_json, "linux", "x64", err);
    require(lin && lin->asset_name == "Moonlight-6.1.0-x86_64.AppImage", "Linux Moonlight asset mismatch");
    const auto mac = parse_moonlight_release_json(release_json, "macos", "arm64", err);
    require(mac && mac->asset_name == "Moonlight-6.1.0.dmg", "macOS Moonlight asset mismatch");
  }

  // 4. Moonlight stream CLI flags from settings
  {
    StreamSettings s;
    s.resolution = "4K";
    s.fps = 120;
    s.bitrate_mbps = 80;
    s.codec = "HEVC";
    s.controller_passthrough = true;
    const auto args = build_moonlight_stream_args("192.168.1.42", "OpenXMB", s);
    require(args[0] == "stream", "expected stream command");
    require(std::ranges::find(args, "--4K") != args.end(), "missing --4K flag");
    require(std::ranges::find(args, "--fullscreen") != args.end(), "missing --fullscreen flag");
    require(std::ranges::find(args, "--quit-after") != args.end(), "missing --quit-after flag");
    require(std::ranges::find(args, "80000") != args.end(), "missing bitrate flag");
    require(std::ranges::find(args, "HEVC") != args.end(), "missing HEVC codec flag");
    require(std::ranges::find(args, "--multi-controller") != args.end(), "missing multi-controller flag");
    require(args[args.size() - 2] == "192.168.1.42", "missing host arg");
    require(args[args.size() - 1] == "OpenXMB", "missing app arg");
  }

  // 5. Moonlight pair PIN & app list parsing
  {
    const auto pin = parse_moonlight_pair_pin("Connecting...\nPlease enter the following PIN on the target PC: 7391\n");
    require(pin && *pin == "7391", "failed to parse Moonlight pairing PIN");

    const auto apps = parse_moonlight_list_output("Searching for server...\nOpenXMB\nSteam Big Picture\nDesktop\n", 0);
    require(apps.ok && !apps.unpaired && apps.apps.size() == 3 && apps.apps[0] == "OpenXMB", "failed to parse Moonlight app list");

    const auto unpaired = parse_moonlight_list_output("Host 192.168.1.10 is not paired with this PC.\n", 1);
    require(!unpaired.ok && unpaired.unpaired, "failed to detect unpaired Moonlight host");
  }

  // 6. Saved hosts persistence
  {
    const auto store = tmp / "hosts.json";
    std::vector<RemoteHost> hosts{
        {"living-room", "Living Room PC", "192.168.1.50", true, true, {"OpenXMB", "Steam Big Picture"}},
        {"office", "Office Workstation", "192.168.1.88", false, true, {}},
    };
    require(save_hosts(store, hosts), "save_hosts failed");
    const auto loaded = load_saved_hosts(store);
    require(loaded.size() == 2, "wrong saved host count");
    require(loaded[0].name == "Living Room PC" && loaded[0].paired && loaded[0].apps.size() == 2, "host 0 mismatch");
    require(loaded[1].name == "Office Workstation" && !loaded[1].paired, "host 1 mismatch");
  }

  std::filesystem::remove_all(tmp, ec);
  std::cout << "openxmb_remote_play_tests passed\n";
  return 0;
}
