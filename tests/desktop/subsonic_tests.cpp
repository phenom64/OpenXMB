#include "openxmb/desktop/subsonic.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace subsonic = openxmb::desktop::subsonic;

void check(bool condition, const char *message) {
  if (!condition) throw std::runtime_error(message);
}

void parse_tests() {
  std::string error;
  const auto artists = subsonic::Client::parse_artists(R"({
    "subsonic-response": {
      "status": "ok", "version": "1.16.1",
      "artists": {"index": [
        {"name": "A", "artist": [
          {"id": "ar-1", "name": "Aphex Twin", "albumCount": 3},
          {"id": "ar-2", "name": "Autechre"}
        ]},
        {"name": "B", "artist": [{"id": "ar-3", "name": "Boards of Canada", "albumCount": 4}]}
      ]}
    }
  })", error);
  check(error.empty() && artists.size() == 3, "getArtists response parses every index");
  check(artists[0].name == "Aphex Twin" && artists[0].album_count == 3, "artist fields parse");

  const auto albums = subsonic::Client::parse_artist_albums(R"({
    "subsonic-response": {"status": "ok", "artist": {
      "id": "ar-1", "name": "Aphex Twin",
      "album": [{"id": "al-1", "name": "Selected Ambient Works", "artist": "Aphex Twin",
                 "artistId": "ar-1", "coverArt": "al-1", "songCount": 13, "year": 1992}]
    }}
  })", error);
  check(error.empty() && albums.size() == 1, "getArtist response lists albums");
  check(albums[0].name == "Selected Ambient Works" && albums[0].cover_id == "al-1" &&
            albums[0].song_count == 13 && albums[0].year == 1992,
        "album fields parse");

  const auto tracks = subsonic::Client::parse_album(R"({
    "subsonic-response": {"status": "ok", "album": {
      "id": "al-1", "name": "Selected Ambient Works",
      "song": [
        {"id": "tr-1", "title": "Xtal", "artist": "Aphex Twin", "album": "Selected Ambient Works",
         "coverArt": "al-1", "suffix": "flac", "duration": 293, "track": 1, "size": 12345678},
        {"id": "tr-2", "title": "", "name": "Tha", "suffix": "mp3", "duration": 546.5}
      ]
    }}
  })", error);
  check(error.empty() && tracks.size() == 2, "getAlbum response lists songs");
  check(tracks[0].title == "Xtal" && tracks[0].suffix == "flac" && tracks[0].duration == 293 &&
            tracks[0].number == 1 && tracks[0].size == 12345678,
        "track fields parse");
  check(tracks[1].title == "Tha", "track title falls back to name");

  const auto playlists = subsonic::Client::parse_playlists(R"({
    "subsonic-response": {"status": "ok", "playlists": {"playlist": [
      {"id": "pl-1", "name": "Evening", "owner": "max", "songCount": 12, "duration": 2400}
    ]}}
  })", error);
  check(error.empty() && playlists.size() == 1 && playlists[0].name == "Evening" &&
            playlists[0].song_count == 12,
        "getPlaylists response parses");

  const auto entries = subsonic::Client::parse_playlist(R"({
    "subsonic-response": {"status": "ok", "playlist": {
      "id": "pl-1", "name": "Evening",
      "entry": [{"id": "tr-9", "title": "Roygbiv", "artist": "Boards of Canada", "suffix": "flac"}]
    }}
  })", error);
  check(error.empty() && entries.size() == 1 && entries[0].title == "Roygbiv", "getPlaylist response parses");

  const auto starred = subsonic::Client::parse_starred(R"({
    "subsonic-response": {"status": "ok", "starred2": {
      "artist": [{"id": "ar-1", "name": "Aphex Twin", "albumCount": 3}],
      "album": [{"id": "al-1", "name": "Selected Ambient Works", "artist": "Aphex Twin", "coverArt": "al-1"}],
      "song": [{"id": "tr-1", "title": "Xtal", "artist": "Aphex Twin", "suffix": "flac"}]
    }}
  })", error);
  check(error.empty() && starred.artists.size() == 1 && starred.albums.size() == 1 &&
            starred.tracks.size() == 1 && starred.artists[0].name == "Aphex Twin",
        "getStarred2 response exposes favorite artists, albums and tracks");
  check(starred.albums[0].cover_id == "al-1", "favorite albums keep their cover id");

  const auto found = subsonic::Client::parse_search(R"({
    "subsonic-response": {"status": "ok", "searchResult3": {
      "artist": [{"id": "ar-1", "name": "Aphex Twin", "albumCount": 3}],
      "album": [{"id": "al-1", "name": "Selected Ambient Works", "artist": "Aphex Twin", "coverArt": "al-1"}],
      "song": [{"id": "tr-1", "title": "Xtal", "artist": "Aphex Twin", "suffix": "flac"}]
    }}
  })", error);
  check(error.empty() && found.artists.size() == 1 && found.albums.size() == 1 &&
            found.tracks.size() == 1 && found.tracks[0].title == "Xtal",
        "search3 response exposes matching artists, albums and tracks");

  subsonic::Client::parse_album(R"({"subsonic-response": {"status": "failed",
    "error": {"code": 40, "message": "Wrong username or password"}}})", error);
  check(error == "Wrong username or password", "API error messages are surfaced");

  error.clear();
  subsonic::Client::parse_album("<html>not json</html>", error);
  check(!error.empty(), "non-JSON responses are rejected");
}

