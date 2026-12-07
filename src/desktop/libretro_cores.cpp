#include "openxmb/desktop/libretro_cores.hpp"
#include "openxmb/integrations/desktop.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <stdexcept>
namespace openxmb::desktop {
namespace {
namespace fs = std::filesystem;
constexpr std::uint64_t max_archive = 128ull * 1024 * 1024;   // largest compressed core accepted
constexpr std::uint64_t max_library = 384ull * 1024 * 1024;   // largest extracted library accepted
constexpr std::size_t max_info = 64u * 1024;
constexpr std::string_view suffix = "_libretro";
std::string lower(std::string_view text) { std::string out(text); for (auto& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a'); return out; }
std::string_view extension_for(CorePlatform platform) { return platform == CorePlatform::windows ? ".dll" : platform == CorePlatform::macos ? ".dylib" : ".so"; }
bool regular(const fs::path& path) { std::error_code e; const auto s = fs::symlink_status(path, e); return !e && fs::is_regular_file(s); }
std::string utf8(const fs::path& p) { const auto v = p.u8string(); return {v.begin(), v.end()}; }
// Cleans up the staging folder however the install ends.
struct StageGuard { fs::path path; ~StageGuard() { if (!path.empty()) { std::error_code e; fs::remove_all(path, e); } } };
void notify(const CoreProgress& progress, std::string_view stage) { if (progress && !progress(stage, 0, 0)) throw std::runtime_error("The download was canceled."); }
void write_file(const fs::path& path, std::string_view bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size())); out.close();
  if (!out) throw std::runtime_error("Cannot write the core to disk.");
}
// A crash between staging and promotion leaves .stage-* folders; drop old ones.
void prune_stale_stages(const fs::path& directory) {
  std::error_code walk;
  for (fs::directory_iterator it(directory, walk), end; !walk && it != end; it.increment(walk)) {
    const auto name = it->path().filename().string();
    if (!name.starts_with(".stage-")) continue;
    std::error_code e; const auto age = fs::file_time_type::clock::now() - fs::last_write_time(it->path(), e);
    if (!e && age > std::chrono::hours(1)) fs::remove_all(it->path(), e);
  }
}
} // namespace
CoreTarget host_core_target() {
  CoreTarget target;
#ifdef _WIN32
  target.platform = CorePlatform::windows;
#elif defined(__APPLE__)
  target.platform = CorePlatform::macos;
#else
  target.platform = CorePlatform::gnu_linux;
#endif
#if defined(_M_X64) || defined(__x86_64__)
  target.arch = CoreArch::x86_64;
#elif defined(_M_ARM64) || defined(__aarch64__)
  target.arch = CoreArch::arm64;
#endif
  return target;
}
std::string libretro_core_base_name(std::string_view name) {
  auto base = lower(name);
  if (base.ends_with(suffix)) base.resize(base.size() - suffix.size());
  if (base.empty() || base.size() > 64 || base.front() == '.' || base.find("..") != std::string::npos) return {};
  const auto allowed = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; };
  return std::ranges::all_of(base, allowed) ? base : std::string{};
}
std::string libretro_core_file_name(std::string_view name, CorePlatform platform) {
  const auto base = libretro_core_base_name(name);
  return base.empty() ? std::string{} : base + std::string(suffix) + std::string(extension_for(platform));
}
std::string libretro_core_url(std::string_view name, const CoreTarget& target) {
  const auto file = libretro_core_file_name(name, target.platform);
  if (file.empty()) return {};
  std::string folder;
  if (target.platform == CorePlatform::windows && target.arch == CoreArch::x86_64) folder = "windows/x86_64";
  else if (target.platform == CorePlatform::gnu_linux && target.arch == CoreArch::x86_64) folder = "linux/x86_64";
  else if (target.platform == CorePlatform::macos && target.arch == CoreArch::x86_64) folder = "apple/osx/x86_64";
  else if (target.platform == CorePlatform::macos && target.arch == CoreArch::arm64) folder = "apple/osx/arm64";
  else return {};
  return "https://buildbot.libretro.com/nightly/" + folder + "/latest/" + file + ".zip";
}
std::string libretro_core_info_archive_url() { return "https://buildbot.libretro.com/assets/frontend/info.zip"; }
std::string libretro_core_display_name(std::string_view info) {
  std::size_t at = 0;
  while (at < info.size()) {
    auto end = info.find('\n', at); if (end == std::string_view::npos) end = info.size();
    auto line = info.substr(at, end - at); at = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    if (!line.starts_with("display_name")) continue;
    auto rest = line.substr(12);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    if (rest.empty() || rest.front() != '=') continue;
    rest.remove_prefix(1);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    if (rest.size() < 2 || rest.front() != '"' || rest.back() != '"') return {};
    const auto value = std::string(rest.substr(1, rest.size() - 2));
    if (value.empty() || value.size() > 96 || std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; })) return {};
    return value;
  }
  return {};
}
std::string libretro_core_title(const fs::path& core) {
  auto stem = core.stem().string();
  const auto info = core.parent_path() / (stem + ".info");
  if (regular(info)) {
    std::error_code e; const auto size = fs::file_size(info, e);
    if (!e && size <= max_info) {
      std::ifstream in(info, std::ios::binary); std::string text(static_cast<std::size_t>(size), '\0');
      if (in.read(text.data(), static_cast<std::streamsize>(text.size()))) if (auto name = libretro_core_display_name(text); !name.empty()) return name;
    }
  }
  if (lower(stem).ends_with(suffix)) stem.resize(stem.size() - suffix.size());
  return stem;
}
fs::path managed_libretro_core_directory() { return integrations::user_data_directory() / "cores"; }
std::vector<std::string> installed_libretro_core_names(const fs::path& directory, CorePlatform platform) {
  std::vector<std::string> names;
  std::error_code walk;
  for (fs::directory_iterator it(directory, walk), end; !walk && it != end; it.increment(walk)) {
    if (!regular(it->path()) || lower(it->path().extension().string()) != extension_for(platform)) continue;
    const auto stem = lower(it->path().stem().string());
    if (stem.ends_with(suffix)) if (auto base = libretro_core_base_name(stem); !base.empty()) names.push_back(base);
  }
  std::ranges::sort(names);
  return names;
}
namespace detail {
std::map<std::string, std::string> read_zip_entries(std::string_view bytes, const std::set<std::string>& names) {
  std::map<std::string, std::string> found;
  if (!bytes.starts_with("PK\x03\x04")) return found;
  auto* ar = archive_read_new(); if (!ar) return found;
  struct Guard { archive* a; ~Guard() { archive_read_free(a); } } guard{ar};
  archive_read_support_format_zip(ar);
  if (archive_read_open_memory(ar, bytes.data(), bytes.size()) != ARCHIVE_OK) return found;
  archive_entry* entry{}; unsigned entries{};
  while (archive_read_next_header(ar, &entry) == ARCHIVE_OK && ++entries <= 4096) {
    const char* raw = archive_entry_pathname(entry);
    if (!raw || !names.contains(raw) || found.contains(raw) || archive_entry_filetype(entry) != AE_IFREG || !archive_entry_size_is_set(entry) || archive_entry_size(entry) <= 0 || static_cast<std::uint64_t>(archive_entry_size(entry)) > max_info) continue;
    std::string text(static_cast<std::size_t>(archive_entry_size(entry)), '\0');
    const auto n = archive_read_data(ar, text.data(), text.size());
    if (n == static_cast<la_ssize_t>(text.size())) found.emplace(raw, std::move(text));
  }
  return found;
}
bool looks_like_native_library(std::string_view h, CorePlatform platform) {
  if (platform == CorePlatform::windows) return h.starts_with("MZ");
  if (platform == CorePlatform::gnu_linux) return h.starts_with("\x7f" "ELF");
  if (h.size() < 4) return false;
  static constexpr std::string_view magic[]{"\xfe\xed\xfa\xce", "\xfe\xed\xfa\xcf", "\xce\xfa\xed\xfe", "\xcf\xfa\xed\xfe", "\xca\xfe\xba\xbe", "\xbe\xba\xfe\xca"};
  return std::ranges::any_of(magic, [&](std::string_view m) { return h.starts_with(m); });
}
void extract_libretro_core_archive(std::string_view bytes, std::string_view expected, const fs::path& destination) {
  if (!bytes.starts_with("PK\x03\x04")) throw std::runtime_error("The download is not a valid core archive.");
  auto* ar = archive_read_new(); if (!ar) throw std::runtime_error("Cannot initialize the archive reader.");
  struct Guard { archive* a; ~Guard() { archive_read_free(a); } } guard{ar};
  archive_read_support_format_zip(ar);
  if (archive_read_open_memory(ar, bytes.data(), bytes.size()) != ARCHIVE_OK) throw std::runtime_error("The core archive is invalid.");
  archive_entry* entry{}; unsigned entries{};
  int status{};
  while ((status = archive_read_next_header(ar, &entry)) == ARCHIVE_OK) {
    if (++entries > 1) throw std::runtime_error("The core archive contains unexpected files.");
    const char* raw = archive_entry_pathname_utf8(entry); if (!raw) raw = archive_entry_pathname(entry);
    if (!raw || expected != raw || archive_entry_filetype(entry) != AE_IFREG || archive_entry_hardlink(entry) || archive_entry_is_encrypted(entry) > 0)
      throw std::runtime_error("The core archive does not contain the expected core library.");
    if (!archive_entry_size_is_set(entry) || archive_entry_size(entry) <= 0 || static_cast<std::uint64_t>(archive_entry_size(entry)) > max_library)
      throw std::runtime_error("The core library has an invalid size.");
    const auto size = static_cast<std::uint64_t>(archive_entry_size(entry));
    std::ofstream out(destination, std::ios::binary | std::ios::trunc); if (!out) throw std::runtime_error("Cannot write the core to disk.");
    char buffer[65536]; std::uint64_t written{}; la_ssize_t n{};
    while ((n = archive_read_data(ar, buffer, sizeof buffer)) > 0) {
      if (static_cast<std::uint64_t>(n) > size - written) throw std::runtime_error("The core library exceeded its declared size.");
      out.write(buffer, n); if (!out) throw std::runtime_error("Cannot write the core to disk.");
      written += static_cast<std::uint64_t>(n);
    }
    out.close();
    if (n < 0 || written != size || !out) throw std::runtime_error("The core library is incomplete or corrupt.");
  }
  if (status != ARCHIVE_EOF || entries != 1) throw std::runtime_error("The core archive is incomplete.");
}
} // namespace detail
CoreInstallResult install_libretro_core(const fs::path& directory, std::string_view name, const CoreTarget& target, const HttpTransport& transport, const CoreProgress& progress) {
  CoreInstallResult result; result.name = libretro_core_base_name(name);
  const auto url = libretro_core_url(name, target); const auto file = libretro_core_file_name(name, target.platform);
  if (directory.empty() || url.empty() || !transport) { result.error = "No download is available for this core on this system."; return result; }
  StageGuard stage;
  try {
    std::error_code ec; fs::create_directories(directory, ec);
    if (ec) throw std::runtime_error("Cannot create the cores folder.");
    prune_stale_stages(directory);
    notify(progress, "Downloading");
    HttpRequest request; request.url = url; request.max_bytes = static_cast<std::size_t>(max_archive); request.timeout_seconds = 120; request.max_redirects = 3;
    request.progress = [&](std::uint64_t done, std::uint64_t total) { return !progress || progress("Downloading", done, total); };
    const auto response = transport(request);
    if (!response.success || response.status != 200 || response.body.empty()) throw std::runtime_error(response.status == 404 ? "The libretro buildbot has no build of this core for your system." : "The core download failed or was incomplete.");
    notify(progress, "Verifying");
    static std::atomic<std::uint64_t> serial{};
    stage.path = directory / (".stage-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(++serial));
    if (!fs::create_directory(stage.path, ec) || ec) { stage.path.clear(); throw std::runtime_error("Cannot create a staging folder."); }
    const auto staged = stage.path / file;
    detail::extract_libretro_core_archive(response.body, file, staged);
    std::string header(8, '\0');
    { std::ifstream in(staged, std::ios::binary); in.read(header.data(), 8); header.resize(static_cast<std::size_t>(in.gcount())); }
    if (!detail::looks_like_native_library(header, target.platform)) throw std::runtime_error("The downloaded file is not a loadable library for this system.");
    notify(progress, "Installing");
    const auto destination = directory / file;
    if (fs::exists(fs::symlink_status(destination, ec)) && !regular(destination)) throw std::runtime_error("A non-file entry blocks the core's install location.");
    if (regular(destination)) { fs::copy_file(destination, destination.string() + ".previous", fs::copy_options::overwrite_existing, ec); }
    fs::rename(staged, destination, ec);
    if (ec) throw std::runtime_error("Cannot replace the installed core; it may be in use. The previous version was kept.");
    result.path = destination;
    result.title = libretro_core_title(destination);
    if (progress) try { static_cast<void>(progress("Ready", 0, 0)); } catch (...) {}
    return result;
  } catch (const std::exception& error) { result.path.clear(); result.error = error.what(); }
  catch (...) { result.path.clear(); result.error = "The core download failed."; }
  return result;
}
CoreBatchResult install_libretro_cores(const fs::path& directory, const std::vector<std::string>& names, const CoreTarget& target, const HttpTransport& transport, const CoreProgress& progress) {
  CoreBatchResult batch; std::size_t index{};
  for (const auto& name : names) {
    // Name the core being fetched so a multi-core update reads as one job.
    const auto label = " " + name + (names.size() > 1 ? " (" + std::to_string(++index) + "/" + std::to_string(names.size()) + ")" : std::string{});
    const CoreProgress labelled = progress ? CoreProgress{[&](std::string_view stage, std::uint64_t done, std::uint64_t total) { return progress(std::string(stage) + label, done, total); }} : CoreProgress{};
    auto one = install_libretro_core(directory, name, target, transport, labelled);
    if (one) { batch.done.push_back(std::move(one)); continue; }
    if (one.error == "The download was canceled.") { batch.cancelled = true; batch.failed.push_back(std::move(one)); break; }
    batch.failed.push_back(std::move(one));
  }
  if (!batch.done.empty() && transport) try {
    // Display names only; any failure here leaves the installs untouched.
    std::set<std::string> wanted;
    for (const auto& core : batch.done) wanted.insert(core.path.stem().string() + ".info");
    HttpRequest request; request.url = libretro_core_info_archive_url(); request.max_bytes = 4u * 1024 * 1024; request.timeout_seconds = 30; request.max_redirects = 3;
    const auto response = transport(request);
    if (response.success && response.status == 200) {
      const auto infos = detail::read_zip_entries(response.body, wanted);
      for (auto& core : batch.done) {
        const auto found = infos.find(core.path.stem().string() + ".info");
        if (found == infos.end() || libretro_core_display_name(found->second).empty()) continue;
        auto sidecar = core.path; sidecar.replace_extension(".info");
        const auto temp = sidecar.string() + ".tmp"; std::error_code ec;
        write_file(temp, found->second); fs::rename(temp, sidecar, ec);
        if (!ec) core.title = libretro_core_title(core.path);
      }
    }
  } catch (...) {}
  return batch;
}
} // namespace openxmb::desktop
