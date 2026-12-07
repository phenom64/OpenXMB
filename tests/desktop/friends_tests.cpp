#include "openxmb/desktop/friends.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <string>
#include <vector>

using namespace openxmb::desktop;
using namespace openxmb::desktop::social;

namespace {
void require(bool condition, const char* message) {
  if(!condition) throw std::runtime_error(message);
}

FriendEntry person(std::string id, std::string name, Presence presence, std::string game = {}) {
  FriendEntry f;
  f.id = std::move(id);
  f.name = std::move(name);
  f.presence = presence;
  f.game = std::move(game);
  return f;
}

void test_sort_order() {
  std::vector<FriendEntry> list{person("1", "zed", Presence::offline), person("2", "Bob", Presence::away),
                                person("3", "alex", Presence::online), person("4", "Carl", Presence::in_game, "Elden Ring"),
                                person("5", "amy", Presence::busy), person("6", "Abe", Presence::online)};
  sort_friends(list);
  std::string order;
  for(const auto& f : list) order += f.id;
  require(order == "463521", "In Game, Online, Busy/Away, Offline; alphabetical ignoring case within groups");
}

void test_status_lines() {
  constexpr std::uint64_t now = 1'800'000'000;
  require(status_line(person("1", "a", Presence::in_game, "Elden Ring"), now) == StatusLine{"In Game: {0}", "Elden Ring"},
          "in game names the game");
  require(status_line(person("1", "a", Presence::online), now).key == "Online", "online");
  require(status_line(person("1", "a", Presence::away), now).key == "Away", "away");
  auto off = person("1", "a", Presence::offline);
  require(status_line(off, now).key == "Offline", "offline with no last-online time");
  off.last_online_unix = now - 90;
  require(status_line(off, now) == StatusLine{"Last online {0} min. ago", "1"}, "minutes ago");
  off.last_online_unix = now - 5 * 3600;
  require(status_line(off, now) == StatusLine{"Last online {0} hr. ago", "5"}, "hours ago");
  off.last_online_unix = now - 3 * 86400 - 10;
  require(status_line(off, now) == StatusLine{"Last online {0} days ago", "3"}, "days ago");
}

void test_events() {
  const std::vector<FriendEntry> before{person("1", "Alex", Presence::offline), person("2", "Sam", Presence::online),
                                        person("3", "Kim", Presence::in_game, "Tekken 8")};
  const std::vector<FriendEntry> after{person("1", "Alex", Presence::online), person("2", "Sam", Presence::in_game, "Elden Ring"),
                                       person("3", "Kim", Presence::in_game, "Tekken 8"), person("4", "New", Presence::online)};
  const auto events = presence_events(before, after);
  require(events.size() == 2, "one event each for Alex and Sam; none for an unchanged or newly listed friend");
  require(events[0] == FriendEvent{EventKind::came_online, "1", "Alex", {}}, "Alex is now online");
  require(events[1] == FriendEvent{EventKind::started_game, "2", "Sam", "Elden Ring"}, "Sam started Elden Ring");
  require(presence_events(after, after).empty(), "repeating the same state does not notify again");
}

void test_steam_web_api() {
  std::vector<std::string> urls;
  HttpTransport transport = [&](const HttpRequest& request) {
    urls.push_back(request.url);
    require(request.sensitive, "requests carrying the key are marked sensitive");
    HttpResponse r;
    r.success = true;
    r.status = 200;
    if(request.url.find("GetFriendList") != std::string::npos) {
      r.body = R"({"friendslist":{"friends":[{"steamid":"76561190000000001","relationship":"friend"},{"steamid":"76561190000000002"},{"steamid":"bogus"}]}})";
    } else {
      r.body = R"({"response":{"players":[
        {"steamid":"76561190000000001","personaname":"Alex","personastate":1,"gameextrainfo":"Elden Ring","gameid":"1245620","lobbysteamid":"109775241000000000","avatarfull":"https://avatars.steamstatic.com/a_full.jpg"},
        {"steamid":"76561190000000002","personaname":"Sam","personastate":0,"lastlogoff":1799990000,"avatarfull":"http://insecure/a.jpg"}]}})";
    }
    return r;
  };
  const auto result = fetch_steam_friends(transport, "ABC123", "76561190000000000");
  require(result.error.empty() && result.friends.size() == 2, "two friends listed");
  require(urls.size() == 2 && urls[0].find("steamid=76561190000000000") != std::string::npos &&
              urls[1].find("steamids=76561190000000001,76561190000000002") != std::string::npos,
          "friend list then one summaries batch, skipping malformed ids");
  const auto& alex = result.friends[0];
  require(alex.name == "Alex" && alex.presence == Presence::in_game && alex.game == "Elden Ring", "Alex in game, sorted first");
  require(steam_join_url(alex) == "steam://joinlobby/1245620/109775241000000000/76561190000000001", "joinable lobby URL");
  const auto& sam = result.friends[1];
  require(sam.presence == Presence::offline && sam.last_online_unix == 1799990000 && sam.avatar_url.empty(),
          "offline with last logoff; insecure avatar URLs are dropped");
  require(steam_join_url(sam).empty(), "no join for an offline friend");

  HttpTransport private_list = [](const HttpRequest&) { HttpResponse r; r.success = true; r.status = 401; return r; };
  const auto hidden = fetch_steam_friends(private_list, "ABC123", "76561190000000000");
  require(hidden.private_list && hidden.error == "Your Steam friends list is private. Make it visible in your Steam profile privacy settings.", "401 means the friend list is private");
  HttpTransport forbidden = [](const HttpRequest&) { HttpResponse r; r.success = true; r.status = 403; return r; };
  require(fetch_steam_friends(forbidden, "ABC123", "76561190000000000").key_rejected, "403 means the key was rejected");
  bool called = false;
  HttpTransport never = [&](const HttpRequest&) { called = true; return HttpResponse{}; };
  require(fetch_steam_friends(never, "", "76561190000000000").error == "Set a Steam Web API key to see your Steam friends." && !called, "no key, no request");
  require(fetch_steam_friends(never, "bad key&x=1", "76561190000000000").key_rejected && !called, "keys that would alter the URL are refused");
  require(fetch_steam_friends(never, "ABC123", "").error == "Sign in to Steam on this computer to see your Steam friends." && !called, "no signed-in account, no request");
}

