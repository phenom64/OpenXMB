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
#include "openxmb/integrations/guide_takeover.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace openxmb::integrations {
namespace fs = std::filesystem;

namespace {

[[nodiscard]] std::string trim(std::string_view sv) {
  std::size_t a = 0;
  while (a < sv.size() && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) ++a;
  std::size_t b = sv.size();
  while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r' || sv[b - 1] == '\n')) --b;
  return std::string(sv.substr(a, b - a));
}

[[nodiscard]] std::optional<std::string> read_text_file(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

[[nodiscard]] bool write_text_file_atomic(const fs::path& path, const std::string& content) {
  auto tmp = path;
  tmp += ".openxmb-tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    if (!out) return false;
  }
#ifdef _WIN32
  if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
    std::error_code ec;
    fs::remove(tmp, ec);
    return false;
  }
  return true;
#else
  std::error_code ec;
  fs::rename(tmp, path, ec);
  if (ec) { fs::remove(tmp, ec); return false; }
  return true;
#endif
}

[[nodiscard]] bool vdf_section_has_zero(const std::string& content, const std::string& section_name,
                                        const std::string& key) {
  const std::string sec_tok = "\"" + section_name + "\"";
  const std::string key_tok = "\"" + key + "\"";
  std::istringstream in(content);
  std::string line;
  bool wait_brace = false;
  int depth = 0;
  bool in_section = false;
  while (std::getline(in, line)) {
    const auto t = trim(line);
    if (!in_section) {
      if (wait_brace) {
        if (t == "{") { in_section = true; depth = 1; wait_brace = false; continue; }
        wait_brace = false;
      }
      if (t == sec_tok) { wait_brace = true; continue; }
    } else {
      if (t == "{") { ++depth; continue; }
      if (t == "}") { --depth; if (depth <= 0) { in_section = false; } continue; }
      if (depth == 1 && t.starts_with(key_tok)) {
        const auto rest = trim(std::string_view(t).substr(key_tok.size()));
        if (rest == "\"0\"") return true;
      }
    }
  }
  return false;
}

#ifdef _WIN32
[[nodiscard]] std::optional<fs::path> find_steam_root() {
  auto read_reg = [](HKEY root, const wchar_t* subkey, const wchar_t* name) -> std::optional<std::wstring> {
    DWORD type{}, size{};
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, &type, nullptr, &size) != ERROR_SUCCESS || size < 2)
      return std::nullopt;
    std::wstring buf(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, &type, buf.data(), &size) != ERROR_SUCCESS)
      return std::nullopt;
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return buf;
  };
  if (const auto p = read_reg(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath")) {
    fs::path dir(*p);
    std::error_code ec;
    if (fs::is_directory(dir, ec) && !ec) return dir;
  }
  if (const auto exe = read_reg(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe")) {
    fs::path dir = fs::path(*exe).parent_path();
    std::error_code ec;
    if (fs::is_directory(dir, ec) && !ec) return dir;
  }
  return std::nullopt;
}

[[nodiscard]] bool is_steam_process_running() noexcept {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  bool found = false;
  for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
    if (_wcsicmp(pe.szExeFile, L"steam.exe") == 0) { found = true; break; }
  }
  CloseHandle(snap);
  return found;
}

[[nodiscard]] bool run_steam_args(const fs::path& steam_exe, const std::wstring& args) noexcept {
  std::wstring cmd = L"\"" + steam_exe.native() + L"\" " + args;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(steam_exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                      DETACHED_PROCESS | CREATE_NO_WINDOW, nullptr,
                      steam_exe.parent_path().c_str(), &si, &pi)) {
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

[[nodiscard]] DWORD read_steam_reg_startup_mode() noexcept {
  DWORD data = 0, type = 0, size = sizeof(data);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam",
                   L"StartupMode", RRF_RT_REG_DWORD, &type, &data, &size) == ERROR_SUCCESS) {
    return data;
  }
  return 0;
}

