#pragma once

#include "openxmb/desktop/discs.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace openxmb::desktop {

// Non-game media in an optical drive. Like the PS3, an audio CD appears first
// in the Music column and a DVD-Video / Blu-ray disc first in the Video column.
enum class MediaDiscKind { audio_cd, dvd_video, blu_ray };

// One row of a CD table of contents. The lead-out has number 0xAA.
inline constexpr unsigned toc_lead_out = 0xAA;
struct TocEntry {
  unsigned number{};
  bool data{};          // Control bit 2: a data (not Red Book audio) track
  std::uint32_t lba{};  // logical block address, 75 per second
};

struct DiscTrack {
  unsigned number{};
  double seconds{};
};

struct MediaDisc {
  MediaDiscKind kind{MediaDiscKind::audio_cd};
  std::string title;              // "Audio CD", or the volume label of a video disc
  OpticalVolume volume;           // root (when mounted) and device
  std::vector<DiscTrack> tracks;  // audio CDs only
};

// Audio tracks of a table of contents, with durations taken from the next
// track (the lead-out ends the last). Empty unless the disc is pure Red Book:
// at least one audio track and no data track, so that mixed-mode game discs
// are not mistaken for music.
[[nodiscard]] std::vector<DiscTrack> audio_tracks_from_toc(const std::vector<TocEntry>& toc);
// VIDEO_TS (DVD-Video) or BDMV (Blu-ray) among the root's entries, matched
// case-insensitively. Blu-ray wins when both exist.
[[nodiscard]] std::optional<MediaDiscKind> classify_listing(const std::vector<std::string>& root_entries);
// Combines both: an audio table of contents, else the file-system structure.
[[nodiscard]] std::optional<MediaDisc> describe_media_disc(const OpticalVolume& volume,
                                                           const std::vector<std::string>& root_entries,
                                                           const std::vector<TocEntry>& toc);
// "Track 01"
[[nodiscard]] std::string disc_track_title(unsigned number);
// "3:45", or "1:02:03" from an hour up
[[nodiscard]] std::string format_track_duration(double seconds);

// Audio CDs, DVD-Video and Blu-ray discs currently in an optical drive. May
// block while a drive spins up; never raises a system dialog. Windows reads the
// table of contents with IOCTL_CDROM_READ_TOC and Linux with CDROMREADTOC*;
// macOS reads the cddafs track files. Audio CD titles are always "Audio CD"
// (CD-Text is not read).
[[nodiscard]] std::vector<MediaDisc> discover_media_discs();

} // namespace openxmb::desktop