void artwork_tests() {
  const std::string jpeg{"\xff\xd8\xff\xe0", 4};
  const std::string png{"\x89PNG\r\n\x1a\n", 8};
  check(subsonic::Client::looks_like_image(jpeg), "JPEG cover art is recognised");
  check(subsonic::Client::looks_like_image(png), "PNG cover art is recognised");
  check(subsonic::Client::looks_like_image("GIF89a....."), "GIF cover art is recognised");
  check(!subsonic::Client::looks_like_image(R"({"subsonic-response":{}})"), "a JSON error is not cached as artwork");
  const auto first = subsonic::cover_art_path({"https://music.example.com", "max", "sesame"}, "al-1", false);
  const auto second = subsonic::cover_art_path({"https://music.example.com", "max", "sesame"}, "al-1", false);
  const auto artist = subsonic::cover_art_path({"https://music.example.com", "max", "sesame"}, "al-1", true);
  check(first == second && first != artist && first.extension() == ".img",
        "artwork cache paths are stable and separate artist images");
}

void token_tests() {
  check(subsonic::Client::auth_token("sesame", "c19b2d") == "26719a1196d2a940705a59634eb18eab",
        "Subsonic token matches MD5(password + salt)");
  check(subsonic::Client::stable_key("https://music.example.com\nal-42") ==
            "8bc5fa68670fadf60992d529c21638f3",
        "cache keys are stable");
}

void url_tests() {
  if (!subsonic::network_available()) return;
  subsonic::Client client({"https://music.example.com/", "max", "sesame"});
  const auto stream = client.stream_url("tr 1&2");
  check(stream.starts_with("https://music.example.com/rest/stream.view?"), "stream URL uses the API path");
  check(stream.find("id=tr%201%262") != std::string::npos, "track identifiers are escaped");
  check(stream.find("format=raw") != std::string::npos, "raw audio is requested");
  check(stream.find("c=OpenXMB") != std::string::npos, "the client identifies itself");
  check(stream.find('?') == stream.rfind('?'), "only one query string is produced");
  check(client.cover_url("al-42", 300).find("size=300") != std::string::npos, "cover size is forwarded");

  subsonic::Client invalid({"ftp://music.example.com", "max", "sesame"});
  std::string error;
  check(!invalid.ping(error) && !error.empty(), "non-HTTP servers are refused");
}

int main() {
  try {
    check(subsonic::Server{"https://music.example.com", "max", "sesame"}.configured(), "complete settings configure a server");
    check(!subsonic::Server{"https://music.example.com", "max", ""}.configured(), "incomplete settings do not");
    parse_tests();
    artwork_tests();
    token_tests();
    url_tests();
    std::cout << "subsonic tests passed\n";
    return 0;
  } catch (const std::exception &failure) {
    std::cerr << "subsonic test failure: " << failure.what() << '\n';
    return 1;
  }
}