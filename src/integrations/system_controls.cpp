#include "openxmb/integrations/system_controls.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <wlanapi.h>
#include <bluetoothapis.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <winhttp.h>
#include <powrprof.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netpacket/packet.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace openxmb::integrations {
namespace {

std::string trim_copy(std::string_view sv) {
  std::size_t b = 0;
  while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
  std::size_t e = sv.size();
  while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
  return std::string(sv.substr(b, e - b));
}

std::string lower_copy(std::string_view sv) {
  std::string out(sv);
  for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return out;
}

#ifdef _WIN32
std::string narrow_utf8(const wchar_t* wide) {
  if (!wide || !*wide) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return {};
  std::string out(static_cast<std::size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), n, nullptr, nullptr);
  return out;
}

std::wstring widen_utf8(std::string_view utf8) {
  if (utf8.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) return {};
  std::wstring out(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
  return out;
}

std::string escape_xml(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}

std::string to_hex_utf8(std::string_view text) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(text.size() * 2);
  for (unsigned char b : text) {
    out.push_back(hex[b >> 4]);
    out.push_back(hex[b & 0x0F]);
  }
  return out;
}

struct ComScope {
  bool should_uninit{};
  ComScope() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    should_uninit = SUCCEEDED(hr);
  }
  ~ComScope() {
    if (should_uninit) CoUninitialize();
  }
};

struct WinSockScope {
  bool ok{};
  WinSockScope() {
    WSADATA data{};
    ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }
  ~WinSockScope() {
    if (ok) WSACleanup();
  }
};

std::string format_ipv4_sockaddr(const SOCKADDR* sa) {
  if (!sa || sa->sa_family != AF_INET) return {};
  char buf[INET_ADDRSTRLEN]{};
  const auto* sin = reinterpret_cast<const SOCKADDR_IN*>(sa);
  if (InetNtopA(AF_INET, &sin->sin_addr, buf, sizeof(buf))) return buf;
  return {};
}

std::string prefix_to_netmask_v4(unsigned prefix_len) {
  if (prefix_len > 32U) return "-";
  const std::uint32_t mask = prefix_len == 0U ? 0U : (~0U << (32U - prefix_len));
  return std::to_string((mask >> 24) & 0xFFU) + "." +
         std::to_string((mask >> 16) & 0xFFU) + "." +
         std::to_string((mask >> 8) & 0xFFU) + "." +
         std::to_string(mask & 0xFFU);
}

std::string format_link_speed(std::uint64_t bps) {
  if (bps == 0 || bps == static_cast<std::uint64_t>(-1)) return "Auto-Detect";
  if (bps >= 1000000000ULL) {
    const double gbps = static_cast<double>(bps) / 1000000000.0;
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(gbps >= 10.0 ? 0 : 1) << gbps << " Gbps";
    return oss.str();
  }
  const double mbps = static_cast<double>(bps) / 1000000.0;
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(0) << mbps << " Mbps";
  return oss.str();
}

std::string bluetooth_class_category(ULONG cod) {
  const unsigned major = (cod >> 8) & 0x1FU;
  const unsigned minor = (cod >> 2) & 0x3FU;
  if (major == 0x04U) return "Audio";
  if (major == 0x05U) {
    if ((minor & 0x03U) == 0x01U || (minor & 0x03U) == 0x02U) return "Controller";
    if ((minor & 0x10U) != 0U) return "Keyboard";
    if ((minor & 0x20U) != 0U) return "Mouse";
    return "Controller";
  }
  if (major == 0x02U) return "Phone";
  if (major == 0x01U) return "Computer";
  return "Device";
}

std::string format_bt_address(const BLUETOOTH_ADDRESS_STRUCT& addr) {
  char buf[32]{};
  std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                addr.rgBytes[5], addr.rgBytes[4], addr.rgBytes[3],
                addr.rgBytes[2], addr.rgBytes[1], addr.rgBytes[0]);
  return buf;
}

bool parse_bt_address(std::string_view text, BLUETOOTH_ADDRESS_STRUCT& out) {
  if (text.size() != 17) return false;
  auto hex_val = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
  };
  out.ullLong = 0;
  for (int i = 0; i < 6; ++i) {
    if (i > 0 && text[static_cast<std::size_t>(i * 3 - 1)] != ':') return false;
    const int hi = hex_val(text[static_cast<std::size_t>(i * 3)]);
    const int lo = hex_val(text[static_cast<std::size_t>(i * 3 + 1)]);
    if (hi < 0 || lo < 0) return false;
    out.rgBytes[5 - i] = static_cast<BYTE>((hi << 4) | lo);
  }
  return true;
}

#else

std::string read_small_file(const std::filesystem::path& path) {
  std::ifstream in(path);
  if (!in) return {};
  std::string line;
  std::getline(in, line);
  return trim_copy(line);
}

std::string run_shell_capture(const std::string& cmd, int* exit_code = nullptr) {
  std::string out;
  FILE* pipe = popen(cmd.c_str(), "r");
  if (!pipe) {
    if (exit_code) *exit_code = -1;
    return {};
  }
  std::array<char, 512> buf{};
  while (std::fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
    out += buf.data();
    if (out.size() > 256U * 1024U) break;
  }
  const int rc = pclose(pipe);
  if (exit_code) *exit_code = rc;
  return out;
}

std::string shell_quote(std::string_view s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\'') out += "'\\''";
    else out.push_back(c);
  }
  out.push_back('\'');
  return out;
}

bool command_exists(std::string_view name) {
  int rc = -1;
  static_cast<void>(run_shell_capture("command -v " + std::string(name) + " >/dev/null 2>&1", &rc));
  return rc == 0;
}

#endif

} // namespace

// ---------------------------------------------------------------------------
// Pure parsing helpers
// ---------------------------------------------------------------------------

SystemPowerStatus parse_linux_power_supply(
    std::string_view capacity_text, std::string_view status_text, std::string_view source_name) {
  SystemPowerStatus result;
  result.source_name = std::string(source_name);
  const std::string cap = trim_copy(capacity_text);
  const std::string st = lower_copy(trim_copy(status_text));
  if (!cap.empty()) {
    char* end = nullptr;
    const long val = std::strtol(cap.c_str(), &end, 10);
    if (end != cap.c_str()) {
      result.has_battery = true;
      result.percent = std::clamp(static_cast<int>(val), 0, 100);
    }
  }
  if (st == "charging") {
    result.has_battery = true;
    result.charging = true;
    result.on_ac_power = true;
  } else if (st == "full" || st == "not charging") {
    result.has_battery = true;
    result.charging = false;
    result.on_ac_power = true;
  } else if (st == "discharging") {
    result.has_battery = true;
    result.charging = false;
    result.on_ac_power = false;
  }
  return result;
}

std::string format_mac_bytes(const std::uint8_t* bytes, std::size_t length) {
  if (!bytes || length == 0) return "-";
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(length * 3);
  for (std::size_t i = 0; i < length; ++i) {
    if (i > 0) out.push_back(':');
    out.push_back(hex[bytes[i] >> 4]);
    out.push_back(hex[bytes[i] & 0x0F]);
  }
  return out;
}

std::string format_bandwidth_mbps(double mbps) {
  if (!std::isfinite(mbps) || mbps < 0.0) return "-";
  std::ostringstream oss;
  if (mbps < 1.0) {
    oss << std::fixed << std::setprecision(1) << (mbps * 1000.0) << " kbps";
  } else {
    oss << std::fixed << std::setprecision(1) << mbps << " Mbps";
  }
  return oss.str();
}

int rssi_to_signal_percent(int rssi_dbm) noexcept {
  if (rssi_dbm >= -50) return 100;
  if (rssi_dbm <= -100) return 0;
  return (rssi_dbm + 100) * 2;
}

// ---------------------------------------------------------------------------
// Power / Battery
// ---------------------------------------------------------------------------

SystemPowerStatus query_system_power() {
  SystemPowerStatus status;
#ifdef _WIN32
  SYSTEM_POWER_STATUS sps{};
  if (GetSystemPowerStatus(&sps)) {
    status.on_ac_power = (sps.ACLineStatus == 1);
    const bool no_batt = (sps.BatteryFlag & 128) != 0 || sps.BatteryFlag == 255;
    if (!no_batt && sps.BatteryLifePercent <= 100) {
      status.has_battery = true;
      status.percent = static_cast<int>(sps.BatteryLifePercent);
      status.charging = (sps.BatteryFlag & 8) != 0 || (status.on_ac_power && status.percent < 100);
      if (sps.BatteryLifeTime != static_cast<DWORD>(-1)) {
        status.remaining_seconds = static_cast<int>(sps.BatteryLifeTime);
      }
      status.source_name = "Windows";
    }
  }
#elif defined(__APPLE__)
  CFTypeRef info = IOPSCopyPowerSourcesInfo();
  if (info) {
    CFArrayRef list = IOPSCopyPowerSourcesList(info);
    if (list) {
      const CFIndex count = CFArrayGetCount(list);
      for (CFIndex i = 0; i < count; ++i) {
        CFDictionaryRef desc = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(list, i));
        if (!desc) continue;
        int cur = 0, max_cap = 100;
        if (CFNumberRef n = static_cast<CFNumberRef>(CFDictionaryGetValue(desc, CFSTR(kIOPSCurrentCapacityKey)))) {
          CFNumberGetValue(n, kCFNumberIntType, &cur);
          status.has_battery = true;
        }
        if (CFNumberRef m = static_cast<CFNumberRef>(CFDictionaryGetValue(desc, CFSTR(kIOPSMaxCapacityKey)))) {
          CFNumberGetValue(m, kCFNumberIntType, &max_cap);
        }
        if (status.has_battery && max_cap > 0) {
          status.percent = std::clamp((cur * 100) / max_cap, 0, 100);
          if (CFBooleanRef chg = static_cast<CFBooleanRef>(CFDictionaryGetValue(desc, CFSTR(kIOPSIsChargingKey)))) {
            status.charging = CFBooleanGetValue(chg);
          }
          if (CFStringRef ps = static_cast<CFStringRef>(CFDictionaryGetValue(desc, CFSTR(kIOPSPowerSourceStateKey)))) {
            status.on_ac_power = CFStringCompare(ps, CFSTR(kIOPSACPowerValue), 0) == kCFCompareEqualTo;
          }
          status.source_name = "IOKit";
          break;
        }
      }
      CFRelease(list);
    }
    CFRelease(info);
  }
