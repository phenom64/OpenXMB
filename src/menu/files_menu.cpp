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
#include "../localization/ui_literal_text.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <initializer_list>
#include <thread>
#include <mutex>
#include <map>
#include <numeric>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <variant>
#include <vector>
#include <fstream>
#include <nlohmann/json.hpp>
#include "openxmb/music/player.hpp"
#include "openxmb/music/library.hpp"
#include "openxmb/desktop/media_discs.hpp"
#include "../programs/music_reentry.hpp"
#include "media_preview_queue.hpp"
#include <cstring>
#include <format>
#include <list>
#include <optional>
#include <unordered_map>
#include <future>

module openxmb.app;

import :files_menu;
import :menu_base;
import :menu_utils;
import :message_overlay;
import :choice_overlay;
import :programs;
import :music_player;
import :text_entry;

import openxmb.config;
import openxmb.utils;
import auroreengine;
import sdl2;
import spdlog;
import i18n;

namespace menu {
    using namespace mfk::i18n::literals;

    // Decoded thumbnails, kept while the column lives so a return visit
    // uploads them again instead of decoding every file anew. Keyed by path
    // and modification time; the least recently used go first past 12 MiB.
    // The decoder thread fills it, so a thumbnail finished after its row has
    // gone is kept too.
    class thumbnail_cache {
    public:
        std::optional<openxmb::photos::Bitmap> find(const std::string& key) {
            std::lock_guard lock(mutex_);
            const auto found=index_.find(key);
            if(found==index_.end())return std::nullopt;
            images_.splice(images_.begin(),images_,found->second);
            return found->second->second;
        }
        void store(const std::string& key,const openxmb::photos::Bitmap& image) {
            if(key.empty()||image.rgba.empty())return;
            std::lock_guard lock(mutex_);
            if(index_.contains(key))return;
            images_.emplace_front(key,image);
            index_.emplace(key,images_.begin());
            bytes_+=image.rgba.size();
            while(bytes_>budget&&images_.size()>1) {
                bytes_-=images_.back().second.rgba.size();
                index_.erase(images_.back().first);
                images_.pop_back();
            }
        }
    private:
        std::size_t budget = config::handheld_profile() ? (4u*1024*1024) : (12u*1024*1024);
        using entry=std::pair<std::string,openxmb::photos::Bitmap>;
        std::mutex mutex_;
        std::list<entry> images_;
        std::unordered_map<std::string,std::list<entry>::iterator> index_;
        std::size_t bytes_{};
    };

    class media_preview_entry;

    struct file_preview_context {
        std::size_t max_gpu_textures = config::handheld_profile() ? 24u : 48u;
        std::shared_ptr<thumbnail_cache> thumbnails=std::make_shared<thumbnail_cache>();
        openxmb::menu_preview::Queue queue{openxmb::menu_preview::decode,24,
            [cache=thumbnails](const openxmb::menu_preview::Request& request) {cache->store(request.key,request.image);}};
        auroreengine::resource_loader& loader;
        auroreengine::window* win{};
        std::map<std::filesystem::path,std::shared_ptr<auroreengine::texture>> defaults;
        std::vector<std::future<void>> loads;
        std::list<const media_preview_entry*> gpu_lru;
        std::unordered_map<const media_preview_entry*, std::list<const media_preview_entry*>::iterator> gpu_lru_index;
        explicit file_preview_context(auroreengine::resource_loader& value, auroreengine::window* w = nullptr)
            : loader(value), win(w) {}
        ~file_preview_context() {for(auto& load:loads)if(load.valid())load.wait();}
        void touch_gpu(const media_preview_entry* entry);
        void untrack_gpu(const media_preview_entry* entry) {
            if(auto it = gpu_lru_index.find(entry); it != gpu_lru_index.end()) {
                gpu_lru.erase(it->second);
                gpu_lru_index.erase(it);
            }
        }
        // The default icon for a kind of file, shared by every entry showing
        // it. It loads on the loader thread; the menu draws nothing for it
        // until it is ready rather than waiting for it mid-frame.
        std::shared_ptr<auroreengine::texture> fallback(const std::filesystem::path& path) {
            auto& texture=defaults[path];
            if(!texture) {
                texture=std::make_shared<auroreengine::texture>(loader.make_texture());
                try {loads.push_back(loader.loadTexture(texture.get(),path));}
                catch(const std::exception& error) {spdlog::debug("Failed to load {}: {}",path.string(),error.what());}
            }
            return texture;
        }
    };

    namespace {

    // A row showing one of the shared default icons (the Loading... row).
    class shared_icon_entry final : public action_menu_entry {
    public:
        shared_icon_entry(std::string name,auroreengine::resource_loader& loader,std::shared_ptr<auroreengine::texture> icon)
            : action_menu_entry(std::move(name),loader.make_texture(),[] {return result::success;}),
              icon_(std::move(icon)) {}
        const auroreengine::texture& get_icon() const override {return *icon_;}
    private:
        std::shared_ptr<auroreengine::texture> icon_;
    };

    } // namespace

