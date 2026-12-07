#include "openxmb/desktop/media_discs.hpp"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <filesystem>
#include <set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <ntddcdrm.h>
#elif defined(__APPLE__)
#include <IOKit/storage/IOCDMediaBSDClient.h>
#include <IOKit/storage/IOCDTypes.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/types.h>
#include <unistd.h>
#include <cstddef>
#include <cstring>
#elif defined(__linux__)
#include <fcntl.h>
#include <linux/cdrom.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace openxmb::desktop {
namespace {
namespace fs = std::filesystem;

std::string upper(std::string value) {
  std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return value;
}

std::vector<std::string> list_root(const fs::path& root) {
  std::vector<std::string> names;
  std::error_code error;
  for (fs::directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
    const auto name = it->path().filename().u8string();
    names.emplace_back(name.begin(), name.end());
  }
  return names;
}

struct Probe {
  OpticalVolume volume;
  std::vector<std::string> listing;
  std::vector<TocEntry> toc;
};

#ifdef _WIN32
std::vector<Probe> probe_drives() {
  std::vector<Probe> probes;
  // An empty drive otherwise raises "There is no disk in the drive".
  DWORD previous = 0;
  const bool restore = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous) != 0;
  const auto drives = GetLogicalDrives();
  for (unsigned index = 0; index < 26; ++index) {
    if ((drives & (1UL << index)) == 0) continue;
    const std::wstring root{static_cast<wchar_t>(L'A' + index), L':', L'\\'};
    if (GetDriveTypeW(root.c_str()) != DRIVE_CDROM) continue;
    Probe probe;
    probe.volume.root = root;
    probe.volume.device = std::wstring{L"\\\\.\\"} + root.substr(0, 2);
    std::wstring label(MAX_PATH + 1, L'\0');
    DWORD serial = 0;
    if (GetVolumeInformationW(root.c_str(), label.data(), static_cast<DWORD>(label.size()), &serial, nullptr, nullptr, nullptr, 0)) {
      label.resize(std::wcslen(label.c_str()));
      const auto narrow = fs::path(label).u8string();
      probe.volume.label.assign(narrow.begin(), narrow.end());
      probe.volume.serial = std::to_string(serial);
      probe.listing = list_root(root);
    }
    const HANDLE handle = CreateFileW(probe.volume.device.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
      CDROM_TOC toc{};
      DWORD returned = 0;
      if (DeviceIoControl(handle, IOCTL_CDROM_READ_TOC, nullptr, 0, &toc, sizeof(toc), &returned, nullptr)) {
        const unsigned length = (static_cast<unsigned>(toc.Length[0]) << 8) | toc.Length[1];
        const unsigned count = length >= 2 ? std::min<unsigned>((length - 2) / sizeof(TRACK_DATA), MAXIMUM_NUMBER_TRACKS) : 0;
        for (unsigned i = 0; i < count; ++i) {
          const auto& track = toc.TrackData[i];
          const auto frames = (static_cast<std::uint32_t>(track.Address[1]) * 60 + track.Address[2]) * 75 + track.Address[3];
          probe.toc.push_back({track.TrackNumber, (track.Control & 4) != 0, frames >= 150 ? frames - 150 : 0});
        }
      }
      CloseHandle(handle);
    }
    if (probe.toc.empty() && probe.listing.empty()) continue;
    probes.push_back(std::move(probe));
  }
  if (restore) SetThreadErrorMode(previous, nullptr);
  return probes;
}
#elif defined(__APPLE__)
// Reads the full table of contents (DKIOCCDREADTOC, kCDTOCFormatTOC) of the raw
// device behind a cddafs volume. Returns an empty table when the device cannot
// be opened (usually permissions) or the ioctl fails.
std::vector<TocEntry> read_toc_macos(const std::string& mounted_from) {
  std::vector<TocEntry> toc;
  std::string raw = mounted_from;
  if (raw.starts_with("/dev/disk")) raw.insert(5, "r");  // /dev/disk3 -> /dev/rdisk3
  const int fd = open(raw.c_str(), O_RDONLY | O_NONBLOCK);
  if (fd < 0) return toc;
  alignas(8) std::uint8_t buffer[4096];
  std::memset(buffer, 0, sizeof buffer);
  dk_cd_read_toc_t request;
  std::memset(&request, 0, sizeof request);
  request.format = kCDTOCFormatTOC;
  request.formatAsTime = 0;
  request.buffer = buffer;
  request.bufferLength = sizeof buffer;
  if (ioctl(fd, DKIOCCDREADTOC, &request) == 0) {
    const CDTOC* header = reinterpret_cast<const CDTOC*>(buffer);
    // Same value as CDTOCGetDescriptorCount(): the length field is big-endian
    // and counts everything after itself (session first/last + descriptors).
    const unsigned length = (static_cast<unsigned>(buffer[0]) << 8) | buffer[1];
    const unsigned descriptors = length >= 2 ? (length - 2) / sizeof(CDTOCDescriptor) : 0;
    const unsigned limit = (sizeof buffer - offsetof(CDTOC, descriptors)) / sizeof(CDTOCDescriptor);
    for (unsigned i = 0; i < descriptors && i < limit; ++i) {
      const CDTOCDescriptor& d = header->descriptors[i];
      if (d.adr != 1) continue;  // only position entries carry track addresses
      const bool lead_out = d.point == 0xA2;
      if (!lead_out && (d.point < 1 || d.point > 99)) continue;
      // CDConvertMSFToLBA(d.p): MSF includes the 150-frame pregap offset.
      const long lba = ((d.p.minute * 60L + d.p.second) * 75L) + d.p.frame - 150L;
      toc.push_back({lead_out ? toc_lead_out : d.point, (d.control & 4) != 0, static_cast<std::uint32_t>(lba < 0 ? 0 : lba)});
    }
  }
  close(fd);
  return toc;
}