#else
  std::error_code ec;
  const std::filesystem::path root("/sys/class/power_supply");
  if (std::filesystem::is_directory(root, ec) && !ec) {
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
      if (ec) break;
      const auto type = lower_copy(read_small_file(entry.path() / "type"));
      if (type != "battery") continue;
      const auto cap = read_small_file(entry.path() / "capacity");
      const auto st = read_small_file(entry.path() / "status");
      auto parsed = parse_linux_power_supply(cap, st, entry.path().filename().string());
      if (parsed.has_battery) {
        status = std::move(parsed);
        break;
      }
    }
  }
#endif
  return status;
}

bool power_action_supported(PowerAction action) noexcept {
  (void)action;
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
  return true;
#else
  return false;
#endif
}

SystemControlResult request_power_action(PowerAction action) {
#ifdef _WIN32
  if (action == PowerAction::suspend) {
    HMODULE mod = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!mod) return {false, true, "Suspend is unavailable on this system."};
    using SetSuspendFn = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);
    auto fn = reinterpret_cast<SetSuspendFn>(GetProcAddress(mod, "SetSuspendState"));
    const bool ok = fn && fn(FALSE, FALSE, FALSE) != FALSE;
    FreeLibrary(mod);
    return {ok, !ok, ok ? "Suspending system..." : "Could not enter sleep mode."};
  }
  HANDLE token{};
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
    TOKEN_PRIVILEGES tp{};
    if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &tp.Privileges[0].Luid)) {
      tp.PrivilegeCount = 1;
      tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
      AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
    }
    CloseHandle(token);
  }
  const UINT flags = (action == PowerAction::reboot ? EWX_REBOOT : EWX_SHUTDOWN | EWX_POWEROFF);
  if (ExitWindowsEx(flags, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED) != FALSE) {
    return {true, false, action == PowerAction::reboot ? "Restarting system..." : "Turning off system..."};
  }
  return {false, false, "The operating system declined the power request."};
#elif defined(__APPLE__)
  if (action == PowerAction::suspend) {
    int rc = -1;
    static_cast<void>(run_shell_capture("pmset sleepnow 2>/dev/null", &rc));
    return {rc == 0, rc != 0, rc == 0 ? "Suspending system..." : "Suspend is unavailable."};
  }
  return {false, true, "System shutdown requires macOS privileges."};
#else
  if (action == PowerAction::suspend) {
    std::ofstream state("/sys/power/state");
    if (state) {
      state << "mem";
      state.flush();
      if (state) return {true, false, "Suspending system..."};
    }
    int rc = -1;
    if (command_exists("systemctl")) {
      static_cast<void>(run_shell_capture("systemctl suspend 2>/dev/null", &rc));
      if (rc == 0) return {true, false, "Suspending system..."};
    }
    return {false, true, "Suspend is unavailable without power permissions."};
  }
  const char* cmd = (action == PowerAction::reboot)
      ? "(systemctl reboot || reboot) >/dev/null 2>&1"
      : "(systemctl poweroff || poweroff) >/dev/null 2>&1";
  int rc = -1;
  static_cast<void>(run_shell_capture(cmd, &rc));
  if (rc == 0) return {true, false, action == PowerAction::reboot ? "Restarting..." : "Turning off system..."};
  return {false, false, "System power control requires privileges."};
#endif
}

// ---------------------------------------------------------------------------
// Network Status & Connection Test
// ---------------------------------------------------------------------------

NetworkStatus query_network_status() {
  NetworkStatus st;
#ifdef _WIN32
  WinSockScope ws;
  ULONG buf_len = 32768;
  std::vector<BYTE> buffer(buf_len);
  const ULONG flags = GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_INCLUDE_GATEWAYS;
  ULONG res = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                   reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &buf_len);
  if (res == ERROR_BUFFER_OVERFLOW && buf_len < 4U * 1024U * 1024U) {
    buffer.resize(buf_len);
    res = GetAdaptersAddresses(AF_INET, flags, nullptr,
                               reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &buf_len);
  }
  if (res == NO_ERROR) {
    const IP_ADAPTER_ADDRESSES* best = nullptr;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a != nullptr; a = a->Next) {
      if (a->OperStatus != IfOperStatusUp) continue;
      if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
      if (!a->FirstUnicastAddress) continue;
      const bool has_gw = a->FirstGatewayAddress != nullptr;
      if (!best || (has_gw && best->FirstGatewayAddress == nullptr)) {
        best = a;
        if (has_gw && (a->IfType == IF_TYPE_ETHERNET_CSMACD || a->IfType == IF_TYPE_IEEE80211)) break;
      }
    }
    if (best) {
      st.connected = true;
      st.is_wireless = (best->IfType == IF_TYPE_IEEE80211);
      st.connection_method = st.is_wireless ? "Wireless" : "Wired Connection";
      st.interface_name = narrow_utf8(best->FriendlyName);
      st.speed_duplex = format_link_speed(best->TransmitLinkSpeed);
      st.address_mode = (best->Flags & IP_ADAPTER_DHCP_ENABLED) ? "Automatic" : "Manual";
      if (best->FirstUnicastAddress) {
        st.ip_address = format_ipv4_sockaddr(best->FirstUnicastAddress->Address.lpSockaddr);
        st.subnet_mask = prefix_to_netmask_v4(best->FirstUnicastAddress->OnLinkPrefixLength);
      }
      if (best->FirstGatewayAddress) {
        st.default_router = format_ipv4_sockaddr(best->FirstGatewayAddress->Address.lpSockaddr);
      }
      int dns_idx = 0;
      for (auto* dns = best->FirstDnsServerAddress; dns != nullptr && dns_idx < 2; dns = dns->Next) {
        const auto addr = format_ipv4_sockaddr(dns->Address.lpSockaddr);
        if (addr.empty()) continue;
        if (dns_idx == 0) st.primary_dns = addr;
        else st.secondary_dns = addr;
        ++dns_idx;
      }
      if (best->PhysicalAddressLength > 0) {
        st.mac_address = format_mac_bytes(best->PhysicalAddress, best->PhysicalAddressLength);
      }
      if (best->Mtu > 0 && best->Mtu < 65536) {
        st.mtu = std::to_string(best->Mtu);
      }
    } else {
      st.connection_method = "Not Connected";
    }
  }
  if (st.is_wireless) {
    const auto wifi = query_wifi_state();
    if (!wifi.current_ssid.empty()) {
      st.ssid = wifi.current_ssid;
      st.signal_percent = wifi.signal_percent;
    }
  }
#else
  struct ifaddrs* ifaddr = nullptr;
  if (getifaddrs(&ifaddr) == 0 && ifaddr) {
    for (struct ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
      if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
      if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) continue;
      char ip_buf[INET_ADDRSTRLEN]{};
      const auto* sin = reinterpret_cast<const sockaddr_in*>(ifa->ifa_addr);
      if (!inet_ntop(AF_INET, &sin->sin_addr, ip_buf, sizeof(ip_buf))) continue;
      st.connected = true;
      st.interface_name = ifa->ifa_name ? ifa->ifa_name : "";
      st.ip_address = ip_buf;
      if (ifa->ifa_netmask && ifa->ifa_netmask->sa_family == AF_INET) {
        char nm_buf[INET_ADDRSTRLEN]{};
        const auto* nsin = reinterpret_cast<const sockaddr_in*>(ifa->ifa_netmask);
        if (inet_ntop(AF_INET, &nsin->sin_addr, nm_buf, sizeof(nm_buf))) st.subnet_mask = nm_buf;
      }
#ifdef __linux__
      const std::filesystem::path net_dir = std::filesystem::path("/sys/class/net") / st.interface_name;
      std::error_code ec;
      st.is_wireless = std::filesystem::exists(net_dir / "wireless", ec) ||
                       st.interface_name.starts_with("wl");
      const auto mac = read_small_file(net_dir / "address");
      if (!mac.empty()) {
        st.mac_address = mac;
        for (char& ch : st.mac_address) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      }
      const auto mtu_txt = read_small_file(net_dir / "mtu");
      if (!mtu_txt.empty()) st.mtu = mtu_txt;
      const auto spd_txt = read_small_file(net_dir / "speed");
      if (!spd_txt.empty() && spd_txt[0] != '-') st.speed_duplex = spd_txt + " Mbps";
#else
      st.is_wireless = st.interface_name.starts_with("en");
#endif
      st.connection_method = st.is_wireless ? "Wireless" : "Wired Connection";
      break;
    }
    freeifaddrs(ifaddr);
  } else {
    st.connection_method = "Not Connected";
  }
#ifdef __linux__
  // Default gateway from /proc/net/route
  if (std::ifstream route("/proc/net/route"); route) {
    std::string line;
    std::getline(route, line); // header
    while (std::getline(route, line)) {
      std::istringstream iss(line);
      std::string iface, dest_hex, gw_hex;
      if (iss >> iface >> dest_hex >> gw_hex && dest_hex == "00000000") {
        const unsigned long gw = std::strtoul(gw_hex.c_str(), nullptr, 16);
        in_addr addr{};
        addr.s_addr = static_cast<in_addr_t>(gw);
        char gw_buf[INET_ADDRSTRLEN]{};
        if (inet_ntop(AF_INET, &addr, gw_buf, sizeof(gw_buf))) {
          st.default_router = gw_buf;
          break;
        }
      }
    }
  }
  // DNS servers from /etc/resolv.conf
  if (std::ifstream resolv("/etc/resolv.conf"); resolv) {
    std::string line;
    int idx = 0;
    while (std::getline(resolv, line) && idx < 2) {
      std::istringstream iss(line);
      std::string kw, ip;
      if (iss >> kw >> ip && kw == "nameserver") {
        if (idx == 0) st.primary_dns = ip;
        else st.secondary_dns = ip;
        ++idx;
      }
    }
  }
#endif
  if (!st.connected) st.connection_method = "Not Connected";
  if (st.is_wireless) {
    const auto wifi = query_wifi_state();
    if (!wifi.current_ssid.empty()) {
      st.ssid = wifi.current_ssid;
      st.signal_percent = wifi.signal_percent;
    }
  }
#endif
  return st;
}

