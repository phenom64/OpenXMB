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

module;

#include "openxmb/desktop/async_job.hpp"
#include "openxmb/desktop/subsonic.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "openxmb/music/player.hpp"
#include "openxmb/music/queue.hpp"
#include "../localization/shell_locale.hpp"
#include "../programs/music_reentry.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:subsonic_menu;

import :menu_base;
import :live_menu;
import :main;
import :choice_overlay;
import :message_overlay;
import :music_player;
import :text_entry;
import auroreengine;
import openxmb.config;
import openxmb.utils;

namespace menu {
namespace {
namespace subsonic = openxmb::desktop::subsonic;
namespace music = openxmb::music;

std::string tr(std::string_view text) { return openxmb::localization::shell_locale::translate(text); }
} // namespace

// These are module-internal, not exported: only subsonic_root_entries crosses
// the partition boundary. Keeping them out of the anonymous namespace avoids
// Clang's TU-local-entity-exposure warning for the list class below.
enum class subsonic_list {
  search, favorites, favorite_artists, favorite_albums, favorite_tracks,
  artists, albums, playlists, artist, album, playlist
};
enum class subsonic_item_kind { folder, track, message, loading, search };

struct subsonic_item {
  subsonic_item_kind kind{subsonic_item_kind::loading};
  std::string title, detail, message;
  std::filesystem::path icon{"theme/icon_music_default.png"};
  subsonic_list child{subsonic_list::favorites};
  std::string child_id;
  std::string cover_id;
  bool artist_cover{};
  std::shared_ptr<std::vector<music::QueueEntry>> queue;
  std::size_t index{};
};

struct subsonic_loaded {
  std::vector<subsonic_item> items;
  std::string error;
};

namespace {
subsonic::Server server_from_config() {
  return {config::CONFIG.preference("music.subsonic.server"),
          config::CONFIG.preference("music.subsonic.username"),
          config::CONFIG.preference("music.subsonic.password")};
}

std::string duration_text(double seconds) {
  if (!(seconds > 0.0)) return {};
  const auto total = static_cast<unsigned long>(seconds + 0.5);
  const auto hours = total / 3600;
  const auto minutes = (total % 3600) / 60;
  const auto remaining = total % 60;
  auto two = [](unsigned long value) { return (value < 10 ? "0" : "") + std::to_string(value); };
  return hours ? std::to_string(hours) + ":" + two(minutes) + ":" + two(remaining) : std::to_string(minutes) + ":" + two(remaining);
}

std::shared_ptr<std::vector<music::QueueEntry>> make_queue(const subsonic::Client &client,
                                                           const std::vector<subsonic::Track> &tracks,
                                                           const std::filesystem::path &album_artwork = {}) {
  auto queue = std::make_shared<std::vector<music::QueueEntry>>();
  queue->reserve(tracks.size());
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    const auto &track = tracks[index];
    music::QueueEntry entry;
    entry.path = client.stream_url(track.id);
    entry.title = track.title.empty() ? "Track " + std::to_string(index + 1) : track.title;
    entry.artist = track.artist;
    entry.album = track.album;
    if (!track.cover_id.empty()) entry.artwork = subsonic::cover_art_path(client.server(), track.cover_id, false);
    else entry.artwork = album_artwork;
    entry.suffix = track.suffix;
    entry.duration = track.duration;
    entry.remote = true;
    queue->push_back(std::move(entry));
  }
  return queue;
}

subsonic_loaded message_result(std::string message, bool failure = false) {
  subsonic_loaded loaded;
  loaded.error = failure ? message : std::string{};
  subsonic_item item;
  item.kind = subsonic_item_kind::message;
  item.title = tr("Subsonic");
  item.detail = std::move(message);
  item.icon = "theme/icon_music_setting.png";
  loaded.items.push_back(std::move(item));
  return loaded;
}

subsonic_item artist_row(const subsonic::Artist &artist) {
  subsonic_item item;
  item.kind = subsonic_item_kind::folder;
  item.title = artist.name;
  item.detail = artist.album_count ? std::to_string(artist.album_count) + " " + tr("albums") : tr("Artist");
  item.icon = "theme/icon_music_album_default.png";
  item.child = subsonic_list::artist;
  item.child_id = artist.id;
  item.cover_id = artist.id;
  item.artist_cover = true;
  return item;
}

subsonic_item album_row(const subsonic::Album &album) {
  subsonic_item item;
  item.kind = subsonic_item_kind::folder;
  item.title = album.name;
  item.detail = album.artist;
  if (album.year) item.detail += (item.detail.empty() ? "" : "  ") + std::to_string(album.year);
  item.icon = "theme/icon_music_album_default.png";
  item.child = subsonic_list::album;
  item.child_id = album.id;
  item.cover_id = album.cover_id;
  return item;
}

std::vector<subsonic_item> track_rows(const subsonic::Client &client, const std::vector<subsonic::Track> &tracks,
                                      const std::filesystem::path &album_artwork = {}, bool show_artist = false) {
  auto queue = make_queue(client, tracks, album_artwork);
  std::vector<subsonic_item> items;
  items.reserve(tracks.size());
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    subsonic_item item;
    item.kind = subsonic_item_kind::track;
    item.title = queue->at(index).title;
    item.detail = show_artist ? tracks[index].artist : std::string{};
    if (const auto duration = duration_text(tracks[index].duration); !duration.empty())
      item.detail += (item.detail.empty() ? "" : "  ") + duration;
    item.icon = "theme/icon_music_default.png";
    item.cover_id = tracks[index].cover_id;
    item.queue = queue;
    item.index = index;
    items.push_back(std::move(item));
  }
  return items;
}

