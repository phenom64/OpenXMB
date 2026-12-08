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

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Minimal read-only client for the Subsonic REST API (1.16.1), compatible
// with Navidrome, Gonic, Airsonic and Subsonic itself. All calls are blocking
// and must run outside the render thread.
namespace openxmb::desktop::subsonic {
// False when the build was made without libcurl; callers can then explain
// that streaming is unavailable instead of attempting an empty request.
[[nodiscard]] bool network_available();

struct Server {
  std::string url, username, password;
  [[nodiscard]] bool configured() const;
};

struct Artist {
  std::string id, name;
  unsigned album_count{};
};

struct Album {
  std::string id, name, artist, artist_id, cover_id;
  unsigned song_count{}, year{};
  double duration{};
};

struct Track {
  std::string id, title, artist, album, cover_id, suffix, content_type;
  unsigned number{};
  double duration{};
  std::int64_t size{};
};

struct Playlist {
  std::string id, name, owner, cover_id;
  unsigned song_count{};
  double duration{};
};

struct Starred {
  std::vector<Artist> artists;
  std::vector<Album> albums;
  std::vector<Track> tracks;
};

struct SearchResult {
  std::vector<Artist> artists;
  std::vector<Album> albums;
  std::vector<Track> tracks;
};

struct ArtResult {
  enum class State { pending, ready, failed } state{State::failed};
  std::filesystem::path path;
};

// Downloads run on a bounded background pool. Repeated requests for the same
// artist or cover share one job and one cache file.
[[nodiscard]] ArtResult request_cover_art(const Server &server, std::string_view cover_id, bool artist);
[[nodiscard]] std::filesystem::path cover_art_path(const Server &server, std::string_view cover_id, bool artist);

class Client {
public:
  explicit Client(Server server);

  [[nodiscard]] const Server &server() const noexcept { return server_; }
  [[nodiscard]] bool ping(std::string &error) const;
  [[nodiscard]] std::vector<Artist> artists(std::string &error) const;
  [[nodiscard]] std::vector<Album> artist_albums(std::string_view artist_id, std::string &error) const;
  [[nodiscard]] std::vector<Album> albums(std::string &error) const;
  [[nodiscard]] std::vector<Track> album(std::string_view album_id, std::string &error) const;
  [[nodiscard]] std::vector<Playlist> playlists(std::string &error) const;
  [[nodiscard]] std::vector<Track> playlist(std::string_view playlist_id, std::string &error) const;
  [[nodiscard]] Starred starred(std::string &error) const;
  [[nodiscard]] SearchResult search(std::string_view query, std::string &error) const;
  [[nodiscard]] std::string stream_url(std::string_view track_id) const;
  [[nodiscard]] std::string cover_url(std::string_view cover_id, unsigned size = 300) const;
  // Writes cover art to `target` unless a non-empty image is already cached.
  bool download_cover(std::string_view cover_id, const std::filesystem::path &target, std::string &error) const;
  // Artist images use local artist artwork when the server has it, then the
  // artistInfo2 image URL. Missing art is not an error the caller must show.
  bool download_artist_cover(std::string_view artist_id, const std::filesystem::path &target, std::string &error) const;
  [[nodiscard]] static bool looks_like_image(std::string_view bytes);

  // Tokens and cache keys stay deterministic so playlists, URLs and artwork
  // survive restarts. Subsonic token auth is MD5(password + salt).
  static std::string auth_token(std::string_view password, std::string_view salt);
  static std::string stable_key(std::string_view text);
  static std::vector<Artist> parse_artists(std::string_view json, std::string &error);
  static std::vector<Album> parse_artist_albums(std::string_view json, std::string &error);
  static std::vector<Album> parse_album_list(std::string_view json, std::string &error);
  static std::vector<Track> parse_album(std::string_view json, std::string &error);
  static std::vector<Playlist> parse_playlists(std::string_view json, std::string &error);
  static std::vector<Track> parse_playlist(std::string_view json, std::string &error);
  static Starred parse_starred(std::string_view json, std::string &error);
  static SearchResult parse_search(std::string_view json, std::string &error);

private:
  [[nodiscard]] std::string request(std::string_view method,
                                    const std::vector<std::pair<std::string, std::string>> &parameters,
                                    bool json_response, std::string &error) const;
  [[nodiscard]] std::string fetch_url(std::string_view url, std::string &error, bool redirects = false) const;
  [[nodiscard]] std::string signed_query(std::string_view method,
                                         const std::vector<std::pair<std::string, std::string>> &parameters,
                                         bool json_response) const;

  Server server_;
  std::string salt_;
};
} // namespace openxmb::desktop::subsonic