std::vector<Probe> probe_drives() {
  std::vector<Probe> probes;
  struct statfs* mounts = nullptr;
  const int count = getmntinfo(&mounts, MNT_NOWAIT);
  for (int index = 0; index < count; ++index) {
    const std::string type = mounts[index].f_fstypename;
    if (type != "cd9660" && type != "udf" && type != "cddafs") continue;
    Probe probe;
    probe.volume.root = mounts[index].f_mntonname;
    probe.volume.device = mounts[index].f_mntfromname;
    probe.volume.label = probe.volume.root.filename().string();
    probe.listing = list_root(probe.volume.root);
    if (type == "cddafs") probe.toc = read_toc_macos(mounts[index].f_mntfromname);
    if (type == "cddafs" && probe.toc.empty()) {
      // Fallback when the raw device cannot be read: cddafs exposes each track
      // as an AIFF file (16-bit stereo, 44.1 kHz), so derive durations from sizes.
      std::vector<std::pair<std::string, std::uintmax_t>> tracks;
      std::error_code error;
      for (fs::directory_iterator it(probe.volume.root, error), end; !error && it != end; it.increment(error))
        if (upper(it->path().extension().string()) == ".AIFF") tracks.emplace_back(it->path().filename().string(), it->file_size(error));
      std::ranges::sort(tracks);
      std::uint32_t at = 0;
      unsigned number = 0;
      for (const auto& [name, bytes] : tracks) {
        probe.toc.push_back({++number, false, at});
        at += static_cast<std::uint32_t>(bytes / (44100 * 4) * 75 + (bytes % (44100 * 4)) * 75 / (44100 * 4));
      }
      if (!tracks.empty()) probe.toc.push_back({toc_lead_out, false, at});
    }
    probes.push_back(std::move(probe));
  }
  return probes;
}
#elif defined(__linux__)
std::vector<Probe> probe_drives() {
  std::vector<Probe> probes;
  const auto mounted = optical_volumes();
  std::error_code error;
  std::set<std::string> devices;
  for (fs::directory_iterator it("/dev", error), end; !error && it != end; it.increment(error)) {
    const auto name = it->path().filename().string();
    if (name.starts_with("sr") && name.find_first_not_of("0123456789", 2) == std::string::npos && name.size() > 2) devices.insert(it->path().string());
  }
  for (const auto& device : devices) {
    Probe probe;
    probe.volume.device = device;
    for (const auto& volume : mounted)
      if (volume.device == probe.volume.device) { probe.volume = volume; break; }
    const int fd = open(device.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0) continue;
    if (ioctl(fd, CDROM_DRIVE_STATUS, CDSL_CURRENT) == CDS_DISC_OK) {
      cdrom_tochdr header{};
      if (ioctl(fd, CDROMREADTOCHDR, &header) == 0) {
        for (unsigned track = header.cdth_trk0; track <= header.cdth_trk1 + 1u; ++track) {
          const bool lead_out = track == header.cdth_trk1 + 1u;
          cdrom_tocentry entry{};
          entry.cdte_track = lead_out ? CDROM_LEADOUT : static_cast<unsigned char>(track);
          entry.cdte_format = CDROM_LBA;
          if (ioctl(fd, CDROMREADTOCENTRY, &entry) != 0) { probe.toc.clear(); break; }
          probe.toc.push_back({lead_out ? toc_lead_out : track, (entry.cdte_ctrl & CDROM_DATA_TRACK) != 0, static_cast<std::uint32_t>(entry.cdte_addr.lba)});
        }
      }
    }
    close(fd);
    if (!probe.volume.root.empty()) probe.listing = list_root(probe.volume.root);
    if (probe.toc.empty() && probe.listing.empty()) continue;
    probes.push_back(std::move(probe));
  }
  return probes;
}
#else
std::vector<Probe> probe_drives() { return {}; }
#endif
} // namespace