    class media_preview_entry final : public action_menu_entry {
    public:
        media_preview_entry(std::string name, std::shared_ptr<file_preview_context> context,
            std::shared_ptr<auroreengine::texture> fallback, std::filesystem::path path,
            openxmb::menu_preview::Kind kind, std::function<result(action)> activate, std::string key={})
            : action_menu_entry(std::move(name),context->loader.make_texture(),{},std::move(activate)),
              context_(std::move(context)),fallback_(std::move(fallback)),request_(std::make_shared<openxmb::menu_preview::Request>()),
              key_(std::move(key)) {
            request_->path=std::move(path);request_->kind=kind;request_->key=key_;
            if(auto image=key_.empty()?std::nullopt:context_->thumbnails->find(key_)) {
                request_->image=std::move(*image);
                request_->state.store(openxmb::menu_preview::State::ready,std::memory_order_release);
            }
        }
        ~media_preview_entry() override {
            context_->untrack_gpu(this);
            if(upload_.valid())upload_.wait();
        }
        void evict_gpu() const {
            if(upload_.valid()) return;
            if(candidate_) {
                if(context_->win) context_->win->retire_after_flight(std::move(candidate_));
                else candidate_.reset();
            }
            published_ = false;
            request_->state.store(openxmb::menu_preview::State::idle, std::memory_order_release);
        }
        const auroreengine::texture& get_icon() const override {
            using openxmb::menu_preview::State;
            auto state=request_->state.load(std::memory_order_acquire);
            if(state==State::idle) {
                if(auto image=key_.empty()?std::nullopt:context_->thumbnails->find(key_)) {
                    request_->image=std::move(*image);
                    request_->state.store(State::ready,std::memory_order_release);
                    state=State::ready;
                } else {
                    context_->queue.enqueue(request_);
                }
            }
            if(state==State::ready&&!candidate_&&!failed_) {
                try {
                    const auto& image=request_->image;
                    candidate_=std::make_unique<auroreengine::texture>(context_->loader.make_texture(image.width,image.height));
                    upload_=context_->loader.loadTexture(candidate_.get(),auroreengine::LoaderFunction{
                        [request=request_](std::uint8_t* out,std::size_t size) {
                            if(request->image.rgba.size()>size)throw std::runtime_error("Preview exceeds texture upload capacity");
                            std::memcpy(out,request->image.rgba.data(),request->image.rgba.size());
                        }});
                } catch(const std::exception& error) {failed_=true;spdlog::debug("Preview upload failed: {}",error.what());}
            }
            if(upload_.valid()&&upload_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                try {
                    upload_.get();
                    published_=candidate_&&candidate_->loaded.load(std::memory_order_acquire);
                    // Decoded RGBA is already cached in thumbnail_cache (bounded LRU);
                    // drop the per-row duplicate CPU copy once GPU upload completes.
                    request_->image.rgba.clear();
                    request_->image.rgba.shrink_to_fit();
                    if(published_) context_->touch_gpu(this);
                }
                catch(const std::exception& error) {
                    failed_=true;
                    request_->image.rgba.clear();
                    request_->image.rgba.shrink_to_fit();
                    spdlog::debug("Preview upload failed: {}",error.what());
                }
            }
            if(published_) {
                context_->touch_gpu(this);
                return *candidate_;
            }
            return *fallback_;
        }
    private:
        std::shared_ptr<file_preview_context> context_;
        std::shared_ptr<auroreengine::texture> fallback_;
        std::shared_ptr<openxmb::menu_preview::Request> request_;
        mutable std::unique_ptr<auroreengine::texture> candidate_;
        mutable std::future<void> upload_;
        std::string key_;
        mutable bool published_{},failed_{};
    };

    void file_preview_context::touch_gpu(const media_preview_entry* entry) {
        if(auto it = gpu_lru_index.find(entry); it != gpu_lru_index.end()) {
            gpu_lru.splice(gpu_lru.begin(), gpu_lru, it->second);
            return;
        }
        gpu_lru.push_front(entry);
        gpu_lru_index.emplace(entry, gpu_lru.begin());
        while(gpu_lru.size() > max_gpu_textures) {
            const auto* victim = gpu_lru.back();
            gpu_lru.pop_back();
            gpu_lru_index.erase(victim);
            victim->evict_gpu();
        }
    }

    namespace {

    std::string lower_extension(std::filesystem::path path)
    {
        auto ext = path.extension().string();
        std::ranges::transform(ext, ext.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return ext;
    }

    std::string format_size(std::uint64_t size)
    {
        const std::array units{"B", "KB", "MB", "GB", "TB"};
        double value = static_cast<double>(size);
        std::size_t unit = 0;
        while(value >= 1024.0 && unit + 1 < units.size()) {
            value /= 1024.0;
            ++unit;
        }

        std::ostringstream ss;
        if(unit == 0) {
            ss << size << " " << units[unit];
        } else {
            ss << std::fixed << std::setprecision(1) << value << " " << units[unit];
        }
        return ss.str();
    }

    std::string format_file_time(std::filesystem::file_time_type time)
    {
        auto system_time = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            time - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now()
        );
        std::time_t raw_time = std::chrono::system_clock::to_time_t(system_time);
        std::tm local_time{};
#if defined(_WIN32)
        localtime_s(&local_time, &raw_time);
#else
        localtime_r(&raw_time, &local_time);
#endif

        std::ostringstream ss;
        ss << std::put_time(&local_time, "%Y-%m-%d %H:%M:%S");
        return ss.str();
    }

    std::filesystem::path fallback_icon_for(const file_info& info)
    {
        return config::CONFIG.asset_directory / "icons" / (info.is_directory ? "icon_files_folder.png" : "icon_files_file.png");
    }

    bool has_extension(const file_info& info, std::initializer_list<std::string_view> extensions)
    {
        const auto extension = lower_extension(info.name);
        return std::ranges::any_of(extensions, [&](std::string_view candidate) {
            return extension == candidate;
        });
    }

    bool is_photo_file(const file_info& info)
    {
        return info.content_type.starts_with("image/") ||
            has_extension(info, {".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp", ".tif", ".tiff", ".heic"});
    }

    bool is_music_file(const file_info& info)
    {
        return info.content_type.starts_with("audio/") ||
            has_extension(info, {".mp3", ".wav", ".ogg", ".flac", ".m4a", ".aac", ".wma", ".aif", ".aiff", ".opus", ".oga", ".m3u", ".m3u8", ".pls", ".mod", ".xm", ".it", ".s3m"});
    }

    bool is_video_file(const file_info& info)
    {
        return info.content_type.starts_with("video/") ||
            has_extension(info, {".mp4", ".avi", ".mkv", ".mov", ".m4v", ".mpeg", ".mpg", ".webm", ".wmv"});
    }

    bool filter_for_profile(files_menu_profile profile, const file_info& info)
    {
        if(info.is_hidden) {
            return false;
        }
        if(info.is_directory) {
            return true;
        }

        switch(profile) {
            case files_menu_profile::photo:
                return is_photo_file(info);
            case files_menu_profile::music:
                return is_music_file(info);
            case files_menu_profile::video:
                return is_video_file(info);
            case files_menu_profile::generic:
                return true;
        }
        return true;
    }

    std::function<bool(const file_info&)> normal_filter_for(files_menu_profile profile)
    {
        return [profile](const file_info& info) {
            return filter_for_profile(profile, info);
        };
    }

    std::string_view normal_filter_label(files_menu_profile profile)
    {
        switch(profile) {
            case files_menu_profile::photo:
                return "Photo";
            case files_menu_profile::music:
                return "Music";
            case files_menu_profile::video:
                return "Video";
            case files_menu_profile::generic:
                return "Normal";
        }
        return "Normal";
    }

    std::optional<std::filesystem::path> xmb_web_media_icon(std::string_view relative_path)
    {
        auto path = config::CONFIG.asset_directory /
            std::filesystem::path{std::string{relative_path}};
        std::error_code error;
        if(std::filesystem::is_regular_file(path, error) && !error) {
            return path;
        }
        return std::nullopt;
    }