ConnectionTestResult run_internet_connection_test(
    std::function<void(const ConnectionTestResult&)> progress) {
  ConnectionTestResult res;
  const auto push_progress = [&] {
    if (progress) progress(res);
  };

  // Step 1: Local IP & Interface
  const auto net = query_network_status();
  res.ip_obtained = net.connected && !net.ip_address.empty() && net.ip_address != "-";
  res.ip_address = net.ip_address;
  res.interface_name = net.interface_name;
  res.connection_method = net.connection_method;
  res.rows = {
      {"Obtain IP Address", res.ip_obtained ? ("Succeeded (" + res.ip_address + ")") : "Failed", res.ip_obtained},
      {"DNS Resolution", "Checking...", false},
      {"Internet Connection", "Checking...", false},
      {"Response Latency", "-", false},
      {"Connection Speed (Download)", "-", false},
  };
  push_progress();

  if (!res.ip_obtained) {
    res.rows[1] = {"DNS Resolution", "Failed", false};
    res.rows[2] = {"Internet Connection", "Failed", false};
    res.error_detail = "No active network interface with an IP address was found.";
    push_progress();
    return res;
  }

  // Step 2: DNS resolution
#ifdef _WIN32
  WinSockScope ws;
#endif
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* ai = nullptr;
  const int dns_rc = getaddrinfo("connectivitycheck.gstatic.com", "443", &hints, &ai);
  if (ai) freeaddrinfo(ai);
  res.dns_resolved = (dns_rc == 0);
  res.rows[1] = {"DNS Resolution", res.dns_resolved ? "Succeeded" : "Failed", res.dns_resolved};
  push_progress();

  // Step 3 & 4: HTTPS reachability + latency + short download throughput sample
#ifdef _WIN32
  const auto t0 = std::chrono::steady_clock::now();
  HINTERNET session = WinHttpOpen(L"OpenXMB/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (session) {
    WinHttpSetTimeouts(session, 4000, 4000, 4000, 5000);
    auto try_winhttp = [&](const wchar_t* host, INTERNET_PORT port, const wchar_t* path, bool tls) -> bool {
      HINTERNET conn = WinHttpConnect(session, host, port, 0);
      if (!conn) return false;
      HINTERNET req = WinHttpOpenRequest(conn, L"GET", path, nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         tls ? WINHTTP_FLAG_SECURE : 0);
      bool ok = false;
      if (req) {
        if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
          DWORD status_code = 0;
          DWORD sz = sizeof(status_code);
          WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz, WINHTTP_NO_HEADER_INDEX);
          const auto t1 = std::chrono::steady_clock::now();
          res.latency_ms = std::max(1, static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()));
          ok = (status_code >= 200 && status_code < 400);
        } else {
          res.error_detail = "HTTP request failed (error " + std::to_string(GetLastError()) + ").";
        }
        WinHttpCloseHandle(req);
      }
      WinHttpCloseHandle(conn);
      return ok;
    };
    res.internet_connected = try_winhttp(L"connectivitycheck.gstatic.com", INTERNET_DEFAULT_HTTPS_PORT, L"/generate_204", true);
    if (!res.internet_connected) {
      res.error_detail.clear();
      res.internet_connected = try_winhttp(L"www.msftconnecttest.com", INTERNET_DEFAULT_HTTP_PORT, L"/connecttest.txt", false);
    }

    res.rows[2] = {"Internet Connection", res.internet_connected ? "Succeeded" : "Failed", res.internet_connected};
    res.rows[3] = {"Response Latency", res.latency_ms >= 0 ? (std::to_string(res.latency_ms) + " ms") : "-", res.latency_ms >= 0};
    push_progress();

    // Multi-stream sustained download throughput measurement:
    // excludes DNS/TCP/TLS/TTFB by starting the clock on the first received body
    // chunk, warms up for 350 ms so TCP slow-start exits, then samples 2.5 s of
    // sustained throughput across 4 parallel keep-alive streams (accurate past 1 Gbps).
    if (res.internet_connected) {
      auto sample_download = [&](const wchar_t* host, INTERNET_PORT port, const wchar_t* path, bool tls) -> bool {
        constexpr int kStreams = 4;
        constexpr double kWarmupSec = 0.35;
        constexpr double kMeasureSec = 2.50;
        constexpr double kTotalTransferSec = kWarmupSec + kMeasureSec;
        constexpr auto kHardTimeout = std::chrono::milliseconds(6000);

        std::atomic<bool> stop{false};
        std::atomic<bool> started{false};
        std::atomic<std::uint64_t> warmup_bytes{0};
        std::atomic<std::uint64_t> steady_bytes{0};
        std::atomic<std::int64_t> last_byte_us{0};
        std::mutex clock_mu;
        auto t_launch = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point t_first{};

        auto worker = [&]() {
          HINTERNET dl_conn = WinHttpConnect(session, host, port, 0);
          if (!dl_conn) return;
          std::vector<char> chunk(131072);
          while (!stop.load(std::memory_order_acquire)) {
            HINTERNET dl_req = WinHttpOpenRequest(dl_conn, L"GET", path, nullptr,
                                                  WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  tls ? WINHTTP_FLAG_SECURE : 0);
            if (!dl_req) break;
            if (WinHttpSendRequest(dl_req, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(dl_req, nullptr)) {
              DWORD status_code = 0;
              DWORD sz = sizeof(status_code);
              WinHttpQueryHeaders(dl_req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                  WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz, WINHTTP_NO_HEADER_INDEX);
              if (status_code < 200 || status_code >= 300) {
                WinHttpCloseHandle(dl_req);
                break;
              }
              while (!stop.load(std::memory_order_acquire)) {
                DWORD read_now = 0;
                if (!WinHttpReadData(dl_req, chunk.data(), static_cast<DWORD>(chunk.size()), &read_now) || read_now == 0) {
                  break;
                }
                const auto now = std::chrono::steady_clock::now();
                std::chrono::steady_clock::time_point first_copy;
                if (!started.load(std::memory_order_acquire)) {
                  std::lock_guard<std::mutex> lk(clock_mu);
                  if (!started.load(std::memory_order_relaxed)) {
                    t_first = now;
                    started.store(true, std::memory_order_release);
                  }
                  first_copy = t_first;
                } else {
                  first_copy = t_first;
                }
                const double elapsed = std::chrono::duration<double>(now - first_copy).count();
                const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(now - first_copy).count();
                auto prev_us = last_byte_us.load(std::memory_order_relaxed);
                while (elapsed_us > prev_us && !last_byte_us.compare_exchange_weak(prev_us, elapsed_us, std::memory_order_relaxed)) {}

                if (elapsed < kWarmupSec) {
                  warmup_bytes.fetch_add(read_now, std::memory_order_relaxed);
                } else if (elapsed <= kTotalTransferSec) {
                  steady_bytes.fetch_add(read_now, std::memory_order_relaxed);
                } else {
                  stop.store(true, std::memory_order_release);
                  break;
                }
              }
            } else {
              WinHttpCloseHandle(dl_req);
              break;
            }
            WinHttpCloseHandle(dl_req);
          }
          WinHttpCloseHandle(dl_conn);
        };

        std::vector<std::thread> threads;
        threads.reserve(kStreams);
        for (int i = 0; i < kStreams; ++i) threads.emplace_back(worker);

        while (!stop.load(std::memory_order_acquire)) {
          std::this_thread::sleep_for(std::chrono::milliseconds(120));
          const auto now = std::chrono::steady_clock::now();
          if (now - t_launch >= kHardTimeout) {
            stop.store(true, std::memory_order_release);
            break;
          }
          if (started.load(std::memory_order_acquire)) {
            const double elapsed = std::chrono::duration<double>(now - t_first).count();
            const std::uint64_t sb = steady_bytes.load(std::memory_order_relaxed);
            if (elapsed > kWarmupSec + 0.15 && sb > 0) {
              const double live_mbps = (static_cast<double>(sb) * 8.0) / ((elapsed - kWarmupSec) * 1000000.0);
              res.rows[4] = {"Connection Speed (Download)", format_bandwidth_mbps(live_mbps), true};
              push_progress();
            }
            if (elapsed >= kTotalTransferSec) {
              stop.store(true, std::memory_order_release);
              break;
            }
          }
        }
        for (auto& th : threads) {
          if (th.joinable()) th.join();
        }

        if (!started.load(std::memory_order_acquire)) return false;
        const double total_sec = static_cast<double>(last_byte_us.load(std::memory_order_relaxed)) / 1000000.0;
        const std::uint64_t sb = steady_bytes.load(std::memory_order_relaxed);
        const std::uint64_t wb = warmup_bytes.load(std::memory_order_relaxed);
        const double steady_sec = std::min(kMeasureSec, std::max(0.0, total_sec - kWarmupSec));
        if (sb >= 32768 && steady_sec >= 0.25) {
          res.download_mbps = (static_cast<double>(sb) * 8.0) / (steady_sec * 1000000.0);
          return true;
        }
        if (wb + sb >= 8192 && total_sec > 0.01) {
          res.download_mbps = (static_cast<double>(wb + sb) * 8.0) / (total_sec * 1000000.0);
          return true;
        }
        return false;
      };
      if (!sample_download(L"speed.cloudflare.com", INTERNET_DEFAULT_HTTPS_PORT, L"/__down?bytes=25000000", true)) {
        static_cast<void>(sample_download(L"speed.cloudflare.com", INTERNET_DEFAULT_HTTP_PORT, L"/__down?bytes=25000000", false));
      }
    }
    WinHttpCloseHandle(session);
  }
#else
  // Portable HTTPS check + bandwidth sample via curl (if installed) or TCP connect latency fallback.
  const auto t0 = std::chrono::steady_clock::now();
  if (command_exists("curl")) {
    int rc = -1;
    const auto out = run_shell_capture(
        "curl -sS -o /dev/null --max-time 5 -w '%{http_code} %{time_starttransfer}' https://connectivitycheck.gstatic.com/generate_204 2>/dev/null",
        &rc);
    if (rc == 0) {
      int code = 0;
      double ttfb = 0.0;
      if (std::sscanf(out.c_str(), "%d %lf", &code, &ttfb) >= 1 && code >= 200 && code < 400) {
        res.internet_connected = true;
        res.latency_ms = std::max(1, static_cast<int>(std::lround(ttfb * 1000.0)));
      }
    }
    res.rows[2] = {"Internet Connection", res.internet_connected ? "Succeeded" : "Failed", res.internet_connected};
    res.rows[3] = {"Response Latency", res.latency_ms >= 0 ? (std::to_string(res.latency_ms) + " ms") : "-", res.latency_ms >= 0};
    push_progress();

    if (res.internet_connected) {
      // 4 parallel curl streams capped at 3.2s each; exclude DNS/TCP/TLS/TTFB via
      // (time_total - time_starttransfer) so gigabit links measure accurately.
      constexpr int kStreams = 4;
      std::array<double, kStreams> stream_bps{};
      std::vector<std::thread> threads;
      threads.reserve(kStreams);
      for (int i = 0; i < kStreams; ++i) {
        threads.emplace_back([&, i]() {
          int drc = -1;
          const auto dl_out = run_shell_capture(
              "curl -sS -o /dev/null --connect-timeout 3 --max-time 3.2 "
              "-w '%{size_download} %{time_starttransfer} %{time_total}' "
              "'https://speed.cloudflare.com/__down?bytes=25000000' 2>/dev/null",
              &drc);
          double sz = 0.0, ttfb = 0.0, total = 0.0;
          if (std::sscanf(dl_out.c_str(), "%lf %lf %lf", &sz, &ttfb, &total) == 3 && sz >= 8192.0) {
            const double xfer = std::max(0.05, total - ttfb);
            if (std::isfinite(sz / xfer)) stream_bps[static_cast<std::size_t>(i)] = sz / xfer;
          }
        });
      }
      for (auto& th : threads) {
        if (th.joinable()) th.join();
      }
      double total_bps = 0.0;
      for (double b : stream_bps) total_bps += b;
      if (std::isfinite(total_bps) && total_bps > 1000.0) {
        res.download_mbps = (total_bps * 8.0) / 1000000.0;
      }
    }
  } else if (res.dns_resolved) {
    addrinfo* target = nullptr;
    if (getaddrinfo("1.1.1.1", "443", &hints, &target) == 0 && target) {
      int fd = socket(target->ai_family, target->ai_socktype, target->ai_protocol);
      if (fd >= 0) {
        timeval tv{4, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, target->ai_addr, target->ai_addrlen) == 0) {
          res.internet_connected = true;
          res.latency_ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now() - t0).count());
        }
        close(fd);
      }
      freeaddrinfo(target);
    }
    res.rows[2] = {"Internet Connection", res.internet_connected ? "Succeeded" : "Failed", res.internet_connected};
    res.rows[3] = {"Response Latency", res.latency_ms >= 0 ? (std::to_string(res.latency_ms) + " ms") : "-", res.latency_ms >= 0};
    push_progress();
  }