std::vector<DiscTrack> audio_tracks_from_toc(const std::vector<TocEntry>& toc) {
  std::vector<DiscTrack> tracks;
  std::vector<TocEntry> rows;
  const TocEntry* lead_out = nullptr;
  for (const auto& entry : toc) {
    if (entry.number == toc_lead_out) lead_out = &entry;
    else if (entry.data) return {};
    else if (entry.number >= 1 && entry.number <= 99) rows.push_back(entry);
  }
  if (rows.empty()) return {};
  std::ranges::sort(rows, {}, &TocEntry::number);
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto end = i + 1 < rows.size() ? rows[i + 1].lba : lead_out ? lead_out->lba : rows[i].lba;
    const auto frames = end > rows[i].lba ? end - rows[i].lba : 0;
    tracks.push_back({rows[i].number, frames / 75.0});
  }
  return tracks;
}

std::optional<MediaDiscKind> classify_listing(const std::vector<std::string>& root_entries) {
  bool video = false;
  for (const auto& name : root_entries) {
    const auto key = upper(name);
    if (key == "BDMV") return MediaDiscKind::blu_ray;
    if (key == "VIDEO_TS") video = true;
  }
  if (video) return MediaDiscKind::dvd_video;
  return std::nullopt;
}

std::optional<MediaDisc> describe_media_disc(const OpticalVolume& volume, const std::vector<std::string>& root_entries,
                                             const std::vector<TocEntry>& toc) {
  MediaDisc disc;
  disc.volume = volume;
  if (auto tracks = audio_tracks_from_toc(toc); !tracks.empty()) {
    disc.kind = MediaDiscKind::audio_cd;
    disc.title = "Audio CD";
    disc.tracks = std::move(tracks);
    return disc;
  }
  const auto kind = classify_listing(root_entries);
  if (!kind) return std::nullopt;
  disc.kind = *kind;
  disc.title = volume.label.empty() ? (*kind == MediaDiscKind::blu_ray ? "Blu-ray Disc" : "DVD Video") : volume.label;
  return disc;
}

std::string disc_track_title(unsigned number) {
  char text[16];
  std::snprintf(text, sizeof(text), "Track %02u", number);
  return text;
}

std::string format_track_duration(double seconds) {
  const auto total = static_cast<unsigned long long>(seconds < 0 ? 0 : seconds + 0.5);
  char text[32];
  if (total >= 3600) std::snprintf(text, sizeof(text), "%llu:%02llu:%02llu", total / 3600, total / 60 % 60, total % 60);
  else std::snprintf(text, sizeof(text), "%llu:%02llu", total / 60, total % 60);
  return text;
}

std::vector<MediaDisc> discover_media_discs() {
  std::vector<MediaDisc> discs;
  for (auto& probe : probe_drives())
    if (auto disc = describe_media_disc(probe.volume, probe.listing, probe.toc)) discs.push_back(std::move(*disc));
  return discs;
}

} // namespace openxmb::desktop