    std::filesystem::path icon_for_file(const std::filesystem::path& file_path, const file_info& info,
        files_menu_profile profile)
    {
        if(profile == files_menu_profile::music) {
            const auto name = info.is_directory ? "theme/icon_music_album_default.png" :
                openxmb::music::supported_playlist(file_path) ? "theme/icon_playlist.png" : "theme/icon_music_default.png";
            return config::CONFIG.asset_directory / "icons" / name;
        }
        if(profile==files_menu_profile::video)
            return config::CONFIG.asset_directory/"icons/theme"/(info.is_directory?"icon_video_album_default.png":"icon_video_default.png");
        if(profile==files_menu_profile::photo&&info.is_directory)
            return config::CONFIG.asset_directory/"icons/theme/icon_photo_album_default.png";
        if(is_photo_file(info)&&!info.is_directory)
            return config::CONFIG.asset_directory/"icons/theme/icon_photo_default.png";

        auto extension = lower_extension(file_path);
        if(info.content_type.starts_with("image/") ||
            extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
            extension == ".bmp" || extension == ".gif") {
            return config::CONFIG.asset_directory/"icons/theme/icon_photo_default.png";
        }

        if(is_music_file(info)) {
            if(auto icon = xmb_web_media_icon("compat/xmb-ui-compat/images/icon_fw_track.png")) {
                return *icon;
            }
        }

        if(auto r = utils::resolve_icon_from_json(info.content_type)) {
            return *r;
        }

        return fallback_icon_for(info);
    }

    bool target_inside_source(const std::filesystem::path& src, const std::filesystem::path& dst)
    {
        std::error_code ec;
        auto canonical_src = std::filesystem::weakly_canonical(src, ec);
        if(ec) {
            return false;
        }
        auto canonical_dst = std::filesystem::weakly_canonical(dst, ec);
        if(ec) {
            canonical_dst = std::filesystem::weakly_canonical(dst.parent_path(), ec) / dst.filename();
            if(ec) {
                return false;
            }
        }

        auto src_string = canonical_src.lexically_normal().string();
        auto dst_string = canonical_dst.lexically_normal().string();
        if(dst_string.size() <= src_string.size() || !dst_string.starts_with(src_string)) {
            return false;
        }
        char next = dst_string[src_string.size()];
        return next == std::filesystem::path::preferred_separator || next == '/';
    }

    bool copy_path(app::shell* xmb, const std::filesystem::path& src, const std::filesystem::path& dst)
    {
        std::error_code ec;
        if(!std::filesystem::is_directory(dst, ec) || ec) {
            spdlog::error("Target is not a directory: {}", dst.string());
            return false;
        }

        auto target = dst / src.filename();
        if(std::filesystem::exists(target, ec) && !ec) {
            xmb->emplace_overlay<app::message_overlay>(
                "Copy failed"_(),
                "A file or folder with that name already exists."_()
            );
            return false;
        }

        if(std::filesystem::is_directory(src, ec) && !ec && target_inside_source(src, target)) {
            xmb->emplace_overlay<app::message_overlay>(
                "Copy failed"_(),
                "A folder cannot be copied into itself."_()
            );
            return false;
        }

        try {
            if(std::filesystem::is_directory(src)) {
                std::filesystem::copy(src, target,
                    std::filesystem::copy_options::recursive |
                    std::filesystem::copy_options::copy_symlinks
                );
            } else {
                std::filesystem::copy_file(src, target);
            }
            return true;
        } catch(const std::exception& e) {
            spdlog::error("Failed to copy {} to {}: {}", src.string(), target.string(), e.what());
            xmb->emplace_overlay<app::message_overlay>(
                "Copy failed"_(),
                std::string{"Failed to copy file: "} + e.what()
            );
            return false;
        }
    }

    bool move_path(app::shell* xmb, const std::filesystem::path& src, const std::filesystem::path& dst)
    {
        std::error_code ec;
        if(!std::filesystem::is_directory(dst, ec) || ec) {
            spdlog::error("Target is not a directory: {}", dst.string());
            return false;
        }

        auto target = dst / src.filename();
        if(std::filesystem::exists(target, ec) && !ec) {
            xmb->emplace_overlay<app::message_overlay>(
                "Move failed"_(),
                "A file or folder with that name already exists."_()
            );
            return false;
        }

        if(std::filesystem::is_directory(src, ec) && !ec && target_inside_source(src, target)) {
            xmb->emplace_overlay<app::message_overlay>(
                "Move failed"_(),
                "A folder cannot be moved into itself."_()
            );
            return false;
        }

        try {
            std::filesystem::rename(src, target);
            return true;
        } catch(const std::exception& e) {
            spdlog::error("Failed to move {} to {}: {}", src.string(), target.string(), e.what());
            xmb->emplace_overlay<app::message_overlay>(
                "Move failed"_(),
                std::string{"Failed to move file: "} + e.what()
            );
            return false;
        }
    }

    bool open_path_external(const std::filesystem::path& file_path)
    {
#if defined(_WIN32)
        return launch_detached({"explorer", file_path.string()});
#elif defined(__APPLE__)
        return launch_detached({"open", file_path.string()});
#else
        if(command_available("xdg-open")) {
            return launch_detached({"xdg-open", file_path.string()});
        }
        return false;
#endif
    }

    } // namespace

