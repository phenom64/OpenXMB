#include "openxmb/desktop/media_discs.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace openxmb::desktop;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
}

int main() {
  try {
    // Three audio tracks: 3:00, 4:00 and 1:15.30 (frames), lead-out ends the last.
    const std::vector<TocEntry> cd{{1, false, 0}, {2, false, 13500}, {3, false, 31500}, {toc_lead_out, false, 31500 + 5655}};
    const auto tracks = audio_tracks_from_toc(cd);
    require(tracks.size() == 3, "three audio tracks expected");
    require(tracks[0].number == 1 && std::abs(tracks[0].seconds - 180.0) < 1e-9, "track 1 duration comes from the next track");
    require(std::abs(tracks[1].seconds - 240.0) < 1e-9, "track 2 duration");
    require(std::abs(tracks[2].seconds - 75.4) < 1e-9, "last track ends at the lead-out");
    require(disc_track_title(1) == "Track 01" && disc_track_title(12) == "Track 12", "track titles are zero padded");
    require(format_track_duration(225) == "3:45" && format_track_duration(75.4) == "1:15" && format_track_duration(3723) == "1:02:03" && format_track_duration(0) == "0:00",
            "duration formatting");

    // A data track makes it a mixed-mode or data disc (e.g. a PS1 game), not music.
    require(audio_tracks_from_toc({{1, true, 0}, {2, false, 20000}, {toc_lead_out, false, 40000}}).empty(), "mixed-mode disc is not an audio CD");
    require(audio_tracks_from_toc({{1, true, 0}, {toc_lead_out, false, 300000}}).empty(), "data disc is not an audio CD");
    require(audio_tracks_from_toc({}).empty() && audio_tracks_from_toc({{toc_lead_out, false, 100}}).empty(), "no tracks, no audio CD");
    // Tracks arrive in any order; a missing lead-out gives a zero-length last track rather than a crash.
    const auto unordered = audio_tracks_from_toc({{2, false, 1000}, {1, false, 0}});
    require(unordered.size() == 2 && unordered[0].number == 1 && unordered[1].seconds == 0.0, "unordered TOC without lead-out");

    require(classify_listing({"VIDEO_TS", "AUDIO_TS"}) == MediaDiscKind::dvd_video, "DVD-Video structure");
    require(classify_listing({"video_ts"}) == MediaDiscKind::dvd_video, "Linux lower-case DVD-Video structure");
    require(classify_listing({"BDMV", "CERTIFICATE"}) == MediaDiscKind::blu_ray, "Blu-ray structure");
    require(classify_listing({"autorun.inf", "photos"}) == std::nullopt, "data disc is not video");
    require(classify_listing({}) == std::nullopt, "empty listing");

    OpticalVolume volume;
    volume.root = "D:\\"; volume.device = "\\\\.\\D:"; volume.label = "MY_MOVIE";
    const auto audio = describe_media_disc(volume, {"Track01.cda", "Track02.cda"}, cd);
    require(audio && audio->kind == MediaDiscKind::audio_cd && audio->title == "Audio CD" && audio->tracks.size() == 3, "audio CD wins over its .cda listing");
    const auto movie = describe_media_disc(volume, {"VIDEO_TS"}, {{1, true, 0}, {toc_lead_out, false, 1000000}});
    require(movie && movie->kind == MediaDiscKind::dvd_video && movie->title == "MY_MOVIE" && movie->tracks.empty(), "DVD-Video uses its volume label");
    volume.label.clear();
    const auto bluray = describe_media_disc(volume, {"BDMV"}, {});
    require(bluray && bluray->kind == MediaDiscKind::blu_ray && bluray->title == "Blu-ray Disc", "Blu-ray falls back to a generic title");
    require(!describe_media_disc(volume, {"docs"}, {{1, true, 0}, {toc_lead_out, false, 5}}), "plain data disc yields nothing");
    require(!describe_media_disc(volume, {}, {}), "empty drive yields nothing");
    std::cout << "Media disc checks passed\n";
  } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
