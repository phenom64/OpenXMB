#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::integrations {

// ---------------------------------------------------------------------------
// Power / Battery Telemetry & Actions
// ---------------------------------------------------------------------------

enum class PowerAction {
  suspend,
  power_off,
  reboot,
};

struct SystemPowerStatus {
  bool has_battery{};
  bool on_ac_power{};
  bool charging{};
  int percent{-1};             // 0..100, or -1 if unknown
  int remaining_seconds{-1};   // -1 if unknown
  std::string source_name;     // e.g. "axp2202-battery", "BAT0", "Windows"
};

struct SystemControlResult {
  bool ok{};
  bool unavailable{};
  std::string message;
  explicit operator bool() const noexcept { return ok; }
};

[[nodiscard]] SystemPowerStatus query_system_power();
[[nodiscard]] bool power_action_supported(PowerAction action) noexcept;
[[nodiscard]] SystemControlResult request_power_action(PowerAction action);

// ---------------------------------------------------------------------------
// Network Status, Live Connection Test & Wi-Fi Controls
// ---------------------------------------------------------------------------

struct NetworkStatus {
  bool connected{};
  bool is_wireless{};
  std::string connection_method{"Unavailable"}; // "Wired Connection" / "Wireless" / "Not Connected"
  std::string interface_name;
  std::string ssid;
  int signal_percent{-1};
  std::string speed_duplex{"-"};
  std::string address_mode{"Automatic"};
  std::string ip_address{"-"};
  std::string subnet_mask{"-"};
  std::string default_router{"-"};
  std::string primary_dns{"-"};
  std::string secondary_dns{"-"};
  std::string mac_address{"-"};
  std::string mtu{"Automatic"};
  std::string proxy_server{"Do Not Use"};
  std::string upnp{"-"};
};

struct ConnectionTestStep {
  std::string label;
  std::string value;
  bool succeeded{};
};

struct ConnectionTestResult {
  bool ip_obtained{};
  bool dns_resolved{};
  bool internet_connected{};
  std::string ip_address{"-"};
  std::string interface_name;
  std::string connection_method;
  int latency_ms{-1};
  double download_mbps{-1.0};
  std::string error_detail;
  std::vector<ConnectionTestStep> rows;
};

struct WifiNetwork {
  std::string ssid;
  int signal_percent{}; // 0..100
  std::string security; // "None", "WEP", "WPA2-PSK", "WPA3-SAE", etc.
  bool secured{};
  bool connected{};
  bool saved{};
};

struct WifiState {
  bool supported{};
  bool radio_enabled{};
  std::string interface_name;
  std::string current_ssid;
  int signal_percent{-1};
  std::string status_message;
};

[[nodiscard]] NetworkStatus query_network_status();
[[nodiscard]] ConnectionTestResult run_internet_connection_test(
    std::function<void(const ConnectionTestResult&)> progress = {});

[[nodiscard]] WifiState query_wifi_state();
[[nodiscard]] std::vector<WifiNetwork> scan_wifi_networks(std::string* error_out = nullptr);
[[nodiscard]] SystemControlResult connect_wifi_network(
    std::string_view ssid, std::string_view passphrase, std::string_view security = "WPA2-PSK");
[[nodiscard]] SystemControlResult forget_wifi_network(std::string_view ssid);
[[nodiscard]] SystemControlResult set_wifi_radio(bool enabled);

// ---------------------------------------------------------------------------
// Bluetooth Devices
// ---------------------------------------------------------------------------

struct BluetoothDevice {
  std::string address;
  std::string name;
  std::string category; // "Audio", "Controller", "Keyboard", "Mouse", "Device"
  bool paired{};
  bool connected{};
  int battery_percent{-1}; // 0..100 if exposed, else -1
};

struct BluetoothState {
  bool supported{};
  bool radio_enabled{};
  std::string adapter_name;
  std::string status_message;
};

[[nodiscard]] BluetoothState query_bluetooth_state();
[[nodiscard]] std::vector<BluetoothDevice> list_bluetooth_devices(std::string* error_out = nullptr);
[[nodiscard]] std::vector<BluetoothDevice> scan_bluetooth_devices(std::string* error_out = nullptr);
[[nodiscard]] SystemControlResult connect_bluetooth_device(std::string_view address);
[[nodiscard]] SystemControlResult disconnect_bluetooth_device(std::string_view address);
[[nodiscard]] SystemControlResult unpair_bluetooth_device(std::string_view address);

// ---------------------------------------------------------------------------
// Audio Output / Input, Master Volume & Live Input Level Meter
// ---------------------------------------------------------------------------

struct AudioEndpoint {
  std::string id;
  std::string name;
  bool is_default{};
  bool is_bluetooth{};
};

struct SystemAudioState {
  bool supported{};
  float master_volume{1.0F}; // 0.0..1.0
  bool muted{};
  float mic_volume{0.75F};  // 0.0..1.0
  std::string default_output_id;
  std::string default_output_name{"System Default"};
  std::string default_input_id;
  std::string default_input_name{"Do Not Use"};
  std::vector<AudioEndpoint> outputs;
  std::vector<AudioEndpoint> inputs;
  std::string status_message;
};

[[nodiscard]] SystemAudioState query_system_audio();
[[nodiscard]] SystemControlResult set_system_master_volume(float volume01);
[[nodiscard]] SystemControlResult set_system_master_mute(bool muted);
[[nodiscard]] SystemControlResult set_system_mic_volume(float volume01);
[[nodiscard]] SystemControlResult set_system_audio_output(std::string_view endpoint_id_or_name);
[[nodiscard]] SystemControlResult set_system_audio_input(std::string_view endpoint_id_or_name);
// Returns live input peak level in [0.0, 1.0] for Audio Device Settings VU meter.
[[nodiscard]] float sample_audio_input_peak();

// ---------------------------------------------------------------------------
// Native Display Brightness
// ---------------------------------------------------------------------------

struct DisplayBrightnessState {
  bool supported{};
  float level{1.0F}; // 0.0..1.0
  std::string backend;
  std::string status_message;
};

[[nodiscard]] DisplayBrightnessState query_display_brightness();
[[nodiscard]] SystemControlResult set_display_brightness(float level01);

// ---------------------------------------------------------------------------
// Pure parsing helpers (unit-tested on all platforms)
// ---------------------------------------------------------------------------

[[nodiscard]] SystemPowerStatus parse_linux_power_supply(
    std::string_view capacity_text, std::string_view status_text,
    std::string_view source_name = {});
[[nodiscard]] std::string format_mac_bytes(const std::uint8_t* bytes, std::size_t length);
[[nodiscard]] std::string format_bandwidth_mbps(double mbps);
[[nodiscard]] int rssi_to_signal_percent(int rssi_dbm) noexcept;

} // namespace openxmb::integrations
