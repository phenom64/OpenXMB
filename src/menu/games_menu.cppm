module;
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/discs.hpp"
#include "openxmb/desktop/runners.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "../localization/shell_locale.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <stdexcept>
#include <utility>
#include <vector>

export module openxmb.app:games_menu;
import :menu_base;
import :main;
import :choice_overlay;
import :message_overlay;
import auroreengine;
import openxmb.config;
import openxmb.utils;

namespace menu {
namespace desktop = openxmb::desktop;
namespace fs = std::filesystem;
namespace {
std::string tr(std::string_view value) { return openxmb::localization::shell_locale::translate(value); }

// Only prepare() may release textures. The shell calls it before recording a
// frame; get_icon() only queues a request and returns an already-live texture.
class game_icon_cache {
  struct request {fs::path icon,background;std::uint64_t touched{};};
  struct item {
    std::shared_ptr<auroreengine::texture> texture;
    std::future<void> ready;
    fs::path icon,background;
    std::uint64_t touched{};
    bool icon_tried{},background_tried{},loading_background{},published{};
  };
  std::size_t max_textures = config::handheld_profile() ? 12u : 20u;
  static constexpr std::size_t max_requests=40;
  std::uint64_t max_bytes = config::handheld_profile() ? (16ull*1024*1024) : (64ull*1024*1024);
  auroreengine::resource_loader& loader_;
  app::shell* host_;
  std::unique_ptr<auroreengine::texture> fallback_;
  std::map<std::string,item,std::less<>> items_;
  std::map<std::string,request,std::less<>> requests_;
  // Disc and missing-artwork placeholders from icons/discs, loaded with the
  // fallback so get_icon() never waits on them.
  std::map<std::string,std::unique_ptr<auroreengine::texture>,std::less<>> stock_;
  std::uint64_t sequence_{};
public:
  game_icon_cache(auroreengine::resource_loader& loader,app::shell* host)
      :loader_(loader),host_(host),fallback_(std::make_unique<auroreengine::texture>(loader.make_texture())) {
    try {
      // draw_image_a reads dimensions before checking loaded. Wait for this
      // one shared fallback to initialize rather than exposing empty metadata.
      loader_.loadTexture(fallback_.get(),config::CONFIG.asset_directory/"icons/theme/icon_game.png").get();
      if(!fallback_->loaded) throw std::runtime_error("Fallback icon did not load");
    } catch(...) {
      // Keep known dimensions even when the fallback asset is unavailable;
      // its unloaded flag makes the renderer omit the empty texture.
      fallback_=std::make_unique<auroreengine::texture>(loader.make_texture(1,1));
    }
    for(const auto* name:{"disc_ps1","disc_ps2_cd","disc_dvd","disc_bd","disc_psp","disc_unknown","default_ps2","default_ps3","default_psp"}) {
      try {
        auto texture=std::make_unique<auroreengine::texture>(loader.make_texture());
        loader_.loadTexture(texture.get(),config::CONFIG.resolve_icon(config::CONFIG.asset_directory/"icons/discs"/(std::string(name)+".png"))).get();
        if(texture->loaded) stock_.emplace(name,std::move(texture));
      } catch(...) {}
    }
  }
  // A placeholder by name, or nullptr when the asset is unavailable.
  const auroreengine::texture* stock(std::string_view name) const {
    const auto found=stock_.find(name);
    return found==stock_.end()?nullptr:found->second.get();
  }
  const auroreengine::texture& fallback() const {return *fallback_;}
  ~game_icon_cache() {
    for(auto& [key,value]:items_) if(value.ready.valid()) value.ready.wait();
    try {if(host_&&host_->get_window()) host_->get_window()->waitIdle();else loader_.wait_idle();} catch(...) {}
  }
  const auroreengine::texture& icon(const desktop::Game& game) {
    const auto* found=loaded_icon(game);
    return found?*found:*fallback_;
  }
  // The game's own icon once it is ready; queues it otherwise.
  const auroreengine::texture* loaded_icon(const desktop::Game& game) {
    auto it=items_.find(game.id);
    if(it!=items_.end()) {
      it->second.touched=++sequence_;
      if(it->second.published&&it->second.texture&&it->second.texture->loaded) return it->second.texture.get();
      return nullptr;
    }
    if(!game.icon.empty()||!game.background.empty()) {
      auto [request_it,inserted]=requests_.try_emplace(game.id);
      if(inserted) {request_it->second.icon=game.icon;request_it->second.background=game.background;}
      request_it->second.touched=++sequence_;
      if(requests_.size()>max_requests) {
        auto oldest=std::min_element(requests_.begin(),requests_.end(),
          [](const auto& a,const auto& b){return a.second.touched<b.second.touched;});
        if(oldest!=requests_.end())requests_.erase(oldest);
      }
    }
    return nullptr;
  }
  void request_selected(const desktop::Game& game) {static_cast<void>(icon(game));}
  void prepare(std::string_view selected) {
    // Resolve futures only on the render thread. Invalid/portrait backgrounds
    // cannot replace ICON0 and quietly fall back to the generic game icon.
    for(auto& [id,value]:items_) {
      if(value.ready.valid()&&value.ready.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try {value.ready.get();
          const auto size=value.texture&&value.texture->loaded&&value.texture->width>1&&value.texture->height>1
            ? static_cast<std::uint64_t>(std::max(0,value.texture->width))*static_cast<std::uint64_t>(std::max(0,value.texture->height))*4 : 0;
          value.published=size>0&&size<=max_bytes &&
            (!value.loading_background||value.texture->width>value.texture->height);
          if(!value.published)value.texture.reset();
        } catch(...) {value.published=false;}
      }
    }
    auto bytes=[&] {
      std::uint64_t total=0;
      for(const auto& [id,value]:items_) if(value.texture&&value.texture->loaded)
        total+=static_cast<std::uint64_t>(std::max(0,value.texture->width))*static_cast<std::uint64_t>(std::max(0,value.texture->height))*4;
      return total;
    };
    const auto retire=[&](auto it) {
      if(host_&&host_->get_window()) {
        if(it->second.texture) host_->get_window()->retire_after_flight(std::move(it->second.texture));
      } else {
        loader_.wait_idle();
      }
      items_.erase(it);
    };
    // Pre-recording only: all old GPU references are quiesced before erase.
    while(bytes()>max_bytes&&!items_.empty()) {
      auto victim=items_.end();
      for(auto it=items_.begin();it!=items_.end();++it)
        if(!it->second.ready.valid() && it->first!=selected &&
           (victim==items_.end()||it->second.touched<victim->second.touched)) victim=it;
      if(victim==items_.end()) break;
      retire(victim);
    }
    if(!requests_.empty()) {
      auto wanted=requests_.find(selected);
      if(wanted==requests_.end()) wanted=std::max_element(requests_.begin(),requests_.end(),
        [](const auto& a,const auto& b){return a.second.touched<b.second.touched;});
      if(items_.size()>=max_textures) {
        auto victim=items_.end();
        for(auto it=items_.begin();it!=items_.end();++it)
          if(!it->second.ready.valid()&&it->first!=selected&&
             (victim==items_.end()||it->second.touched<victim->second.touched)) victim=it;
        if(victim!=items_.end()) retire(victim);
      }
      if(items_.size()<max_textures) {
        item value;value.icon=wanted->second.icon;value.background=wanted->second.background;value.touched=wanted->second.touched;
        items_.try_emplace(wanted->first,std::move(value));requests_.erase(wanted);
      }
    }
    // Issue at most one request per tick; loader decoding and upload remain
    // asynchronous and a failed path is tried only once per cache residency.
    auto pending=items_.find(selected);
    const auto needs=[](const item& value) {return !value.published&&!value.ready.valid()&&
      ((!value.icon_tried&&!value.icon.empty())||(!value.background_tried&&!value.background.empty()));};
    if(pending==items_.end()||!needs(pending->second)) {
      pending=items_.end();
      for(auto it=items_.begin();it!=items_.end();++it)
        if(needs(it->second)&&(pending==items_.end()||it->second.touched>pending->second.touched))pending=it;
    }
    if(pending!=items_.end()) {
      auto& value=pending->second;
      const bool bg=value.icon_tried||value.icon.empty();
      const auto path=bg?value.background:value.icon;
      if(bg)value.background_tried=true;else value.icon_tried=true;
      value.loading_background=bg;
      // A failed or rejected texture has never been presented, and its
      // loader future is complete before it is replaced.
      value.texture.reset();
      try {
        value.texture=std::make_shared<auroreengine::texture>(loader_.make_texture());
        value.ready=loader_.loadTexture(value.texture.get(),path);
      } catch(...) {value.texture.reset();}
    }
  }
};

// Which game row holds focus, and since when (the PS3 disc icon morph).
struct game_focus {
  std::string id;
  std::chrono::steady_clock::time_point since{};
};

class game_entry final : public menu_entry {
  std::shared_ptr<const desktop::Game> game_;
  std::shared_ptr<game_icon_cache> cache_;
  app::shell* host_;
  fs::path origin_root_;
  std::string origin_profile_;
  std::shared_ptr<const game_focus> focus_;
  std::string disc_icon_;
  bool held_long_enough() const {
    return focus_&&focus_->id==game_->id&&
      std::chrono::duration<double>(std::chrono::steady_clock::now()-focus_->since).count()>=desktop::ps3_disc_icon_reveal_seconds;
  }
public:
  game_entry(std::shared_ptr<const desktop::Game> game,std::shared_ptr<game_icon_cache> cache,
             app::shell* host,fs::path root,std::string profile,std::shared_ptr<const game_focus> focus,
             std::string disc_icon={})
      :game_(std::move(game)),cache_(std::move(cache)),host_(host),origin_root_(std::move(root)),origin_profile_(std::move(profile)),
       focus_(std::move(focus)),disc_icon_(std::move(disc_icon)) {}
  std::string_view get_name() const override {return game_->title;}
  std::string_view get_description() const override {
    if (game_->runner == "steam") return "Steam";
    if (!game_->title_id.empty()) return game_->title_id;
    return game_->platform;
  }
  const auroreengine::texture& get_icon() const override {
    if(!disc_icon_.empty()) {
      // A disc rests on its disc icon. An inserted PS3 disc reveals its
      // ICON0 (or animated ICON1) once focus has settled on it, and returns
      // to the Blu-ray disc as soon as focus leaves.
      const auto* own=desktop::reveals_disc_icon(*game_)?cache_->loaded_icon(*game_):nullptr;
      if(desktop::reveals_disc_icon(*game_)&&held_long_enough()) {
        if(host_)if(const auto* animated=host_->game_preview_icon(game_->id))return *animated;
        if(own)return *own;
      }
      if(const auto* disc=cache_->stock(disc_icon_))return *disc;
      return own?*own:cache_->icon(*game_);
    }
    if(host_)if(const auto* animated=host_->game_preview_icon(game_->id))return *animated;
    if(const auto* own=cache_->loaded_icon(*game_))return *own;
    // Installed games with no ICON0 or artwork use their platform placeholder.
    if(game_->icon.empty()&&game_->background.empty())
      if(const auto* placeholder=cache_->stock(desktop::missing_artwork_icon(*game_)))return *placeholder;
    return cache_->fallback();
  }
  const auroreengine::texture* get_glass_icon() const override {return nullptr;}
  bool preserve_icon_colour() const override {return true;}
  result activate(action input) override {
    if(!host_) return result::failure;
    if(input==action::ok) return host_->launch_game(*game_);
    if(input==action::extra) {
      const auto current = config::CONFIG.preference("games.sort", "all");
      const char* next = current == "all" ? "platform" : current == "platform" ? "favorites" : "all";
      config::CONFIG.preferences["games.sort"] = next;
      config::CONFIG.save_config();
      host_->queue_menu_reload();
      return result::success | result::ok_sound;
    }
    if(input!=action::options) return result::unsupported;
    const auto game=game_;const auto root=origin_root_;const auto profile=origin_profile_;auto* host=host_;
    if(desktop::is_inserted_disc_game(*game)) {
      // A disc is not a library entry: it has no favourite or artwork choice.
      host->emplace_overlay<app::choice_overlay>(std::vector<std::string>{tr("Start"),tr("Information"),tr("Eject")},0,[game,host](unsigned int index) {
        if(index==0) static_cast<void>(host->launch_game(*game));
        else if(index==1) host->show_game_information(*game);
        else if(index==2) host->eject_game_disc(*game);
      });
      return result::success;
    }
    // Authentic PS3 split-group cascading Triangle Options drawer (Images 1-4):
    // upper group = Sort By ▸ / Group Content [□] ▸; lower group = item actions.
    std::vector<std::string> options{
        tr("Sort By"), tr("Group Content"),
        tr("Start"), tr("Information"), tr("Artwork"),
        tr(game->favorite ? "Remove from Favourites" : "Add to Favourites")
    };
    if(game->runner=="steam") {
      options.push_back(tr("Launch Settings"));
      options.push_back(tr("Remote Play Together"));
    }
    std::string core_name;
    if(game->runner=="retroarch") {
      if(game->core.empty())core_name=desktop::recommended_libretro_core(game->content).value_or(std::string{});
      else if(!game->core.has_parent_path()&&game->core.extension().empty())core_name=game->core.string();
      if(!core_name.empty()&&desktop::find_libretro_core(core_name))core_name.clear();
      if(!core_name.empty())options.push_back(tr("Download Core"));
      options.push_back(tr("Update Cores"));
    }
    auto* drawer = host->emplace_overlay<app::choice_overlay>(std::move(options), 2u, [game,root,profile,host,core_name](unsigned int index) {
      if(index < 2) return;
      const unsigned act = index - 2;
      if(act==0) {static_cast<void>(host->launch_game(*game));return;}
      if(act==1) {host->show_game_information(*game);return;}
      if(act==2) {host->show_game_artwork(*game);return;}
      if(act==4 && game->runner=="steam") {host->show_game_launch_settings(*game);return;}
      if(act==5 && game->runner=="steam") {
        static_cast<void>(host->launch_game(*game));
        static_cast<void>(openxmb::integrations::open_client_link("steam://open/friends"));
        return;
      }
      if(game->runner=="retroarch"&&act>=4) {
        if(!core_name.empty()&&act==4) host->offer_libretro_cores({core_name},{});
        else host->update_libretro_cores();
        return;
      }
      if(act!=3) return;
      try {
        desktop::Library library;
        if(root.empty()||profile.empty()||library.root().lexically_normal()!=root.lexically_normal()||library.active_profile().id!=profile)
          throw std::runtime_error("The active profile changed. Reopen the game library and try again.");
        auto games=library.games();
        auto found=std::ranges::find_if(games,[&](const desktop::Game& value){return value.id==game->id;});
        if(found==games.end()) throw std::runtime_error("The selected game is no longer in this library.");
        found->favorite=!found->favorite;library.save_game(std::move(*found));
        host->queue_menu_reload();
      } catch(const std::exception& e) {host->emplace_overlay<app::message_overlay>(tr("Game Library"),e.what());}
    });
    drawer->set_close_on_options(true);
    drawer->set_group_split(2);
    drawer->set_item_button(1, app::prompt_button::extra);
    const auto cur_sort = config::CONFIG.preference("games.sort", "all");
    const unsigned cur_sort_idx = cur_sort == "platform" ? 1u : cur_sort == "favorites" ? 2u : 0u;
    drawer->set_sub_menu(0, app::choice_overlay::sub_menu{
        .items = {tr("All Titles"), tr("By Format"), tr("Favourites")},
        .selected = cur_sort_idx,
        .on_select = [host](unsigned sidx) {
            config::CONFIG.preferences["games.sort"] = sidx == 1 ? "platform" : sidx == 2 ? "favorites" : "all";
            config::CONFIG.save_config();
            host->queue_menu_reload();
        }
    });
    drawer->set_sub_menu(1, app::choice_overlay::sub_menu{
        .items = {tr("All"), tr("By Format"), tr("Favourites")},
        .selected = cur_sort_idx,
        .on_select = [host](unsigned sidx) {
            config::CONFIG.preferences["games.sort"] = sidx == 1 ? "platform" : sidx == 2 ? "favorites" : "all";
            config::CONFIG.save_config();
            host->queue_menu_reload();
        }
    });
    return result::success;
  }
};
}

export class games_menu final : public simple_menu {
  app::shell* host_;
  std::shared_ptr<game_icon_cache> cache_;
  std::vector<std::shared_ptr<const desktop::Game>> games_;
  std::vector<std::shared_ptr<const desktop::Game>> row_games_;
  fs::path origin_root_;
  std::string origin_profile_;
  std::shared_ptr<game_focus> focus_=std::make_shared<game_focus>();
public:
  games_menu(std::string name,auroreengine::texture&& category_icon,app::shell* host,
             auroreengine::resource_loader& loader,
             std::vector<desktop::InsertedDisc> disc_games,
             std::vector<std::unique_ptr<menu_entry>> top_rows,
             std::vector<desktop::Game> library_games)
      :simple_menu(std::move(name),std::move(category_icon)),host_(host),cache_(std::make_shared<game_icon_cache>(loader,host)) {
    try {desktop::Library library;origin_root_=library.root();origin_profile_=library.active_profile().id;} catch(...) {}
    const auto mode = config::CONFIG.preference("games.sort", "all");
    if(mode == "platform") {
      std::stable_sort(library_games.begin(), library_games.end(), [](const desktop::Game& a, const desktop::Game& b) {
        if(a.platform != b.platform) return a.platform < b.platform;
        return a.title < b.title;
      });
    } else if(mode == "favorites") {
      std::stable_sort(library_games.begin(), library_games.end(), [](const desktop::Game& a, const desktop::Game& b) {
        if(a.favorite != b.favorite) return a.favorite > b.favorite;
        return a.title < b.title;
      });
    }
    games_.reserve(disc_games.size() + library_games.size());
    for(auto& disc : disc_games) {
      const auto icon = std::string(desktop::inserted_disc_icon(disc.game.runner, disc.medium));
      auto value = std::make_shared<const desktop::Game>(std::move(disc.game));
      games_.push_back(value);
      row_games_.push_back(value);
      entries.push_back(std::make_unique<game_entry>(value,cache_,host_,origin_root_,origin_profile_,focus_,icon));
    }
    for(auto& row : top_rows) {
      if(!row) continue;
      row_games_.push_back(nullptr);
      entries.push_back(std::move(row));
    }
    for(auto& game : library_games) {
      auto value = std::make_shared<const desktop::Game>(std::move(game));
      games_.push_back(value);
      row_games_.push_back(value);
      entries.push_back(std::make_unique<game_entry>(value,cache_,host_,origin_root_,origin_profile_,focus_));
    }
  }
  void on_open() override {simple_menu::on_open();update_selection();}
  void on_close() override {simple_menu::on_close();focus_->id.clear();if(host_)host_->highlight_game(nullptr);}
  void select_submenu(unsigned int index) override {
    simple_menu::select_submenu(index);
    if(is_open)update_selection();
  }
  result activate(action input) override {
    if(input == action::extra && host_) {
      const auto current = config::CONFIG.preference("games.sort", "all");
      const char* next = current == "all" ? "platform" : current == "platform" ? "favorites" : "all";
      config::CONFIG.preferences["games.sort"] = next;
      config::CONFIG.save_config();
      host_->queue_menu_reload();
      return result::success | result::ok_sound;
    }
    return simple_menu::activate(input);
  }
  void prepare_icons() override {
    const auto game = selected_game();
    cache_->prepare(game ? std::string_view(game->id) : std::string_view{});
  }
  void get_button_actions(std::vector<std::pair<action,std::string>>& actions) override {
    if(actions.empty() && selected_game() != nullptr) {
      actions.emplace_back(action::options, tr("Options"));
      const auto mode = config::CONFIG.preference("games.sort", "all");
      const char* label = mode == "platform" ? "Sort: Platform" : mode == "favorites" ? "Sort: Favourites" : "Sort: All";
      actions.emplace_back(action::extra, tr(label));
    }
  }
private:
  std::shared_ptr<const desktop::Game> selected_game() const {
    return is_open && selected_submenu < row_games_.size() ? row_games_[selected_submenu] : nullptr;
  }
  void update_selection() {
    const auto game = selected_game();
    const std::string id = game ? game->id : std::string{};
    if(id != focus_->id) {focus_->id = id;focus_->since = std::chrono::steady_clock::now();}
    if(!host_) return;
    if(game) {cache_->request_selected(*game);host_->highlight_game(game);}
    else host_->highlight_game(nullptr);
  }
};
}