    // Implementation of file_info constructor
    file_info::file_info(const std::filesystem::directory_entry& entry) {
        name = entry.path().filename().string();
        display_name = name;
        
        try {
            auto status = entry.status();
            is_directory = std::filesystem::is_directory(status);
            is_symlink = std::filesystem::is_symlink(status);
            is_hidden = !name.empty() && name[0] == '.';
            
            if (std::filesystem::is_regular_file(status)) {
                size = std::filesystem::file_size(entry.path());
            } else {
                size = 0;
            }
            
            modification_time = entry.last_write_time();
            
            // Determine content type based on file extension
            std::string ext = lower_extension(entry.path());
            if (ext.empty()) {
                if (is_directory) {
                    content_type = "inode/directory";
                } else {
                    content_type = "application/octet-stream";
                }
            } else {
                // Common MIME type mappings
                static const std::map<std::string, std::string> mime_types = {
                    {".txt", "text/plain"},
                    {".md", "text/markdown"},
                    {".html", "text/html"},
                    {".htm", "text/html"},
                    {".css", "text/css"},
                    {".js", "application/javascript"},
                    {".json", "application/json"},
                    {".xml", "application/xml"},
                    {".pdf", "application/pdf"},
                    {".jpg", "image/jpeg"},
                    {".jpeg", "image/jpeg"},
                    {".png", "image/png"},
                    {".gif", "image/gif"},
                    {".bmp", "image/bmp"},
                    {".svg", "image/svg+xml"},
                    {".ico", "image/x-icon"},
                    {".mp3", "audio/mpeg"},
                    {".wav", "audio/wav"},
                    {".ogg", "audio/ogg"},
                    {".mp4", "video/mp4"},
                    {".avi", "video/x-msvideo"},
                    {".mkv", "video/x-matroska"},
                    {".mov", "video/quicktime"},
                    {".zip", "application/zip"},
                    {".tar", "application/x-tar"},
                    {".gz", "application/gzip"},
                    {".7z", "application/x-7z-compressed"},
                    {".exe", "application/x-executable"},
                    {".deb", "application/vnd.debian.binary-package"},
                    {".rpm", "application/x-rpm"},
                    {".app", "application/x-executable"},
                    {".dmg", "application/x-apple-diskimage"}
                };
                
                auto it = mime_types.find(ext);
                if (it != mime_types.end()) {
                    content_type = it->second;
                } else {
                    content_type = "application/octet-stream";
                }
            }
        } catch (const std::exception& e) {
            spdlog::warn("Error getting file info for {}: {}", entry.path().string(), e.what());
            content_type = "application/octet-stream";
            size = 0;
            is_directory = false;
            is_hidden = false;
            is_symlink = false;
        }
    }

    files_menu::files_menu(std::string name, auroreengine::texture&& icon, app::shell* xmb, std::filesystem::path path, auroreengine::resource_loader& loader,
        files_menu_profile profile)
    : simple_menu(std::move(name), std::move(icon)), xmb(xmb), path(std::move(path)), loader(loader), profile(profile)
    {
        filter = normal_filter_for(profile);
        // Load the column's default icons now, while the shell starts, so the
        // first visit has them.
        if(profile==files_menu_profile::photo||profile==files_menu_profile::video||profile==files_menu_profile::music) {
            previews=std::make_shared<file_preview_context>(loader, xmb ? xmb->get_window() : nullptr);
            const auto theme=config::CONFIG.asset_directory/"icons/theme";
            const auto kind=profile==files_menu_profile::photo?"photo":profile==files_menu_profile::video?"video":"music";
            for(const auto* icon:{"icon_{}_default.png","icon_{}_album_default.png"})
                if(const auto file=theme/std::vformat(icon,std::make_format_args(kind));std::filesystem::is_regular_file(file))
                    (void)previews->fallback(file);
        }
    }

    files_menu::~files_menu() {
        stop_scan();
        if(!entries.empty()||!retired.empty())xmb->get_window()->waitIdle();
        entries.clear();retired.clear();
    }

    // Rows leaving the menu may still be drawn by frames the GPU has not
    // finished. They are kept a moment and freed on a later frame instead of
    // stopping the CPU until the GPU is idle.
    void files_menu::clear_entries() {
        release_retired();
        if(previews)previews->queue.cancel_pending();
        if(entries.empty())return;
        retired.push_back({std::chrono::steady_clock::now(),std::move(entries)});
        entries.clear();
    }
    void files_menu::release_retired() const {
        const auto now=std::chrono::steady_clock::now();
        std::erase_if(retired,[now](const auto& batch){return now-batch.at>std::chrono::milliseconds{500};});
    }

    std::unique_ptr<menu_entry> files_menu::make_media_entry(const file_info& info,
        const std::filesystem::path& source,std::function<result(action)> activate) {
        if(!previews)previews=std::make_shared<file_preview_context>(loader, xmb ? xmb->get_window() : nullptr);
        auto fallback=previews->fallback(icon_for_file(source,info,profile));
        const auto kind=is_photo_file(info)?openxmb::menu_preview::Kind::photo:
            is_video_file(info)?openxmb::menu_preview::Kind::video:openxmb::menu_preview::Kind::music;
        const auto key=source.string()+"|"+std::to_string(static_cast<long long>(info.modification_time.time_since_epoch().count()));
        return std::make_unique<media_preview_entry>(info.display_name,previews,std::move(fallback),source,kind,std::move(activate),key);
    }

    unsigned int files_menu::get_submenus_count() const {
        ensure_built();
        return entries.size();
    }

    menu::menu_entry& files_menu::get_submenu(unsigned int index) const {
        ensure_built();
        return *entries.at(index);
    }

    bool files_menu::music_root() const {
        return profile == files_menu_profile::music && std::filesystem::absolute(path).lexically_normal() == std::filesystem::absolute(config::CONFIG.music_path()).lexically_normal();
    }
    bool files_menu::playlist_directory() const {
        return profile == files_menu_profile::music && std::filesystem::absolute(path).lexically_normal() == std::filesystem::absolute(openxmb::music::PlaylistStore(config::CONFIG.music_path()).directory()).lexically_normal();
    }
    namespace {
    // The inserted Audio CD keeps the colours of its disc artwork.
    class disc_folder final : public simple_menu {
    public:
        using simple_menu::simple_menu;
        bool preserve_icon_colour() const override {return true;}
    };
    }