[[nodiscard]] bool set_steam_reg_startup_mode(DWORD mode, bool save_backup) noexcept {
  HKEY key{};
  if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, nullptr, 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  if (save_backup) {
    DWORD existing = 0, type = 0, size = sizeof(existing);
    if (RegQueryValueExW(key, L"OpenXMBBackupStartupMode", nullptr, &type, nullptr, nullptr) != ERROR_SUCCESS &&
        RegQueryValueExW(key, L"StartupMode", nullptr, &type, reinterpret_cast<BYTE*>(&existing), &size) == ERROR_SUCCESS &&
        type == REG_DWORD) {
      RegSetValueExW(key, L"OpenXMBBackupStartupMode", 0, REG_DWORD,
                     reinterpret_cast<const BYTE*>(&existing), sizeof(existing));
    }
  }
  const DWORD zero = 0u;
  static_cast<void>(RegSetValueExW(key, L"StartupModeTmpIsValid", 0, REG_DWORD,
                                   reinterpret_cast<const BYTE*>(&zero), sizeof(zero)));
  const bool ok = RegSetValueExW(key, L"StartupMode", 0, REG_DWORD,
                                 reinterpret_cast<const BYTE*>(&mode), sizeof(mode)) == ERROR_SUCCESS;
  RegCloseKey(key);
  return ok;
}

void restore_steam_reg_startup_mode() noexcept {
  HKEY key{};
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0,
                    KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
    return;
  }
  DWORD backup = 0, type = 0, size = sizeof(backup);
  if (RegQueryValueExW(key, L"OpenXMBBackupStartupMode", nullptr, &type,
                       reinterpret_cast<BYTE*>(&backup), &size) == ERROR_SUCCESS &&
      type == REG_DWORD) {
    RegSetValueExW(key, L"StartupMode", 0, REG_DWORD,
                   reinterpret_cast<const BYTE*>(&backup), sizeof(backup));
    RegDeleteValueW(key, L"OpenXMBBackupStartupMode");
  }
  RegCloseKey(key);
}

[[nodiscard]] bool game_bar_guide_enabled() noexcept {
  DWORD data = 1, type = 0, size = sizeof(data);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar",
                   L"UseNexusForGameBarEnabled", RRF_RT_REG_DWORD, &type, &data, &size) == ERROR_SUCCESS) {
    return data != 0;
  }
  return true; // Windows default is enabled when absent
}

[[nodiscard]] bool set_game_bar_guide(bool enabled) noexcept {
  HKEY key{};
  if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", 0, nullptr, 0,
                      KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  const DWORD val = enabled ? 1u : 0u;
  const bool ok = RegSetValueExW(key, L"UseNexusForGameBarEnabled", 0, REG_DWORD,
                                 reinterpret_cast<const BYTE*>(&val), sizeof(val)) == ERROR_SUCCESS;
  RegCloseKey(key);
  return ok;
}

[[nodiscard]] std::vector<fs::path> steam_localconfigs(const fs::path& steam_root) {
  std::vector<fs::path> files;
  std::error_code ec;
  const auto userdata = steam_root / "userdata";
  if (!fs::is_directory(userdata, ec) || ec) return files;
  for (const auto& entry : fs::directory_iterator(userdata, fs::directory_options::skip_permission_denied, ec)) {
    if (ec || !entry.is_directory(ec)) continue;
    const auto vdf = entry.path() / "config" / "localconfig.vdf";
    if (fs::is_regular_file(vdf, ec) && !ec) files.push_back(vdf);
  }
  return files;
}
#endif

} // namespace

struct BackgroundGuideWatcher::Impl {
  static constexpr std::size_t capacity = 64;
  std::mutex mutex;
  std::array<GuideButtonEvent, capacity> events{};
  std::size_t first{}, size{};
  bool accepting{};

  static std::uint64_t now_steady_us() noexcept {
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return us > 0 ? static_cast<std::uint64_t>(us) : 0;
  }