#endif

  res.rows[4] = {
      "Connection Speed (Download)",
      res.download_mbps >= 0.0 ? format_bandwidth_mbps(res.download_mbps) : "-",
      res.download_mbps >= 0.0,
  };
  push_progress();
  return res;
}

// ---------------------------------------------------------------------------
// Wi-Fi Controls
// ---------------------------------------------------------------------------

WifiState query_wifi_state() {
  WifiState st;
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) {
    st.status_message = "Wireless LAN service is unavailable on this computer.";
    return st;
  }
  auto pOpen = reinterpret_cast<decltype(&WlanOpenHandle)>(GetProcAddress(mod, "WlanOpenHandle"));
  auto pClose = reinterpret_cast<decltype(&WlanCloseHandle)>(GetProcAddress(mod, "WlanCloseHandle"));
  auto pEnum = reinterpret_cast<decltype(&WlanEnumInterfaces)>(GetProcAddress(mod, "WlanEnumInterfaces"));
  auto pQuery = reinterpret_cast<decltype(&WlanQueryInterface)>(GetProcAddress(mod, "WlanQueryInterface"));
  auto pFree = reinterpret_cast<decltype(&WlanFreeMemory)>(GetProcAddress(mod, "WlanFreeMemory"));
  HANDLE client = nullptr;
  DWORD negotiated = 0;
  if (pOpen && pClose && pEnum && pQuery && pFree && pOpen(2, nullptr, &negotiated, &client) == ERROR_SUCCESS) {
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (pEnum(client, nullptr, &list) == ERROR_SUCCESS && list) {
      if (list->dwNumberOfItems > 0) {
        st.supported = true;
        st.radio_enabled = true;
        const auto& iface = list->InterfaceInfo[0];
        st.interface_name = narrow_utf8(iface.strInterfaceDescription);
        DWORD sz = 0;
        PWLAN_CONNECTION_ATTRIBUTES conn = nullptr;
        WLAN_OPCODE_VALUE_TYPE op{};
        if (pQuery(client, &iface.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &sz,
                   reinterpret_cast<PVOID*>(&conn), &op) == ERROR_SUCCESS && conn) {
          const auto& dot11 = conn->wlanAssociationAttributes.dot11Ssid;
          st.current_ssid.assign(reinterpret_cast<const char*>(dot11.ucSSID), dot11.uSSIDLength);
          st.signal_percent = static_cast<int>(conn->wlanAssociationAttributes.wlanSignalQuality);
          pFree(conn);
        }
      } else {
        st.status_message = "No wireless network adapter was detected.";
      }
      pFree(list);
    }
    pClose(client, nullptr);
  } else {
    st.status_message = "Wireless LAN service is not running.";
  }
  FreeLibrary(mod);
#elif defined(__linux__)
  if (command_exists("nmcli")) {
    st.supported = true;
    int rc = -1;
    const auto radio = lower_copy(trim_copy(run_shell_capture("nmcli radio wifi 2>/dev/null", &rc)));
    st.radio_enabled = (radio == "enabled");
    const auto active = run_shell_capture("nmcli -t -f ACTIVE,SSID,SIGNAL dev wifi 2>/dev/null");
    std::istringstream iss(active);
    std::string line;
    while (std::getline(iss, line)) {
      if (line.starts_with("yes:")) {
        const auto p2 = line.rfind(':');
        if (p2 > 4) {
          st.current_ssid = line.substr(4, p2 - 4);
          st.signal_percent = std::atoi(line.substr(p2 + 1).c_str());
        }
        break;
      }
    }
  } else if (command_exists("wpa_cli")) {
    st.supported = true;
    st.radio_enabled = true;
    const auto out = run_shell_capture("wpa_cli status 2>/dev/null");
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
      if (line.starts_with("ssid=")) st.current_ssid = trim_copy(line.substr(5));
    }
  } else {
    st.status_message = "No supported Wi-Fi manager (NetworkManager or wpa_cli) was found.";
  }
#else
  st.status_message = "Wi-Fi management is unavailable on this platform.";
#endif
  return st;
}

std::vector<WifiNetwork> scan_wifi_networks(std::string* error_out) {
  std::vector<WifiNetwork> networks;
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) {
    if (error_out) *error_out = "Wireless LAN API is unavailable.";
    return networks;
  }
  auto pOpen = reinterpret_cast<decltype(&WlanOpenHandle)>(GetProcAddress(mod, "WlanOpenHandle"));
  auto pClose = reinterpret_cast<decltype(&WlanCloseHandle)>(GetProcAddress(mod, "WlanCloseHandle"));
  auto pEnum = reinterpret_cast<decltype(&WlanEnumInterfaces)>(GetProcAddress(mod, "WlanEnumInterfaces"));
  auto pScan = reinterpret_cast<decltype(&WlanScan)>(GetProcAddress(mod, "WlanScan"));
  auto pList = reinterpret_cast<decltype(&WlanGetAvailableNetworkList)>(GetProcAddress(mod, "WlanGetAvailableNetworkList"));
  auto pFree = reinterpret_cast<decltype(&WlanFreeMemory)>(GetProcAddress(mod, "WlanFreeMemory"));
  HANDLE client = nullptr;
  DWORD negotiated = 0;
  if (pOpen && pClose && pEnum && pList && pFree && pOpen(2, nullptr, &negotiated, &client) == ERROR_SUCCESS) {
    PWLAN_INTERFACE_INFO_LIST ilist = nullptr;
    if (pEnum(client, nullptr, &ilist) == ERROR_SUCCESS && ilist) {
      if (ilist->dwNumberOfItems == 0) {
        if (error_out) *error_out = "No wireless adapter was detected.";
      } else {
        const GUID guid = ilist->InterfaceInfo[0].InterfaceGuid;
        if (pScan) pScan(client, &guid, nullptr, nullptr, nullptr);
        PWLAN_AVAILABLE_NETWORK_LIST nlist = nullptr;
        if (pList(client, &guid, 0, nullptr, &nlist) == ERROR_SUCCESS && nlist) {
          for (DWORD i = 0; i < nlist->dwNumberOfItems; ++i) {
            const auto& n = nlist->Network[i];
            if (n.dot11Ssid.uSSIDLength == 0) continue;
            WifiNetwork w;
            w.ssid.assign(reinterpret_cast<const char*>(n.dot11Ssid.ucSSID), n.dot11Ssid.uSSIDLength);
            w.signal_percent = static_cast<int>(n.wlanSignalQuality);
            w.secured = n.bSecurityEnabled != FALSE;
            w.connected = (n.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
            w.saved = (n.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0;
            if (!w.secured) w.security = "None";
            else if (n.dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_RSNA_PSK) w.security = "WPA2-PSK";
            else if (n.dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_WPA_PSK) w.security = "WPA-PSK";
            else if (n.dot11DefaultCipherAlgorithm == DOT11_CIPHER_ALGO_WEP) w.security = "WEP";
            else w.security = "WPA2/WPA3";
            // Deduplicate by SSID keeping strongest signal
            auto it = std::find_if(networks.begin(), networks.end(), [&](const WifiNetwork& e) { return e.ssid == w.ssid; });
            if (it == networks.end()) {
              networks.push_back(std::move(w));
            } else {
              if (w.signal_percent > it->signal_percent) it->signal_percent = w.signal_percent;
              it->connected = it->connected || w.connected;
              it->saved = it->saved || w.saved;
            }
          }
          pFree(nlist);
        }
      }
      pFree(ilist);
    }
    pClose(client, nullptr);
  } else if (error_out) {
    *error_out = "Wireless LAN service is not running.";
  }
  FreeLibrary(mod);
#elif defined(__linux__)
  if (command_exists("nmcli")) {
    const auto out = run_shell_capture("nmcli -t -f ACTIVE,SSID,SIGNAL,SECURITY dev wifi list --rescan yes 2>/dev/null");
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
      const auto p1 = line.find(':');
      if (p1 == std::string::npos) continue;
      const auto p3 = line.rfind(':');
      if (p3 == std::string::npos || p3 <= p1) continue;
      const auto p2 = line.rfind(':', p3 - 1);
      if (p2 == std::string::npos || p2 <= p1) continue;
      WifiNetwork w;
      w.connected = line.substr(0, p1) == "yes";
      w.ssid = line.substr(p1 + 1, p2 - p1 - 1);
      if (w.ssid.empty()) continue;
      w.signal_percent = std::clamp(std::atoi(line.substr(p2 + 1, p3 - p2 - 1).c_str()), 0, 100);
      w.security = line.substr(p3 + 1);
      if (w.security.empty() || w.security == "--") w.security = "None";
      w.secured = (w.security != "None");
      auto it = std::find_if(networks.begin(), networks.end(), [&](const WifiNetwork& e) { return e.ssid == w.ssid; });
      if (it == networks.end()) networks.push_back(std::move(w));
      else if (w.signal_percent > it->signal_percent) it->signal_percent = w.signal_percent;
    }
  } else if (command_exists("wpa_cli")) {
    static_cast<void>(run_shell_capture("wpa_cli scan >/dev/null 2>&1"));
    const auto out = run_shell_capture("wpa_cli scan_results 2>/dev/null");
    std::istringstream iss(out);
    std::string line;
    std::getline(iss, line); // header
    while (std::getline(iss, line)) {
      std::istringstream ls(line);
      std::string bssid, freq, sig, flags;
      if (!(ls >> bssid >> freq >> sig >> flags)) continue;
      std::string ssid;
      std::getline(ls, ssid);
      ssid = trim_copy(ssid);
      if (ssid.empty()) continue;
      WifiNetwork w;
      w.ssid = ssid;
      w.signal_percent = rssi_to_signal_percent(std::atoi(sig.c_str()));
      w.secured = flags.find("WPA") != std::string::npos || flags.find("WEP") != std::string::npos;
      w.security = flags.find("WPA2") != std::string::npos ? "WPA2-PSK"
                 : flags.find("WPA") != std::string::npos ? "WPA-PSK"
                 : flags.find("WEP") != std::string::npos ? "WEP" : "None";
      auto it = std::find_if(networks.begin(), networks.end(), [&](const WifiNetwork& e) { return e.ssid == w.ssid; });
      if (it == networks.end()) networks.push_back(std::move(w));
    }
  } else if (error_out) {
    *error_out = "Wi-Fi scanning is unavailable on this system.";
  }
#else
  if (error_out) *error_out = "Wi-Fi scanning is unavailable on this platform.";
#endif
  std::sort(networks.begin(), networks.end(), [](const WifiNetwork& a, const WifiNetwork& b) {
    if (a.connected != b.connected) return a.connected > b.connected;
    return a.signal_percent > b.signal_percent;
  });
  return networks;
}

