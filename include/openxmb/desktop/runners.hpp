#pragma once

#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/session.hpp"
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace openxmb::desktop {
struct RunnerDiscoveryOptions {
  std::map<std::string, std::filesystem::path> executable_overrides;
  std::vector<std::filesystem::path> search_roots;
  bool search_path{true}, search_defaults{true};
};
// Reads only runner.<known-id>.path. Empty values restore normal discovery;
// all unrelated preferences are ignored. This function performs no I/O.
[[nodiscard]] RunnerDiscoveryOptions runner_options_from_preferences(const std::map<std::string, std::string>& preferences);
struct RunnerDescriptor {
  std::string id, name;
  std::filesystem::path executable;
  TrackingQuality tracking{TrackingQuality::unknown};
  bool requires_content{}, requires_core{};
  std::string message;
  explicit operator bool() const noexcept { return !executable.empty(); }
};
// Returns all seven supported runners, including actionable missing entries.
// Probes local files only, never starts an emulator, installs or downloads.
[[nodiscard]] std::vector<RunnerDescriptor> discover_runners(const RunnerDiscoveryOptions& options = {});
// Installed libretro core whose file name is `name` (with or without the
// _libretro suffix), searched in OPENXMB_CORE_DIR, OpenXMB's data and the
// RetroArch installation's cores folders. Probes files only.
[[nodiscard]] std::optional<std::filesystem::path> find_libretro_core(const std::string& name,
    const std::filesystem::path& retroarch_executable = {});
// Best installed core for unambiguous content (.sfc, .gba, .n64, ...) in
// preference order; nullopt for ambiguous or unknown content types.
[[nodiscard]] std::optional<std::filesystem::path> suggest_libretro_core(const std::filesystem::path& content,
    const std::filesystem::path& retroarch_executable = {});
// Core names (without the _libretro suffix) that run content with this file
// extension, in preference order; empty for ambiguous or unknown content.
[[nodiscard]] std::vector<std::string> libretro_core_candidates(const std::filesystem::path& content);
// The core OpenXMB offers to download for this content: the first candidate.
[[nodiscard]] std::optional<std::string> recommended_libretro_core(const std::filesystem::path& content);
struct LaunchPlan {
  bool success{};
  std::string runner, message;
  std::string missing_core; // Core name to offer for download when launch failed for lack of one.
  std::vector<std::string> arguments; // Includes executable as argv[0].
  std::filesystem::path working_directory;
  TrackingQuality tracking{TrackingQuality::unknown};
  explicit operator bool() const noexcept { return success; }
};
// Native entries preserve explicit executable/argv/cwd. Named runners validate
// content/core and generate defaults only when no explicit argv is supplied.
// fullscreen requests the runner's supported startup option; absence leaves
// the emulator's own configuration in control where no inverse flag exists.
[[nodiscard]] LaunchPlan plan_game_launch(const Game& game, const RunnerDiscoveryOptions& options = {}, bool fullscreen = true);
} // namespace openxmb::desktop
