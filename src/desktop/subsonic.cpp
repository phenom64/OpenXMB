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

#include "openxmb/desktop/subsonic.hpp"
#include "openxmb/integrations/desktop.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <thread>

#ifdef OPENXMB_HAVE_CURL
#include <curl/curl.h>
#endif
extern "C" {
#include <libavutil/md5.h>
#include <libavutil/mem.h>
}

#ifndef OPENXMB_VERSION_STRING
#define OPENXMB_VERSION_STRING "development"
#endif

namespace openxmb::desktop::subsonic {
namespace {
constexpr std::size_t maximum_body = 16u * 1024u * 1024u;
constexpr const char *api_version = "1.16.1";

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
  return value;
}

std::string trim(std::string value) {
  const auto first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

bool invalid_text(std::string_view text) {
  return text.find('\0') != std::string_view::npos || text.find('\r') != std::string_view::npos ||
         text.find('\n') != std::string_view::npos;
}

// A server address is a scheme plus authority and an optional base path, as
// used by Navidrome behind a reverse proxy. Credentials in the URL and query
// or fragment parts are refused so tokens are the only secrets sent.
bool validate_server_url(std::string_view url, std::string &error) {
  if (url.empty() || url.size() > 2048 || invalid_text(url)) {
    error = "Enter the Subsonic server address.";
    return false;
  }
  for (const unsigned char character : url)
    if (character <= 32 || character == 127) {
      error = "The Subsonic server address cannot contain spaces or control characters.";
      return false;
    }
  const auto scheme = lower(std::string(url.substr(0, url.find(':'))));
  std::size_t prefix{};
  if (scheme == "https") prefix = 8;
  else if (scheme == "http") prefix = 7;
  else {
    error = "The Subsonic server address must start with http:// or https://.";
    return false;
  }
  if (url.size() <= prefix) {
    error = "The Subsonic server address has no host.";
    return false;
  }
  if (url.find_first_of("?#") != std::string_view::npos) {
    error = "Remove the query or fragment from the Subsonic server address.";
    return false;
  }
  const auto authority_end = url.find('/', prefix);
  const auto authority = url.substr(prefix, authority_end == std::string_view::npos ? std::string_view::npos : authority_end - prefix);
  if (authority.empty()) {
    error = "The Subsonic server address has no host.";
    return false;
  }
  if (authority.find('@') != std::string_view::npos) {
    error = "Remove the login details from the Subsonic server address.";
    return false;
  }
  return true;
}

std::string normalized_base(std::string url) {
  url = trim(std::move(url));
  while (!url.empty() && url.back() == '/') url.pop_back();
  return url;
}

std::string md5_hex(std::string_view text) {
  std::unique_ptr<AVMD5, decltype(&av_free)> context(av_md5_alloc(), &av_free);
  if (!context) return {};
  av_md5_init(context.get());
  av_md5_update(context.get(), reinterpret_cast<const std::uint8_t *>(text.data()), text.size());
  std::uint8_t digest[16]{};
  av_md5_final(context.get(), digest);
  static constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(32);
  for (const auto byte : digest) {
    result.push_back(digits[byte >> 4]);
    result.push_back(digits[byte & 15]);
  }
  return result;
}

std::string random_salt() {
  std::random_device device;
  std::uint64_t value = (static_cast<std::uint64_t>(device()) << 32) ^ device();
  value ^= static_cast<std::uint64_t>(device()) * 0x9e3779b97f4a7c15ULL;
  static constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(16);
  for (unsigned i = 0; i < 16; ++i) result.push_back(digits[(value >> (i * 4)) & 15]);
  return result;
}

std::string string_value(const nlohmann::json &object, const char *key) {
  const auto found = object.find(key);
  return found != object.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

unsigned unsigned_value(const nlohmann::json &object, const char *key) {
  const auto found = object.find(key);
  if (found == object.end()) return 0;
  if (found->is_number_unsigned()) return found->get<unsigned>();
  if (found->is_number_integer()) return static_cast<unsigned>(std::max<std::int64_t>(0, found->get<std::int64_t>()));
  if (found->is_number_float()) return static_cast<unsigned>(std::max(0.0, found->get<double>()));
  return 0;
}

double real_value(const nlohmann::json &object, const char *key) {
  const auto found = object.find(key);
  if (found == object.end()) return 0.0;
  if (found->is_number()) return found->get<double>();
  return 0.0;
}

std::string first_string(const nlohmann::json &object, std::initializer_list<const char *> keys) {
  for (const auto *key : keys) {
    auto value = string_value(object, key);
    if (!value.empty()) return value;
  }
  return {};
}

std::optional<nlohmann::json> successful_response(std::string_view body, std::string &error) {
  auto document = nlohmann::json::parse(body, nullptr, false);
  if (document.is_discarded()) {
    error = "The server did not return a valid Subsonic response.";
    return std::nullopt;
  }
  const auto found = document.find("subsonic-response");
  if (found == document.end() || !found->is_object()) {
    error = "This address does not look like a Subsonic server.";
    return std::nullopt;
  }
  if (string_value(*found, "status") != "ok") {
    const auto failure = found->find("error");
    auto message = failure != found->end() && failure->is_object() ? string_value(*failure, "message") : std::string{};
    if (message.empty()) message = "The Subsonic server rejected the request.";
    error = std::move(message);
    return std::nullopt;
  }
  return *found;
}

Track parse_track(const nlohmann::json &object) {
  Track track;
  track.id = string_value(object, "id");
  track.title = first_string(object, {"title", "name"});
  track.artist = string_value(object, "artist");
  track.album = string_value(object, "album");
  track.cover_id = string_value(object, "coverArt");
  track.suffix = string_value(object, "suffix");
  track.content_type = string_value(object, "contentType");
  track.number = unsigned_value(object, "track");
  track.duration = real_value(object, "duration");
  track.size = static_cast<std::int64_t>(real_value(object, "size"));
  return track;
}

Album album_from_json(const nlohmann::json &object) {
  Album album;
  album.id = string_value(object, "id");
  album.name = first_string(object, {"name", "title", "album"});
  album.artist = string_value(object, "artist");
  album.artist_id = string_value(object, "artistId");
  album.cover_id = string_value(object, "coverArt");
  album.song_count = unsigned_value(object, "songCount");
  album.year = unsigned_value(object, "year");
  album.duration = real_value(object, "duration");
  return album;
}

std::vector<Artist> artists_from_array(const nlohmann::json &array) {
  std::vector<Artist> result;
  if (!array.is_array()) return result;
  for (const auto &entry : array) {
    if (!entry.is_object()) continue;
    Artist artist;
    artist.id = string_value(entry, "id");
    artist.name = string_value(entry, "name");
    artist.album_count = unsigned_value(entry, "albumCount");
    if (!artist.id.empty() && !artist.name.empty()) result.push_back(std::move(artist));
  }
  return result;
}

std::vector<Album> albums_from_array(const nlohmann::json &array) {
  std::vector<Album> result;
  if (!array.is_array()) return result;
  for (const auto &entry : array) {
    if (!entry.is_object()) continue;
    auto album = album_from_json(entry);
    if (!album.id.empty()) result.push_back(std::move(album));
  }
  return result;
}

std::vector<Track> tracks_from_array(const nlohmann::json &array) {
  std::vector<Track> result;
  if (!array.is_array()) return result;
  for (const auto &entry : array) {
    if (!entry.is_object()) continue;
    auto track = parse_track(entry);
    if (!track.id.empty()) result.push_back(std::move(track));
  }
  return result;
}
bool cached_image(const std::filesystem::path &path) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error) || error) return false;
  const auto size = std::filesystem::file_size(path, error);
  if (error || size == 0) return false;
  std::ifstream input(path, std::ios::binary);
  std::array<char, 16> magic{};
  input.read(magic.data(), static_cast<std::streamsize>(magic.size()));
  return Client::looks_like_image(std::string_view(magic.data(), static_cast<std::size_t>(input.gcount())));
}