SystemControlResult connect_wifi_network(
    std::string_view ssid, std::string_view passphrase, std::string_view security) {
  if (ssid.empty()) return {false, false, "Enter an SSID first."};
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) return {false, true, "Wireless LAN API is unavailable."};
  auto pOpen = reinterpret_cast<decltype(&WlanOpenHandle)>(GetProcAddress(mod, "WlanOpenHandle"));
  auto pClose = reinterpret_cast<decltype(&WlanCloseHandle)>(GetProcAddress(mod, "WlanCloseHandle"));
  auto pEnum = reinterpret_cast<decltype(&WlanEnumInterfaces)>(GetProcAddress(mod, "WlanEnumInterfaces"));
  auto pSetProf = reinterpret_cast<decltype(&WlanSetProfile)>(GetProcAddress(mod, "WlanSetProfile"));
  auto pConn = reinterpret_cast<decltype(&WlanConnect)>(GetProcAddress(mod, "WlanConnect"));
  auto pFree = reinterpret_cast<decltype(&WlanFreeMemory)>(GetProcAddress(mod, "WlanFreeMemory"));
  HANDLE client = nullptr;
  DWORD negotiated = 0;
  SystemControlResult result{false, false, "Could not connect to the wireless network."};
  if (pOpen && pClose && pEnum && pSetProf && pConn && pFree &&
      pOpen(2, nullptr, &negotiated, &client) == ERROR_SUCCESS) {
    PWLAN_INTERFACE_INFO_LIST ilist = nullptr;
    if (pEnum(client, nullptr, &ilist) == ERROR_SUCCESS && ilist && ilist->dwNumberOfItems > 0) {
      const GUID guid = ilist->InterfaceInfo[0].InterfaceGuid;
      const std::string esc_ssid = escape_xml(ssid);
      const std::string hex_ssid = to_hex_utf8(ssid);
      const bool open_net = (security == "None" || passphrase.empty());
      std::string xml =
          "<?xml version=\"1.0\"?>"
          "<WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
          "<name>" + esc_ssid + "</name>"
          "<SSIDConfig><SSID><hex>" + hex_ssid + "</hex><name>" + esc_ssid + "</name></SSID></SSIDConfig>"
          "<connectionType>ESS</connectionType><connectionMode>auto</connectionMode>"
          "<MSM><security><authEncryption>";
      if (open_net) {
        xml += "<authentication>open</authentication><encryption>none</encryption><useOneX>false</useOneX></authEncryption>";
      } else {
        xml += "<authentication>WPA2PSK</authentication><encryption>AES</encryption><useOneX>false</useOneX></authEncryption>"
               "<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>"
               + escape_xml(passphrase) + "</keyMaterial></sharedKey>";
      }
      xml += "</security></MSM></WLANProfile>";
      const std::wstring wxml = widen_utf8(xml);
      DWORD reason = 0;
      const DWORD prof_rc = pSetProf(client, &guid, 0, wxml.c_str(), nullptr, TRUE, nullptr, &reason);
      if (prof_rc == ERROR_SUCCESS) {
        const std::wstring wprofile = widen_utf8(ssid);
        WLAN_CONNECTION_PARAMETERS params{};
        params.wlanConnectionMode = wlan_connection_mode_profile;
        params.strProfile = wprofile.c_str();
        params.dot11BssType = dot11_BSS_type_infrastructure;
        const DWORD conn_rc = pConn(client, &guid, &params, nullptr);
        if (conn_rc == ERROR_SUCCESS) {
          result = {true, false, "Connecting to " + std::string(ssid) + "..."};
        } else {
          result = {false, false, "Connection request failed (code " + std::to_string(conn_rc) + ")."};
        }
      } else {
        result = {false, false, "Wireless profile could not be saved (code " + std::to_string(prof_rc) + ")."};
      }
      pFree(ilist);
    } else {
      result = {false, true, "No wireless adapter was detected."};
    }
    pClose(client, nullptr);
  }
  FreeLibrary(mod);
  return result;
#elif defined(__linux__)
  if (command_exists("nmcli")) {
    std::string cmd = "nmcli dev wifi connect " + shell_quote(ssid);
    if (!passphrase.empty()) cmd += " password " + shell_quote(passphrase);
    cmd += " 2>&1";
    int rc = -1;
    const auto out = trim_copy(run_shell_capture(cmd, &rc));
    return {rc == 0, false, rc == 0 ? ("Connected to " + std::string(ssid) + ".") : (out.empty() ? "Connection failed." : out)};
  }
  return {false, true, "Wi-Fi connection control requires NetworkManager (nmcli)."};
#else
  (void)passphrase; (void)security;
  return {false, true, "Wi-Fi connection control is unavailable on this platform."};
#endif
}

SystemControlResult forget_wifi_network(std::string_view ssid) {
  if (ssid.empty()) return {false, false, "No network selected."};
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) return {false, true, "Wireless LAN API is unavailable."};
  auto pOpen = reinterpret_cast<decltype(&WlanOpenHandle)>(GetProcAddress(mod, "WlanOpenHandle"));
  auto pClose = reinterpret_cast<decltype(&WlanCloseHandle)>(GetProcAddress(mod, "WlanCloseHandle"));
  auto pEnum = reinterpret_cast<decltype(&WlanEnumInterfaces)>(GetProcAddress(mod, "WlanEnumInterfaces"));
  auto pDel = reinterpret_cast<decltype(&WlanDeleteProfile)>(GetProcAddress(mod, "WlanDeleteProfile"));
  auto pFree = reinterpret_cast<decltype(&WlanFreeMemory)>(GetProcAddress(mod, "WlanFreeMemory"));
  HANDLE client = nullptr;
  DWORD negotiated = 0;
  SystemControlResult result{false, false, "Could not forget the wireless network."};
  if (pOpen && pClose && pEnum && pDel && pFree && pOpen(2, nullptr, &negotiated, &client) == ERROR_SUCCESS) {
    PWLAN_INTERFACE_INFO_LIST ilist = nullptr;
    if (pEnum(client, nullptr, &ilist) == ERROR_SUCCESS && ilist && ilist->dwNumberOfItems > 0) {
      const std::wstring wname = widen_utf8(ssid);
      const DWORD rc = pDel(client, &ilist->InterfaceInfo[0].InterfaceGuid, wname.c_str(), nullptr);
      result = {rc == ERROR_SUCCESS, false, rc == ERROR_SUCCESS ? "Wireless profile deleted." : "Profile was not saved or could not be deleted."};
      pFree(ilist);
    }
    pClose(client, nullptr);
  }
  FreeLibrary(mod);
  return result;
#elif defined(__linux__)
  if (command_exists("nmcli")) {
    int rc = -1;
    const auto out = trim_copy(run_shell_capture("nmcli connection delete id " + shell_quote(ssid) + " 2>&1", &rc));
    return {rc == 0, false, rc == 0 ? "Wireless profile deleted." : out};
  }
  return {false, true, "Forgetting Wi-Fi profiles is unavailable on this system."};
#else
  return {false, true, "Forgetting Wi-Fi profiles is unavailable on this platform."};
#endif
}

SystemControlResult set_wifi_radio(bool enabled) {
#ifdef __linux__
  if (command_exists("nmcli")) {
    int rc = -1;
    static_cast<void>(run_shell_capture(std::string("nmcli radio wifi ") + (enabled ? "on" : "off") + " 2>&1", &rc));
    return {rc == 0, false, rc == 0 ? (enabled ? "Wireless enabled." : "Wireless disabled.") : "Could not change wireless radio state."};
  }
#endif
  (void)enabled;
  return {false, true, "Wi-Fi radio toggle is controlled by the operating system on this device."};
}

// ---------------------------------------------------------------------------
// Bluetooth Controls
// ---------------------------------------------------------------------------

BluetoothState query_bluetooth_state() {
  BluetoothState st;
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"bthprops.cpl", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) mod = LoadLibraryExW(L"BluetoothAPIs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) {
    st.status_message = "Bluetooth stack is unavailable on this computer.";
    return st;
  }
  auto pFindRadio = reinterpret_cast<decltype(&BluetoothFindFirstRadio)>(GetProcAddress(mod, "BluetoothFindFirstRadio"));
  auto pCloseFind = reinterpret_cast<decltype(&BluetoothFindRadioClose)>(GetProcAddress(mod, "BluetoothFindRadioClose"));
  auto pGetInfo = reinterpret_cast<decltype(&BluetoothGetRadioInfo)>(GetProcAddress(mod, "BluetoothGetRadioInfo"));
  if (pFindRadio && pCloseFind) {
    BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(BLUETOOTH_FIND_RADIO_PARAMS)};
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND find = pFindRadio(&params, &radio);
    if (find) {
      st.supported = true;
      st.radio_enabled = true;
      if (pGetInfo && radio) {
        BLUETOOTH_RADIO_INFO info{};
        info.dwSize = sizeof(info);
        if (pGetInfo(radio, &info) == ERROR_SUCCESS) {
          st.adapter_name = narrow_utf8(info.szName);
        }
      }
      if (radio) CloseHandle(radio);
      pCloseFind(find);
    } else {
      st.status_message = "No Bluetooth adapter is currently active.";
    }
  }
  FreeLibrary(mod);