subsonic_loaded load_list(subsonic::Server server, subsonic_list kind, const std::string &id) {
  try {
    if (!server.configured()) return message_result(tr("Set the Subsonic server address and sign-in details in Settings > Music."));
    if (!subsonic::network_available()) return message_result(tr("This build does not include network music support."), true);
    subsonic::Client client(std::move(server));
    std::string error;
    subsonic_loaded loaded;
    switch (kind) {
    case subsonic_list::search: {
      const auto results = client.search(id, error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &artist : results.artists) {
        auto item = artist_row(artist);
        item.detail = tr("Artist");
        if (artist.album_count) item.detail += "  ·  " + std::to_string(artist.album_count) + " " + tr("albums");
        loaded.items.push_back(std::move(item));
      }
      for (const auto &album : results.albums) {
        auto item = album_row(album);
        item.detail = tr("Album");
        if (!album.artist.empty()) item.detail += "  ·  " + album.artist;
        loaded.items.push_back(std::move(item));
      }
      auto tracks = track_rows(client, results.tracks, {}, true);
      for (std::size_t index = 0; index < tracks.size() && index < results.tracks.size(); ++index) {
        tracks[index].detail = tr("Track");
        if (!results.tracks[index].artist.empty()) tracks[index].detail += "  ·  " + results.tracks[index].artist;
      }
      loaded.items.insert(loaded.items.end(), std::make_move_iterator(tracks.begin()), std::make_move_iterator(tracks.end()));
      if (loaded.items.empty()) return message_result(tr("No artists, albums or tracks matched that search."));
      return loaded;
    }
    case subsonic_list::favorites: {
      const auto add = [&](const char *title, const char *detail, subsonic_list child, const char *icon) {
        subsonic_item item;
        item.kind = subsonic_item_kind::folder;
        item.title = tr(title);
        item.detail = tr(detail);
        item.child = child;
        item.icon = icon;
        loaded.items.push_back(std::move(item));
      };
      add("Artists", "Favorite artists", subsonic_list::favorite_artists, "theme/icon_music_album_default.png");
      add("Albums", "Favorite albums", subsonic_list::favorite_albums, "theme/icon_music_album_default.png");
      add("Tracks", "Favorite tracks", subsonic_list::favorite_tracks, "theme/icon_music_default.png");
      return loaded;
    }
    case subsonic_list::favorite_artists: {
      const auto starred = client.starred(error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &artist : starred.artists) loaded.items.push_back(artist_row(artist));
      if (loaded.items.empty()) return message_result(tr("You have no favorite artists."));
      return loaded;
    }
    case subsonic_list::favorite_albums: {
      const auto starred = client.starred(error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &album : starred.albums) loaded.items.push_back(album_row(album));
      if (loaded.items.empty()) return message_result(tr("You have no favorite albums."));
      return loaded;
    }
    case subsonic_list::favorite_tracks: {
      const auto starred = client.starred(error);
      if (!error.empty()) return message_result(error, true);
      loaded.items = track_rows(client, starred.tracks, {}, true);
      if (loaded.items.empty()) return message_result(tr("You have no favorite tracks."));
      return loaded;
    }
    case subsonic_list::artists: {
      const auto artists = client.artists(error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &artist : artists) loaded.items.push_back(artist_row(artist));
      if (loaded.items.empty()) return message_result(tr("The Subsonic server has no artists."));
      return loaded;
    }
    case subsonic_list::albums: {
      const auto albums = client.albums(error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &album : albums) loaded.items.push_back(album_row(album));
      if (loaded.items.empty()) return message_result(tr("The Subsonic server has no albums."));
      return loaded;
    }
    case subsonic_list::artist: {
      const auto albums = client.artist_albums(id, error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &album : albums) loaded.items.push_back(album_row(album));
      if (loaded.items.empty()) return message_result(tr("This artist has no albums."));
      return loaded;
    }
    case subsonic_list::album: {
      const auto tracks = client.album(id, error);
      if (!error.empty()) return message_result(error, true);
      if (tracks.empty()) return message_result(tr("This album has no songs."));
      std::filesystem::path album_artwork;
      std::string cover_id;
      for (const auto &track : tracks)
        if (!track.cover_id.empty()) {
          cover_id = track.cover_id;
          break;
        }
      if (!cover_id.empty()) {
        auto path = subsonic::cover_art_path(client.server(), cover_id, false);
        std::string artwork_error;
        if (client.download_cover(cover_id, path, artwork_error)) album_artwork = std::move(path);
      }
      loaded.items = track_rows(client, tracks, album_artwork);
      return loaded;
    }
    case subsonic_list::playlists: {
      const auto playlists = client.playlists(error);
      if (!error.empty()) return message_result(error, true);
      for (const auto &playlist : playlists) {
        subsonic_item item;
        item.kind = subsonic_item_kind::folder;
        item.title = playlist.name;
        item.detail = playlist.song_count ? std::to_string(playlist.song_count) + " " + tr("songs") : playlist.owner;
        item.icon = "theme/icon_playlist.png";
        item.child = subsonic_list::playlist;
        item.child_id = playlist.id;
        item.cover_id = playlist.cover_id;
        loaded.items.push_back(std::move(item));
      }
      if (loaded.items.empty()) return message_result(tr("The Subsonic server has no playlists."));
      return loaded;
    }
    case subsonic_list::playlist: {
      const auto tracks = client.playlist(id, error);
      if (!error.empty()) return message_result(error, true);
      if (tracks.empty()) return message_result(tr("This playlist has no songs."));
      loaded.items = track_rows(client, tracks, {}, true);
      return loaded;
    }
    default:
      break;
    }
    return message_result(tr("Nothing to show."));
  } catch (const std::exception &failure) {
    return message_result(failure.what(), true);
  }
}

} // namespace

