#include "openxmb/desktop/friends.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <map>
#include <tuple>

namespace openxmb::desktop::social {
namespace {

[[nodiscard]] int rank(Presence p) noexcept {
  switch(p) {
  case Presence::in_game: return 0;
  case Presence::online: return 1;
  case Presence::busy:
  case Presence::away: return 2;
  case Presence::offline: return 3;
  }
  return 3;
}

[[nodiscard]] std::string folded(std::string_view text) {
  std::string out(text);
  for(auto& c : out)
    if(c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return out;
}

[[nodiscard]] bool digits(std::string_view text) {
  return !text.empty() && text.size() <= 20 && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

[[nodiscard]] std::string url_encode(std::string_view text) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  for(const char raw : text) {
    const auto c = static_cast<unsigned char>(raw);
    if((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    }
  }
  return out;
}

// Steam personastate: 0 offline, 1 online, 2 busy, 3 away, 4 snooze,
// 5 looking to trade, 6 looking to play.
[[nodiscard]] Presence steam_presence(int state, bool in_game) noexcept {
  if(state == 0) return Presence::offline;
  if(in_game) return Presence::in_game;
  if(state == 2) return Presence::busy;
  if(state == 3 || state == 4) return Presence::away;
  return Presence::online;
}

[[nodiscard]] std::string text_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if(found == object.end()) return {};
  if(found->is_string()) return found->get<std::string>();
  if(found->is_number_unsigned()) return std::to_string(found->get<std::uint64_t>());
  if(found->is_number_integer()) return std::to_string(found->get<std::int64_t>());
  return {};
}

} // namespace

void sort_friends(std::vector<FriendEntry>& friends) {
  std::stable_sort(friends.begin(), friends.end(), [](const FriendEntry& a, const FriendEntry& b) {
    return std::tuple(rank(a.presence), folded(a.name), a.id) < std::tuple(rank(b.presence), folded(b.name), b.id);
  });
}

StatusLine status_line(const FriendEntry& entry, std::uint64_t now_unix) {
  switch(entry.presence) {
  case Presence::in_game:
    return entry.game.empty() ? StatusLine{"In Game", {}} : StatusLine{"In Game: {0}", entry.game};
  case Presence::online: return {"Online", {}};
  case Presence::busy: return {"Busy", {}};
  case Presence::away: return {"Away", {}};
  case Presence::offline: break;
  }
  if(entry.last_online_unix == 0 || entry.last_online_unix > now_unix) return {"Offline", {}};
  const std::uint64_t ago = now_unix - entry.last_online_unix;
  if(ago < 3600) return {"Last online {0} min. ago", std::to_string(std::max<std::uint64_t>(1, ago / 60))};
  if(ago < 86400) return {"Last online {0} hr. ago", std::to_string(ago / 3600)};
  return {"Last online {0} days ago", std::to_string(ago / 86400)};
}

std::vector<FriendEvent> presence_events(const std::vector<FriendEntry>& before, const std::vector<FriendEntry>& after) {
  std::map<std::pair<Source, std::string>, const FriendEntry*> previous;
  for(const auto& f : before) previous[{f.source, f.id}] = &f;
  std::vector<FriendEvent> events;
  for(const auto& now : after) {
    const auto found = previous.find({now.source, now.id});
    if(found == previous.end()) continue;
    const FriendEntry& was = *found->second;
    if(was.presence == Presence::offline && now.presence != Presence::offline)
      events.push_back({EventKind::came_online, now.id, now.name, {}});
    if(now.presence == Presence::in_game && !now.game.empty() && (was.presence != Presence::in_game || was.game != now.game))
      events.push_back({EventKind::started_game, now.id, now.name, now.game});
  }
  return events;
}

FriendsResult fetch_steam_friends(const HttpTransport& transport, const std::string& api_key, const std::string& steam_id64) {
  FriendsResult result;
  if(api_key.empty() || api_key.size() > 128 || api_key.find_first_of(" &?#/\r\n") != std::string::npos) {
    result.error = "Set a Steam Web API key to see your Steam friends.";
    result.key_rejected = api_key.size() > 0;
    return result;
  }
  if(!digits(steam_id64)) {
    result.error = "Sign in to Steam on this computer to see your Steam friends.";
    return result;
  }
  const std::string base = "https://api.steampowered.com/ISteamUser/";
  const auto get = [&](const std::string& url) {
    HttpRequest request;
    request.url = url;
    request.max_bytes = 4U * 1024U * 1024U;
    request.timeout_seconds = 20;
    request.sensitive = true;   // the URL carries the key: keep it out of logs
    return transport(request);
  };
  const auto failed = [&](const HttpResponse& response) {
    if(response.status == 401 || response.status == 403) {
      // GetFriendList answers 401 for a private list as well as a bad key.
      result.key_rejected = response.status == 403;
      result.private_list = response.status == 401;
      result.error = response.status == 401 ? "Your Steam friends list is private. Make it visible in your Steam profile privacy settings." : "Steam rejected the Web API key.";
    } else if(response.status == 429) {
      result.error = "Steam is busy. OpenXMB will try again shortly.";
    } else {
      result.error = "Could not connect to Steam.";
    }
    return result;
  };

  const auto list = get(base + "GetFriendList/v1/?key=" + url_encode(api_key) + "&steamid=" + steam_id64 + "&relationship=friend");
  if(!list.success || list.status != 200) return failed(list);
  std::vector<std::string> ids;
  {
    const auto json = nlohmann::json::parse(list.body, nullptr, false);
    if(json.is_discarded() || !json.is_object()) {
      result.error = "Could not connect to Steam.";
      return result;
    }
    const auto friends = json.value("friendslist", nlohmann::json::object()).value("friends", nlohmann::json::array());
    for(const auto& f : friends) {
      if(!f.is_object()) continue;
      const auto id = text_field(f, "steamid");
      if(digits(id) && ids.size() < 2000) ids.push_back(id);
    }
  }
  for(std::size_t at = 0; at < ids.size(); at += 100) {
    std::string joined;
    for(std::size_t i = at; i < std::min(ids.size(), at + 100); ++i) joined += (joined.empty() ? "" : ",") + ids[i];
    const auto summaries = get(base + "GetPlayerSummaries/v2/?key=" + url_encode(api_key) + "&steamids=" + joined);
    if(!summaries.success || summaries.status != 200) return failed(summaries);
    const auto json = nlohmann::json::parse(summaries.body, nullptr, false);
    if(json.is_discarded() || !json.is_object()) {
      result.error = "Could not connect to Steam.";
      return result;
    }
    const auto players = json.value("response", nlohmann::json::object()).value("players", nlohmann::json::array());
    for(const auto& p : players) {
      if(!p.is_object()) continue;
      FriendEntry entry;
      entry.source = Source::steam;
      entry.id = text_field(p, "steamid");
      entry.name = text_field(p, "personaname");
      if(!digits(entry.id) || entry.name.empty()) continue;
      entry.game = text_field(p, "gameextrainfo");
      entry.game_id = text_field(p, "gameid");
      const bool in_game = !entry.game.empty() || digits(entry.game_id);
      entry.presence = steam_presence(p.value("personastate", 0), in_game);
      const auto lobby = text_field(p, "lobbysteamid");
      if(digits(lobby)) entry.lobby_id = lobby;
      if(p.contains("lastlogoff") && p["lastlogoff"].is_number_unsigned()) entry.last_online_unix = p["lastlogoff"].get<std::uint64_t>();
      entry.avatar_url = text_field(p, "avatarfull");
      if(!entry.avatar_url.starts_with("https://")) entry.avatar_url.clear();
      result.friends.push_back(std::move(entry));
    }
  }
  sort_friends(result.friends);
  return result;
}

std::string steam_join_url(const FriendEntry& entry) {
  if(entry.source != Source::steam || entry.presence != Presence::in_game || !digits(entry.game_id) || !digits(entry.lobby_id) || !digits(entry.id))
    return {};
  return "steam://joinlobby/" + entry.game_id + "/" + entry.lobby_id + "/" + entry.id;
}

struct FriendsService::Impl {
  HttpTransport transport;
  std::chrono::milliseconds interval;
  mutable std::mutex lock;
  std::condition_variable wake;
  FriendsConfig config;
  bool has_config{false}, stop{false}, poke{false};
  FriendsSnapshot snapshot;
  std::vector<FriendEvent> events;
  std::thread worker;

