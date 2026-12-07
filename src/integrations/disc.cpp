#include "openxmb/integrations/disc.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

#ifdef __linux__
#include <fcntl.h>
#include <linux/cdrom.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <string_view>
#include <sys/mount.h>
#endif
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#endif

namespace openxmb::integrations {
namespace {
std::filesystem::path case_child(const std::filesystem::path& parent, std::string_view name) {
  std::error_code error;
  for (std::filesystem::directory_iterator it(parent, error), end; !error && it != end; it.increment(error)) {
    auto candidate = it->path().filename().string();
    std::ranges::transform(candidate, candidate.begin(), [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    if (candidate == name) return it->path();
  }
  return {};
}
std::filesystem::path largest_stream(const std::filesystem::path& parent, std::string_view extension) {
  std::error_code error;
  std::filesystem::path found;
  std::uintmax_t largest{};
  for (std::filesystem::directory_iterator it(parent, error), end; !error && it != end; it.increment(error)) {
    if (!it->is_regular_file(error)) continue;
    auto ext = it->path().extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (ext != extension) continue;
    const auto bytes = it->file_size(error);
    if (!error && bytes > largest) { largest = bytes; found = it->path(); }
  }
  return found;
}
}
std::vector<MountEntry> parse_mount_table(std::string_view text) {
  const auto decode = [](std::string_view field) {
    std::string result;
    for (std::size_t i = 0; i < field.size(); ++i) {
      if (field[i] == '\\' && i + 3 < field.size() &&field.substr(i + 1, 3).find_first_not_of("01234567") == std::string_view::npos) {
        result += static_cast<char>(std::stoi(std::string{field.substr(i + 1, 3)}, nullptr, 8));
        i += 3;
      } else result += field[i];
    }
    return result;
  };
  std::vector<MountEntry> entries;
  std::istringstream lines{std::string{text}};
  std::string line;
  while (std::getline(lines, line)) {
    const auto first = line.find(' ');
    if (first == std::string::npos) continue;
    const auto second = line.find(' ', first + 1);
    if (second == std::string::npos) continue;
    entries.push_back({decode(std::string_view{line}.substr(0, first)),
                       std::filesystem::path{decode(std::string_view{line}.substr(first + 1, second - first - 1))}});
  }
  return entries;
}
std::string_view disc_kind_name(DiscKind kind) noexcept {
  switch (kind) {
  case DiscKind::absent: return "No disc";
  case DiscKind::audio_cd: return "Audio CD";
  case DiscKind::dvd_video: return "DVD Video";
  case DiscKind::blu_ray: return "Blu-ray";
  case DiscKind::data: return "Data disc";
  }
  return "Unknown disc";
}
DiscInfo probe_disc(const std::filesystem::path& path) {
  DiscInfo info;
  info.path = path;
  info.label = path.filename().string();
  std::error_code error;
  if (std::filesystem::is_directory(path, error)) {
    if (const auto video = case_child(path, "VIDEO_TS"); !video.empty()) {
      info.kind = DiscKind::dvd_video;
      info.representative_stream = largest_stream(video, ".vob");
    } else if (const auto bdmv = case_child(path, "BDMV"); !bdmv.empty()) {
      info.kind = DiscKind::blu_ray;
      info.representative_stream = largest_stream(case_child(bdmv, "STREAM"), ".m2ts");
    }
#ifdef __APPLE__
    // macOS mounts an audio CD through cddafs as one AIFF file per track.
    else if (struct statfs volume{}; statfs(path.c_str(), &volume) == 0 && std::string_view(volume.f_fstypename) == "cddafs") {
      info.kind = DiscKind::audio_cd;
      info.representative_stream = largest_stream(path, ".aiff");
    }
#endif
    else info.kind = DiscKind::data;
  }
#ifdef __linux__
  else if (std::filesystem::is_block_file(path, error)) {
    const auto fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0) return info;
    const auto status = ioctl(fd, CDROM_DISC_STATUS, CDSL_CURRENT);
    close(fd);
    if (status == CDS_AUDIO || status == CDS_MIXED) info.kind = DiscKind::audio_cd;
    else if (status == CDS_DATA_1 || status == CDS_DATA_2 || status == CDS_XA_2_1 || status == CDS_XA_2_2) info.kind = DiscKind::data;
    // A mounted medium is classified by its file system, which distinguishes a
    // video disc from a data DVD that udev alone reports as "DVD".
    std::ifstream mounts("/proc/self/mounts");
    const std::string table{std::istreambuf_iterator<char>(mounts), std::istreambuf_iterator<char>()};
    const auto canonical_device = std::filesystem::weakly_canonical(path, error);
    for (const auto& entry : parse_mount_table(table)) {
      if (!entry.device.starts_with('/')) continue;
      std::error_code mount_error;
      if (std::filesystem::weakly_canonical(entry.device, mount_error) != canonical_device) continue;
      info.mount_point = entry.mount_point;
      break;
    }
    if (!info.mount_point.empty()) {
      const auto mounted = probe_disc(info.mount_point);
      if (mounted.kind == DiscKind::dvd_video || mounted.kind == DiscKind::blu_ray) {
        info.kind = mounted.kind;
        info.representative_stream = mounted.representative_stream;
      } else if (info.kind == DiscKind::absent) info.kind = DiscKind::data;
    }
    // udev identifies the medium even when the desktop has not mounted it.
    struct stat device{};
    if (info.kind != DiscKind::absent && stat(path.c_str(), &device) == 0) {
      std::ifstream properties("/run/udev/data/b" + std::to_string(major(device.st_rdev)) + ":" + std::to_string(minor(device.st_rdev)));
      std::string property;
      while (std::getline(properties, property)) {
        // Mounted media were classified from their structure above; udev only
        // describes the physical medium and would call a data DVD "DVD Video".
        if (info.mount_point.empty()) {
          if (property == "E:ID_CDROM_MEDIA_BD=1") info.kind = DiscKind::blu_ray;
          else if (property == "E:ID_CDROM_MEDIA_DVD=1" && info.kind != DiscKind::blu_ray) info.kind = DiscKind::dvd_video;
        }
        if (property.starts_with("E:ID_FS_LABEL=")) info.label = property.substr(14);
      }
    }
  }
#endif
  if (info.label.empty()) info.label = std::string{disc_kind_name(info.kind)};
  return info;
}
std::vector<DiscInfo> discover_discs(const std::vector<std::filesystem::path>& requested_roots) {
#ifdef _WIN32
  // Probing an empty optical drive otherwise raises "There is no disk in the
  // drive" on the shell thread. Scope the suppression to this scan.
  DWORD previous_mode = 0;
  const bool restore_mode = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous_mode) != 0;
  struct ErrorModeGuard { bool active; DWORD mode; ~ErrorModeGuard() { if (active) SetThreadErrorMode(mode, nullptr); } } error_mode{restore_mode, previous_mode};
#endif
  auto roots = requested_roots;
  if (roots.empty()) {
#ifdef _WIN32
    const auto drives = GetLogicalDrives();
    for (unsigned index = 0; index < 26; ++index) {
      if ((drives & (1UL << index)) == 0) continue;
      std::string drive{static_cast<char>('A' + index), ':', '\\'};
      if (GetDriveTypeA(drive.c_str()) == DRIVE_CDROM) roots.emplace_back(drive);
    }
#elif defined(__APPLE__)
    roots.emplace_back("/Volumes");
#else
    roots = {"/media", "/run/media", "/mnt"};
    std::error_code error;
    for (std::filesystem::directory_iterator it("/dev", error), end; !error && it != end; it.increment(error))
      if (it->path().filename().string().starts_with("sr")) roots.push_back(it->path());
#endif
  }
  std::set<std::filesystem::path> seen;
  std::vector<DiscInfo> discs;
  const auto consider = [&](const std::filesystem::path& path) {
    auto info = probe_disc(path);
    if (info.kind == DiscKind::absent || info.kind == DiscKind::data || !seen.insert(path).second) return;
    discs.push_back(std::move(info));
  };
  const auto drop_mounted_duplicates = [&] {
    // A mounted /dev/srN and its mount directory are one medium; keep the
    // device (it carries the playable address) and drop the directory.
    std::set<std::filesystem::path> device_mounts;
    for (const auto& disc : discs) if (!disc.mount_point.empty()) device_mounts.insert(disc.mount_point.lexically_normal());
    std::erase_if(discs, [&](const DiscInfo& disc) { return disc.mount_point.empty() && device_mounts.contains(disc.path.lexically_normal()); });
  };
  for (const auto& root : roots) {
    consider(root);
    std::error_code error;
    if (!std::filesystem::is_directory(root, error)) continue;
    for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
      if (it.depth() > 2) { it.disable_recursion_pending(); continue; }
      if (it->is_directory(error)) {
        const auto before = discs.size();
        consider(it->path());
        if (discs.size() > before) it.disable_recursion_pending();
      }
    }
  }
  drop_mounted_duplicates();
  return discs;
}
Result eject_disc(const std::filesystem::path& target) {
  if (target.empty()) return {false, "No disc was selected"};
#ifdef _WIN32
  auto root = target.root_name().string();
  if (root.size() != 2 || root[1] != ':') return {false, "Choose an optical drive letter such as D:"};
  const std::string drive = root + "\\";
  if (GetDriveTypeA(drive.c_str()) != DRIVE_CDROM) return {false, "Only optical drives can be ejected"};
  const auto device = "\\\\.\\" + root;
  const HANDLE handle = CreateFileA(device.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return {false, "The drive is busy or cannot be opened for ejection"};
  DWORD returned = 0;
  // The lock fails while a program has files open on the disc; do not force it.
  if (!DeviceIoControl(handle, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &returned, nullptr)) {
    CloseHandle(handle);
    return {false, "The disc is in use; close programs using it and try again"};
  }
  DeviceIoControl(handle, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &returned, nullptr);
  PREVENT_MEDIA_REMOVAL allow{false};
  DeviceIoControl(handle, IOCTL_STORAGE_MEDIA_REMOVAL, &allow, sizeof(allow), nullptr, 0, &returned, nullptr);
  const bool ejected = DeviceIoControl(handle, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &returned, nullptr) != 0;
  CloseHandle(handle);
  return {ejected, ejected ? "Disc ejected" : "The drive did not eject the disc"};
#elif defined(__APPLE__)
  const auto diskutil = find_executable("diskutil");
  if (!diskutil) return {false, "diskutil is unavailable"};
  const auto launched = launch_process({diskutil->string(), "eject", target.string()});
  return {launched.success, launched.success ? "Ejecting disc" : launched.message};
#else
  if (const auto eject = find_executable("eject")) {
    const auto launched = launch_process({eject->string(), target.string()});
    return {launched.success, launched.success ? "Ejecting disc" : launched.message};
  }
  std::error_code error;
  if (std::filesystem::is_block_file(target, error)) {
    const auto fd = open(target.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0) return {false, "The drive cannot be opened for ejection"};
    const bool ejected = ioctl(fd, CDROMEJECT) == 0;
    close(fd);
    return {ejected, ejected ? "Disc ejected" : "The drive did not eject the disc; unmount it first"};
  }
  return {false, "Install the eject utility or choose the optical device (for example /dev/sr0)"};
#endif
}
ProcessResult play_disc(const DiscInfo& disc) {
  if (disc.kind == DiscKind::absent) return {false, -1, "No disc is present"};
#ifdef __APPLE__
  // cddafs already exposes the tracks as files; players take the volume as a
  // folder playlist instead of a raw cdda device.
  if (disc.kind == DiscKind::audio_cd) {
    if (auto player = find_executable("mpv")) return launch_process({player->string(), "--force-window=yes", disc.path.string()});
    if (auto player = find_executable("vlc")) return launch_process({player->string(), disc.path.string()});
  }
#endif
  if (auto player = find_executable("mpv")) {
    const auto device_option = disc.kind == DiscKind::blu_ray ? "--bluray-device=" : "--dvd-device=";
    const auto uri = disc.kind == DiscKind::audio_cd ? "cdda://" : disc.kind == DiscKind::blu_ray ? "bd://" : "dvd://";
    std::vector<std::string> args{player->string(), "--force-window=yes"};
    if (disc.kind == DiscKind::audio_cd) args.push_back("--cdda-device=" + disc.path.string());
    else args.push_back(std::string{device_option} + disc.path.string());
    args.emplace_back(uri);
    return launch_process(args);
  }
  if (auto player = find_executable("vlc")) {
    const auto scheme = disc.kind == DiscKind::audio_cd ? "cdda://" : disc.kind == DiscKind::blu_ray ? "bluray://" : "dvd://";
    return launch_process({player->string(), std::string{scheme} + disc.path.string()});
  }
  if (!disc.representative_stream.empty()) {
    if (auto player = find_executable("ffplay")) {
      auto launched = launch_process({player->string(), "-autoexit", disc.representative_stream.string()});
      if (launched) launched.message = "Playing the largest disc stream; install mpv or VLC for disc navigation";
      return launched;
    }
  }
  return {false, -1, "Install mpv or VLC for optical-disc playback. Encrypted media also requires a supported local decoder."};
}
} // namespace openxmb::integrations