    void files_menu::add_disc_entries() {
        const bool music=music_root();
        const bool video=profile==files_menu_profile::video &&
            std::filesystem::absolute(path).lexically_normal()==std::filesystem::absolute(config::CONFIG.videos_path()).lexically_normal();
        if(!music && !video) return;
        const auto discs=xmb->inserted_media_discs();
        for(const auto& disc:discs) {
            const bool audio=disc.kind==openxmb::desktop::MediaDiscKind::audio_cd;
            if(audio!=music) continue;
            file_info info{};info.name=disc.title;info.display_name=disc.title;
            std::unique_ptr<menu_entry> entry;
            if(audio) {
                std::vector<std::unique_ptr<menu_entry>> children;
                double total=0;
                for(const auto& track:disc.tracks) {
                    total+=track.seconds;
                    auto child=std::make_unique<action_menu_entry>(openxmb::desktop::disc_track_title(track.number),loader.make_texture(),
                        [this,disc] {xmb->play_media_disc(disc);return result::success;},std::function<result(action)>{},openxmb::desktop::format_track_duration(track.seconds));
                    loader.loadTexture(&child->get_icon(),config::CONFIG.asset_directory/"icons/theme/icon_music_album_default.png");
                    children.push_back(std::move(child));
                }
                auto eject=std::make_unique<action_menu_entry>("Eject",loader.make_texture(),
                    [this,disc] {xmb->eject_media_disc(disc);return result::success;});
                loader.loadTexture(&eject->get_icon(),config::CONFIG.asset_directory/"icons/actions/quit_session.png");
                children.push_back(std::move(eject));
                auto folder=std::make_unique<disc_folder>(disc.title,loader.make_texture(),std::move(children),
                    std::to_string(disc.tracks.size())+" tracks  "+openxmb::desktop::format_track_duration(total));
                loader.loadTexture(&folder->get_icon(),config::CONFIG.resolve_icon(config::CONFIG.asset_directory/"icons/discs/disc_cd.png"));
                entry=std::move(folder);
            } else {
                auto row=std::make_unique<action_menu_entry>(disc.title,loader.make_texture(),
                    std::function<result()>{},[this,disc](action value) {
                        if(value==action::ok) {xmb->play_media_disc(disc);return result::success;}
                        if(value!=action::options) return result::unsupported;
                        xmb->emplace_overlay<app::choice_overlay>(std::vector<std::string>{"Start","Eject"},0,[this,disc](unsigned index) {
                            if(index==0) xmb->play_media_disc(disc);else xmb->eject_media_disc(disc);
                        });
                        return result::success;
                    },disc.kind==openxmb::desktop::MediaDiscKind::blu_ray?"Blu-ray Disc":"DVD Video",true);
                loader.loadTexture(&row->get_icon(),config::CONFIG.resolve_icon(config::CONFIG.asset_directory/
                    (disc.kind==openxmb::desktop::MediaDiscKind::blu_ray?"icons/discs/disc_bd_video.png":"icons/discs/disc_dvd.png")));
                entry=std::move(row);
            }
            entries.push_back(std::move(entry));
            // A stable pseudo path keeps the selection on the disc across reloads.
            extra_data_entries.push_back({std::filesystem::path("optical-disc:"+disc.volume.device.string()+disc.volume.root.string()),info,{}});
        }
    }
    void files_menu::add_music_library_entries() {
        if(profile != files_menu_profile::music) return;
        if(music_root() && config::CONFIG.preference("music.group","Folders") != "Playlists") {
            file_info info{}; info.name="Playlists";info.display_name="Playlists";info.is_directory=true;
            const auto directory=openxmb::music::PlaylistStore(config::CONFIG.music_path()).directory();
            auto entry=std::make_unique<files_menu>("Playlists",loader.make_texture(),xmb,directory,loader,profile);
            loader.loadTexture(&entry->get_icon(),config::CONFIG.asset_directory/"icons/theme/icon_playlist.png");
            entries.push_back(std::move(entry)); extra_data_entries.push_back({directory,info,{}});
        }
        if(music_root() || playlist_directory()) {
            auto entry=std::make_unique<action_menu_entry>("Create Playlist...",loader.make_texture(),[this] {
                programs::create_music_playlist(xmb,{},[this] {{std::lock_guard lock(cache_mutex);last_scanned_path.clear();} reload();});return result::success;
            });
            loader.loadTexture(&entry->get_icon(),config::CONFIG.asset_directory/"icons/theme/icon_playlist_add.png");
            entries.push_back(std::move(entry));extra_data_entries.push_back({{},file_info{},{}});
        }
        const auto grouping=music_root()?config::CONFIG.preference("music.group","Folders"):"Folders";
        if(grouping!="Albums" && grouping!="Artists") return;
        std::vector<openxmb::music::LibraryTrack> tracks;
        {std::lock_guard lock(cache_mutex);tracks=cached_music_tracks;}
        openxmb::music::sort_library(tracks,config::CONFIG.preference("music.sort","Name"));
        for(const auto& [label,items] : openxmb::music::group_library(tracks,grouping)) {
            std::vector<openxmb::music::QueueEntry> group_tracks;
            for(const auto& item:items) group_tracks.push_back(item.entry);
            std::vector<std::unique_ptr<menu_entry>> children;
            for(const auto& item:items) {
                file_info info{};info.name=item.entry.path.string();info.display_name=item.entry.title;info.size=item.size;info.modification_time=item.modified;info.content_type="audio/";
                auto entry=make_media_entry(info,item.entry.path,[this,info,group_tracks](action value) {
                    if(value==action::options) return music_actions(std::filesystem::path(info.name));
                    if(value!=action::ok) return result::unsupported;
                    const auto it=std::find_if(group_tracks.begin(),group_tracks.end(),[&](const auto& item){return item.path==std::filesystem::path(info.name);});
                    auto& player=openxmb::music::service();
                    if(openxmb::music::reentry::open(player,std::filesystem::path(info.name),config::CONFIG.preferences,[&] {
                        return player.set_queue(group_tracks,static_cast<std::size_t>(it-group_tracks.begin()));
                    }))
                        xmb->emplace_overlay<programs::music_player>(std::filesystem::path(info.name),loader);
                    else xmb->emplace_overlay<app::message_overlay>("Cannot Play Music",openxmb::music::service().snapshot().error);
                    return result::success;
                });
                children.push_back(std::move(entry));
            }
            auto group=std::make_unique<simple_menu>(label,loader.make_texture(),std::move(children),std::to_string(items.size())+" songs");
            loader.loadTexture(&group->get_icon(),config::CONFIG.asset_directory/"icons/theme"/"icon_music_album_default.png");
            entries.push_back(std::move(group));
            file_info info{};info.name=label;info.display_name=label;info.is_directory=true;
            extra_data_entries.push_back({path/label,info,std::move(group_tracks)});
        }
    }
    result files_menu::music_actions(const std::filesystem::path& source,std::vector<openxmb::music::QueueEntry> grouped) {
        std::vector<std::string> choices{"Play Now","Play Next","Add to Queue","Add to Playlist..."};
        const bool playlist=openxmb::music::supported_playlist(source);
        if(playlist) choices.push_back("Edit Playlist...");
        xmb->emplace_overlay<app::choice_overlay>(::app::detail::localize_ui_choices(choices),0,[this,source,grouped=std::move(grouped),playlist](unsigned index) {
            try {
                if(playlist && index==4) {xmb->emplace_overlay<programs::playlist_editor>(source,loader);return;}
                auto tracks=grouped.empty()?openxmb::music::collect_tracks(source):grouped;
                if(tracks.empty()) throw std::runtime_error("No supported music tracks were found. Use Edit Playlist to add songs.");
                auto& player=openxmb::music::service();
                if(index==0) {
                    const auto selected=tracks.front().path;
                    if(!openxmb::music::reentry::start_new(player,config::CONFIG.preferences,[&] {
                        return player.set_queue(std::move(tracks));
                    })) throw std::runtime_error(player.snapshot().error);
                    xmb->emplace_overlay<programs::music_player>(selected,loader);
                } else if(index==1 || index==2) {
                    if(!player.enqueue(std::move(tracks),index==1)) throw std::runtime_error(player.snapshot().error);
                    xmb->emplace_overlay<app::message_overlay>(index==1?"Play Next":"Added to Queue",index==1?"The selected music will follow the current track.":"The selected music was added to the end of the play queue.");
                } else if(index==3) programs::add_to_music_playlist(xmb,std::move(tracks));
            } catch(const std::exception& error) {xmb->emplace_overlay<app::message_overlay>("Music",error.what());}
        });
        return result::success;
    }

