#include "openxmb/integrations/system_controls.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>

int main() {
  using namespace openxmb::integrations;

  // Linux sysfs power supply parsing
  {
    const auto p = parse_linux_power_supply("82\n", "Discharging\n", "axp2202-battery");
    assert(p.has_battery);
    assert(p.percent == 82);
    assert(!p.charging);
    assert(!p.on_ac_power);
    assert(p.source_name == "axp2202-battery");
  }
  {
    const auto p = parse_linux_power_supply("64", "Charging", "BAT0");
    assert(p.has_battery);
    assert(p.percent == 64);
    assert(p.charging);
    assert(p.on_ac_power);
  }
  {
    const auto p = parse_linux_power_supply("105", "Full", "BAT0");
    assert(p.has_battery);
    assert(p.percent == 100);
    assert(!p.charging);
    assert(p.on_ac_power);
  }

  // MAC formatting
  {
    const std::uint8_t mac[6]{0x00, 0x1A, 0x2B, 0x3C, 0x4D, 0xFF};
    assert(format_mac_bytes(mac, 6) == "00:1A:2B:3C:4D:FF");
    assert(format_mac_bytes(nullptr, 0) == "-");
  }

  // Bandwidth formatting
  {
    assert(format_bandwidth_mbps(-1.0) == "-");
    assert(format_bandwidth_mbps(0.5) == "500.0 kbps");
    assert(format_bandwidth_mbps(125.45) == "125.5 Mbps");
  }

  // RSSI mapping
  {
    assert(rssi_to_signal_percent(-40) == 100);
    assert(rssi_to_signal_percent(-50) == 100);
    assert(rssi_to_signal_percent(-75) == 50);
    assert(rssi_to_signal_percent(-100) == 0);
    assert(rssi_to_signal_percent(-120) == 0);
  }

  // Live non-mutating smoke queries (must never throw or crash on any host)
  const auto power = query_system_power();
  assert(power.percent >= -1 && power.percent <= 100);
  const auto net = query_network_status();
  assert(!net.connection_method.empty());
  const auto wifi = query_wifi_state();
  (void)wifi;
  const auto bt = query_bluetooth_state();
  (void)bt;
  const auto audio = query_system_audio();
  assert(audio.master_volume >= 0.0F && audio.master_volume <= 1.0F);
  const auto bright = query_display_brightness();
  assert(bright.level >= 0.0F && bright.level <= 1.0F);

  std::cout << "openxmb_system_controls_tests: PASS\n";
  return 0;
}