// A row icon that starts with the normal theme artwork and swaps in the
// server's artist or cover image once it has been downloaded. Only visible
// rows call get(), so a large list queues a handful of downloads at a time.
class cover_icon {
public:
  cover_icon(auroreengine::resource_loader &loader, icon_cache::icons icons, subsonic::Server server,
             std::string cover_id, bool artist)
      : loader_(loader), icons_(std::move(icons)), server_(std::move(server)),
        cover_id_(std::move(cover_id)), artist_(artist) {}
  cover_icon(const cover_icon &) = delete;
  cover_icon &operator=(const cover_icon &) = delete;
  cover_icon(cover_icon &&other) noexcept
      : loader_(other.loader_), icons_(std::move(other.icons_)), server_(std::move(other.server_)),
        cover_id_(std::move(other.cover_id_)), artist_(other.artist_), cover_(std::move(other.cover_)),
        upload_(std::move(other.upload_)), finished_(other.finished_) {}
  ~cover_icon() {
    if (upload_.valid()) upload_.wait();
  }
  [[nodiscard]] bool ready() const { return cover_ && cover_->loaded.load(std::memory_order_acquire); }
  const auroreengine::texture &get() const {
    if (ready()) return *cover_;
    if (!finished_ && !cover_id_.empty()) {
      const auto result = subsonic::request_cover_art(server_, cover_id_, artist_);
      if (result.state == subsonic::ArtResult::State::ready) {
        finished_ = true;
        try {
          cover_ = std::make_shared<auroreengine::texture>(loader_.getDevice(), loader_.getAllocator());
          upload_ = loader_.loadTexture(cover_.get(), result.path);
        } catch (...) {
          cover_.reset();
        }
      } else if (result.state == subsonic::ArtResult::State::failed) {
        finished_ = true;
      }
    }
    return *icons_.colour;
  }
  const auroreengine::texture *glass() const { return ready() ? nullptr : icons_.glass.get(); }

private:
  auroreengine::resource_loader &loader_;
  icon_cache::icons icons_;
  subsonic::Server server_;
  std::string cover_id_;
  bool artist_{};
  mutable std::shared_ptr<auroreengine::texture> cover_;
  mutable std::future<void> upload_;
  mutable bool finished_{};
};