    void files_menu::start_scan_async() {
        stop_scan();
        uint64_t gen = ++scan_generation;
        scanning = true;
        needs_rebuild = false;

        // Show a placeholder while scanning
        clear_entries();
        extra_data_entries.clear();
        {
            if(!previews)previews=std::make_shared<file_preview_context>(loader, xmb ? xmb->get_window() : nullptr);
            const auto fallback=profile==files_menu_profile::photo?"icon_photo_default.png":
                profile==files_menu_profile::video?"icon_video_default.png":"icon_music_default.png";
            entries.push_back(std::make_unique<shared_icon_entry>(std::string{"Loading..."},loader,
                previews->fallback(config::CONFIG.asset_directory/"icons/theme"/fallback)));
        }

        // Launch background scan
        const auto grouping = music_root() ? config::CONFIG.preference("music.group", "Folders") : "Folders";
        const auto source = music_root() && grouping == "Playlists" ? openxmb::music::PlaylistStore(config::CONFIG.music_path()).directory() : path;
        scan_worker = std::thread([this, gen, p = source, grouping]() {
            std::vector<file_info> file_infos;
            std::vector<openxmb::music::LibraryTrack> music_tracks;
            try {
                if(profile == files_menu_profile::music && grouping != "Folders" && grouping != "Playlists") {
                    music_tracks = openxmb::music::scan_library(p, [this, gen] { return scan_generation.load() != gen; });
                    for(const auto& track : music_tracks) {
                        file_info info{std::filesystem::directory_entry(track.entry.path)};
                        info.name = track.entry.path.string(); info.display_name = track.entry.title;
                        file_infos.push_back(std::move(info));
                    }
                } else {
                std::filesystem::directory_iterator it{p};
                for (auto iter = it; iter != std::filesystem::end(it); ++iter) {
                    const auto& entry = *iter;
                    try {
                        if (scan_generation.load() != gen) return; // superseded
                        file_info info(entry);
                        file_infos.push_back(std::move(info));
                    } catch (const std::exception& e) {
                        spdlog::warn("Error processing file {}: {}", entry.path().string(), e.what());
                    }
                }
                }
            } catch (const std::exception& e) {
                spdlog::error("Error scanning directory {}: {}", p.string(), e.what());
            }

            if (scan_generation.load() == gen) {
                {
                    std::lock_guard<std::mutex> lk(cache_mutex);
                    last_scanned_path = p;
                    cached_file_infos.swap(file_infos);
                    cached_music_tracks.swap(music_tracks);
                }
                needs_rebuild = true;
                scanning = false;
            }
        });
    }

    void files_menu::ensure_built() const {
        if(!retired.empty())release_retired();
        if (needs_rebuild.load() && !scanning.load()) {
            needs_rebuild = false;
            const_cast<files_menu*>(this)->rebuild_entries_from_cache();
        }
    }

    void files_menu::stop_scan() {
        ++scan_generation; // supersede any worker
        if(scan_worker.joinable()) scan_worker.join();
        scanning = false;
    }

    void files_menu::rebuild_entries_from_cache() {
        std::filesystem::path selected_path;
        if(selected_submenu < extra_data_entries.size()) {
            selected_path = extra_data_entries[selected_submenu].path;
        } else {
            selected_path = old_selected_item;
        }

        std::vector<file_info> infos;
        {
            std::lock_guard<std::mutex> lk(cache_mutex);
            infos = cached_file_infos;
        }

        std::vector<file_info> view;
        view.reserve(infos.size());
        for (const auto& info : infos) {
            if (filter(info)) {
                if(music_root() && config::CONFIG.preference("music.group", "Folders") == "Folders" && info.is_directory && info.name == "Playlists") continue;
                auto item=info;
                if(music_root() && config::CONFIG.preference("music.group", "Folders") == "Playlists") item.name=(openxmb::music::PlaylistStore(config::CONFIG.music_path()).directory()/info.name).string();
                view.push_back(std::move(item));
            }
        }

        std::ranges::sort(view, [this](const file_info& a, const file_info& b) {
            if(profile == files_menu_profile::music) {
                if(a.is_directory != b.is_directory) return a.is_directory;
                const auto order=config::CONFIG.preference("music.sort","Name");
                if(order=="Date" && a.modification_time!=b.modification_time) return a.modification_time>b.modification_time;
                if(order=="Size" && a.size!=b.size) return a.size<b.size;
            }
            bool a_before_b = sort(a, b);
            bool b_before_a = sort(b, a);
            if(a_before_b != b_before_a) {
                return sort_descending ? b_before_a : a_before_b;
            }
            return a.display_name < b.display_name;
        });

        clear_entries();
        extra_data_entries.clear();

        add_disc_entries();
        add_music_library_entries();
        const auto grouping = music_root() ? config::CONFIG.preference("music.group", "Folders") : "Folders";
        if(grouping == "Albums" || grouping == "Artists") view.clear();
        for (const auto& info : view) {
            auto file_path = path / info.name;
            extra_data_entries.push_back({file_path, info});

            auto icon_path = icon_for_file(file_path, info, profile);
            auroreengine::texture icon_texture = loader.make_texture();
            std::unique_ptr<menu_entry> entry;
            if(info.is_directory) {
                entry = std::make_unique<files_menu>(info.display_name,std::move(icon_texture),xmb,file_path,loader,profile);
            } else if(is_photo_file(info)||is_video_file(info)||(is_music_file(info)&&!openxmb::music::supported_playlist(file_path))) {
                entry=make_media_entry(info,file_path,[this,info](action value){return activate_file(info,value);});
            } else {
                entry = std::make_unique<action_menu_entry>(info.display_name,std::move(icon_texture),std::function<result()>{},
                    [this,info](action a) { return activate_file(info,a); });
            }
            auto* mutable_icon = const_cast<auroreengine::texture*>(&entry->get_icon());

            if(!icon_path.empty()&&!dynamic_cast<media_preview_entry*>(entry.get())) {
                try {
                    loader.loadTexture(mutable_icon, icon_path);
                } catch (const std::exception& e) {
                    spdlog::debug("Failed to load icon for {}: {}", info.name, e.what());
                    auto fallback = fallback_icon_for(info);
                    if(fallback != icon_path) {
                        try {
                            loader.loadTexture(mutable_icon, fallback);
                        } catch (const std::exception& fallback_error) {
                            spdlog::debug("Failed to load fallback icon for {}: {}", info.name, fallback_error.what());
                        }
                    }
                }
            }

            entries.push_back(std::move(entry));
        }

        selected_submenu = 0;
        if(!selected_path.empty()) {
            if(auto it = std::ranges::find_if(extra_data_entries, [&selected_path](const extra_data& data) {
                return data.path == selected_path;
            }); it != extra_data_entries.end()) {
                selected_submenu = static_cast<unsigned int>(std::distance(extra_data_entries.begin(), it));
            }
        }
    }

