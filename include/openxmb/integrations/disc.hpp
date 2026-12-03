#pragma once

#include "openxmb/integrations/desktop.hpp"

namespace openxmb::integrations {

enum class DiscKind { absent, audio_cd, dvd_video, blu_ray, data };
struct DiscInfo {
  DiscKind kind{DiscKind::absent};
  std::filesystem::path path;
  std::string label;
  // An existing media stream can also be opened by OpenXMB's native player.
  std::filesystem::path representative_stream;
  // Where a block device is currently mounted, when the platform exposes it.
  std::filesystem::path mount_point;
};
struct MountEntry { std::string device; std::filesystem::path mount_point; };
// Parses /proc/self/mounts text; octal escapes in fields are decoded.
[[nodiscard]] std::vector<MountEntry> parse_mount_table(std::string_view text);
// Opens the tray or releases the medium. Only optical drives are touched.
[[nodiscard]] Result eject_disc(const std::filesystem::path& device_or_volume);
[[nodiscard]] DiscInfo probe_disc(const std::filesystem::path& path);
[[nodiscard]] std::vector<DiscInfo> discover_discs(
    const std::vector<std::filesystem::path>& roots = {});
[[nodiscard]] std::string_view disc_kind_name(DiscKind kind) noexcept;
[[nodiscard]] ProcessResult play_disc(const DiscInfo& disc);

} // namespace openxmb::integrations