bool write_bytes_atomic(const std::filesystem::path &target, std::string_view body, std::string &error) {
  try {
    std::filesystem::create_directories(target.parent_path());
    static std::atomic<unsigned> serial{};
    auto temporary = target;
    temporary += ".tmp" + std::to_string(++serial);
    {
      std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
      output.write(body.data(), static_cast<std::streamsize>(body.size()));
      if (!output) throw std::runtime_error("Cannot write cover art");
    }
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, target, filesystem_error);
    if (filesystem_error) {
      std::filesystem::remove(temporary, filesystem_error);
      filesystem_error.clear();
      if (!std::filesystem::is_regular_file(target, filesystem_error)) throw std::runtime_error("Cannot save cover art");
    }
    return true;
  } catch (const std::exception &failure) {
    error = failure.what();
    return false;
  }
}

// Artist image URLs from artistInfo2 are normally absolute, but reverse
// proxies and some servers return protocol-relative or root-relative paths.
std::string resolve_art_url(const std::string &server, std::string url) {
  if (url.starts_with("http://") || url.starts_with("https://")) return url;
  const auto scheme_end = server.find("://");
  if (scheme_end == std::string::npos) return {};
  if (url.starts_with("//")) return server.substr(0, scheme_end + 1) + url;
  if (!url.empty() && url.front() == '/') {
    const auto host_end = server.find('/', scheme_end + 3);
    return server.substr(0, host_end == std::string::npos ? server.size() : host_end) + url;
  }
  return {};
}
} // namespace

