#pragma once

#include "openxmb/desktop/http.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::desktop::social {

// One friend from a connected service, shaped for the PS3 Friends column.
enum class Source { steam, discord };
enum class Presence { in_game, online, busy, away, offline };

struct FriendEntry {
  Source source{Source::steam};
  std::string id;            // service-unique (SteamID64 for Steam)
  std::string name;
  Presence presence{Presence::offline};
  std::string game;          // title when in game
  std::string game_id;       // Steam app id when in game
  std::string lobby_id;      // joinable Steam lobby, when any
  std::uint64_t last_online_unix{};
  std::string avatar_url;
  bool operator==(const FriendEntry&) const = default;
};

// PS3 order: In Game, Online, Busy/Away, Offline; alphabetical (case
// insensitive) within each group, then by id for stability.
void sort_friends(std::vector<FriendEntry>& friends);

// The row subtitle as an English message ID (translated by the shell) plus
// its single {0} argument, e.g. {"In Game: {0}", "Elden Ring"}.
struct StatusLine {
  std::string key, argument;
  bool operator==(const StatusLine&) const = default;
};
[[nodiscard]] StatusLine status_line(const FriendEntry& entry, std::uint64_t now_unix);

// Notifications between two refreshes: came online, started a game. A
// friend's first appearance (initial load) never notifies.
enum class EventKind { came_online, started_game };
struct FriendEvent {
  EventKind kind{};
  std::string friend_id, name, game;
  bool operator==(const FriendEvent&) const = default;
};
[[nodiscard]] std::vector<FriendEvent> presence_events(const std::vector<FriendEntry>& before,
                                                      const std::vector<FriendEntry>& after);

// Steam Web API friends: ISteamUser/GetFriendList then GetPlayerSummaries in
// batches of 100. Needs the user's own Web API key; the friend list must be
// visible to that key's account.
struct FriendsResult {
  std::vector<FriendEntry> friends;
  std::string error;        // English message ID; empty on success
  bool key_rejected{}, private_list{};
};
[[nodiscard]] FriendsResult fetch_steam_friends(const HttpTransport& transport, const std::string& api_key,
                                                const std::string& steam_id64);

// steam://joinlobby/<app>/<lobby>/<friend> when the friend is in a joinable
// lobby, otherwise empty.
[[nodiscard]] std::string steam_join_url(const FriendEntry& entry);

// Keeps the Steam friend list fresh on a worker thread: refreshes every
// `interval` (backing off on errors), caches avatars as <cache>/<id>.jpg and
// queues presence events for notifications. The UI only copies snapshots.
struct FriendsConfig {
  std::string api_key, steam_id;
  std::filesystem::path cache;
  bool operator==(const FriendsConfig&) const = default;
};
struct FriendsSnapshot {
  std::uint64_t version{};
  bool loaded{};             // at least one successful refresh
  std::vector<FriendEntry> friends;
  std::string error;         // English message ID of the last failure
  std::map<std::string, std::filesystem::path> avatars;   // friend id -> image
};
class FriendsService {
public:
  explicit FriendsService(HttpTransport transport = http_get, std::chrono::milliseconds interval = std::chrono::seconds(60));
  ~FriendsService();
  FriendsService(const FriendsService&) = delete;
  FriendsService& operator=(const FriendsService&) = delete;
  // Cheap when unchanged; a change refreshes immediately.
  void configure(FriendsConfig config);
  void refresh_now();
  [[nodiscard]] FriendsSnapshot snapshot() const;
  [[nodiscard]] std::uint64_t version() const;
  [[nodiscard]] std::vector<FriendEvent> take_events();

private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
};

} // namespace openxmb::desktop::social
