#include "openxmb/desktop/remote_play.hpp"
#include "openxmb/integrations/desktop.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <regex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef OPENXMB_HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

namespace openxmb::desktop::remote_play {
namespace {
namespace fs = std::filesystem;

std::string to_lower(std::string_view s) {
  std::string out(s);
  std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

std::string trim(std::string_view s) {
  std::size_t a = 0;
  while(a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  std::size_t b = s.size();
  while(b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return std::string(s.substr(a, b - a));
}

bool path_exists(const fs::path& p) {
  std::error_code ec;
  return !p.empty() && fs::exists(p, ec) && !ec;
}

bool is_file(const fs::path& p) {
  std::error_code ec;
  return !p.empty() && fs::is_regular_file(p, ec) && !ec;
}

std::uint16_t read_sunshine_port(const fs::path& conf_path) {
  std::ifstream in(conf_path);
  if(!in) return 47990;
  std::string line;
  while(std::getline(in, line)) {
    const auto trimmed = trim(line);
    if(trimmed.empty() || trimmed[0] == '#') continue;
    const auto eq = trimmed.find('=');
    if(eq == std::string::npos) continue;
    const auto key = trim(std::string_view(trimmed).substr(0, eq));
    if(key == "port") {
      try {
        const auto base = std::stoul(trim(std::string_view(trimmed).substr(eq + 1)));
        // Sunshine web UI port is base port + 1 (default 47989 + 1 = 47990).
        if(base >= 1024 && base <= 65500) return static_cast<std::uint16_t>(base + 1);
      } catch(...) {}
    }
  }
  return 47990;
}

#ifdef _WIN32
std::wstring widen_utf8(std::string_view s) {
  if(s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if(n <= 0) return {};
  std::wstring out(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
  return out;
}

std::wstring quote_win_arg(const std::wstring& arg) {
  if(arg.empty()) return L"\"\"";
  if(arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
  std::wstring out = L"\"";
  for(wchar_t c : arg) {
    if(c == L'"') out += L"\\\"";
    else out += c;
  }
  out += L"\"";
  return out;
}

bool is_process_running_win(std::wstring_view exe_name) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if(snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  bool found = false;
  if(Process32FirstW(snap, &pe)) {
    do {
      if(_wcsicmp(pe.szExeFile, exe_name.data()) == 0) {
        found = true;
        break;
      }
    } while(Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  return found;
}
#endif

struct CommandOutput {
  bool launched{};
  int exit_code{-1};
  std::string output;
};

CommandOutput run_process_capture(const fs::path& exe, const std::vector<std::string>& args,
                                  unsigned timeout_seconds,
                                  const std::function<void(std::string_view)>& on_chunk = {},
                                  const std::function<bool()>& should_cancel = {}) {
  CommandOutput res;
  if(!is_file(exe)) return res;

#ifdef _WIN32
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE read_pipe = nullptr, write_pipe = nullptr;
  if(!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) return res;
  SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

  std::wstring cmd = quote_win_arg(exe.wstring());
  for(const auto& a : args) cmd += L" " + quote_win_arg(widen_utf8(a));

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = write_pipe;
  si.hStdError = write_pipe;

  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
  mutable_cmd.push_back(L'\0');
  const BOOL ok = CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(write_pipe);
  if(!ok) {
    CloseHandle(read_pipe);
    return res;
  }
  res.launched = true;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
  std::array<char, 4096> buf{};
  bool done = false;
  while(!done) {
    DWORD avail = 0;
    while(PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
      DWORD got = 0;
      const DWORD want = static_cast<DWORD>(std::min<std::size_t>(avail, buf.size()));
      if(ReadFile(read_pipe, buf.data(), want, &got, nullptr) && got > 0) {
        res.output.append(buf.data(), got);
        if(on_chunk) on_chunk(std::string_view(buf.data(), got));
      } else {
        break;
      }
    }
    const DWORD wait = WaitForSingleObject(pi.hProcess, 40);
    if(wait == WAIT_OBJECT_0) {
      done = true;
    } else if((should_cancel && should_cancel()) || std::chrono::steady_clock::now() >= deadline) {
      TerminateProcess(pi.hProcess, 1);
      WaitForSingleObject(pi.hProcess, 1000);
      done = true;
    }
  }
  // Drain remaining bytes
  DWORD avail = 0;
  while(PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(std::min<std::size_t>(avail, buf.size()));
    if(ReadFile(read_pipe, buf.data(), want, &got, nullptr) && got > 0) {
      res.output.append(buf.data(), got);
      if(on_chunk) on_chunk(std::string_view(buf.data(), got));
    } else {
      break;
    }
  }
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  res.exit_code = static_cast<int>(code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  CloseHandle(read_pipe);
#else
  int pipefd[2]{-1, -1};
  if(pipe(pipefd) != 0) return res;
  const pid_t pid = fork();
  if(pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return res;
  }
  if(pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    dup2(pipefd[1], STDERR_FILENO);
    close(pipefd[1]);
    std::vector<std::string> storage;
    storage.push_back(exe.string());
    storage.insert(storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for(auto& s : storage) argv.push_back(s.data());
    argv.push_back(nullptr);
    execv(exe.c_str(), argv.data());
    _exit(127);
  }
  close(pipefd[1]);
  fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
  res.launched = true;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
  std::array<char, 4096> buf{};
  int status = 0;
  bool exited = false;
  while(!exited) {
    const ssize_t got = read(pipefd[0], buf.data(), buf.size());
    if(got > 0) {
      res.output.append(buf.data(), static_cast<std::size_t>(got));
      if(on_chunk) on_chunk(std::string_view(buf.data(), static_cast<std::size_t>(got)));
    }
    const pid_t w = waitpid(pid, &status, WNOHANG);
    if(w == pid) {
      exited = true;
    } else if((should_cancel && should_cancel()) || std::chrono::steady_clock::now() >= deadline) {
      kill(pid, SIGTERM);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      exited = true;
    } else if(got <= 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
  }
  for(;;) {
    const ssize_t got = read(pipefd[0], buf.data(), buf.size());
    if(got <= 0) break;
    res.output.append(buf.data(), static_cast<std::size_t>(got));
    if(on_chunk) on_chunk(std::string_view(buf.data(), static_cast<std::size_t>(got)));
  }
  close(pipefd[0]);
  res.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
  return res;
}

bool extract_archive_bytes(const std::string& bytes, const fs::path& dest, std::string& error) {
#ifdef OPENXMB_HAVE_LIBARCHIVE
  struct archive* a = archive_read_new();
  if(!a) { error = "Could not initialize archive reader."; return false; }
  archive_read_support_format_all(a);
  archive_read_support_filter_all(a);
  if(archive_read_open_memory(a, bytes.data(), bytes.size()) != ARCHIVE_OK) {
    error = "Failed to open Moonlight archive.";
    archive_read_free(a);
    return false;
  }
  std::error_code ec;
  fs::create_directories(dest, ec);
  struct archive_entry* entry = nullptr;
  while(archive_read_next_header(a, &entry) == ARCHIVE_OK) {
    const char* raw_path = archive_entry_pathname(entry);
    if(!raw_path || !*raw_path) continue;
    const fs::path rel = fs::u8path(raw_path).lexically_normal();
    if(rel.is_absolute() || (!rel.empty() && *rel.begin() == "..")) continue;
    const fs::path target = dest / rel;
    if(archive_entry_filetype(entry) == AE_IFDIR) {
      fs::create_directories(target, ec);
      continue;
    }
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    if(!out) {
      error = "Could not write extracted Moonlight file.";
      archive_read_free(a);
      return false;
    }
    const void* buff = nullptr;
    std::size_t size = 0;
    la_int64_t offset = 0;
    while(archive_read_data_block(a, &buff, &size, &offset) == ARCHIVE_OK) {
      if(size > 0) out.write(static_cast<const char*>(buff), static_cast<std::streamsize>(size));
    }
  }
  archive_read_free(a);
  return true;
#else
  (void)bytes; (void)dest;
  error = "Archive extraction is unavailable in this build.";
  return false;
#endif
}

fs::path find_moonlight_binary_in_dir(const fs::path& dir) {
  std::error_code ec;
  if(!fs::is_directory(dir, ec) || ec) return {};
  for(const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
    if(ec) break;
    if(!entry.is_regular_file(ec)) continue;
    const auto name = to_lower(entry.path().filename().string());
#ifdef _WIN32
    if(name == "moonlight.exe") return entry.path();
#elif defined(__APPLE__)
    if(name == "moonlight" && entry.path().parent_path().filename() == "MacOS") return entry.path();
#else
    if(name == "moonlight" || name == "moonlight-qt" || name.ends_with(".appimage")) return entry.path();
#endif
  }
  return {};
}
} // namespace

fs::path default_sunshine_apps_path(const fs::path& sunshine_exe) {
#ifdef _WIN32
  if(!sunshine_exe.empty()) {
    const auto beside = sunshine_exe.parent_path() / "config" / "apps.json";
    if(path_exists(beside.parent_path())) return beside;
  }
  const fs::path pf = fs::u8path("C:/Program Files/Sunshine/config/apps.json");
  if(path_exists(pf.parent_path())) return pf;
  if(const char* appdata = std::getenv("APPDATA"); appdata && *appdata) {
    return fs::u8path(appdata) / "Sunshine" / "apps.json";
  }
  return pf;
#else
  (void)sunshine_exe;
  if(const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
    return fs::u8path(xdg) / "sunshine" / "apps.json";
  }
  if(const char* home = std::getenv("HOME"); home && *home) {
    return fs::u8path(home) / ".config" / "sunshine" / "apps.json";
  }
  return fs::path("sunshine/apps.json");
#endif
}

bool probe_sunshine_running(std::uint16_t port) {
#ifdef _WIN32
  if(is_process_running_win(L"sunshine.exe")) return true;
#endif
  HttpRequest req;
  req.url = "https://127.0.0.1:" + std::to_string(port) + "/";
  req.timeout_seconds = 1;
  const auto resp = http_local_request(req);
  return resp.status > 0;
}

bool is_openxmb_in_sunshine_apps(const fs::path& apps_json, const fs::path& openxmb_exe) {
  std::ifstream in(apps_json);
  if(!in) return false;
  const auto doc = nlohmann::json::parse(in, nullptr, false);
  if(doc.is_discarded() || !doc.contains("apps") || !doc["apps"].is_array()) return false;
  const auto exe_lower = openxmb_exe.empty() ? std::string{} : to_lower(openxmb_exe.string());
  for(const auto& app : doc["apps"]) {
    if(!app.is_object()) continue;
    if(to_lower(app.value("name", std::string{})) == "openxmb") return true;
    if(!exe_lower.empty() && to_lower(app.value("cmd", std::string{})).find(exe_lower) != std::string::npos) return true;
  }
  return false;
}

bool add_openxmb_to_sunshine_apps(const fs::path& apps_json, const fs::path& openxmb_exe, std::string& error) {
  if(apps_json.empty()) { error = "Sunshine configuration path is unavailable."; return false; }
  nlohmann::json doc = nlohmann::json::object();
  if(is_file(apps_json)) {
    std::ifstream in(apps_json);
    auto parsed = nlohmann::json::parse(in, nullptr, false);
    if(!parsed.is_discarded() && parsed.is_object()) doc = std::move(parsed);
  }
  if(!doc.contains("env") || !doc["env"].is_object()) doc["env"] = nlohmann::json::object();
  if(!doc.contains("apps") || !doc["apps"].is_array()) doc["apps"] = nlohmann::json::array();

  const std::string cmd = "\"" + openxmb_exe.string() + "\"";
  const std::string workdir = openxmb_exe.parent_path().string();

  bool updated = false;
  for(auto& app : doc["apps"]) {
    if(app.is_object() && to_lower(app.value("name", std::string{})) == "openxmb") {
      app["cmd"] = cmd;
      app["working-dir"] = workdir;
      app["auto-detach"] = true;
      updated = true;
      break;
    }
  }
  if(!updated) {
    doc["apps"].push_back({
        {"name", "OpenXMB"},
        {"output", ""},
        {"cmd", cmd},
        {"working-dir", workdir},
        {"auto-detach", true},
    });
  }

  std::error_code ec;
  fs::create_directories(apps_json.parent_path(), ec);
  const fs::path tmp = apps_json.string() + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if(!out) {
      error = "Could not write Sunshine apps.json. Check file permissions (on Windows, Sunshine in Program Files may require administrator rights).";
      return false;
    }
    const std::string text = doc.dump(4) + "\n";
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if(!out.good()) {
      error = "Failed writing Sunshine apps.json.";
      return false;
    }
  }
  fs::rename(tmp, apps_json, ec);
  if(ec) {
    fs::remove(apps_json, ec);
    ec.clear();
    fs::rename(tmp, apps_json, ec);
    if(ec) {
      fs::remove(tmp, ec);
      error = "Could not update Sunshine apps.json (permission denied).";
      return false;
    }
  }
  return true;
}

SunshineStatus detect_sunshine(const fs::path& openxmb_exe) {
  SunshineStatus status;
  if(auto found = openxmb::integrations::find_executable("sunshine"); found && is_file(*found)) {
    status.executable = *found;
  } else {
#ifdef _WIN32
    for(const char* p : {"C:/Program Files/Sunshine/sunshine.exe", "C:/Program Files (x86)/Sunshine/sunshine.exe"}) {
      if(is_file(fs::u8path(p))) { status.executable = fs::u8path(p); break; }
    }
#elif defined(__APPLE__)
    for(const char* p : {"/Applications/Sunshine.app/Contents/MacOS/sunshine", "/opt/homebrew/bin/sunshine", "/usr/local/bin/sunshine"}) {
      if(is_file(fs::u8path(p))) { status.executable = fs::u8path(p); break; }
    }
#else
    for(const char* p : {"/usr/bin/sunshine", "/usr/local/bin/sunshine"}) {
      if(is_file(fs::u8path(p))) { status.executable = fs::u8path(p); break; }
    }
#endif
  }
  status.installed = !status.executable.empty();
  status.apps_json = default_sunshine_apps_path(status.executable);
  const fs::path conf = status.apps_json.parent_path() / "sunshine.conf";
  if(is_file(conf)) status.web_port = read_sunshine_port(conf);
  if(status.installed) {
    status.running = probe_sunshine_running(status.web_port);
    status.openxmb_registered = is_openxmb_in_sunshine_apps(status.apps_json, openxmb_exe);
  }
  return status;
}

bool start_sunshine_host(const SunshineStatus& status, std::string& error) {
  if(!status.installed || status.executable.empty()) {
    error = "Sunshine is not installed on this computer.";
    return false;
  }
#ifdef _WIN32
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  std::wstring cmd = quote_win_arg(status.executable.wstring());
  std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
  mutable_cmd.push_back(L'\0');
  const std::wstring workdir = status.executable.parent_path().wstring();
  if(!CreateProcessW(status.executable.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE,
                     DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW,
                     nullptr, workdir.empty() ? nullptr : workdir.c_str(), &si, &pi)) {
    error = "Could not start Sunshine.";
    return false;
  }
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return true;
#else
  const pid_t pid = fork();
  if(pid < 0) { error = "Could not start Sunshine."; return false; }
  if(pid == 0) {
    setsid();
    execl(status.executable.c_str(), status.executable.c_str(), static_cast<char*>(nullptr));
    _exit(127);
  }
  return true;
#endif
}

bool stop_sunshine_host(std::string& error) {
#ifdef _WIN32
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if(snap == INVALID_HANDLE_VALUE) { error = "Could not inspect running processes."; return false; }
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  bool terminated = false;
  if(Process32FirstW(snap, &pe)) {
    do {
      if(_wcsicmp(pe.szExeFile, L"sunshine.exe") == 0) {
        if(HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID)) {
          if(TerminateProcess(h, 0)) terminated = true;
          CloseHandle(h);
        }
      }
    } while(Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  if(!terminated) {
    error = "Sunshine is either not running or running as an elevated system service.";
    return false;
  }
  return true;
#else
  if(std::system("pkill -x sunshine >/dev/null 2>&1") != 0) {
    error = "Sunshine is not running or could not be stopped.";
    return false;
  }
  return true;
#endif
}

PinResult submit_sunshine_pin(std::string_view pin, std::string_view device_name, std::uint16_t port,
                              std::string_view basic_auth_header,
                              const std::function<HttpResponse(const HttpRequest&, const std::string&)>& transport) {
  PinResult out;
  const std::string clean_pin = trim(pin);
  if(clean_pin.size() != 4 || !std::ranges::all_of(clean_pin, [](unsigned char c) { return std::isdigit(c) != 0; })) {
    out.message = "Enter the 4-digit PIN displayed on the remote device.";
    return out;
  }
  const std::string name = trim(device_name).empty() ? std::string("OpenXMB Client") : trim(device_name);

  HttpRequest req;
  req.url = "https://127.0.0.1:" + std::to_string(port) + "/api/pin";
  req.timeout_seconds = 8;
  req.headers.push_back("Content-Type: application/json");
  if(!basic_auth_header.empty()) {
    req.headers.push_back("Authorization: " + std::string(basic_auth_header));
  }
  const nlohmann::json payload{{"pin", clean_pin}, {"name", name}};
  const auto resp = transport ? transport(req, payload.dump()) : http_local_request(req, payload.dump());
  if(resp.status == 401 || resp.status == 403) {
    out.needs_auth = true;
    out.message = "Sunshine requires your web UI login to pair a device. Open the Sunshine pairing page in the browser to complete registration.";
    return out;
  }
  if(!resp.success) {
    out.message = resp.error.empty() ? "Could not send PIN to Sunshine. Ensure Sunshine is running." : resp.error;
    return out;
  }
  const auto json = nlohmann::json::parse(resp.body, nullptr, false);
  if(!json.is_discarded() && json.is_object() && json.contains("status")) {
    if(json["status"].is_boolean() && !json["status"].get<bool>()) {
      out.message = "Sunshine rejected the PIN. Confirm the code on the remote device and try again.";
      return out;
    }
  }
  out.ok = true;
  out.message = "Registration completed.";
  return out;
}

MoonlightStatus detect_moonlight(const fs::path& managed_root) {
  MoonlightStatus status;
  const fs::path managed = managed_root.empty() ? (openxmb::integrations::user_data_directory() / "tools" / "moonlight") : managed_root;
  if(const auto bin = find_moonlight_binary_in_dir(managed); !bin.empty()) {
    status.installed = true;
    status.executable = bin;
    return status;
  }
  for(const char* name : {"moonlight", "moonlight-qt"}) {
    if(auto found = openxmb::integrations::find_executable(name); found && is_file(*found)) {
      status.installed = true;
      status.executable = *found;
      return status;
    }
  }
#ifdef _WIN32
  for(const char* p : {
          "C:/Program Files/Moonlight Game Streaming/Moonlight.exe",
          "C:/Program Files (x86)/Moonlight Game Streaming/Moonlight.exe"}) {
    if(is_file(fs::u8path(p))) {
      status.installed = true;
      status.executable = fs::u8path(p);
      return status;
    }
  }
#elif defined(__APPLE__)
  for(const char* p : {"/Applications/Moonlight.app/Contents/MacOS/Moonlight"}) {
    if(is_file(fs::u8path(p))) {
      status.installed = true;
      status.executable = fs::u8path(p);
      return status;
    }
  }
#endif
  return status;
}

std::string current_moonlight_platform() {
#ifdef _WIN32
  return "windows";
#elif defined(__APPLE__)
  return "macos";
#else
  return "linux";
#endif
}

std::string current_moonlight_arch() {
#if defined(__aarch64__) || defined(_M_ARM64)
  return "arm64";
#else
  return "x64";
#endif
}

std::optional<MoonlightRelease> parse_moonlight_release_json(std::string_view body, std::string_view platform,
                                                             std::string_view arch, std::string& error) {
  const auto doc = nlohmann::json::parse(body, nullptr, false);
  if(doc.is_discarded() || !doc.is_object() || !doc.contains("assets") || !doc["assets"].is_array()) {
    error = "Invalid Moonlight release metadata.";
    return std::nullopt;
  }
  const std::string tag = doc.value("tag_name", std::string{});
  const std::string plat = to_lower(platform);
  const std::string a = to_lower(arch);

  const auto match_asset = [&](const std::function<bool(const std::string&)>& pred) -> std::optional<MoonlightRelease> {
    for(const auto& asset : doc["assets"]) {
      const std::string name = asset.value("name", std::string{});
      const std::string url = asset.value("browser_download_url", std::string{});
      if(name.empty() || url.empty()) continue;
      if(pred(to_lower(name))) {
        MoonlightRelease rel;
        rel.version = tag;
        rel.asset_name = name;
        rel.download_url = url;
        rel.size = asset.value("size", std::uint64_t{0});
        return rel;
      }
    }
    return std::nullopt;
  };

  if(plat == "windows") {
    if(auto m = match_asset([&](const std::string& n) {
         return n.find("portable") != std::string::npos && n.find(a == "arm64" ? "arm64" : "x64") != std::string::npos && n.ends_with(".zip");
       })) return m;
    if(auto m = match_asset([](const std::string& n) { return n.find("portable") != std::string::npos && n.ends_with(".zip"); })) return m;
  } else if(plat == "linux") {
    if(auto m = match_asset([](const std::string& n) { return n.ends_with(".appimage"); })) return m;
  } else if(plat == "macos") {
    if(auto m = match_asset([](const std::string& n) { return n.ends_with(".dmg"); })) return m;
  }
  error = "No compatible Moonlight package was found for this platform.";
  return std::nullopt;
}

std::optional<MoonlightRelease> fetch_moonlight_release(std::string_view platform, std::string_view arch,
                                                        const HttpTransport& transport, std::string& error) {
  HttpRequest req;
  req.url = "https://api.github.com/repos/moonlight-stream/moonlight-qt/releases/latest";
  req.headers.push_back("Accept: application/vnd.github+json");
  req.timeout_seconds = 15;
  req.max_redirects = 3;
  const auto resp = transport ? transport(req) : http_get(req);
  if(!resp.success) {
    error = resp.error.empty() ? "Could not check Moonlight releases." : resp.error;
    return std::nullopt;
  }
  return parse_moonlight_release_json(resp.body, platform, arch, error);
}

MoonlightInstallResult install_moonlight(const fs::path& managed_root, const MoonlightRelease& release,
                                         const HttpTransport& transport, const ProgressCallback& progress) {
  MoonlightInstallResult res;
  if(release.download_url.empty()) { res.error = "Missing Moonlight download URL."; return res; }
  if(progress && !progress("Downloading Moonlight...", 0, release.size)) {
    res.error = "Download was canceled.";
    return res;
  }
  HttpRequest req;
  req.url = release.download_url;
  req.max_bytes = 220u * 1024u * 1024u;
  req.timeout_seconds = 120;
  req.max_redirects = 5;
  if(progress) {
    req.progress = [&progress](std::uint64_t done, std::uint64_t total) {
      return progress("Downloading Moonlight...", done, total);
    };
  }
  const auto resp = transport ? transport(req) : http_get(req);
  if(!resp.success) {
    res.error = resp.error.empty() ? "Failed to download Moonlight." : resp.error;
    return res;
  }
  if(progress && !progress("Installing Moonlight...", resp.body.size(), resp.body.size())) {
    res.error = "Installation was canceled.";
    return res;
  }

  std::error_code ec;
  fs::create_directories(managed_root, ec);
  const auto lower_name = to_lower(release.asset_name);
  if(lower_name.ends_with(".zip")) {
    const fs::path staging = managed_root.string() + ".staging";
    fs::remove_all(staging, ec);
    if(!extract_archive_bytes(resp.body, staging, res.error)) {
      fs::remove_all(staging, ec);
      return res;
    }
    fs::remove_all(managed_root, ec);
    fs::rename(staging, managed_root, ec);
    if(ec) {
      res.error = "Could not finalize Moonlight installation.";
      return res;
    }
    res.executable = find_moonlight_binary_in_dir(managed_root);
    if(res.executable.empty()) {
      res.error = "Moonlight executable was not found in the downloaded archive.";
      return res;
    }
    res.ok = true;
    return res;
  }

  const fs::path target = managed_root / release.asset_name;
  {
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    if(!out) { res.error = "Could not write Moonlight package."; return res; }
    out.write(resp.body.data(), static_cast<std::streamsize>(resp.body.size()));
    if(!out.good()) { res.error = "Failed writing Moonlight package."; return res; }
  }
#ifndef _WIN32
  if(lower_name.ends_with(".appimage")) {
    fs::permissions(target, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add, ec);
  }
#endif
  res.executable = target;
  res.ok = true;
  return res;
}

fs::path default_hosts_store_path() {
  return openxmb::integrations::user_data_directory() / "remote_play_hosts.json";
}

std::vector<RemoteHost> load_saved_hosts(const fs::path& store_path) {
  std::vector<RemoteHost> out;
  std::ifstream in(store_path);
  if(!in) return out;
  const auto doc = nlohmann::json::parse(in, nullptr, false);
  if(doc.is_discarded() || !doc.is_array()) return out;
  for(const auto& item : doc) {
    if(!item.is_object()) continue;
    RemoteHost host;
    host.id = item.value("id", std::string{});
    host.name = item.value("name", std::string{});
    host.address = item.value("address", std::string{});
    host.paired = item.value("paired", false);
    host.online = item.value("online", false);
    if(item.contains("apps") && item["apps"].is_array()) {
      for(const auto& a : item["apps"]) if(a.is_string()) host.apps.push_back(a.get<std::string>());
    }
    if(!host.address.empty()) {
      if(host.id.empty()) host.id = host.address;
      if(host.name.empty()) host.name = host.address;
      out.push_back(std::move(host));
    }
  }
  return out;
}

bool save_hosts(const fs::path& store_path, const std::vector<RemoteHost>& hosts) {
  std::error_code ec;
  fs::create_directories(store_path.parent_path(), ec);
  nlohmann::json arr = nlohmann::json::array();
  for(const auto& h : hosts) {
    arr.push_back({
        {"id", h.id.empty() ? h.address : h.id},
        {"name", h.name.empty() ? h.address : h.name},
        {"address", h.address},
        {"paired", h.paired},
        {"online", h.online},
        {"apps", h.apps},
    });
  }
  std::ofstream out(store_path, std::ios::binary | std::ios::trunc);
  if(!out) return false;
  const std::string text = arr.dump(2) + "\n";
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  return out.good();
}

StreamSettings stream_settings_from_preferences(const std::function<std::string(const std::string&, const std::string&)>& pref) {
  StreamSettings s;
  if(!pref) return s;
  s.resolution = pref("remoteplay.resolution", "1080p");
  const auto fps_str = pref("remoteplay.fps", "60 fps");
  if(fps_str.find("120") != std::string::npos) s.fps = 120;
  else if(fps_str.find("30") != std::string::npos) s.fps = 30;
  else s.fps = 60;

  const auto br_str = pref("remoteplay.bitrate", "20 Mbps");
  if(br_str.find("150") != std::string::npos) s.bitrate_mbps = 150;
  else if(br_str.find("80") != std::string::npos) s.bitrate_mbps = 80;
  else if(br_str.find("40") != std::string::npos) s.bitrate_mbps = 40;
  else if(br_str.find("10") != std::string::npos) s.bitrate_mbps = 10;
  else s.bitrate_mbps = 20;

  s.codec = pref("remoteplay.codec", "Auto");
  s.controller_passthrough = pref("remoteplay.controller", "On") != "Off";
  return s;
}

std::vector<std::string> build_moonlight_stream_args(const std::string& host_address, const std::string& app_name, const StreamSettings& settings) {
  std::vector<std::string> args;
  args.push_back("stream");
  args.push_back("--fullscreen");
  args.push_back("--quit-after");

  if(settings.resolution == "720p") args.push_back("--720");
  else if(settings.resolution == "1440p") args.push_back("--1440");
  else if(settings.resolution == "4K") args.push_back("--4K");
  else args.push_back("--1080");

  args.push_back("--fps");
  args.push_back(std::to_string(settings.fps == 30 || settings.fps == 60 || settings.fps == 120 ? settings.fps : 60u));

  args.push_back("--bitrate");
  args.push_back(std::to_string(std::clamp(settings.bitrate_mbps, 5u, 200u) * 1000u));

  const auto codec = to_lower(settings.codec);
  if(codec == "h.264" || codec == "h264") { args.push_back("--video-codec"); args.push_back("H.264"); }
  else if(codec == "hevc" || codec == "h.265") { args.push_back("--video-codec"); args.push_back("HEVC"); }
  else if(codec == "av1") { args.push_back("--video-codec"); args.push_back("AV1"); }

  if(settings.controller_passthrough) args.push_back("--multi-controller");
  else args.push_back("--no-multi-controller");

  args.push_back(host_address);
  args.push_back(app_name);
  return args;
}

std::optional<std::string> parse_moonlight_pair_pin(std::string_view output) {
  const std::string text(output);
  static const std::regex pin_re(R"((?:PIN|pin)[^0-9]{0,24}([0-9]{4})\b)");
  std::smatch m;
  if(std::regex_search(text, m, pin_re) && m.size() >= 2) {
    return m[1].str();
  }
  // Fallback: standalone 4-digit line
  std::istringstream in(text);
  std::string line;
  while(std::getline(in, line)) {
    const auto t = trim(line);
    if(t.size() == 4 && std::ranges::all_of(t, [](unsigned char c) { return std::isdigit(c) != 0; })) return t;
  }
  return std::nullopt;
}

AppListResult parse_moonlight_list_output(std::string_view output, int exit_code) {
  AppListResult res;
  const std::string lower = to_lower(output);
  if(lower.find("not paired") != std::string::npos || lower.find("unpaired") != std::string::npos ||
     lower.find("must be paired") != std::string::npos) {
    res.unpaired = true;
    res.error = "This host is not paired yet.";
    return res;
  }
  std::istringstream in{std::string(output)};
  std::string line;
  while(std::getline(in, line)) {
    const auto t = trim(line);
    if(t.empty()) continue;
    const auto tl = to_lower(t);
    if(tl.starts_with("searching") || tl.starts_with("connecting") || tl.starts_with("warning:") ||
       tl.starts_with("qt.") || tl.starts_with("info:") || tl.starts_with("error:") ||
       tl.starts_with("failed") || tl.starts_with("could not")) {
      continue;
    }
    res.apps.push_back(t);
  }
  if(exit_code == 0) {
    res.ok = true;
  } else {
    res.error = res.apps.empty() ? "Could not reach the Remote Play host." : "The host returned an error.";
    res.apps.clear();
  }
  return res;
}

AppListResult list_moonlight_apps(const fs::path& moonlight_exe, const std::string& host_address) {
  if(host_address.empty()) return {false, false, {}, "Enter a host address first."};
  const auto out = run_process_capture(moonlight_exe, {"list", host_address}, 12);
  if(!out.launched) return {false, false, {}, "Moonlight could not be launched."};
  return parse_moonlight_list_output(out.output, out.exit_code);
}

PairResult pair_moonlight_host(const fs::path& moonlight_exe, const std::string& host_address,
                               const PinCallback& on_pin, const std::function<bool()>& should_cancel) {
  PairResult res;
  if(host_address.empty()) { res.message = "Enter a host address first."; return res; }
  std::string accumulated;
  bool reported_pin = false;
  const auto out = run_process_capture(
      moonlight_exe, {"pair", host_address}, 90,
      [&](std::string_view chunk) {
        accumulated.append(chunk);
        if(!reported_pin) {
          if(const auto pin = parse_moonlight_pair_pin(accumulated)) {
            reported_pin = true;
            res.pin = *pin;
            if(on_pin) on_pin(*pin);
          }
        }
      },
      should_cancel);
  if(!out.launched) {
    res.message = "Moonlight could not be launched.";
    return res;
  }
  if(res.pin.empty()) {
    if(const auto pin = parse_moonlight_pair_pin(out.output)) res.pin = *pin;
  }
  if(out.exit_code == 0) {
    res.ok = true;
    res.message = "Registration completed.";
  } else {
    res.message = "Pairing did not complete. Confirm the PIN on the host PC and try again.";
  }
  return res;
}

std::optional<std::vector<RemoteHost>> load_fixture_hosts_from_env() {
  const char* raw = std::getenv("OPENXMB_REMOTEPLAY_FIXTURE");
  if(!raw || !*raw) return std::nullopt;
  return load_saved_hosts(fs::u8path(raw));
}

} // namespace openxmb::desktop::remote_play
