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
#pragma once

#include "openxmb/desktop/http.hpp"
#include "openxmb/desktop/signature.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::desktop::updater {

enum class UpdateChannel {
  default_channel, // Stable releases (falls back to newest prerelease while no stable release exists)
  prerelease,      // Newest release including prerelease betas
};

[[nodiscard]] UpdateChannel parse_update_channel(std::string_view value) noexcept;
[[nodiscard]] std::string_view update_channel_label(UpdateChannel channel) noexcept;

struct SemVer {
  std::uint32_t major{};
  std::uint32_t minor{};
  std::uint32_t patch{};
  std::vector<std::string> prerelease;
  bool valid{};
};

[[nodiscard]] std::optional<SemVer> parse_semver(std::string_view text);
[[nodiscard]] int compare_semver(const SemVer& a, const SemVer& b) noexcept;
[[nodiscard]] inline bool operator<(const SemVer& a, const SemVer& b) noexcept { return compare_semver(a, b) < 0; }
[[nodiscard]] inline bool operator>(const SemVer& a, const SemVer& b) noexcept { return compare_semver(a, b) > 0; }
[[nodiscard]] inline bool operator==(const SemVer& a, const SemVer& b) noexcept { return compare_semver(a, b) == 0; }

// PS3-style error codes for System Update dialogs.
enum class UpdateErrorCode {
  none = 0,
  network_unreachable,   // 80710092 - Cannot connect to GitHub / offline
  download_failed,       // 8002F14E - Download transfer or HTTP failure
  verification_failed,   // 8002F169 - Minisign signature or SHA-512/SHA-256 mismatch
  extract_failed,        // 8002F157 - Delta patch or archive extraction failure
  install_permission,    // 8002F1F9 - Install location is not writable / staging failure
  cancelled,             // 8002F156 - Cancelled by user
  unsupported_platform,  // 8002F147 - No compatible package asset on release
};

[[nodiscard]] std::string_view error_code_string(UpdateErrorCode code) noexcept;

struct UpdateDeltaFile {
  std::string path;
  std::uint64_t size{};
  std::string sha512;
  std::string from_sha512;
};

struct UpdateDelta {
  std::string from_version;
  std::string url;
  std::uint64_t size{};
  std::string sha512;
  std::vector<UpdateDeltaFile> files;
  std::vector<std::string> removed;
};

struct UpdateReleaseInfo {
  std::string version;
  std::string tag;
  std::string name;
  std::string notes;
  std::string released_at;
  bool prerelease{};
  bool manifest_verified{};
  bool using_delta{};

  std::string download_url;
  std::string asset_name;
  std::uint64_t download_size{};
  std::string expected_sha512;
  std::string expected_sha256;

  std::string full_url;
  std::string full_asset_name;
  std::uint64_t full_size{};
  std::string full_sha512;
  std::string full_sha256;

  std::optional<UpdateDelta> delta;
};

struct UpdateCheckOptions {
  std::string current_version;
  std::string platform;
  std::string repository{"phenom64/OpenXMB"};
  UpdateChannel channel{UpdateChannel::default_channel};
  std::optional<signature::MinisignKey> public_key;
  bool require_signature{false};
};

struct UpdateCheckResult {
  bool ok{};
  bool update_available{};
  UpdateErrorCode error_code{UpdateErrorCode::none};
  std::string error;
  std::optional<UpdateReleaseInfo> release;
};

struct UpdateProgress {
  std::string stage;
  std::uint64_t downloaded{};
  std::uint64_t total{};
  double fraction{-1.0}; // 0..1 or negative for indeterminate
};

using UpdateProgressCallback = std::function<bool(const UpdateProgress&)>;

struct UpdateStageResult {
  bool ok{};
  bool used_delta{};
  bool requires_manual_package_install{};
  std::filesystem::path staged_directory;
  std::filesystem::path swap_helper_script;
  std::filesystem::path downloaded_package;
  UpdateErrorCode error_code{UpdateErrorCode::none};
  std::string error;
};

[[nodiscard]] std::string current_update_platform();
[[nodiscard]] std::string current_installed_version();
[[nodiscard]] std::string format_byte_size(std::uint64_t bytes);

// Queries GitHub Releases for the selected channel. Default tracks stable
// releases and automatically falls back to the newest prerelease when the
// repository has no non-prerelease releases yet.
[[nodiscard]] UpdateCheckResult check_for_system_update(
    const UpdateCheckOptions& options,
    HttpTransport transport = http_get);

// Downloads, verifies (SHA-512 / SHA-256), and stages an update cleanly into
// <work_root>/staging (using the direct zstd delta patch when available,
// falling back automatically to the full package archive).
[[nodiscard]] UpdateStageResult download_and_stage_update(
    const UpdateReleaseInfo& release,
    const std::filesystem::path& install_root,
    const std::filesystem::path& work_root,
    HttpTransport transport = http_get,
    UpdateProgressCallback progress = {});

// Decompresses a zstd payload or applies a `zstd --patch-from` delta patch
// against `old_file` (when non-empty), writing to `out_file`.
[[nodiscard]] bool apply_zstd_payload(
    std::string_view compressed,
    const std::filesystem::path& old_file,
    const std::filesystem::path& out_file,
    std::string& error);

// Launches the platform swap helper detached so OpenXMB can exit and let the
// helper atomically replace the install directory with rollback protection.
[[nodiscard]] bool launch_staged_update_and_restart(
    const UpdateStageResult& staged,
    const std::filesystem::path& exe_path,
    std::string& error);

// Clears any post-update health marker and cleans up `.update-backup` once the
// newly updated build has booted cleanly.
void finalize_post_update_cleanup(const std::filesystem::path& install_root);

} // namespace openxmb::desktop::updater