  void push_event(bool pressed) noexcept {
    const auto ts = now_steady_us();
    std::lock_guard lock(mutex);
    if (!accepting) return;
    if (size == capacity) {
      first = (first + 1) % capacity;
      --size;
    }
    events[(first + size) % capacity] = {pressed, ts, ts};
    ++size;
  }

#ifdef _WIN32
  struct XInputGamepadEx {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
  };
  struct XInputStateEx {
    DWORD dwPacketNumber;
    XInputGamepadEx Gamepad;
  };
  using XInputGetStateExFn = DWORD(WINAPI*)(DWORD, XInputStateEx*);
  // Minimal hid.dll ABI (no WDK/hidpi.h dependency required).
  using HidPGetUsagesFn = LONG(NTAPI*)(int /*HidP_Input=0*/, USHORT /*UsagePage*/, USHORT /*LinkCollection*/,
                                       USHORT* /*UsageList*/, ULONG* /*UsageLength*/, void* /*PreparsedData*/,
                                       char* /*Report*/, ULONG /*ReportLength*/);
  static constexpr LONG kHidpStatusSuccess = 0x00110000L;

  std::thread worker;
  std::atomic<bool> stop_flag{false};
  std::atomic<bool> active{false};
  std::atomic<DWORD> thread_id{0};

  struct RawHidState {
    Impl* self{};
    HidPGetUsagesFn hidp_get_usages{};
    struct DeviceMeta {
      DWORD vid{}, pid{};
      USHORT usage_page{}, usage{};
      std::vector<std::uint8_t> preparsed;
      bool preparsed_loaded{};
    };
    std::map<HANDLE, DeviceMeta> devices;
    std::map<HANDLE, bool> hid_pressed;
    std::array<bool, 4> xinput_pressed{};
    bool combined_pressed{false};

    void update_combined() noexcept {
      bool any = false;
      for (bool p : xinput_pressed) any = any || p;
      for (const auto& [dev, p] : hid_pressed) any = any || p;
      if (any != combined_pressed) {
        combined_pressed = any;
        self->push_event(any);
      }
    }

    std::optional<bool> parse_report(DeviceMeta& meta, const std::uint8_t* report, UINT len) noexcept {
      if (!report || len == 0) return std::nullopt;
      const DWORD vid = meta.vid;
      const DWORD pid = meta.pid;

      if (vid == 0x054CU) { // Sony DualSense / DualSense Edge / DualShock 4
        if (pid == 0x0CE6U || pid == 0x0DF2U) {
          if (report[0] == 0x01U && len >= 11U) return (report[10] & 0x01U) != 0;
          if (report[0] == 0x31U && len >= 12U) return (report[11] & 0x01U) != 0;
        } else if (pid == 0x05C4U || pid == 0x09CCU || pid == 0x0BA0U) {
          if (report[0] == 0x01U && len >= 8U) return (report[7] & 0x01U) != 0;
          if (report[0] == 0x11U && len >= 10U) return (report[9] & 0x01U) != 0;
        }
      } else if (vid == 0x057EU && pid == 0x2009U) { // Nintendo Switch Pro Controller
        if (report[0] == 0x30U && len >= 5U) return (report[4] & 0x10U) != 0;
        if (report[0] == 0x3FU && len >= 3U) return (report[2] & 0x10U) != 0;
      }

      // Descriptor-driven HID Consumer Control (Usage Page 0x0C) parsing via hid.dll:
      // catches AC Home (0x0223) on Xbox One/Series BLE/USB, 8BitDo, Switch, DualSense
      // and generic Bluetooth controllers regardless of report ID or byte offset.
      if (hidp_get_usages && !meta.preparsed.empty() &&
          (meta.usage_page == 0x0CU || meta.usage_page == 0x01U)) {
        USHORT usages[32]{};
        ULONG count = 32;
        const LONG st = hidp_get_usages(
            0 /*HidP_Input*/, 0x000CU /*Consumer Page*/, 0,
            usages, &count, meta.preparsed.data(),
            reinterpret_cast<char*>(const_cast<std::uint8_t*>(report)), len);
        if (st == kHidpStatusSuccess) {
          bool ac_home = false;
          for (ULONG i = 0; i < count; ++i) {
            if (usages[i] == 0x0223U) { ac_home = true; break; }
          }
          return ac_home;
        }
      }

      // Raw fallback when hid.dll or preparsed data is unavailable (Xbox BT / generic 0x02 AC Home).
      if (meta.usage_page == 0x0CU && len >= 3U && len <= 8U && report[0] == 0x02U) {
        const std::uint16_t usage = static_cast<std::uint16_t>(report[1]) | (static_cast<std::uint16_t>(report[2]) << 8);
        if (vid == 0x045EU || usage == 0x0223U || usage == 0x0000U) {
          return usage == 0x0223U;
        }
      }
      return std::nullopt;
    }