  // Downloads avatars not yet cached; at most `budget` per refresh.
  std::map<std::string, std::filesystem::path> avatars(const std::vector<FriendEntry>& friends, const std::filesystem::path& cache) {
    std::map<std::string, std::filesystem::path> out;
    if(cache.empty()) return out;
    std::error_code error;
    std::filesystem::create_directories(cache, error);
    int budget = 40;
    for(const auto& f : friends) {
      const auto path = cache / (f.id + ".jpg");
      if(std::filesystem::is_regular_file(path, error)) {
        out[f.id] = path;
        continue;
      }
      if(f.avatar_url.empty() || budget-- <= 0) continue;
      HttpRequest request;
      request.url = f.avatar_url;
      request.max_bytes = 512U * 1024U;
      request.timeout_seconds = 15;
      const auto response = transport(request);
      if(!response.success || response.status != 200 || response.body.size() < 4) continue;
      const auto* b = reinterpret_cast<const unsigned char*>(response.body.data());
      const bool jpeg = b[0] == 0xFF && b[1] == 0xD8, png = b[0] == 0x89 && b[1] == 'P';
      if(!jpeg && !png) continue;
      const auto partial = std::filesystem::path(path).concat(".part");
      {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        file.write(response.body.data(), static_cast<std::streamsize>(response.body.size()));
        if(!file) continue;
      }
      std::filesystem::rename(partial, path, error);
      if(!error) out[f.id] = path;
    }
    return out;
  }