    void files_menu::reload() {
        if(selected_submenu < extra_data_entries.size()) {
            old_selected_item = extra_data_entries[selected_submenu].path;
        }

        clear_entries();
        extra_data_entries.clear();

        try {
            std::error_code ec;
            if((!std::filesystem::exists(path, ec) || ec) && !music_root() && !playlist_directory()) {
                spdlog::error("Path does not exist: {}", path.string());
                auroreengine::texture icon_texture = loader.make_texture();
                auto entry = std::make_unique<action_menu_entry>(
                    "Folder not found"_(),
                    std::move(icon_texture),
                    [this]() {
                        xmb->emplace_overlay<app::message_overlay>(
                            "Folder not found"_(),
                            path.string()
                        );
                        return result::success;
                    },
                    std::function<result(action)>{},
                    path.string()
                );
                loader.loadTexture(&entry->get_icon(), config::CONFIG.asset_directory/"icons/icon_files_folder.png");
                entries.push_back(std::move(entry));
                selected_submenu = 0;
                return;
            }

            std::filesystem::path scanned_path;
            {
                std::lock_guard<std::mutex> lk(cache_mutex);
                scanned_path = last_scanned_path;
            }

            // Asynchronous rescan if path changed; otherwise rebuild from cached data
            if (scanned_path != path) {
                start_scan_async();
            } else {
                rebuild_entries_from_cache();
            }
        } catch (const std::exception& e) {
            spdlog::error("Error reloading files menu: {}", e.what());
        }
    }

    result files_menu::open_file(const file_info& info) {
        std::filesystem::path file_path = path / info.name;

        if (info.is_directory) {
            return result::submenu;
        }

        if(profile == files_menu_profile::music && openxmb::music::supported_playlist(file_path)) {
            xmb->emplace_overlay<programs::playlist_editor>(file_path,loader);
            return result::success;
        }
        if(profile == files_menu_profile::music && openxmb::music::supported_audio(file_path)) {
            std::vector<openxmb::music::QueueEntry> tracks;
            std::size_t selected = 0;
            for(const auto& item : extra_data_entries) {
                if(item.info.is_directory || !openxmb::music::supported_audio(item.path)) continue;
                if(item.path == file_path) selected = tracks.size();
                tracks.push_back({item.path,item.info.display_name});
            }
            if(tracks.empty()) tracks.push_back({file_path,info.display_name});
            auto& player=openxmb::music::service();
            if(openxmb::music::reentry::open(player,file_path,config::CONFIG.preferences,[&] {
                return player.set_queue(std::move(tracks),selected);
            }))
                xmb->emplace_overlay<programs::music_player>(file_path,loader);
            else xmb->emplace_overlay<app::message_overlay>("Cannot Play Music",openxmb::music::service().snapshot().error);
            return result::success;
        }
        auto open_infos = programs::get_open_infos(file_path, programs::file_info(file_path));
        if (!open_infos.empty()) {
            auto& open_info = open_infos[0];
            auto component = open_info.create(file_path, loader);
            if (component) {
                xmb->push_overlay(std::move(component));
                return result::success;
            }
        }

        spdlog::error("No matching program found for file of type \"{}\": {}", info.content_type, file_path.string());
        xmb->emplace_overlay<app::message_overlay>(
            "No matching program found"_(),
            std::string{"No matching program found for file of type \""} + info.content_type + "\": " + file_path.string()
        );
        return result::success;
    }

    void files_menu::show_file_information(const file_info& info, const std::filesystem::path& file_path) {
        std::string message;
        message += "Name: " + info.display_name + "\n";
        message += "Path: " + file_path.string() + "\n";
        message += "Type: " + info.content_type + "\n";
        message += "Size: " + (info.is_directory ? std::string{"Folder"} : format_size(info.size)) + "\n";
        message += "Modified: " + format_file_time(info.modification_time) + "\n";
        message += "Directory: " + std::string(info.is_directory ? "Yes" : "No") + "\n";
        message += "Hidden: " + std::string(info.is_hidden ? "Yes" : "No") + "\n";
        message += "Symbolic link: " + std::string(info.is_symlink ? "Yes" : "No");

        xmb->emplace_overlay<app::message_overlay>(
            "File Information"_(),
            message
        );
    }