    void handle_raw_input(HRAWINPUT raw_handle) noexcept {
      UINT bytes = 0;
      if (GetRawInputData(raw_handle, RID_INPUT, nullptr, &bytes, sizeof(RAWINPUTHEADER)) != 0 ||
          bytes == 0 || bytes > 8192) return;
      std::vector<std::uint8_t> buf(bytes);
      if (GetRawInputData(raw_handle, RID_INPUT, buf.data(), &bytes, sizeof(RAWINPUTHEADER)) != bytes) return;
      const auto* raw = reinterpret_cast<const RAWINPUT*>(buf.data());
      if (raw->header.dwType != RIM_TYPEHID || raw->data.hid.dwCount == 0 || raw->data.hid.dwSizeHid == 0) return;

      HANDLE dev = raw->header.hDevice;
      auto it = devices.find(dev);
      if (it == devices.end()) {
        DeviceMeta meta{};
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT info_size = sizeof(info);
        if (GetRawInputDeviceInfoW(dev, RIDI_DEVICEINFO, &info, &info_size) != static_cast<UINT>(-1) &&
            info.dwType == RIM_TYPEHID) {
          meta.vid = info.hid.dwVendorId;
          meta.pid = info.hid.dwProductId;
          meta.usage_page = info.hid.usUsagePage;
          meta.usage = info.hid.usUsage;
          UINT pp_size = 0;
          if (GetRawInputDeviceInfoW(dev, RIDI_PREPARSEDDATA, nullptr, &pp_size) == 0 &&
              pp_size > 0 && pp_size <= 65536) {
            meta.preparsed.resize(pp_size);
            if (GetRawInputDeviceInfoW(dev, RIDI_PREPARSEDDATA, meta.preparsed.data(), &pp_size) == static_cast<UINT>(-1)) {
              meta.preparsed.clear();
            }
          }
          meta.preparsed_loaded = true;
        }
        it = devices.emplace(dev, std::move(meta)).first;
      }

      const UINT stride = raw->data.hid.dwSizeHid;
      const DWORD count = raw->data.hid.dwCount;
      const std::size_t avail = bytes > offsetof(RAWINPUT, data.hid.bRawData)
                                    ? bytes - offsetof(RAWINPUT, data.hid.bRawData)
                                    : 0;
      for (DWORD i = 0; i < count; ++i) {
        const std::size_t off = static_cast<std::size_t>(i) * stride;
        if (off + stride > avail) break;
        if (const auto guide_button = parse_report(it->second, raw->data.hid.bRawData + off, stride)) {
          hid_pressed[dev] = *guide_button;
          update_combined();
        }
      }
    }
  };