  void run() {
    auto delay = interval;
    for(;;) {
      FriendsConfig current;
      {
        std::unique_lock l(lock);
        wake.wait_for(l, delay, [&] { return stop || poke; });
        if(stop) return;
        poke = false;
        if(!has_config) {
          delay = interval;
          continue;
        }
        current = config;
      }
      auto result = fetch_steam_friends(transport, current.api_key, current.steam_id);
      std::map<std::string, std::filesystem::path> images;
      if(result.error.empty()) images = avatars(result.friends, current.cache);
      std::scoped_lock l(lock);
      if(stop) return;
      if(!(current == config)) {   // reconfigured meanwhile: discard and go again
        delay = std::chrono::milliseconds(0);
        continue;
      }
      if(result.error.empty()) {
        if(snapshot.loaded) {
          auto fresh = presence_events(snapshot.friends, result.friends);
          events.insert(events.end(), fresh.begin(), fresh.end());
          if(events.size() > 64) events.erase(events.begin(), events.end() - 64);
        }
        const bool changed = !snapshot.loaded || snapshot.friends != result.friends || snapshot.avatars != images || !snapshot.error.empty();
        snapshot.loaded = true;
        snapshot.friends = std::move(result.friends);
        snapshot.avatars = std::move(images);
        snapshot.error.clear();
        if(changed) ++snapshot.version;
        delay = interval;
      } else {
        if(snapshot.error != result.error) {
          snapshot.error = result.error;
          ++snapshot.version;
        }
        // Configuration problems wait for a change; transient ones back off.
        const bool transient = result.error == "Steam is busy. OpenXMB will try again shortly." || result.error == "Could not connect to Steam.";
        delay = transient ? std::min(std::max(delay * 2, interval), std::chrono::milliseconds(std::chrono::minutes(10))) : interval * 5;
      }
    }
  }
};

FriendsService::FriendsService(HttpTransport transport, std::chrono::milliseconds interval) : impl_(std::make_shared<Impl>()) {
  impl_->transport = std::move(transport);
  impl_->interval = interval;
  impl_->worker = std::thread([impl = impl_] { impl->run(); });
}

FriendsService::~FriendsService() {
  {
    std::scoped_lock l(impl_->lock);
    impl_->stop = true;
  }
  impl_->wake.notify_all();
  if(impl_->worker.joinable()) impl_->worker.join();
}

void FriendsService::configure(FriendsConfig config) {
  {
    std::scoped_lock l(impl_->lock);
    if(impl_->has_config && impl_->config == config) return;
    const bool account_changed = !(impl_->config.steam_id == config.steam_id && impl_->config.api_key == config.api_key);
    impl_->config = std::move(config);
    impl_->has_config = true;
    impl_->poke = true;
    if(account_changed) {
      impl_->snapshot.friends.clear();
      impl_->snapshot.avatars.clear();
      impl_->snapshot.loaded = false;
      impl_->snapshot.error.clear();
      impl_->events.clear();
      ++impl_->snapshot.version;
    }
  }
  impl_->wake.notify_all();
}

void FriendsService::refresh_now() {
  {
    std::scoped_lock l(impl_->lock);
    impl_->poke = true;
  }
  impl_->wake.notify_all();
}

FriendsSnapshot FriendsService::snapshot() const {
  std::scoped_lock l(impl_->lock);
  return impl_->snapshot;
}

std::uint64_t FriendsService::version() const {
  std::scoped_lock l(impl_->lock);
  return impl_->snapshot.version;
}

std::vector<FriendEvent> FriendsService::take_events() {
  std::scoped_lock l(impl_->lock);
  return std::exchange(impl_->events, {});
}

} // namespace openxmb::desktop::social