    result files_menu::activate_file(const file_info& info, action action) {
        std::filesystem::path file_path = path / info.name;

        if(action == action::ok) {
            return open_file(info);
        }

        if(action == action::options && profile == files_menu_profile::music) return music_actions(file_path);
        if(action == action::options) {
            std::vector<std::string> options;
            std::vector<std::function<void()>> actions;

            options.push_back(info.is_directory ? "Open Folder"_() : "Open"_());
            actions.push_back([this, info]() {
                open_file(info);
            });

            options.push_back("Open using external program"_());
            actions.push_back([this, file_path]() {
                if(!open_path_external(file_path)) {
                    xmb->emplace_overlay<app::message_overlay>(
                        "Cannot Open File"_(),
                        "No external opener is available on this system."_()
                    );
                }
            });

            options.push_back("View information"_());
            actions.push_back([this, info, file_path]() {
                show_file_information(info, file_path);
            });

            options.push_back("Copy"_());
            actions.push_back([this, file_path]() {
                xmb->set_clipboard([xmb = this->xmb, file_path](std::filesystem::path dst) {
                    return copy_path(xmb, file_path, dst);
                });
            });

            options.push_back("Cut"_());
            actions.push_back([this, file_path]() {
                std::weak_ptr<bool> exists = exists_flag;
                auto* shell = xmb;
                xmb->set_clipboard([this, exists, shell, file_path](std::filesystem::path dst) {
                    bool moved = move_path(shell, file_path, dst);
                    if(moved) {
                        if(exists.lock()) {
                            reload();
                        }
                    }
                    return moved;
                });
            });

            options.push_back("Refresh"_());
            actions.push_back([this]() {
                {
                    std::lock_guard<std::mutex> lk(cache_mutex);
                    last_scanned_path.clear();
                }
                reload();
            });

            if(const auto& cb = xmb->get_clipboard()) {
                if(std::holds_alternative<std::function<bool(std::filesystem::path)>>(*cb)) {
                    options.push_back("Paste here"_());
                    actions.push_back([this]() {
                        if(const auto& clipboard = xmb->get_clipboard()) {
                            if(auto f = std::get_if<std::function<bool(std::filesystem::path)>>(&clipboard.value())) {
                                if((*f)(path)) {
                                    {
                                        std::lock_guard<std::mutex> lk(cache_mutex);
                                        last_scanned_path.clear();
                                    }
                                    reload();
                                }
                            }
                        }
                    });

                    if(info.is_directory) {
                        options.push_back("Paste into this folder"_());
                        actions.push_back([this, file_path]() {
                            if(const auto& clipboard = xmb->get_clipboard()) {
                                if(auto f = std::get_if<std::function<bool(std::filesystem::path)>>(&clipboard.value())) {
                                    if((*f)(file_path)) {
                                        {
                                            std::lock_guard<std::mutex> lk(cache_mutex);
                                            last_scanned_path.clear();
                                        }
                                        reload();
                                    }
                                }
                            }
                        });
                    }
                }
            }

            xmb->emplace_overlay<app::choice_overlay>(options, 0, [actions = std::move(actions)](unsigned int index) {
                if(index < actions.size()) {
                    actions[index]();
                }
            });
            return result::success;
        }

        return result::unsupported;
    }

    void files_menu::show_sort_filter_options() {
        if(profile == files_menu_profile::music) {
            xmb->emplace_overlay<app::choice_overlay>(::app::detail::localize_ui_choices(std::vector<std::string>{openxmb::localization::shell_locale::translate("View")+": "+openxmb::localization::shell_locale::translate(config::CONFIG.preference("music.group","Folders")),openxmb::localization::shell_locale::translate("Sort")+": "+openxmb::localization::shell_locale::translate(config::CONFIG.preference("music.sort","Name")),"Create Playlist...","Save Queue as Playlist...","Refresh"}),0,[this](unsigned index) {
                if(index==0 || index==1) {
                    const std::vector<std::string> values=index==0?std::vector<std::string>{"Folders","Songs","Albums","Artists","Playlists"}:std::vector<std::string>{"Name","Date","Size"};
                    const auto key=index==0?"music.group":"music.sort";
                    xmb->emplace_overlay<app::choice_overlay>(::app::detail::localize_ui_choices(values),0,[this,key,values](unsigned choice) {
                        if(choice>=values.size()) return;
                        config::CONFIG.preferences[key]=values[choice];config::CONFIG.save_config();
                        {std::lock_guard lock(cache_mutex);last_scanned_path.clear();}
                        reload();
                    });
                } else if(index==2 || index==3) programs::create_music_playlist(xmb,index==3?openxmb::music::service().queue().entries():std::vector<openxmb::music::QueueEntry>{},[this] {
                    {std::lock_guard lock(cache_mutex);last_scanned_path.clear();} reload();
                });
                else if(index==4) { {std::lock_guard lock(cache_mutex);last_scanned_path.clear();} reload(); }
            });
            return;
        }
        std::vector<std::string> options{
            std::string{"Filter: "} + (selected_filter == 0
                ? std::string{normal_filter_label(profile)}
                : std::string{filters[selected_filter].first}),
            std::string{"Sort: "} + std::string(sorts[selected_sort].first),
            std::string{"Order: "} + (sort_descending ? "Descending"_() : "Ascending"_()),
            "Refresh"_()
        };

        xmb->emplace_overlay<app::choice_overlay>(options, 0, [this](unsigned int index) {
            switch(index) {
                case 0:
                    selected_filter = (selected_filter + 1) % filters.size();
                    filter = selected_filter == 0
                        ? normal_filter_for(profile)
                        : std::function<bool(const file_info&)>{filters[selected_filter].second};
                    resort();
                    break;
                case 1:
                    selected_sort = (selected_sort + 1) % sorts.size();
                    sort = sorts[selected_sort].second;
                    resort();
                    break;
                case 2:
                    sort_descending = !sort_descending;
                    resort();
                    break;
                case 3:
                    {
                        std::lock_guard<std::mutex> lk(cache_mutex);
                        last_scanned_path.clear();
                    }
                    reload();
                    break;
                default:
                    break;
            }
        });
    }

    result files_menu::activate(action action) {
        if(action == action::options && profile == files_menu_profile::music && is_open && selected_submenu < extra_data_entries.size() && extra_data_entries[selected_submenu].info.is_directory)
            return music_actions(extra_data_entries[selected_submenu].path,extra_data_entries[selected_submenu].tracks);
        if(action == action::extra) {
            show_sort_filter_options();
            return result::success;
        }

        auto r = simple_menu::activate(action);
        if(r != result::unsupported) {
            return r;
        }

        if(action == action::options) {
            show_sort_filter_options();
            return result::success;
        }

        return result::unsupported;
    }

    void files_menu::get_button_actions(std::vector<std::pair<action, std::string>>& v) {
        if(!v.empty()) {
            return;
        }
        v.emplace_back(action::none, "");
        v.emplace_back(action::none, "");
        v.emplace_back(action::options, "Options"_());
        v.emplace_back(action::extra, profile == files_menu_profile::music ? "Music Library" : "Sort and Filter"_());
    }

    void files_menu::on_open() {
        simple_menu::on_open();
        reload();
    }

    void files_menu::resort() {
        try {
            rebuild_entries_from_cache();
        } catch(const std::exception& e) {
            spdlog::error("Error resorting files menu: {}", e.what());
        }
    }

}