#elif defined(__linux__)
  if (command_exists("bluetoothctl")) {
    const auto out = run_shell_capture("bluetoothctl show 2>/dev/null");
    if (out.find("Controller ") != std::string::npos) {
      st.supported = true;
      st.radio_enabled = out.find("Powered: yes") != std::string::npos;
      std::istringstream iss(out);
      std::string line;
      while (std::getline(iss, line)) {
        line = trim_copy(line);
        if (line.starts_with("Alias:")) {
          st.adapter_name = trim_copy(line.substr(6));
          break;
        }
      }
    } else {
      st.status_message = "No Bluetooth adapter was detected.";
    }
  } else {
    st.status_message = "BlueZ (bluetoothctl) was not found.";
  }
#else
  st.status_message = "Bluetooth management is unavailable on this platform.";
#endif
  return st;
}

namespace {
#ifdef _WIN32
std::vector<BluetoothDevice> enumerate_windows_bluetooth(bool inquiry, std::string* error_out) {
  std::vector<BluetoothDevice> out;
  HMODULE mod = LoadLibraryExW(L"bthprops.cpl", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) mod = LoadLibraryExW(L"BluetoothAPIs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) {
    if (error_out) *error_out = "Bluetooth API is unavailable on this computer.";
    return out;
  }
  auto pFirst = reinterpret_cast<decltype(&BluetoothFindFirstDevice)>(GetProcAddress(mod, "BluetoothFindFirstDevice"));
  auto pNext = reinterpret_cast<decltype(&BluetoothFindNextDevice)>(GetProcAddress(mod, "BluetoothFindNextDevice"));
  auto pClose = reinterpret_cast<decltype(&BluetoothFindDeviceClose)>(GetProcAddress(mod, "BluetoothFindDeviceClose"));
  if (!pFirst || !pNext || !pClose) {
    FreeLibrary(mod);
    if (error_out) *error_out = "Bluetooth discovery functions are unavailable.";
    return out;
  }
  BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
  sp.dwSize = sizeof(sp);
  sp.fReturnAuthenticated = TRUE;
  sp.fReturnRemembered = TRUE;
  sp.fReturnConnected = TRUE;
  sp.fReturnUnknown = inquiry ? TRUE : FALSE;
  sp.fIssueInquiry = inquiry ? TRUE : FALSE;
  sp.cTimeoutMultiplier = inquiry ? 4 : 0;

  BLUETOOTH_DEVICE_INFO info{};
  info.dwSize = sizeof(info);
  HBLUETOOTH_DEVICE_FIND find = pFirst(&sp, &info);
  if (find) {
    do {
      BluetoothDevice d;
      d.address = format_bt_address(info.Address);
      d.name = narrow_utf8(info.szName);
      if (d.name.empty()) d.name = d.address;
      d.category = bluetooth_class_category(info.ulClassofDevice);
      d.paired = (info.fAuthenticated != FALSE || info.fRemembered != FALSE);
      d.connected = (info.fConnected != FALSE);
      out.push_back(std::move(d));
    } while (pNext(find, &info));
    pClose(find);
  }
  FreeLibrary(mod);
  std::sort(out.begin(), out.end(), [](const BluetoothDevice& a, const BluetoothDevice& b) {
    if (a.connected != b.connected) return a.connected > b.connected;
    if (a.paired != b.paired) return a.paired > b.paired;
    return a.name < b.name;
  });
  return out;
}
#endif
} // namespace

std::vector<BluetoothDevice> list_bluetooth_devices(std::string* error_out) {
#ifdef _WIN32
  return enumerate_windows_bluetooth(false, error_out);
#elif defined(__linux__)
  std::vector<BluetoothDevice> out;
  if (!command_exists("bluetoothctl")) {
    if (error_out) *error_out = "BlueZ (bluetoothctl) is unavailable.";
    return out;
  }
  const auto paired = run_shell_capture("bluetoothctl devices Paired 2>/dev/null");
  std::istringstream iss(paired);
  std::string line;
  while (std::getline(iss, line)) {
    if (!line.starts_with("Device ")) continue;
    const auto sp = line.find(' ', 7);
    if (sp == std::string::npos) continue;
    BluetoothDevice d;
    d.address = line.substr(7, sp - 7);
    d.name = trim_copy(line.substr(sp + 1));
    d.paired = true;
    d.category = "Device";
    const auto info = run_shell_capture("bluetoothctl info " + shell_quote(d.address) + " 2>/dev/null");
    d.connected = info.find("Connected: yes") != std::string::npos;
    if (const auto bpos = info.find("Battery Percentage:"); bpos != std::string::npos) {
      const auto lp = info.find('(', bpos);
      if (lp != std::string::npos) d.battery_percent = std::clamp(std::atoi(info.c_str() + lp + 1), 0, 100);
    }
    if (info.find("audio") != std::string::npos || info.find("headset") != std::string::npos) d.category = "Audio";
    else if (info.find("input-gaming") != std::string::npos) d.category = "Controller";
    out.push_back(std::move(d));
  }
  return out;
#else
  if (error_out) *error_out = "Bluetooth management is unavailable on this platform.";
  return {};
#endif
}

std::vector<BluetoothDevice> scan_bluetooth_devices(std::string* error_out) {
#ifdef _WIN32
  return enumerate_windows_bluetooth(true, error_out);
#elif defined(__linux__)
  if (!command_exists("bluetoothctl")) {
    if (error_out) *error_out = "BlueZ (bluetoothctl) is unavailable.";
    return {};
  }
  static_cast<void>(run_shell_capture("bluetoothctl --timeout 5 scan on >/dev/null 2>&1"));
  std::vector<BluetoothDevice> out;
  const auto text = run_shell_capture("bluetoothctl devices 2>/dev/null");
  std::istringstream iss(text);
  std::string line;
  while (std::getline(iss, line)) {
    if (!line.starts_with("Device ")) continue;
    const auto sp = line.find(' ', 7);
    if (sp == std::string::npos) continue;
    BluetoothDevice d;
    d.address = line.substr(7, sp - 7);
    d.name = trim_copy(line.substr(sp + 1));
    d.category = "Device";
    const auto info = run_shell_capture("bluetoothctl info " + shell_quote(d.address) + " 2>/dev/null");
    d.paired = info.find("Paired: yes") != std::string::npos;
    d.connected = info.find("Connected: yes") != std::string::npos;
    out.push_back(std::move(d));
  }
  return out;
#else
  if (error_out) *error_out = "Bluetooth scanning is unavailable on this platform.";
  return {};
#endif
}

SystemControlResult connect_bluetooth_device(std::string_view address) {
#ifdef _WIN32
  BLUETOOTH_ADDRESS_STRUCT addr{};
  if (!parse_bt_address(address, addr)) return {false, false, "Invalid Bluetooth address."};
  HMODULE mod = LoadLibraryExW(L"bthprops.cpl", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) mod = LoadLibraryExW(L"BluetoothAPIs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) return {false, true, "Bluetooth API is unavailable."};
  auto pSetSvc = reinterpret_cast<decltype(&BluetoothSetServiceState)>(GetProcAddress(mod, "BluetoothSetServiceState"));
  auto pEnumSvc = reinterpret_cast<decltype(&BluetoothEnumerateInstalledServices)>(GetProcAddress(mod, "BluetoothEnumerateInstalledServices"));
  SystemControlResult res{false, false, "Could not connect to the Bluetooth device. Ensure it is powered on."};
  if (pSetSvc && pEnumSvc) {
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    info.Address = addr;
    DWORD count = 16;
    std::array<GUID, 16> guids{};
    if (pEnumSvc(nullptr, &info, &count, guids.data()) == ERROR_SUCCESS && count > 0) {
      bool any_ok = false;
      for (DWORD i = 0; i < count; ++i) {
        if (pSetSvc(nullptr, &info, &guids[i], BLUETOOTH_SERVICE_ENABLE) == ERROR_SUCCESS) any_ok = true;
      }
      if (any_ok) res = {true, false, "Bluetooth device connection requested."};
    }
  }
  FreeLibrary(mod);
  return res;
#elif defined(__linux__)
  if (command_exists("bluetoothctl")) {
    int rc = -1;
    const auto out = trim_copy(run_shell_capture("bluetoothctl connect " + shell_quote(address) + " 2>&1", &rc));
    return {rc == 0, false, rc == 0 ? "Connected." : (out.empty() ? "Connection failed." : out)};
  }
  return {false, true, "BlueZ (bluetoothctl) is unavailable."};
#else
  (void)address;
  return {false, true, "Bluetooth connection is unavailable on this platform."};
#endif
}

SystemControlResult disconnect_bluetooth_device(std::string_view address) {
#ifdef _WIN32
  BLUETOOTH_ADDRESS_STRUCT addr{};
  if (!parse_bt_address(address, addr)) return {false, false, "Invalid Bluetooth address."};
  HMODULE mod = LoadLibraryExW(L"bthprops.cpl", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) mod = LoadLibraryExW(L"BluetoothAPIs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) return {false, true, "Bluetooth API is unavailable."};
  auto pSetSvc = reinterpret_cast<decltype(&BluetoothSetServiceState)>(GetProcAddress(mod, "BluetoothSetServiceState"));
  auto pEnumSvc = reinterpret_cast<decltype(&BluetoothEnumerateInstalledServices)>(GetProcAddress(mod, "BluetoothEnumerateInstalledServices"));
  SystemControlResult res{false, false, "Could not disconnect the Bluetooth device."};
  if (pSetSvc && pEnumSvc) {
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    info.Address = addr;
    DWORD count = 16;
    std::array<GUID, 16> guids{};
    if (pEnumSvc(nullptr, &info, &count, guids.data()) == ERROR_SUCCESS && count > 0) {
      bool any_ok = false;
      for (DWORD i = 0; i < count; ++i) {
        if (pSetSvc(nullptr, &info, &guids[i], BLUETOOTH_SERVICE_DISABLE) == ERROR_SUCCESS) any_ok = true;
      }
      if (any_ok) res = {true, false, "Disconnected Bluetooth device."};
    }
  }
  FreeLibrary(mod);
  return res;
#elif defined(__linux__)
  if (command_exists("bluetoothctl")) {
    int rc = -1;
    const auto out = trim_copy(run_shell_capture("bluetoothctl disconnect " + shell_quote(address) + " 2>&1", &rc));
    return {rc == 0, false, rc == 0 ? "Disconnected." : out};
  }
  return {false, true, "BlueZ (bluetoothctl) is unavailable."};
#else
  (void)address;
  return {false, true, "Bluetooth disconnect is unavailable on this platform."};
#endif
}

SystemControlResult unpair_bluetooth_device(std::string_view address) {
#ifdef _WIN32
  BLUETOOTH_ADDRESS_STRUCT addr{};
  if (!parse_bt_address(address, addr)) return {false, false, "Invalid Bluetooth address."};
  HMODULE mod = LoadLibraryExW(L"bthprops.cpl", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) mod = LoadLibraryExW(L"BluetoothAPIs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) return {false, true, "Bluetooth API is unavailable."};
  auto pRemove = reinterpret_cast<decltype(&BluetoothRemoveDevice)>(GetProcAddress(mod, "BluetoothRemoveDevice"));
  const bool ok = pRemove && pRemove(&addr) == ERROR_SUCCESS;
  FreeLibrary(mod);
  return {ok, false, ok ? "Bluetooth device registration deleted." : "Could not delete Bluetooth device."};
#elif defined(__linux__)
  if (command_exists("bluetoothctl")) {
    int rc = -1;
    const auto out = trim_copy(run_shell_capture("bluetoothctl remove " + shell_quote(address) + " 2>&1", &rc));
    return {rc == 0, false, rc == 0 ? "Bluetooth device registration deleted." : out};
  }
  return {false, true, "BlueZ (bluetoothctl) is unavailable."};
#else
  (void)address;
  return {false, true, "Bluetooth unpairing is unavailable on this platform."};
#endif
}

// ---------------------------------------------------------------------------
// System Audio (Output/Input endpoints, Master Volume/Mute & Live VU Meter)
// ---------------------------------------------------------------------------

#ifdef _WIN32
namespace {

static constexpr CLSID kClsidMMDeviceEnumerator = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static constexpr IID kIidIMMDeviceEnumerator = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static constexpr IID kIidIAudioEndpointVolume = {0x5cdf2c82, 0x841e, 0x4546, {0x97, 0x22, 0x0c, 0xf7, 0x40, 0x78, 0x22, 0x9a}};
static constexpr IID kIidIAudioMeterInformation = {0xc02216f6, 0x8c67, 0x4b5b, {0x9d, 0x00, 0xd0, 0x08, 0xe7, 0x3e, 0x00, 0x64}};
static constexpr CLSID kClsidPolicyConfig = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
static constexpr IID kIidPolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};

// Standard Windows IPolicyConfig COM interface for switching default endpoint.
struct IOpenXmbPolicyConfig : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
  virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, struct DeviceShareMode*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, struct DeviceShareMode*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

std::string get_mmdevice_name(IMMDevice* dev) {
  if (!dev) return {};
  IPropertyStore* store = nullptr;
  std::string name;
  if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store) {
    PROPVARIANT var{};
    PropVariantInit(&var);
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &var)) && var.vt == VT_LPWSTR && var.pwszVal) {
      name = narrow_utf8(var.pwszVal);
    }
    PropVariantClear(&var);
    store->Release();
  }
  return name;
}