class subsonic_entry final : public menu_entry {
public:
  subsonic_entry(std::string title, std::string detail, cover_icon icon, std::function<result(action)> act)
      : title_(std::move(title)), detail_(std::move(detail)), icon_(std::move(icon)), act_(std::move(act)) {}
  std::string_view get_name() const override { return title_; }
  std::string_view get_description() const override { return detail_; }
  const auroreengine::texture &get_icon() const override { return icon_.get(); }
  const auroreengine::texture *get_glass_icon() const override { return icon_.glass(); }
  bool preserve_icon_colour() const override { return icon_.ready(); }
  result activate(action input) override { return act_ ? act_(input) : result::unsupported; }

private:
  std::string title_, detail_;
  cover_icon icon_;
  std::function<result(action)> act_;
};

void warm_cover(std::string_view cover_id) {
  if (!cover_id.empty()) (void)subsonic::request_cover_art(server_from_config(), cover_id, false);
}

result play_track(app::shell *host, auroreengine::resource_loader &loader,
                  const std::shared_ptr<std::vector<music::QueueEntry>> &queue, std::size_t index,
                  std::string_view cover_id) {
  if (!queue || index >= queue->size()) return result::failure;
  warm_cover(cover_id);
  auto &player = music::service();
  const bool started = music::reentry::start_new(player, config::CONFIG.preferences,
                                                 [&] { return player.set_queue(*queue, index); });
  if (!started) {
    host->emplace_overlay<app::message_overlay>(tr("Cannot Play Music"), player.snapshot().error);
    return result::success;
  }
  host->emplace_overlay<programs::music_player>(queue->at(index).path, loader);
  return result::success;
}

// A live XMB list backed by a Subsonic library. Every level loads its contents
// on a detached worker; the row list is rebuilt from the result on the control
// thread, so an unreachable server never freezes the crossbar.
class subsonic_menu final : public menu {
public:
  subsonic_menu(std::string name, std::filesystem::path icon, std::shared_ptr<live_tree> tree,
                subsonic_list kind, std::string id, app::shell *host,
                auroreengine::resource_loader &loader, std::string cover_id = {}, bool artist_cover = false,
                std::string description = {})
      : name_(std::move(name)), description_(std::move(description)), icons_(tree->icons.get(icon)),
        cover_(loader, icons_, server_from_config(), std::move(cover_id), artist_cover),
        tree_(std::move(tree)), kind_(kind), id_(std::move(id)), host_(host), loader_(loader) {
    if (description_.empty()) {
      if (kind_ == subsonic_list::favorites) description_ = tr("Favorite artists, albums and tracks");
      else if (kind_ == subsonic_list::artists) description_ = tr("Browse by artist");
      else if (kind_ == subsonic_list::albums) description_ = tr("Browse all albums");
      else if (kind_ == subsonic_list::playlists) description_ = tr("Server playlists");
      else if (kind_ == subsonic_list::search) description_ = tr("Search artists, albums and tracks");
    }
    if (kind_ == subsonic_list::search) build_search_prompt();
    else build_loading();
    rebuild();
  }