  static LRESULT CALLBACK raw_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
      const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
      return TRUE;
    }
    if (msg == WM_INPUT) {
      if (auto* st = reinterpret_cast<RawHidState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
        st->handle_raw_input(reinterpret_cast<HRAWINPUT>(lp));
      }
      return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
  }

  void run() noexcept {
    thread_id.store(GetCurrentThreadId(), std::memory_order_release);
    HMODULE xinput_mod = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xinput_mod) xinput_mod = LoadLibraryExW(L"xinput1_3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    XInputGetStateExFn get_state_ex = nullptr;
    if (xinput_mod) {
      get_state_ex = reinterpret_cast<XInputGetStateExFn>(GetProcAddress(xinput_mod, MAKEINTRESOURCEA(100)));
    }
    HMODULE hid_mod = LoadLibraryExW(L"hid.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HidPGetUsagesFn hidp_get_usages = nullptr;
    if (hid_mod) {
      hidp_get_usages = reinterpret_cast<HidPGetUsagesFn>(GetProcAddress(hid_mod, "HidP_GetUsages"));
    }

    RawHidState state{};
    state.self = this;
    state.hidp_get_usages = hidp_get_usages;

    static constexpr wchar_t kRawClass[] = L"OpenXMBGuideRawInput";
    WNDCLASSW wc{};
    wc.lpfnWndProc = &raw_wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kRawClass;
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, kRawClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, &state);
    bool registered_consumer_raw = false;
    if (hwnd) {
      // NEVER register Generic Desktop Gamepad (0x01/0x05) or Joystick (0x01/0x04) here!
      // Win32 RegisterRawInputDevices is per-process: registering 0x01/0x05 or 0x01/0x04
      // overwrites SDL2's RAWINPUT target HWND and breaks all controller navigation in
      // OpenXMB / In-Game XMB. SDL2 (with SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1)
      // already receives gamepad/joystick reports; we only register Consumer Control
      // (0x0C/0x01) for Bluetooth Xbox/8BitDo AC Home (0x0223), and only if unclaimed.
      bool consumer_already_claimed = false;
      UINT reg_count = 0;
      if (GetRegisteredRawInputDevices(nullptr, &reg_count, sizeof(RAWINPUTDEVICE)) == 0 && reg_count > 0) {
        std::vector<RAWINPUTDEVICE> existing(reg_count);
        if (GetRegisteredRawInputDevices(existing.data(), &reg_count, sizeof(RAWINPUTDEVICE)) != static_cast<UINT>(-1)) {
          for (UINT i = 0; i < reg_count; ++i) {
            if (existing[i].usUsagePage == 0x0CU && existing[i].usUsage == 0x01U) {
              consumer_already_claimed = true;
              break;
            }
          }
        }
      }
      if (!consumer_already_claimed) {
        RAWINPUTDEVICE rid{0x0C, 0x01, RIDEV_INPUTSINK, hwnd};
        registered_consumer_raw = RegisterRawInputDevices(&rid, 1, sizeof(RAWINPUTDEVICE)) != FALSE;
      }
    }

    active.store(true, std::memory_order_release);
    while (!stop_flag.load(std::memory_order_acquire)) {
      if (get_state_ex) {
        bool changed = false;
        for (DWORD slot = 0; slot < 4; ++slot) {
          XInputStateEx xst{};
          const bool pressed = (get_state_ex(slot, &xst) == ERROR_SUCCESS) && ((xst.Gamepad.wButtons & 0x0400U) != 0);
          if (state.xinput_pressed[slot] != pressed) {
            state.xinput_pressed[slot] = pressed;
            changed = true;
          }
        }
        if (changed) state.update_combined();
      }
      if (hwnd) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
          if (msg.message == WM_QUIT) {
            stop_flag.store(true, std::memory_order_release);
            break;
          }
          DispatchMessageW(&msg);
        }
        if (!stop_flag.load(std::memory_order_acquire)) {
          MsgWaitForMultipleObjects(0, nullptr, FALSE, 12, QS_ALLINPUT);
        }
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
      }
    }

    if (hwnd) {
      if (registered_consumer_raw) {
        RAWINPUTDEVICE rid{0x0C, 0x01, RIDEV_REMOVE, nullptr};
        RegisterRawInputDevices(&rid, 1, sizeof(RAWINPUTDEVICE));
      }
      DestroyWindow(hwnd);
    }
    if (hid_mod) FreeLibrary(hid_mod);
    if (xinput_mod) FreeLibrary(xinput_mod);
    active.store(false, std::memory_order_release);
    thread_id.store(0, std::memory_order_release);
  }

  bool start() noexcept {
    if (worker.joinable()) return active.load(std::memory_order_acquire);
    {
      std::lock_guard lock(mutex);
      first = size = 0;
      accepting = true;
    }
    stop_flag.store(false, std::memory_order_release);
    try {
      worker = std::thread(&Impl::run, this);
      return true;
    } catch (...) {
      return false;
    }
  }

  void stop() noexcept {
    {
      std::lock_guard lock(mutex);
      accepting = false;
      first = size = 0;
    }
    stop_flag.store(true, std::memory_order_release);
    const DWORD tid = thread_id.load(std::memory_order_acquire);
    if (tid != 0) PostThreadMessageW(tid, WM_QUIT, 0, 0);
    if (worker.joinable()) worker.join();
  }
#else
  bool start() noexcept { return false; }
  void stop() noexcept {}