bool Server::configured() const {
  return !trim(url).empty() && !username.empty() && !password.empty();
}

bool network_available() {
#ifdef OPENXMB_HAVE_CURL
  return true;
#else
  return false;
#endif
}

Client::Client(Server server) : server_(std::move(server)), salt_(random_salt()) { server_.url = normalized_base(std::move(server_.url)); }

std::string Client::auth_token(std::string_view password, std::string_view salt) {
  return md5_hex(std::string(password) + std::string(salt));
}

std::string Client::stable_key(std::string_view text) {
  return md5_hex(text);
}

std::string Client::signed_query(std::string_view method,
                                 const std::vector<std::pair<std::string, std::string>> &parameters,
                                 bool json_response) const {
  std::vector<std::pair<std::string, std::string>> all{
      {"u", server_.username},
      {"t", auth_token(server_.password, salt_)},
      {"s", salt_},
      {"v", api_version},
      {"c", "OpenXMB"},
  };
  if (json_response) all.emplace_back("f", "json");
  all.insert(all.end(), parameters.begin(), parameters.end());

#ifdef OPENXMB_HAVE_CURL
  const auto release = [](CURL *value) { curl_easy_cleanup(value); };
  const std::unique_ptr<CURL, decltype(release)> handle(curl_easy_init(), release);
  if (!handle) return {};
  std::string query;
  for (const auto &[key, value] : all) {
    char *escaped = curl_easy_escape(handle.get(), value.data(), static_cast<int>(value.size()));
    if (!escaped) return {};
    if (!query.empty()) query.push_back('&');
    query.append(key);
    query.push_back('=');
    query.append(escaped);
    curl_free(escaped);
  }
  return server_.url + "/rest/" + std::string(method) + ".view?" + query;
#else
  (void)method;
  (void)all;
  return {};
#endif
}