  std::string_view get_name() const override { return name_; }
  std::string_view get_description() const override { return description_; }
  const auroreengine::texture &get_icon() const override { return cover_.get(); }
  const auroreengine::texture *get_glass_icon() const override { return cover_.glass(); }
  bool preserve_icon_colour() const override { return cover_.ready(); }

  unsigned int get_submenus_count() const override {
    poll();
    return static_cast<unsigned int>(entries_.size());
  }
  unsigned int get_selected_submenu() const override {
    poll();
    return selected_;
  }
  void select_submenu(unsigned int index) override { selected_ = index; }
  menu_entry &get_submenu(unsigned int index) const override {
    poll();
    return *entries_.at(index);
  }
  void on_open() override {
    open_ = true;
    if (kind_ == subsonic_list::search) {
      prompt_search();
      return;
    }
    if (!job_.valid() && !loaded_) start_load();
    else if (!job_.valid() && failed_) {
      failed_ = false;
      start_load();
    }
  }
  void on_close() override { open_ = false; }
  result activate(action input) override {
    if (!open_) return result::submenu;
    if (kind_ == subsonic_list::search && input == action::extra) {
      prompt_search();
      return result::success;
    }
    poll();
    if (selected_ >= entries_.size()) return result::unsupported;
    return entries_[selected_]->activate(input);
  }

private:
  void prompt_search() {
    if (!host_) return;
    host_->emplace_overlay<app::text_entry_overlay>("Search Subsonic", id_, [this](std::string text) {
      while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(0, 1);
      while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
      if (text.empty()) return;
      id_ = std::move(text);
      loaded_ = false;
      failed_ = false;
      start_load();
    });
  }

  void build_search_prompt() {
    items_.clear();
    subsonic_item item;
    item.kind = subsonic_item_kind::search;
    item.title = tr("Search");
    item.detail = tr("Find artists, albums and tracks");
    item.icon = "theme/icon_mediaserver_search.png";
    items_.push_back(std::move(item));
  }

  void build_loading() {
    items_.clear();
    subsonic_item item;
    item.kind = subsonic_item_kind::loading;
    item.title = tr("Loading...");
    item.icon = "theme/icon_music_setting.png";
    items_.push_back(std::move(item));
  }

  void start_load() {
    loaded_ = false;
    failed_ = false;
    build_loading();
    rebuild();
    selected_ = 0;
    auto server = server_from_config();
    const auto kind = kind_;
    const auto id = id_;
    job_.start([server = std::move(server), kind, id](std::stop_token) {
      return load_list(server, kind, id);
    });
  }

  void poll() const {
    if (!job_.valid() || !job_.ready()) return;
    subsonic_loaded loaded;
    try {
      loaded = job_.get();
    } catch (const std::exception &failure) {
      loaded = message_result(failure.what(), true);
    } catch (...) {
      loaded = message_result(tr("The Subsonic server could not be reached."), true);
    }
    items_ = std::move(loaded.items);
    failed_ = !loaded.error.empty();
    loaded_ = true;
    selected_ = 0;
    rebuild();
  }