#endif
};

BackgroundGuideWatcher::BackgroundGuideWatcher() noexcept = default;
BackgroundGuideWatcher::~BackgroundGuideWatcher() { stop(); }
bool BackgroundGuideWatcher::start() noexcept {
  try {
    if (!impl_) impl_ = std::make_unique<Impl>();
    return impl_->start();
  } catch (...) {
    stop();
    return false;
  }
}
void BackgroundGuideWatcher::stop() noexcept {
  if (impl_) impl_->stop();
}
bool BackgroundGuideWatcher::running() const noexcept {
#ifdef _WIN32
  return impl_ && impl_->active.load(std::memory_order_acquire);
#else
  return false;
#endif
}
std::vector<GuideButtonEvent> BackgroundGuideWatcher::drain() {
  std::vector<GuideButtonEvent> out;
  if (!impl_) return out;
  std::lock_guard lock(impl_->mutex);
  out.reserve(impl_->size);
  for (std::size_t i = 0; i < impl_->size; ++i)
    out.push_back(impl_->events[(impl_->first + i) % Impl::capacity]);
  impl_->first = impl_->size = 0;
  return out;
}

std::string patch_vdf_section_key(const std::string& content, const std::string& section_name,
                                  const std::string& key, const std::string& value) {
  const bool crlf = content.find("\r\n") != std::string::npos;
  const std::string nl = crlf ? "\r\n" : "\n";
  const std::string sec_tok = "\"" + section_name + "\"";
  const std::string key_tok = "\"" + key + "\"";

  std::vector<std::string> lines;
  std::size_t pos = 0;
  while (pos <= content.size()) {
    const auto end = content.find('\n', pos);
    if (end == std::string::npos) {
      if (pos < content.size()) lines.push_back(content.substr(pos));
      break;
    }
    std::string line = content.substr(pos, end - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(std::move(line));
    pos = end + 1;
  }

  bool wait_brace = false;
  bool in_section = false;
  int depth = 0;
  std::size_t section_open_line = std::string::npos;
  std::size_t found_key_line = std::string::npos;
  std::string section_indent = "\t\t";

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto t = trim(lines[i]);
    if (!in_section) {
      if (wait_brace) {
        if (t == "{") {
          in_section = true;
          depth = 1;
          section_open_line = i;
          const auto lead = lines[i].find('{');
          section_indent = (lead == std::string::npos ? "" : lines[i].substr(0, lead)) + "\t";
          wait_brace = false;
          continue;
        }
        wait_brace = false;
      }
      if (t == sec_tok) {
        wait_brace = true;
      }
    } else {
      if (t == "{") { ++depth; continue; }
      if (t == "}") {
        --depth;
        if (depth <= 0) break;
        continue;
      }
      if (depth == 1 && t.starts_with(key_tok)) {
        found_key_line = i;
        break;
      }
    }
  }

  const std::string replacement = section_indent + key_tok + "\t\t\"" + value + "\"";
  if (found_key_line != std::string::npos) {
    const auto lead = lines[found_key_line].find('"');
    const std::string ind = lead == std::string::npos ? section_indent : lines[found_key_line].substr(0, lead);
    lines[found_key_line] = ind + key_tok + "\t\t\"" + value + "\"";
  } else if (section_open_line != std::string::npos) {
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(section_open_line + 1), replacement);
  } else {
    return content;
  }

  std::ostringstream out;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    out << lines[i];
    if (i + 1 < lines.size() || (!content.empty() && content.back() == '\n')) out << nl;
  }
  return out.str();
}