std::string get_mmdevice_id(IMMDevice* dev) {
  if (!dev) return {};
  LPWSTR wid = nullptr;
  std::string id;
  if (SUCCEEDED(dev->GetId(&wid)) && wid) {
    id = narrow_utf8(wid);
    CoTaskMemFree(wid);
  }
  return id;
}

std::vector<AudioEndpoint> enumerate_mmdevices(IMMDeviceEnumerator* enumerator, EDataFlow flow, std::string& default_id, std::string& default_name) {
  std::vector<AudioEndpoint> out;
  IMMDevice* def = nullptr;
  if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &def)) && def) {
    default_id = get_mmdevice_id(def);
    default_name = get_mmdevice_name(def);
    def->Release();
  }
  IMMDeviceCollection* coll = nullptr;
  if (SUCCEEDED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &coll)) && coll) {
    UINT count = 0;
    coll->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
      IMMDevice* dev = nullptr;
      if (SUCCEEDED(coll->Item(i, &dev)) && dev) {
        AudioEndpoint ep;
        ep.id = get_mmdevice_id(dev);
        ep.name = get_mmdevice_name(dev);
        ep.is_default = (!default_id.empty() && ep.id == default_id);
        const auto low = lower_copy(ep.name);
        ep.is_bluetooth = low.find("bluetooth") != std::string::npos ||
                          low.find("hands-free") != std::string::npos ||
                          low.find("airpods") != std::string::npos ||
                          low.find("buds") != std::string::npos ||
                          low.find("headset") != std::string::npos;
        if (!ep.name.empty()) out.push_back(std::move(ep));
        dev->Release();
      }
    }
    coll->Release();
  }
  return out;
}

bool set_windows_default_endpoint(std::string_view endpoint_id_or_name, EDataFlow flow) {
  ComScope com;
  IMMDeviceEnumerator* enumerator = nullptr;
  if (FAILED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                              kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) || !enumerator) {
    return false;
  }
  std::string target_id;
  std::string def_id, def_name;
  const auto eps = enumerate_mmdevices(enumerator, flow, def_id, def_name);
  enumerator->Release();
  for (const auto& ep : eps) {
    if (ep.id == endpoint_id_or_name || ep.name == endpoint_id_or_name) {
      target_id = ep.id;
      break;
    }
  }
  if (target_id.empty()) return false;
  IOpenXmbPolicyConfig* policy = nullptr;
  if (FAILED(CoCreateInstance(kClsidPolicyConfig, nullptr, CLSCTX_ALL,
                              kIidPolicyConfig, reinterpret_cast<void**>(&policy))) || !policy) {
    return false;
  }
  const std::wstring wid = widen_utf8(target_id);
  const HRESULT r1 = policy->SetDefaultEndpoint(wid.c_str(), eConsole);
  static_cast<void>(policy->SetDefaultEndpoint(wid.c_str(), eMultimedia));
  static_cast<void>(policy->SetDefaultEndpoint(wid.c_str(), eCommunications));
  policy->Release();
  return SUCCEEDED(r1);
}

} // namespace
#endif

SystemAudioState query_system_audio() {
  SystemAudioState st;
#ifdef _WIN32
  ComScope com;
  IMMDeviceEnumerator* enumerator = nullptr;
  if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                 kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) && enumerator) {
    st.supported = true;
    st.outputs = enumerate_mmdevices(enumerator, eRender, st.default_output_id, st.default_output_name);
    st.inputs = enumerate_mmdevices(enumerator, eCapture, st.default_input_id, st.default_input_name);
    if (st.default_output_name.empty()) st.default_output_name = "System Default Device";
    if (st.default_input_name.empty()) st.default_input_name = "Do Not Use";

    IMMDevice* render_dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &render_dev)) && render_dev) {
      IAudioEndpointVolume* vol = nullptr;
      if (SUCCEEDED(render_dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol))) && vol) {
        float level = 1.0F;
        BOOL muted = FALSE;
        if (SUCCEEDED(vol->GetMasterVolumeLevelScalar(&level))) st.master_volume = std::clamp(level, 0.0F, 1.0F);
        if (SUCCEEDED(vol->GetMute(&muted))) st.muted = (muted != FALSE);
        vol->Release();
      }
      render_dev->Release();
    }
    IMMDevice* cap_dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &cap_dev)) && cap_dev) {
      IAudioEndpointVolume* vol = nullptr;
      if (SUCCEEDED(cap_dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol))) && vol) {
        float level = 0.75F;
        if (SUCCEEDED(vol->GetMasterVolumeLevelScalar(&level))) st.mic_volume = std::clamp(level, 0.0F, 1.0F);
        vol->Release();
      }
      cap_dev->Release();
    }
    enumerator->Release();
  }
#elif defined(__linux__)
  if (command_exists("pactl")) {
    st.supported = true;
    const auto def_sink = trim_copy(run_shell_capture("pactl get-default-sink 2>/dev/null"));
    st.default_output_id = def_sink;
    st.default_output_name = def_sink.empty() ? "System Default Device" : def_sink;
    const auto sinks = run_shell_capture("pactl list short sinks 2>/dev/null");
    std::istringstream iss(sinks);
    std::string line;
    while (std::getline(iss, line)) {
      std::istringstream ls(line);
      std::string idx, name;
      if (ls >> idx >> name) {
        AudioEndpoint ep;
        ep.id = name;
        ep.name = name;
        ep.is_default = (name == def_sink);
        ep.is_bluetooth = lower_copy(name).find("bluez") != std::string::npos;
        st.outputs.push_back(std::move(ep));
      }
    }
    const auto vol_txt = run_shell_capture("pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null");
    if (const auto pct = vol_txt.find('%'); pct != std::string::npos && pct >= 1) {
      std::size_t b = pct;
      while (b > 0 && std::isdigit(static_cast<unsigned char>(vol_txt[b - 1]))) --b;
      st.master_volume = std::clamp(std::atoi(vol_txt.substr(b, pct - b).c_str()) / 100.0F, 0.0F, 1.0F);
    }
    const auto mute_txt = lower_copy(run_shell_capture("pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null"));
    st.muted = mute_txt.find("yes") != std::string::npos;
  } else if (command_exists("amixer")) {
    st.supported = true;
    st.default_output_name = "ALSA Master";
    const auto out = run_shell_capture("amixer sget Master 2>/dev/null");
    if (const auto lb = out.find('['); lb != std::string::npos) {
      st.master_volume = std::clamp(std::atoi(out.c_str() + lb + 1) / 100.0F, 0.0F, 1.0F);
    }
    st.muted = out.find("[off]") != std::string::npos;
  } else {
    st.status_message = "System audio mixer control is unavailable.";
  }
#else
  st.status_message = "System audio endpoint control is unavailable on this platform.";
#endif
  return st;
}

SystemControlResult set_system_master_volume(float volume01) {
  volume01 = std::clamp(volume01, 0.0F, 1.0F);
#ifdef _WIN32
  ComScope com;
  IMMDeviceEnumerator* enumerator = nullptr;
  bool ok = false;
  if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                 kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) && enumerator) {
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
      IAudioEndpointVolume* vol = nullptr;
      if (SUCCEEDED(dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol))) && vol) {
        ok = SUCCEEDED(vol->SetMasterVolumeLevelScalar(volume01, nullptr));
        vol->Release();
      }
      dev->Release();
    }
    enumerator->Release();
  }
  return {ok, !ok, ok ? "Master volume updated." : "Could not adjust system volume."};
#elif defined(__linux__)
  const int pct = static_cast<int>(std::lround(volume01 * 100.0F));
  int rc = -1;
  if (command_exists("pactl")) {
    static_cast<void>(run_shell_capture("pactl set-sink-volume @DEFAULT_SINK@ " + std::to_string(pct) + "% 2>/dev/null", &rc));
    return {rc == 0, false, rc == 0 ? "Master volume updated." : "Could not adjust system volume."};
  }
  if (command_exists("amixer")) {
    static_cast<void>(run_shell_capture("amixer sset Master " + std::to_string(pct) + "% >/dev/null 2>&1", &rc));
    return {rc == 0, false, rc == 0 ? "Master volume updated." : "Could not adjust ALSA volume."};
  }
  return {false, true, "System volume control is unavailable."};