void test_service() {
  namespace fs = std::filesystem;
  const auto cache = fs::temp_directory_path() / "openxmb_friends_service_test";
  fs::remove_all(cache);
  std::mutex lock;
  int state = 0;   // Alex: 0 offline, 1 online
  std::atomic<int> avatar_downloads{0};
  HttpTransport transport = [&](const HttpRequest& request) {
    HttpResponse r;
    r.success = true;
    r.status = 200;
    if(request.url.find("GetFriendList") != std::string::npos) {
      r.body = R"({"friendslist":{"friends":[{"steamid":"76561190000000001"}]}})";
    } else if(request.url.find("GetPlayerSummaries") != std::string::npos) {
      std::scoped_lock l(lock);
      r.body = std::string(R"({"response":{"players":[{"steamid":"76561190000000001","personaname":"Alex","personastate":)") +
               (state ? "1" : "0") + R"(,"avatarfull":"https://avatars.steamstatic.com/a.jpg"}]}})";
    } else {
      ++avatar_downloads;
      r.body = std::string("\xFF\xD8\xFF\xE0" " fake jpeg", 14);
    }
    return r;
  };
  FriendsService service(transport, std::chrono::milliseconds(30));
  require(!service.snapshot().loaded, "nothing loads before configuration");
  service.configure({"ABC123", "76561190000000000", cache});
  const auto wait = [&](auto condition) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while(std::chrono::steady_clock::now() < until && !condition()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return condition();
  };
  require(wait([&] { return service.snapshot().loaded; }), "loads after configuration");
  auto snap = service.snapshot();
  require(snap.friends.size() == 1 && snap.friends[0].presence == Presence::offline, "Alex starts offline");
  require(snap.avatars.count("76561190000000001") && fs::exists(snap.avatars["76561190000000001"]), "avatar cached on disk");
  require(service.take_events().empty(), "the first load does not notify");
  {
    std::scoped_lock l(lock);
    state = 1;
  }
  require(wait([&] { return service.snapshot().friends[0].presence == Presence::online; }), "a later refresh sees Alex online");
  const auto events = service.take_events();
  require(events.size() == 1 && events[0].kind == EventKind::came_online && events[0].name == "Alex", "Alex is now online");
  require(avatar_downloads.load() == 1, "cached avatars are not downloaded again");
  service.configure({"ABC123", "76561190000000099", cache});
  require(!service.snapshot().loaded, "switching account drops the previous account's friends");
  fs::remove_all(cache);
}
} // namespace

int main() {
  try {
    test_sort_order();
    test_status_lines();
    test_events();
    test_steam_web_api();
    test_service();
    std::cout << "Friends tests passed\n";
    return 0;
  } catch(const std::exception& error) {
    std::cerr << "Friends test failure: " << error.what() << '\n';
    return 1;
  }
}