GuideTakeoverStatus inspect_guide_takeover() {
  GuideTakeoverStatus st{};
#ifdef _WIN32
  st.supported = true;
  st.game_bar_claims_guide = game_bar_guide_enabled();
  if (const auto root = find_steam_root()) {
    st.steam_found = true;
    st.steam_running = is_steam_process_running();
    bool all_configured = true;
    std::error_code ec;
    const auto global_cfg = *root / "config" / "config.vdf";
    if (fs::is_regular_file(global_cfg, ec) && !ec) {
      if (fs::is_regular_file(fs::path(global_cfg).concat(".openxmb-backup"), ec)) st.backup_present = true;
      if (const auto txt = read_text_file(global_cfg)) {
        // Modern Steam reads Controller_CheckGuideButton (UI: controller_guide_button_focus_steam)
        // and SteamController_Enable_Chord (UI: controller_enable_chord).
        if (!vdf_section_has_zero(*txt, "InstallConfigStore", "Controller_CheckGuideButton") &&
            !vdf_section_has_zero(*txt, "Steam", "Controller_CheckGuideButton")) {
          all_configured = false;
        }
      }
    }
    if (read_steam_reg_startup_mode() == 4u) {
      // StartupMode == 4 launches Steam into Big Picture Mode on restart.
      all_configured = false;
    }
    const auto locals = steam_localconfigs(*root);
    if (locals.empty()) all_configured = false;
    for (const auto& vdf : locals) {
      if (fs::is_regular_file(fs::path(vdf).concat(".openxmb-backup"), ec)) st.backup_present = true;
      if (const auto txt = read_text_file(vdf)) {
        if (!vdf_section_has_zero(*txt, "system", "EnableGameOverlay") ||
            !vdf_section_has_zero(*txt, "system", "InGameOverlayEnabled") ||
            !vdf_section_has_zero(*txt, "UserLocalConfigStore", "Controller_CheckGuideButton")) {
          all_configured = false;
        }
      } else {
        all_configured = false;
      }
    }
    st.steam_claims_guide = !all_configured;
  }
#endif
  return st;
}