#else
  return {false, true, "System volume control is unavailable on this platform."};
#endif
}

SystemControlResult set_system_master_mute(bool muted) {
#ifdef _WIN32
  ComScope com;
  IMMDeviceEnumerator* enumerator = nullptr;
  bool ok = false;
  if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                 kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) && enumerator) {
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
      IAudioEndpointVolume* vol = nullptr;
      if (SUCCEEDED(dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol))) && vol) {
        ok = SUCCEEDED(vol->SetMute(muted ? TRUE : FALSE, nullptr));
        vol->Release();
      }
      dev->Release();
    }
    enumerator->Release();
  }
  return {ok, !ok, ok ? (muted ? "Muted." : "Unmuted.") : "Could not change mute state."};
#elif defined(__linux__)
  int rc = -1;
  if (command_exists("pactl")) {
    static_cast<void>(run_shell_capture(std::string("pactl set-sink-mute @DEFAULT_SINK@ ") + (muted ? "1" : "0") + " 2>/dev/null", &rc));
    return {rc == 0, false, rc == 0 ? "Mute state updated." : "Could not change mute state."};
  }
  return {false, true, "System mute control is unavailable."};
#else
  (void)muted;
  return {false, true, "System mute control is unavailable on this platform."};
#endif
}

SystemControlResult set_system_mic_volume(float volume01) {
  volume01 = std::clamp(volume01, 0.0F, 1.0F);
#ifdef _WIN32
  ComScope com;
  IMMDeviceEnumerator* enumerator = nullptr;
  bool ok = false;
  if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                 kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) && enumerator) {
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &dev)) && dev) {
      IAudioEndpointVolume* vol = nullptr;
      if (SUCCEEDED(dev->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&vol))) && vol) {
        ok = SUCCEEDED(vol->SetMasterVolumeLevelScalar(volume01, nullptr));
        vol->Release();
      }
      dev->Release();
    }
    enumerator->Release();
  }
  return {ok, !ok, ok ? "Microphone level updated." : "No active microphone device."};
#elif defined(__linux__)
  const int pct = static_cast<int>(std::lround(volume01 * 100.0F));
  int rc = -1;
  if (command_exists("pactl")) {
    static_cast<void>(run_shell_capture("pactl set-source-volume @DEFAULT_SOURCE@ " + std::to_string(pct) + "% 2>/dev/null", &rc));
    return {rc == 0, false, rc == 0 ? "Microphone level updated." : "Could not adjust microphone level."};
  }
  return {false, true, "Microphone level control is unavailable."};
#else
  return {false, true, "Microphone level control is unavailable on this platform."};
#endif
}

SystemControlResult set_system_audio_output(std::string_view endpoint_id_or_name) {
#ifdef _WIN32
  const bool ok = set_windows_default_endpoint(endpoint_id_or_name, eRender);
  return {ok, false, ok ? "Audio output device updated." : "Could not switch system audio output device."};
#elif defined(__linux__)
  if (command_exists("pactl")) {
    int rc = -1;
    static_cast<void>(run_shell_capture("pactl set-default-sink " + shell_quote(endpoint_id_or_name) + " 2>/dev/null", &rc));
    return {rc == 0, false, rc == 0 ? "Audio output device updated." : "Could not switch default audio sink."};
  }
  return {false, true, "Audio output switching is unavailable."};
#else
  (void)endpoint_id_or_name;
  return {false, true, "Audio output switching is unavailable on this platform."};
#endif
}

SystemControlResult set_system_audio_input(std::string_view endpoint_id_or_name) {
#ifdef _WIN32
  const bool ok = set_windows_default_endpoint(endpoint_id_or_name, eCapture);
  return {ok, false, ok ? "Audio input device updated." : "Could not switch system audio input device."};
#elif defined(__linux__)
  if (command_exists("pactl")) {
    int rc = -1;
    static_cast<void>(run_shell_capture("pactl set-default-source " + shell_quote(endpoint_id_or_name) + " 2>/dev/null", &rc));
    return {rc == 0, false, rc == 0 ? "Audio input device updated." : "Could not switch default audio source."};
  }
  return {false, true, "Audio input switching is unavailable."};
#else
  (void)endpoint_id_or_name;
  return {false, true, "Audio input switching is unavailable on this platform."};
#endif
}

float sample_audio_input_peak() {
#ifdef _WIN32
  ComScope com;
  IMMDeviceEnumerator* enumerator = nullptr;
  float peak = 0.0F;
  if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                 kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) && enumerator) {
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &dev)) && dev) {
      IAudioMeterInformation* meter = nullptr;
      if (SUCCEEDED(dev->Activate(kIidIAudioMeterInformation, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&meter))) && meter) {
        static_cast<void>(meter->GetPeakValue(&peak));
        meter->Release();
      }
      dev->Release();
    }
    enumerator->Release();
  }
  return std::clamp(peak, 0.0F, 1.0F);
#else
  return 0.0F;
#endif
}

// ---------------------------------------------------------------------------
// Native Display Brightness
// ---------------------------------------------------------------------------

DisplayBrightnessState query_display_brightness() {
  DisplayBrightnessState st;
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"dxva2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) {
    st.status_message = "Display brightness control is unavailable.";
    return st;
  }
  auto pNum = reinterpret_cast<decltype(&GetNumberOfPhysicalMonitorsFromHMONITOR)>(
      GetProcAddress(mod, "GetNumberOfPhysicalMonitorsFromHMONITOR"));
  auto pPhys = reinterpret_cast<decltype(&GetPhysicalMonitorsFromHMONITOR)>(
      GetProcAddress(mod, "GetPhysicalMonitorsFromHMONITOR"));
  auto pGet = reinterpret_cast<decltype(&GetMonitorBrightness)>(GetProcAddress(mod, "GetMonitorBrightness"));
  auto pDestroy = reinterpret_cast<decltype(&DestroyPhysicalMonitors)>(GetProcAddress(mod, "DestroyPhysicalMonitors"));
  if (pNum && pPhys && pGet && pDestroy) {
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    DWORD count = 0;
    if (mon && pNum(mon, &count) && count > 0) {
      std::vector<PHYSICAL_MONITOR> pm(count);
      if (pPhys(mon, count, pm.data())) {
        DWORD min_b = 0, cur_b = 0, max_b = 0;
        if (pGet(pm[0].hPhysicalMonitor, &min_b, &cur_b, &max_b) && max_b > min_b) {
          st.supported = true;
          st.level = std::clamp(static_cast<float>(cur_b - min_b) / static_cast<float>(max_b - min_b), 0.0F, 1.0F);
          st.backend = "DDC/CI";
        }
        pDestroy(count, pm.data());
      }
    }
  }
  FreeLibrary(mod);
  if (!st.supported) st.status_message = "No adjustable DDC/CI monitor was detected.";
#elif defined(__linux__)
  std::error_code ec;
  const std::filesystem::path root("/sys/class/backlight");
  if (std::filesystem::is_directory(root, ec) && !ec) {
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
      if (ec) break;
      const int cur = std::atoi(read_small_file(entry.path() / "brightness").c_str());
      const int max_b = std::atoi(read_small_file(entry.path() / "max_brightness").c_str());
      if (max_b > 0) {
        st.supported = true;
        st.level = std::clamp(static_cast<float>(cur) / static_cast<float>(max_b), 0.0F, 1.0F);
        st.backend = entry.path().filename().string();
        break;
      }
    }
  }
  if (!st.supported) st.status_message = "No system backlight interface was found.";
#else
  st.status_message = "Display brightness control is unavailable on this platform.";
#endif
  return st;
}

SystemControlResult set_display_brightness(float level01) {
  level01 = std::clamp(level01, 0.05F, 1.0F);
#ifdef _WIN32
  HMODULE mod = LoadLibraryExW(L"dxva2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!mod) return {false, true, "Display brightness control is unavailable."};
  auto pNum = reinterpret_cast<decltype(&GetNumberOfPhysicalMonitorsFromHMONITOR)>(
      GetProcAddress(mod, "GetNumberOfPhysicalMonitorsFromHMONITOR"));
  auto pPhys = reinterpret_cast<decltype(&GetPhysicalMonitorsFromHMONITOR)>(
      GetProcAddress(mod, "GetPhysicalMonitorsFromHMONITOR"));
  auto pGet = reinterpret_cast<decltype(&GetMonitorBrightness)>(GetProcAddress(mod, "GetMonitorBrightness"));
  auto pSet = reinterpret_cast<decltype(&SetMonitorBrightness)>(GetProcAddress(mod, "SetMonitorBrightness"));
  auto pDestroy = reinterpret_cast<decltype(&DestroyPhysicalMonitors)>(GetProcAddress(mod, "DestroyPhysicalMonitors"));
  bool ok = false;
  if (pNum && pPhys && pGet && pSet && pDestroy) {
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    DWORD count = 0;
    if (mon && pNum(mon, &count) && count > 0) {
      std::vector<PHYSICAL_MONITOR> pm(count);
      if (pPhys(mon, count, pm.data())) {
        DWORD min_b = 0, cur_b = 0, max_b = 0;
        if (pGet(pm[0].hPhysicalMonitor, &min_b, &cur_b, &max_b) && max_b > min_b) {
          const DWORD target = min_b + static_cast<DWORD>(std::lround(level01 * static_cast<float>(max_b - min_b)));
          ok = (pSet(pm[0].hPhysicalMonitor, target) != FALSE);
        }
        pDestroy(count, pm.data());
      }
    }
  }
  FreeLibrary(mod);
  return {ok, !ok, ok ? "Display brightness updated." : "Hardware brightness is unavailable on this display."};
#elif defined(__linux__)
  std::error_code ec;
  const std::filesystem::path root("/sys/class/backlight");
  if (std::filesystem::is_directory(root, ec) && !ec) {
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
      if (ec) break;
      const int max_b = std::atoi(read_small_file(entry.path() / "max_brightness").c_str());
      if (max_b <= 0) continue;
      const int target = std::clamp(static_cast<int>(std::lround(level01 * static_cast<float>(max_b))), 1, max_b);
      std::ofstream out(entry.path() / "brightness");
      if (out) {
        out << target;
        out.flush();
        if (out) return {true, false, "Display brightness updated."};
      }
      return {false, false, "Permission denied while writing display backlight."};
    }
  }
  return {false, true, "No system backlight interface was found."};
#else
  return {false, true, "Display brightness control is unavailable on this platform."};
#endif
}

} // namespace openxmb::integrations
