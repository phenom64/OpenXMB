#pragma once
#include "openxmb/desktop/http.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::desktop::remote_play {

struct SunshineStatus {
  bool installed{};
  bool running{};
  std::uint16_t web_port{47990};
  std::filesystem::path executable;
  std::filesystem::path apps_json;
  bool openxmb_registered{};
};

struct MoonlightStatus {
  bool installed{};
  std::filesystem::path executable;
};

struct StreamSettings {
  std::string resolution{"1080p"};   // 720p, 1080p, 1440p, 4K
  unsigned fps{60};                  // 30, 60, 120
  unsigned bitrate_mbps{20};         // 10, 20, 40, 80, 150
  std::string codec{"Auto"};         // Auto, H.264, HEVC, AV1
  bool controller_passthrough{true}; // On / Off
};

struct RemoteHost {
  std::string id;
  std::string name;
  std::string address;
  bool paired{};
  bool online{};
  std::vector<std::string> apps;
};

struct PinResult {
  bool ok{};
  bool needs_auth{};
  std::string message;
};

struct MoonlightRelease {
  std::string version;
  std::string asset_name;
  std::string download_url;
  std::uint64_t size{};
};

struct MoonlightInstallResult {
  bool ok{};
  std::filesystem::path executable;
  std::string error;
};

struct PairResult {
  bool ok{};
  std::string pin;
  std::string message;
};

struct AppListResult {
  bool ok{};
  bool unpaired{};
  std::vector<std::string> apps;
  std::string error;
};

using ProgressCallback = std::function<bool(std::string_view stage, std::uint64_t done, std::uint64_t total)>;
using PinCallback = std::function<void(const std::string& pin)>;

// Sunshine host detection, configuration, and local pairing API.
[[nodiscard]] SunshineStatus detect_sunshine(const std::filesystem::path& openxmb_exe = {});
[[nodiscard]] bool probe_sunshine_running(std::uint16_t port);
[[nodiscard]] std::filesystem::path default_sunshine_apps_path(const std::filesystem::path& sunshine_exe = {});
[[nodiscard]] bool is_openxmb_in_sunshine_apps(const std::filesystem::path& apps_json, const std::filesystem::path& openxmb_exe = {});
[[nodiscard]] bool add_openxmb_to_sunshine_apps(const std::filesystem::path& apps_json, const std::filesystem::path& openxmb_exe, std::string& error);
[[nodiscard]] bool start_sunshine_host(const SunshineStatus& status, std::string& error);
[[nodiscard]] bool stop_sunshine_host(std::string& error);
[[nodiscard]] PinResult submit_sunshine_pin(std::string_view pin, std::string_view device_name, std::uint16_t port,
                                            std::string_view basic_auth_header = {},
                                            const std::function<HttpResponse(const HttpRequest&, const std::string&)>& transport = {});

// Moonlight client detection, installer, host persistence, and CLI helpers.
[[nodiscard]] MoonlightStatus detect_moonlight(const std::filesystem::path& managed_root = {});
[[nodiscard]] std::string current_moonlight_platform();
[[nodiscard]] std::string current_moonlight_arch();
[[nodiscard]] std::optional<MoonlightRelease> parse_moonlight_release_json(std::string_view body, std::string_view platform, std::string_view arch, std::string& error);
[[nodiscard]] std::optional<MoonlightRelease> fetch_moonlight_release(std::string_view platform, std::string_view arch, const HttpTransport& transport, std::string& error);
[[nodiscard]] MoonlightInstallResult install_moonlight(const std::filesystem::path& managed_root, const MoonlightRelease& release,
                                                       const HttpTransport& transport, const ProgressCallback& progress = {});

[[nodiscard]] std::vector<RemoteHost> load_saved_hosts(const std::filesystem::path& store_path);
[[nodiscard]] bool save_hosts(const std::filesystem::path& store_path, const std::vector<RemoteHost>& hosts);
[[nodiscard]] std::filesystem::path default_hosts_store_path();

[[nodiscard]] StreamSettings stream_settings_from_preferences(const std::function<std::string(const std::string&, const std::string&)>& pref);
[[nodiscard]] std::vector<std::string> build_moonlight_stream_args(const std::string& host_address, const std::string& app_name, const StreamSettings& settings);
[[nodiscard]] std::optional<std::string> parse_moonlight_pair_pin(std::string_view output);
[[nodiscard]] AppListResult parse_moonlight_list_output(std::string_view output, int exit_code);

[[nodiscard]] AppListResult list_moonlight_apps(const std::filesystem::path& moonlight_exe, const std::string& host_address);
[[nodiscard]] PairResult pair_moonlight_host(const std::filesystem::path& moonlight_exe, const std::string& host_address,
                                             const PinCallback& on_pin = {}, const std::function<bool()>& should_cancel = {});

// Fixture loader for deterministic headless visual harness screenshots.
[[nodiscard]] std::optional<std::vector<RemoteHost>> load_fixture_hosts_from_env();

} // namespace openxmb::desktop::remote_play