  void rebuild() const {
    // Keep the previous generation alive for one build, like live_menu: a
    // sliding frame may still reference its icon textures.
    retired_ = std::move(entries_);
    entries_.clear();
    for (const auto &item : items_) {
      switch (item.kind) {
      case subsonic_item_kind::search: {
        auto icons = tree_->icons.get(item.icon);
        auto *self = const_cast<subsonic_menu *>(this);
        entries_.push_back(std::make_unique<live_entry>(
            item.title, item.detail, std::move(icons),
            [self](action input) {
              if (input != action::ok) return result::unsupported;
              self->prompt_search();
              return result::success;
            },
            false));
        break;
      }
      case subsonic_item_kind::folder:
        entries_.push_back(std::unique_ptr<subsonic_menu>(new subsonic_menu(
            item.title, item.icon, tree_, item.child, item.child_id, host_, loader_,
            item.cover_id, item.artist_cover, item.detail)));
        break;
      case subsonic_item_kind::track: {
        auto icons = tree_->icons.get(item.icon);
        auto queue = item.queue;
        auto index = item.index;
        auto *host = host_;
        auto *loader = &loader_;
        auto cover_id = item.cover_id;
        entries_.push_back(std::make_unique<subsonic_entry>(
            item.title, item.detail,
            cover_icon(loader_, std::move(icons), server_from_config(), item.cover_id, false),
            [host, loader, queue, index, cover_id](action input) -> result {
              if (input == action::ok) return play_track(host, *loader, queue, index, cover_id);
              if (input != action::options) return result::unsupported;
              host->emplace_overlay<app::choice_overlay>(
                  std::vector<std::string>{tr("Play Now"), tr("Play Next"), tr("Add to Queue"), tr("Add to Playlist...")}, 0,
                  [host, loader, queue, index, cover_id](unsigned choice) {
                    auto &player = music::service();
                    if (choice == 0) {
                      play_track(host, *loader, queue, index, cover_id);
                      return;
                    }
                    if (choice == 3) {
                      programs::add_to_music_playlist(host, {queue->at(index)});
                      return;
                    }
                    if (!player.enqueue({queue->at(index)}, choice == 1))
                      host->emplace_overlay<app::message_overlay>(tr("Music"), player.snapshot().error);
                    else
                      host->emplace_overlay<app::message_overlay>(
                          tr(choice == 1 ? "Play Next" : "Added to Queue"),
                          tr(choice == 1 ? "The selected music will follow the current track."
                                         : "The selected music was added to the end of the play queue."));
                  });
              return result::success;
            }));
        break;
      }
      case subsonic_item_kind::message: {
        auto icons = tree_->icons.get(item.icon);
        auto *host = host_;
        auto message = item.message.empty() ? item.detail : item.message;
        entries_.push_back(std::make_unique<live_entry>(
            item.title, item.detail, std::move(icons),
            [host, message](action input) {
              if (input != action::ok && input != action::options) return result::unsupported;
              host->emplace_overlay<app::message_overlay>(tr("Subsonic"), message);
              return result::success;
            },
            false));
        break;
      }
      case subsonic_item_kind::loading: {
        auto icons = tree_->icons.get(item.icon);
        entries_.push_back(std::make_unique<live_entry>(item.title, item.detail, std::move(icons),
                                                        std::function<result(action)>{}, false));
        break;
      }
      }
    }
  }

  std::string name_;
  std::string description_;
  icon_cache::icons icons_;
  cover_icon cover_;
  std::shared_ptr<live_tree> tree_;
  subsonic_list kind_;
  std::string id_;
  app::shell *host_;
  auroreengine::resource_loader &loader_;
  mutable std::vector<std::unique_ptr<menu_entry>> entries_, retired_;
  mutable std::vector<subsonic_item> items_;
  mutable openxmb::desktop::AsyncJob<subsonic_loaded> job_;
  mutable unsigned selected_{};
  mutable bool loaded_{}, failed_{};
  bool open_{};
};

// The four server categories are shown directly in the Music column when a
// server is configured, so the root is no longer a separate folder.
export std::vector<std::unique_ptr<menu_entry>> subsonic_root_entries(
    std::shared_ptr<live_tree> tree, app::shell *host, auroreengine::resource_loader &loader) {
  std::vector<std::unique_ptr<menu_entry>> rows;
  const auto add = [&](const char *title, const char *icon, subsonic_list kind) {
    rows.push_back(std::make_unique<subsonic_menu>(tr(title), icon, tree, kind, std::string{}, host, loader));
  };
  add("Search", "theme/icon_mediaserver_search.png", subsonic_list::search);
  add("Favorites", "theme/icon_music.png", subsonic_list::favorites);
  add("Artists", "theme/icon_music_album_default.png", subsonic_list::artists);
  add("Albums", "theme/icon_music_album_default.png", subsonic_list::albums);
  add("Subsonic Playlists", "theme/icon_playlist.png", subsonic_list::playlists);
  return rows;
}
} // namespace menu