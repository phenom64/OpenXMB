module;
#include "openxmb/desktop/friends.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "../localization/shell_locale.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:friends_menu;
import :menu_base;
import :main;
import :choice_overlay;
import :message_overlay;
import auroreengine;
import openxmb.config;
import openxmb.utils;

namespace menu {
namespace social = openxmb::desktop::social;
namespace fs = std::filesystem;
namespace {
std::string tr(std::string_view value) { return openxmb::localization::shell_locale::translate(value); }

std::string format_one(std::string_view message_id, std::string_view argument) {
  auto text = tr(message_id);
  if(const auto at = text.find("{0}"); at != std::string::npos) text.replace(at, 3, argument);
  return text;
}

// Avatars load on demand and are only released in prepare(), before the
// shell records a frame, like the game icon cache.
class avatar_cache {
  auroreengine::resource_loader& loader_;
  std::shared_ptr<auroreengine::texture> fallback_;
  struct Item {
    fs::path path;
    std::shared_ptr<auroreengine::texture> texture;
    std::future<void> ready;
    bool failed{};
  };
  std::map<std::string, Item> items_;

public:
  explicit avatar_cache(auroreengine::resource_loader& loader)
      : loader_(loader), fallback_(std::make_shared<auroreengine::texture>(loader.getDevice(), loader.getAllocator())) {
    try {
      const auto path = config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_friend.png");
      static_cast<void>(loader_.loadTexture(fallback_.get(), path));
    } catch(...) {
    }
  }
  [[nodiscard]] bool has_custom_avatar(const std::string& id) const {
    const auto found = items_.find(id);
    if(found == items_.end() || found->second.failed || !found->second.texture) return false;
    return found->second.texture->loaded.load(std::memory_order_acquire);
  }
  [[nodiscard]] const auroreengine::texture& icon(const std::string& id) const {
    if(!has_custom_avatar(id)) return *fallback_;
    return *items_.at(id).texture;
  }
  // Keeps the avatars of `wanted` (id -> image file), dropping the rest.
  void prepare(const std::map<std::string, fs::path>& wanted) {
    for(auto it = items_.begin(); it != items_.end();) {
      const auto keep = wanted.find(it->first);
      const bool busy = it->second.ready.valid() && it->second.ready.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
      if((keep == wanted.end() || keep->second != it->second.path) && !busy) it = items_.erase(it);
      else ++it;
    }
    int started = 0;
    for(const auto& [id, path] : wanted) {
      if(items_.contains(id) || started >= 4) continue;
      Item item;
      item.path = path;
      try {
        item.texture = std::make_shared<auroreengine::texture>(loader_.getDevice(), loader_.getAllocator());
        item.ready = loader_.loadTexture(item.texture.get(), path);
      } catch(...) {
        item.failed = true;
      }
      items_.emplace(id, std::move(item));
      ++started;
    }
  }
};

void open_link(app::shell* host, const std::string& uri) {
  const auto opened = openxmb::integrations::open_client_link(uri);
  if(!opened && host) host->emplace_overlay<app::message_overlay>(tr("Friends"), tr("Steam must be installed to do this."));
}

class friend_entry final : public menu_entry {
  social::FriendEntry friend_;
  std::string status_;
  std::shared_ptr<avatar_cache> avatars_;
  app::shell* host_;

public:
  friend_entry(social::FriendEntry value, std::uint64_t now, std::shared_ptr<avatar_cache> avatars, app::shell* host)
      : friend_(std::move(value)), avatars_(std::move(avatars)), host_(host) {
    const auto line = social::status_line(friend_, now);
    status_ = line.argument.empty() ? tr(line.key) : format_one(line.key, line.argument);
  }
  [[nodiscard]] const std::string& id() const { return friend_.id; }
  std::string_view get_name() const override { return friend_.name; }
  std::string_view get_description() const override { return status_; }
  const auroreengine::texture& get_icon() const override { return avatars_->icon(friend_.id); }
  bool preserve_icon_colour() const override { return avatars_->has_custom_avatar(friend_.id); }
  result activate(action input) override {
    if(input != action::options && input != action::ok) return result::unsupported;
    // Cross and Triangle both open the friend's options, as on the PS3.
    const auto join = social::steam_join_url(friend_);
    std::vector<std::string> options;
    std::vector<std::string> links;
    if(!join.empty()) {
      options.push_back(tr("Join Game"));
      links.push_back(join);
    }
    options.push_back(tr("Send Message"));
    links.push_back("steam://friends/message/" + friend_.id);
    options.push_back(tr("Open Chat & Voice (Web)"));
    links.push_back("web:https://steamcommunity.com/chat/");
    options.push_back(tr("View Profile"));
    links.push_back("steam://url/SteamIDPage/" + friend_.id);
    auto* host = host_;
    host_->emplace_overlay<app::choice_overlay>(std::move(options), 0, [host, links](unsigned int index) {
      if(index >= links.size()) return;
      if(links[index].starts_with("web:")) host->open_browser_url(links[index].substr(4));
      else open_link(host, links[index]);
    });
    return result::success;
  }
};

// The row shown when Steam friends cannot be listed: what is missing and,
// with Cross, how to fix it.
class status_entry final : public menu_entry {
  std::string title_, detail_;
  std::shared_ptr<avatar_cache> avatars_;
  app::shell* host_;

public:
  status_entry(std::string title, std::string detail, std::shared_ptr<avatar_cache> avatars, app::shell* host)
      : title_(std::move(title)), detail_(std::move(detail)), avatars_(std::move(avatars)), host_(host) {}
  std::string_view get_name() const override { return title_; }
  std::string_view get_description() const override { return detail_; }
  const auroreengine::texture& get_icon() const override { return avatars_->icon({}); }
  result activate(action input) override {
    if(input != action::ok) return result::unsupported;
    const auto variable = config::CONFIG.preference("social.steam.key_env", "STEAM_WEB_API_KEY");
    host_->emplace_overlay<app::message_overlay>(
        tr("Steam"), format_one("To see your Steam friends, sign in to Steam on this computer and set the {0} environment variable to your Steam Web API key, then restart OpenXMB.", variable));
    return result::success;
  }
};
// Direct voice & text chat entry (Discord or Steam) opening inside OpenXMB's
// XMB-framed WebView with microphone access, or launching the desktop client.
class chat_entry final : public menu_entry {
  std::string title_, detail_, web_url_, client_url_;
  auroreengine::texture icon_;
  app::shell* host_;

public:
  chat_entry(std::string title, std::string detail, std::string web_url, std::string client_url,
             const fs::path& icon_path, auroreengine::resource_loader& loader, app::shell* host)
      : title_(std::move(title)), detail_(std::move(detail)),
        web_url_(std::move(web_url)), client_url_(std::move(client_url)),
        icon_(loader.getDevice(), loader.getAllocator()), host_(host) {
    if(!icon_path.empty()) loader.loadTexture(&icon_, icon_path);
  }
  std::string_view get_name() const override { return title_; }
  std::string_view get_description() const override { return detail_; }
  const auroreengine::texture& get_icon() const override { return icon_; }
  result activate(action input) override {
    if(!host_) return result::failure;
    if(input == action::ok) {
      host_->open_browser_url(web_url_);
      return result::success;
    }
    if(input == action::options) {
      auto* host = host_;
      auto web = web_url_;
      auto client = client_url_;
      std::vector<std::string> opts{tr("Open in XMB Browser"), tr("Open Desktop App")};
      host->emplace_overlay<app::choice_overlay>(std::move(opts), 0, [host, web, client](unsigned idx) {
        if(idx == 0) host->open_browser_url(web);
        else if(!client.empty()) open_link(host, client);
      });
      return result::success;
    }
    return result::unsupported;
  }
};
} // namespace

// The Friends column: Discord & Steam voice/text chat at top (like PS3's Start
// New Chat & Message Box), followed by Steam friends sorted in PS3 order
// (In Game, Online, Busy/Away, Offline). Rows are rebuilt from the friends
// service between frames whenever its snapshot changes; focused friend keeps focus.
export class friends_menu final : public simple_menu {
  app::shell* host_;
  auroreengine::resource_loader* loader_;
  std::shared_ptr<avatar_cache> avatars_;
  std::vector<std::unique_ptr<menu_entry>> trailing_;
  std::size_t leading_count_{2};
  std::size_t trailing_count_{};
  std::uint64_t version_{~std::uint64_t{0}};
  std::map<std::string, fs::path> wanted_;

public:
  friends_menu(std::string name, auroreengine::texture&& icon, app::shell* host, auroreengine::resource_loader& loader,
               std::vector<std::unique_ptr<menu_entry>> trailing)
      : simple_menu(std::move(name), std::move(icon)), host_(host), loader_(&loader),
        avatars_(std::make_shared<avatar_cache>(loader)) {
    trailing_count_ = trailing.size();
    entries.push_back(std::make_unique<chat_entry>(
        tr("Discord Chat & Voice"), tr("Text and voice channels in OpenXMB"),
        "https://discord.com/app", "discord://",
        config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_chat.png"),
        loader, host));
    entries.push_back(std::make_unique<chat_entry>(
        tr("Steam Chat & Voice"), tr("Steam messages, groups and voice chat"),
        "https://steamcommunity.com/chat/", "steam://open/friends",
        config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_chatroom_text.png"),
        loader, host));
    for(auto& row : trailing) entries.push_back(std::move(row));
    rebuild();
  }
  void prepare_icons() override {
    rebuild();
    avatars_->prepare(wanted_);
  }
  void get_button_actions(std::vector<std::pair<action, std::string>>& actions) override {
    if(actions.empty() && is_open && selected_submenu < entries.size() &&
       (dynamic_cast<friend_entry*>(entries[selected_submenu].get()) ||
        dynamic_cast<chat_entry*>(entries[selected_submenu].get())))
      actions.emplace_back(action::options, tr("Options"));
  }

private:
  void rebuild() {
    auto* service = host_ ? host_->friends_service() : nullptr;
    const std::uint64_t version = service ? service->version() : 0;
    if(version == version_) return;
    version_ = version;
    std::string focused;
    if(selected_submenu < entries.size())
      if(const auto* f = dynamic_cast<const friend_entry*>(entries[selected_submenu].get())) focused = f->id();
    // Preserve leading chat rows and trailing rows (built by the main menu) while rebuilding friends.
    std::vector<std::unique_ptr<menu_entry>> leading;
    for(std::size_t i = 0; i < std::min(leading_count_, entries.size()); ++i) leading.push_back(std::move(entries[i]));
    std::vector<std::unique_ptr<menu_entry>> trailing;
    const std::size_t trail_start = entries.size() >= trailing_count_ ? entries.size() - trailing_count_ : entries.size();
    for(std::size_t i = trail_start; i < entries.size(); ++i) trailing.push_back(std::move(entries[i]));
    entries.clear();
    wanted_.clear();
    for(auto& row : leading) entries.push_back(std::move(row));
    const auto snapshot = service ? service->snapshot() : social::FriendsSnapshot{};
    const auto now = static_cast<std::uint64_t>(std::time(nullptr));
    if(!snapshot.loaded) {
      const std::string detail = !snapshot.error.empty() ? tr(snapshot.error)
                                 : service           ? tr("Loading your Steam friends...")
                                                     : tr("Set a Steam Web API key to see your Steam friends.");
      entries.push_back(std::make_unique<status_entry>(tr("Steam Friends"), detail, avatars_, host_));
    } else if(snapshot.friends.empty()) {
      entries.push_back(std::make_unique<status_entry>(tr("Steam Friends"), tr("You have no Steam friends yet."), avatars_, host_));
    }
    std::size_t select = selected_submenu;
    for(const auto& f : snapshot.friends) {
      if(f.id == focused) select = entries.size();
      if(const auto found = snapshot.avatars.find(f.id); found != snapshot.avatars.end()) wanted_[f.id] = found->second;
      entries.push_back(std::make_unique<friend_entry>(f, now, avatars_, host_));
    }
    for(auto& row : trailing) entries.push_back(std::move(row));
    if(!focused.empty()) selected_submenu = static_cast<unsigned int>(select);
    selected_submenu = std::min<unsigned int>(selected_submenu, entries.empty() ? 0U : static_cast<unsigned int>(entries.size() - 1));
  }
};
} // namespace menu
