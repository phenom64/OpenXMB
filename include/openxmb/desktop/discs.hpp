#pragma once

#include "openxmb/desktop/library.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace openxmb::desktop {

// Console game media that OpenXMB can hand to an installed emulator. Detection
// reads only file-system metadata (PARAM.SFO, SYSTEM.CNF); nothing is executed
// and no emulator configuration is touched.
enum class DiscSystem { ps1, ps2, ps3, psp };

struct DiscIdentity {
  DiscSystem system{DiscSystem::ps2};
  std::string title;     // PARAM.SFO title, or the volume/file name when the disc carries none
  std::string title_id;  // BLUS30001, SLUS-20062, ULUS-10041...
  std::string label;     // ISO9660 volume identifier or the mounted volume label
};

[[nodiscard]] std::string_view disc_system_name(DiscSystem system) noexcept;
// Runner id that boots the system: rpcs3, pcsx2, duckstation or ppsspp.
[[nodiscard]] std::string_view disc_system_runner(DiscSystem system) noexcept;

// Identify a mounted disc/folder. Child names are matched case-insensitively
// because Linux maps ISO9660 names to lower case.
[[nodiscard]] std::optional<DiscIdentity> identify_disc_volume(const std::filesystem::path& root);
// Identify an ISO9660 image (.iso, or the first data track named by a .cue).
// Cooked 2048-byte and raw 2352-byte sectors are supported.
[[nodiscard]] std::optional<DiscIdentity> identify_disc_image(const std::filesystem::path& image);

// A library entry for an image found by a scan. PS3 images also extract their
// ICON0/PIC1/ICON1/SND0 media into `media_directory` (skipped when empty).
[[nodiscard]] Game disc_image_game(const std::filesystem::path& image, const DiscIdentity& identity,
                                   const std::filesystem::path& media_directory = {});

struct OpticalVolume {
  std::filesystem::path root;    // mounted file-system root (D:\ , /run/media/u/DISC)
  std::filesystem::path device;  // raw device address for emulators (\\.\D: , /dev/sr0), may be empty
  std::string label;
  std::string serial;            // volume serial where the platform reports one (Windows)
};
// Optical drives that currently hold a readable medium. Never blocks on an
// empty drive and never raises a system dialog.
[[nodiscard]] std::vector<OpticalVolume> optical_volumes();

struct InsertedDisc {
  Game game;                    // transient; id begins with "disc-" and is never stored in the library
  OpticalVolume volume;
};
// Game discs among the given volumes. With no argument the optical drives are
// scanned and each medium is read only once while it stays in its drive, so
// polling does not keep the disc spinning.
[[nodiscard]] std::vector<InsertedDisc> discover_inserted_game_discs(std::vector<OpticalVolume> volumes = {});
// True for the transient entries above.
[[nodiscard]] bool is_inserted_disc_game(const Game& game) noexcept;

} // namespace openxmb::desktop
