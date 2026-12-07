#pragma once
#include "openxmb/desktop/http.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
namespace openxmb::desktop {
enum class CorePlatform { windows, gnu_linux, macos };
enum class CoreArch { x86_64, arm64, unknown };
struct CoreTarget { CorePlatform platform{}; CoreArch arch{CoreArch::unknown}; };
// The platform and processor this binary runs on.
[[nodiscard]] CoreTarget host_core_target();
// "SNES9X_libretro" and "snes9x" both give "snes9x"; an empty string means the
// name is not a plain buildbot core name ([a-z0-9_.-] only, no separators).
[[nodiscard]] std::string libretro_core_base_name(std::string_view name);
// snes9x -> snes9x_libretro.dll / .so / .dylib for the platform.
[[nodiscard]] std::string libretro_core_file_name(std::string_view name, CorePlatform platform);
// Official libretro buildbot nightly archive and per-core info file. Empty when
// the name is invalid or the buildbot publishes nothing for this target.
[[nodiscard]] std::string libretro_core_url(std::string_view name, const CoreTarget& target);
// Archive of every core's .info file; per-core info files are not published on the buildbot.
[[nodiscard]] std::string libretro_core_info_archive_url();
// display_name from the text of a .info file; empty when absent or unsuitable.
[[nodiscard]] std::string libretro_core_display_name(std::string_view info_text);
// Human name of an installed core from the .info file beside it, else a tidied
// file stem ("mupen64plus_next"). Reads files only.
[[nodiscard]] std::string libretro_core_title(const std::filesystem::path& core);
// OpenXMB's own cores folder (never RetroArch's), also searched by discovery.
[[nodiscard]] std::filesystem::path managed_libretro_core_directory();
// Base names of the cores in a directory that were installed for this platform.
[[nodiscard]] std::vector<std::string> installed_libretro_core_names(const std::filesystem::path& directory, CorePlatform platform);
struct CoreInstallResult {
  std::filesystem::path path; std::string name, title, error;
  explicit operator bool() const noexcept { return !path.empty() && error.empty(); }
};
// Returning false cancels. `stage` is "Downloading", "Verifying" or "Installing".
using CoreProgress = std::function<bool(std::string_view stage, std::uint64_t done, std::uint64_t total)>;
// Downloads one core from the buildbot into `directory`. The buildbot publishes
// no signatures or digests: integrity rests on HTTPS, a single-entry zip with a
// valid checksum, size limits and a native-library header check. The previous
// copy is kept (as <file>.previous) until the new one has replaced it.
[[nodiscard]] CoreInstallResult install_libretro_core(const std::filesystem::path& directory, std::string_view name,
    const CoreTarget& target, const HttpTransport& transport, const CoreProgress& progress = {});
// Installs several cores in order; one failure does not stop the rest. Afterwards
// the info archive is fetched once (best effort) to give each core its display name.
struct CoreBatchResult { std::vector<CoreInstallResult> done, failed; bool cancelled{}; };
[[nodiscard]] CoreBatchResult install_libretro_cores(const std::filesystem::path& directory, const std::vector<std::string>& names,
    const CoreTarget& target, const HttpTransport& transport, const CoreProgress& progress = {});
namespace detail {
// Extracts the only permitted entry of a core archive to `destination`; throws
// std::runtime_error with a user-facing message for anything else.
void extract_libretro_core_archive(std::string_view bytes, std::string_view expected_file_name, const std::filesystem::path& destination);
// Reads the named top-level entries (each at most 64 KiB) of a zip, ignoring all others.
[[nodiscard]] std::map<std::string, std::string> read_zip_entries(std::string_view bytes, const std::set<std::string>& names);
[[nodiscard]] bool looks_like_native_library(std::string_view header, CorePlatform platform);
} // namespace detail
} // namespace openxmb::desktop