std::string Client::fetch_url(std::string_view url, std::string &error, bool redirects) const {
  if (url.empty() || url.size() > 32768 || invalid_text(url)) {
    error = "The artwork address is invalid.";
    return {};
  }
  if (!url.starts_with("http://") && !url.starts_with("https://")) {
    error = "The artwork address must start with http:// or https://.";
    return {};
  }
#ifdef OPENXMB_HAVE_CURL
  static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
  if (initialized != CURLE_OK) {
    error = "The network service could not initialize.";
    return {};
  }
  const auto release = [](CURL *value) { curl_easy_cleanup(value); };
  const std::unique_ptr<CURL, decltype(release)> client(curl_easy_init(), release);
  if (!client) {
    error = "The network request could not initialize.";
    return {};
  }
  std::string body;
  struct Sink {
    std::string *body;
    bool exceeded{};
  } sink{&body};
  const std::string owned_url(url);
  curl_easy_setopt(client.get(), CURLOPT_URL, owned_url.c_str());
  curl_easy_setopt(client.get(), CURLOPT_USERAGENT, "OpenXMB/" OPENXMB_VERSION_STRING);
  curl_easy_setopt(client.get(), CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(client.get(), CURLOPT_CONNECTTIMEOUT, 4L);
  curl_easy_setopt(client.get(), CURLOPT_TIMEOUT, redirects ? 20L : 15L);
  curl_easy_setopt(client.get(), CURLOPT_PROTOCOLS_STR, "http,https");
  curl_easy_setopt(client.get(), CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
  // Subsonic tokens travel in the query string, so API requests never follow a
  // redirect. Artist image URLs may redirect to a CDN.
  curl_easy_setopt(client.get(), CURLOPT_FOLLOWLOCATION, redirects ? 1L : 0L);
  curl_easy_setopt(client.get(), CURLOPT_MAXREDIRS, redirects ? 5L : 0L);
  curl_easy_setopt(client.get(), CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(maximum_body));
  curl_easy_setopt(client.get(), CURLOPT_WRITEFUNCTION, +[](char *data, std::size_t size, std::size_t count, void *context) -> std::size_t {
    auto &sink = *static_cast<Sink *>(context);
    if (size && count > SIZE_MAX / size) {
      sink.exceeded = true;
      return 0;
    }
    const auto bytes = size * count;
    if (bytes > maximum_body - sink.body->size()) {
      sink.exceeded = true;
      return 0;
    }
    try {
      sink.body->append(data, bytes);
      return bytes;
    } catch (...) {
      sink.exceeded = true;
      return 0;
    }
  });
  curl_easy_setopt(client.get(), CURLOPT_WRITEDATA, &sink);
  const auto status = curl_easy_perform(client.get());
  long http_status{};
  curl_easy_getinfo(client.get(), CURLINFO_RESPONSE_CODE, &http_status);
  if (sink.exceeded || status == CURLE_FILESIZE_EXCEEDED) error = "The server response is too large.";
  else if (status == CURLE_OPERATION_TIMEDOUT) error = "The server did not respond in time.";
  else if (status != CURLE_OK) error = "Could not reach the server. Check the address and network connection.";
  else if (http_status == 401 || http_status == 403) error = "The Subsonic server rejected the username or password.";
  else if (http_status == 404 || http_status == 204) error = "The server has no artwork for this item.";
  else if (http_status < 200 || http_status >= 300) error = "The server returned HTTP " + std::to_string(http_status) + ".";
  if (!error.empty()) return {};
  return body;
#else
  (void)redirects;
  error = "This build does not include network music support.";
  return {};
#endif
}

std::string Client::request(std::string_view method,
                            const std::vector<std::pair<std::string, std::string>> &parameters,
                            bool json_response, std::string &error) const {
  if (!server_.configured()) {
    error = "Set the Subsonic server address and sign-in details in Settings > Music.";
    return {};
  }
  if (!validate_server_url(server_.url, error)) return {};
  if (!network_available()) {
    error = "This build does not include network music support.";
    return {};
  }
  const auto url = signed_query(method, parameters, json_response);
  if (url.empty()) {
    error = "The Subsonic request could not be built.";
    return {};
  }
  return fetch_url(url, error);
}

bool Client::ping(std::string &error) const {
  auto body = request("ping", {}, true, error);
  if (error.empty() && !successful_response(body, error)) return false;
  return error.empty();
}

std::vector<Artist> Client::artists(std::string &error) const {
  const auto body = request("getArtists", {}, true, error);
  if (!error.empty()) return {};
  return parse_artists(body, error);
}

std::vector<Album> Client::artist_albums(std::string_view artist_id, std::string &error) const {
  const auto body = request("getArtist", {{"id", std::string(artist_id)}}, true, error);
  if (!error.empty()) return {};
  return parse_artist_albums(body, error);
}

std::vector<Album> Client::albums(std::string &error) const {
  // getAlbumList2 is paged. Walk it until a short page arrives so "Albums"
  // covers libraries larger than the server's 500-item response limit.
  std::vector<Album> result;
  for (unsigned offset = 0; offset < 5000; offset += 500) {
    const auto body = request("getAlbumList2",
                              {{"type", "alphabeticalByName"}, {"size", "500"},
                               {"offset", std::to_string(offset)}},
                              true, error);
    if (!error.empty()) return {};
    auto page = parse_album_list(body, error);
    if (!error.empty()) return {};
    const auto count = page.size();
    result.insert(result.end(), std::make_move_iterator(page.begin()), std::make_move_iterator(page.end()));
    if (count < 500) break;
  }
  return result;
}

std::vector<Track> Client::album(std::string_view album_id, std::string &error) const {
  const auto body = request("getAlbum", {{"id", std::string(album_id)}}, true, error);
  if (!error.empty()) return {};
  return parse_album(body, error);
}

std::vector<Playlist> Client::playlists(std::string &error) const {
  const auto body = request("getPlaylists", {}, true, error);
  if (!error.empty()) return {};
  return parse_playlists(body, error);
}

std::vector<Track> Client::playlist(std::string_view playlist_id, std::string &error) const {
  const auto body = request("getPlaylist", {{"id", std::string(playlist_id)}}, true, error);
  if (!error.empty()) return {};
  return parse_playlist(body, error);
}

Starred Client::starred(std::string &error) const {
  const auto body = request("getStarred2", {}, true, error);
  if (!error.empty()) return {};
  return parse_starred(body, error);
}

SearchResult Client::search(std::string_view query, std::string &error) const {
  if (trim(std::string(query)).empty()) {
    error = "Enter something to search for.";
    return {};
  }
  const auto body = request("search3",
                            {{"query", std::string(query)}, {"artistCount", "20"}, {"albumCount", "50"},
                             {"songCount", "100"}},
                            true, error);
  if (!error.empty()) return {};
  return parse_search(body, error);
}

std::string Client::stream_url(std::string_view track_id) const {
  return signed_query("stream", {{"id", std::string(track_id)}, {"format", "raw"}}, false);
}

std::string Client::cover_url(std::string_view cover_id, unsigned size) const {
  return signed_query("getCoverArt", {{"id", std::string(cover_id)}, {"size", std::to_string(size)}}, false);
}

bool Client::looks_like_image(std::string_view bytes) {
  const auto byte = [&](std::size_t index) { return static_cast<unsigned char>(bytes[index]); };
  if (bytes.size() >= 3 && byte(0) == 0xff && byte(1) == 0xd8 && byte(2) == 0xff) return true;
  if (bytes.size() >= 8 && bytes.substr(0, 8) == std::string_view("\x89PNG\r\n\x1a\n", 8)) return true;
  if (bytes.size() >= 6 && (bytes.substr(0, 6) == "GIF87a" || bytes.substr(0, 6) == "GIF89a")) return true;
  if (bytes.size() >= 12 && bytes.substr(0, 4) == "RIFF" && bytes.substr(8, 4) == "WEBP") return true;
  if (bytes.size() >= 2 && byte(0) == 'B' && byte(1) == 'M') return true;
  return false;
}

bool Client::download_cover(std::string_view cover_id, const std::filesystem::path &target, std::string &error) const {
  if (cover_id.empty()) {
    error = "This item has no cover art.";
    return false;
  }
  if (cached_image(target)) return true;
  auto body = request("getCoverArt", {{"id", std::string(cover_id)}, {"size", "160"}}, false, error);
  if (!error.empty()) return false;
  if (!looks_like_image(body)) {
    error = "The server did not return image artwork.";
    return false;
  }
  return write_bytes_atomic(target, body, error);
}

bool Client::download_artist_cover(std::string_view artist_id, const std::filesystem::path &target, std::string &error) const {
  if (artist_id.empty()) {
    error = "This artist has no artwork.";
    return false;
  }
  if (cached_image(target)) return true;
  // Navidrome stores artist artwork and serves it through getCoverArt with the
  // artist id. Fall back to the artistInfo2 image (often Last.fm) if the
  // server does not have local art.
  std::string local_error;
  if (download_cover(artist_id, target, local_error)) return true;
  auto body = request("getArtistInfo2", {{"id", std::string(artist_id)}}, true, error);
  if (!error.empty()) {
    error = std::move(local_error);
    return false;
  }
  const auto response = successful_response(body, error);
  if (!response) {
    error = std::move(local_error);
    return false;
  }
  std::string image_url;
  for (const auto *key : {"artistInfo2", "artistInfo"}) {
    const auto info = response->find(key);
    if (info == response->end() || !info->is_object()) continue;
    image_url = first_string(*info, {"largeImageUrl", "mediumImageUrl", "smallImageUrl"});
    if (!image_url.empty()) break;
  }
  if (image_url.empty()) {
    error = std::move(local_error);
    return false;
  }
  image_url = resolve_art_url(server_.url, std::move(image_url));
  if (image_url.empty()) {
    error = std::move(local_error);
    return false;
  }
  std::string remote_error;
  const auto image = fetch_url(image_url, remote_error, true);
  if (!remote_error.empty() || !looks_like_image(image)) {
    error = std::move(local_error);
    return false;
  }
  return write_bytes_atomic(target, image, error);
}

std::vector<Artist> Client::parse_artists(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  const auto artists = response->find("artists");
  if (artists == response->end() || !artists->is_object()) return {};
  const auto indexes = artists->find("index");
  if (indexes == artists->end() || !indexes->is_array()) return {};
  std::vector<Artist> result;
  for (const auto &index : *indexes) {
    if (!index.is_object()) continue;
    const auto entries = index.find("artist");
    if (entries == index.end()) continue;
    auto found = artists_from_array(*entries);
    result.insert(result.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
  }
  return result;
}

std::vector<Album> Client::parse_artist_albums(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  const auto artist = response->find("artist");
  if (artist == response->end() || !artist->is_object()) return {};
  const auto entries = artist->find("album");
  if (entries == artist->end() || !entries->is_array()) return {};
  std::vector<Album> result;
  for (const auto &entry : *entries)
    if (entry.is_object()) {
      auto album = album_from_json(entry);
      if (!album.id.empty()) result.push_back(std::move(album));
    }
  return result;
}

std::vector<Album> Client::parse_album_list(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  const auto list = response->find("albumList2");
  if (list == response->end() || !list->is_object()) return {};
  const auto entries = list->find("album");
  if (entries == list->end() || !entries->is_array()) return {};
  std::vector<Album> result;
  for (const auto &entry : *entries)
    if (entry.is_object()) {
      auto album = album_from_json(entry);
      if (!album.id.empty()) result.push_back(std::move(album));
    }
  return result;
}

std::vector<Track> Client::parse_album(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  const auto album = response->find("album");
  if (album == response->end() || !album->is_object()) return {};
  const auto entries = album->find("song");
  if (entries == album->end()) return {};
  return tracks_from_array(*entries);
}

std::vector<Playlist> Client::parse_playlists(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  const auto playlists = response->find("playlists");
  if (playlists == response->end() || !playlists->is_object()) return {};
  const auto entries = playlists->find("playlist");
  if (entries == playlists->end() || !entries->is_array()) return {};
  std::vector<Playlist> result;
  for (const auto &entry : *entries) {
    if (!entry.is_object()) continue;
    Playlist playlist;
    playlist.id = string_value(entry, "id");
    playlist.name = first_string(entry, {"name", "title"});
    playlist.owner = string_value(entry, "owner");
    playlist.cover_id = string_value(entry, "coverArt");
    playlist.song_count = unsigned_value(entry, "songCount");
    playlist.duration = real_value(entry, "duration");
    if (!playlist.id.empty()) result.push_back(std::move(playlist));
  }
  return result;
}

std::vector<Track> Client::parse_playlist(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  const auto playlist = response->find("playlist");
  if (playlist == response->end() || !playlist->is_object()) return {};
  const auto entries = playlist->find("entry");
  if (entries == playlist->end()) return {};
  return tracks_from_array(*entries);
}

Starred Client::parse_starred(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  auto starred = response->find("starred2");
  if (starred == response->end() || !starred->is_object()) starred = response->find("starred");
  if (starred == response->end() || !starred->is_object()) return {};
  Starred result;
  if (const auto artists = starred->find("artist"); artists != starred->end())
    result.artists = artists_from_array(*artists);
  if (const auto albums = starred->find("album"); albums != starred->end())
    result.albums = albums_from_array(*albums);
  if (const auto songs = starred->find("song"); songs != starred->end())
    result.tracks = tracks_from_array(*songs);
  return result;
}
std::filesystem::path cover_art_path(const Server &server, std::string_view cover_id, bool artist) {
  const auto key = server.url + (artist ? "\nartist:" : "\ncover:") + std::string(cover_id);
  return openxmb::integrations::user_data_directory() / "subsonic-artwork" / (md5_hex(key) + ".img");
}

namespace {
struct ArtJob {
  Server server;
  std::string id;
  bool artist{};
  std::filesystem::path target;
  ArtResult::State state{ArtResult::State::pending};
};

// Four blocking downloads at a time, shared by every menu row. Rows only ask
// for artwork while they are visible, so opening a large album list queues a
// handful of covers instead of one request per album.
class ArtQueue {
public:
  static ArtQueue &instance() {
    // Intentionally process-lifetime: detached workers may be inside a network
    // call while the shell is shutting down, and must never outlive their queue.
    static auto *queue = new ArtQueue;
    return *queue;
  }

  ArtResult request(const Server &server, std::string_view cover_id, bool artist) {
    if (cover_id.empty() || !server.configured() || !network_available()) return {};
    auto target = cover_art_path(server, cover_id, artist);
    if (cached_image(target)) return {ArtResult::State::ready, std::move(target)};
    const auto key = target.filename().string();
    std::lock_guard lock(mutex_);
    if (const auto found = jobs_.find(key); found != jobs_.end()) {
      const auto state = found->second->state;
      return {state, state == ArtResult::State::ready ? found->second->target : std::filesystem::path{}};
    }
    auto job = std::make_shared<ArtJob>();
    job->server = server;
    job->id = std::string(cover_id);
    job->artist = artist;
    job->target = std::move(target);
    jobs_.emplace(key, job);
    pending_.push_back(std::move(job));
    changed_.notify_one();
    return {ArtResult::State::pending, {}};
  }

private:
  ArtQueue() {
    for (int index = 0; index < 4; ++index) std::thread([this] { run(); }).detach();
  }
  void run() {
    for (;;) {
      std::shared_ptr<ArtJob> job;
      {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return !pending_.empty(); });
        job = std::move(pending_.front());
        pending_.pop_front();
      }
      std::string error;
      Client client(job->server);
      const bool downloaded = job->artist
          ? client.download_artist_cover(job->id, job->target, error)
          : client.download_cover(job->id, job->target, error);
      std::lock_guard lock(mutex_);
      job->state = downloaded ? ArtResult::State::ready : ArtResult::State::failed;
    }
  }

  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<std::shared_ptr<ArtJob>> pending_;
  std::map<std::string, std::shared_ptr<ArtJob>> jobs_;
};
} // namespace

ArtResult request_cover_art(const Server &server, std::string_view cover_id, bool artist) {
  return ArtQueue::instance().request(server, cover_id, artist);
}

SearchResult Client::parse_search(std::string_view json, std::string &error) {
  const auto response = successful_response(json, error);
  if (!response) return {};
  auto result_node = response->find("searchResult3");
  if (result_node == response->end() || !result_node->is_object()) result_node = response->find("searchResult2");
  if (result_node == response->end() || !result_node->is_object()) return {};
  SearchResult result;
  if (const auto artists = result_node->find("artist"); artists != result_node->end())
    result.artists = artists_from_array(*artists);
  if (const auto albums = result_node->find("album"); albums != result_node->end())
    result.albums = albums_from_array(*albums);
  if (const auto songs = result_node->find("song"); songs != result_node->end())
    result.tracks = tracks_from_array(*songs);
  return result;
}
} // namespace openxmb::desktop::subsonic