GuideTakeoverResult apply_guide_takeover(bool restart_steam_if_running) {
#ifdef _WIN32
  GuideTakeoverResult res{};
  const bool gb_ok = set_game_bar_guide(false);
  const auto root = find_steam_root();
  if (!root) {
    res.success = gb_ok;
    res.message = gb_ok ? "Disabled Xbox Game Bar Guide hook. Steam installation not found."
                        : "Could not update Xbox Game Bar Guide setting.";
    return res;
  }

  const auto steam_exe = *root / "steam.exe";
  const bool was_running = is_steam_process_running();
  if (was_running && restart_steam_if_running && fs::is_regular_file(steam_exe)) {
    // Steam flushes config.vdf and localconfig.vdf on shutdown, so wait up to 15 s
    // for steam.exe to exit completely before patching.
    static_cast<void>(run_steam_args(steam_exe, L"-shutdown"));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (is_steam_process_running() && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
  }

  auto backup_and_patch = [](const fs::path& file, const std::function<std::string(const std::string&)>& fn) -> bool {
    const auto orig = read_text_file(file);
    if (!orig) return false;
    auto bak = file;
    bak += ".openxmb-backup";
    std::error_code ec;
    if (!fs::exists(bak, ec)) {
      fs::copy_file(file, bak, fs::copy_options::none, ec);
    }
    const auto updated = fn(*orig);
    if (updated == *orig) return true;
    return write_text_file_atomic(file, updated);
  };

  bool ok = gb_ok;
  // Clear HKCU\Software\Valve\Steam\StartupMode (4 = Big Picture) so restarting
  // Steam silently NEVER pops up Steam / Big Picture over OpenXMB!
  static_cast<void>(set_steam_reg_startup_mode(0u, true));
  const auto global_cfg = *root / "config" / "config.vdf";
  std::error_code ec;
  if (fs::is_regular_file(global_cfg, ec) && !ec) {
    ok = backup_and_patch(global_cfg, [](const std::string& s) {
      // Real Steam client setting keys (from steamui.dll CClientSettings):
      // controller_guide_button_focus_steam -> Controller_CheckGuideButton
      // controller_enable_chord -> SteamController_Enable_Chord
      auto out = patch_vdf_section_key(s, "InstallConfigStore", "Controller_CheckGuideButton", "0");
      out = patch_vdf_section_key(out, "InstallConfigStore", "SteamController_Enable_Chord", "0");
      out = patch_vdf_section_key(out, "Steam", "Controller_CheckGuideButton", "0");
      out = patch_vdf_section_key(out, "Steam", "SteamController_Enable_Chord", "0");
      out = patch_vdf_section_key(out, "Steam", "GuideButtonFocusesSteam", "0");
      out = patch_vdf_section_key(out, "Steam", "ControllerGuideButtonFocusesSteam", "0");
      out = patch_vdf_section_key(out, "Steam", "StartupMode", "0");
      out = patch_vdf_section_key(out, "Steam", "BigPictureInForeground", "0");
      out = patch_vdf_section_key(out, "BigPicture", "GuideButtonFocusesSteam", "0");
      return out;
    }) && ok;
  }
  for (const auto& vdf : steam_localconfigs(*root)) {
    ok = backup_and_patch(vdf, [](const std::string& s) {
      auto out = patch_vdf_section_key(s, "UserLocalConfigStore", "Controller_CheckGuideButton", "0");
      out = patch_vdf_section_key(out, "UserLocalConfigStore", "SteamController_Enable_Chord", "0");
      out = patch_vdf_section_key(out, "system", "InGameOverlayEnabled", "0");
      out = patch_vdf_section_key(out, "system", "EnableGameOverlay", "0");
      out = patch_vdf_section_key(out, "system", "Controller_CheckGuideButton", "0");
      out = patch_vdf_section_key(out, "system", "SteamController_Enable_Chord", "0");
      out = patch_vdf_section_key(out, "system", "StartupMode", "0");
      out = patch_vdf_section_key(out, "system", "GuideButtonFocusesSteam", "0");
      out = patch_vdf_section_key(out, "Steam", "GuideButtonFocusesSteam", "0");
      out = patch_vdf_section_key(out, "Steam", "ControllerGuideButtonFocusesSteam", "0");
      return out;
    }) && ok;
  }

  const HWND previous_fg = GetForegroundWindow();
  if (was_running && restart_steam_if_running && fs::is_regular_file(steam_exe)) {
    res.steam_restarted = run_steam_args(steam_exe, L"-silent -nofriendsui");
    if (previous_fg && IsWindow(previous_fg)) {
      SetForegroundWindow(previous_fg);
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
      if (IsWindow(previous_fg) && GetForegroundWindow() != previous_fg) {
        SetForegroundWindow(previous_fg);
      }
    }
  }
  res.success = ok;
  res.message = ok ? (res.steam_restarted
                          ? "Guide button configured for In-Game XMB and Steam restarted silently."
                          : "Guide button configured for In-Game XMB.")
                   : "Some Steam or Windows Guide settings could not be updated.";
  return res;
#else
  (void)restart_steam_if_running;
  return {false, false, "Automatic Guide takeover is only needed on Windows."};
#endif
}

GuideTakeoverResult restore_guide_takeover(bool restart_steam_if_running) {
#ifdef _WIN32
  GuideTakeoverResult res{};
  const bool gb_ok = set_game_bar_guide(true);
  const auto root = find_steam_root();
  if (!root) {
    res.success = gb_ok;
    res.message = "Restored Xbox Game Bar Guide setting.";
    return res;
  }
  const auto steam_exe = *root / "steam.exe";
  const bool was_running = is_steam_process_running();
  if (was_running && restart_steam_if_running && fs::is_regular_file(steam_exe)) {
    static_cast<void>(run_steam_args(steam_exe, L"-shutdown"));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (is_steam_process_running() && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
  }

  auto restore_file = [](const fs::path& file) {
    auto bak = file;
    bak += ".openxmb-backup";
    std::error_code ec;
    if (fs::is_regular_file(bak, ec) && !ec) {
      fs::copy_file(bak, file, fs::copy_options::overwrite_existing, ec);
      if (!ec) fs::remove(bak, ec);
    }
  };
  restore_steam_reg_startup_mode();
  restore_file(*root / "config" / "config.vdf");
  for (const auto& vdf : steam_localconfigs(*root)) restore_file(vdf);

  if (was_running && restart_steam_if_running && fs::is_regular_file(steam_exe)) {
    res.steam_restarted = run_steam_args(steam_exe, L"-silent");
  }
  res.success = gb_ok;
  res.message = "Restored original Steam and Windows Guide button settings.";
  return res;
#else
  (void)restart_steam_if_running;
  return {false, false, "Nothing to restore on this platform."};
#endif
}

} // namespace openxmb::integrations
