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
#include "openxmb/desktop/updater.hpp"
#include "openxmb/integrations/desktop.hpp"
#include "../../localization/shell_locale.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:system_update;
import :component;
import :main;
import :xmb_presentation;
import :dialog_chrome;
import :message_overlay;
import auroreengine;
import glm;
import openxmb.config;

namespace app {
namespace update_ui {
inline std::string tr(std::string_view text) {
  return openxmb::localization::shell_locale::translate(text);
}

inline std::filesystem::path update_icon_path() {
  return config::CONFIG.resolve_icon(config::CONFIG.asset_directory / "icons/theme/icon_update.png");
}

inline std::optional<openxmb::desktop::signature::MinisignKey> configured_public_key() {
  if(const char* env = std::getenv("OPENXMB_UPDATE_PUBLIC_KEY"); env && *env) {
    return openxmb::desktop::signature::parse_minisign_key(env);
  }
  const auto key_file = config::CONFIG.asset_directory / "update-key.pub";
  std::error_code ec;
  if(std::filesystem::is_regular_file(key_file, ec) && !ec) {
    std::ifstream in(key_file);
    std::string body((std::istreambuf_iterator<char>(in)), {});
    return openxmb::desktop::signature::parse_minisign_key(body);
  }
  return std::nullopt;
}

inline std::string trim_notes(std::string_view raw, std::size_t max_chars = 260) {
  std::string out;
  out.reserve(std::min(raw.size(), max_chars + 4));
  bool prev_space = true;
  int lines = 0;
  for(char c : raw) {
    if(c == '\r') continue;
    if(c == '#' || c == '*') continue;
    if(c == '\n') {
      if(out.empty() || prev_space) continue;
      if(++lines >= 4) break;
      out.push_back('\n');
      prev_space = true;
      continue;
    }
    if(c == ' ' || c == '\t') {
      if(prev_space) continue;
      out.push_back(' ');
      prev_space = true;
    } else {
      out.push_back(c);
      prev_space = false;
    }
    if(out.size() >= max_chars) {
      out += "...";
      break;
    }
  }
  while(!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
  return out;
}
} // namespace update_ui

// Authentic PS3 System Update overlay:
//   Mode::check    -> checks GitHub Releases on the selected channel, then opens
//                     the PS3 Up-to-date or Update-available confirmation dialog.
//   Mode::download -> downloads (delta patch or full archive), verifies SHA-512 /
//                     SHA-256, stages files safely, and offers Restart Now.
//   Mode::preview  -> headless visual-verification preview of the progress screen.
export class system_update_overlay final : public component, public action_receiver {
public:
  enum class Mode { check, download, preview };

  // Construct in Check mode (Settings -> System Update -> Update via Internet)
  explicit system_update_overlay(openxmb::desktop::updater::UpdateChannel channel)
      : mode_(Mode::check), channel_(channel) {
    stage_ = update_ui::tr("Checking for the latest version of the system software...");
    auto key = update_ui::configured_public_key();
    check_job_.start([channel, key = std::move(key)](std::stop_token stop) {
      using namespace openxmb::desktop;
      updater::UpdateCheckOptions opts;
      opts.channel = channel;
      opts.public_key = key;
      HttpTransport transport = [stop](const HttpRequest& req) {
        HttpRequest r = req;
        r.progress = [stop, prev = req.progress](std::uint64_t d, std::uint64_t t) {
          return !stop.stop_requested() && (!prev || prev(d, t));
        };
        return http_get(r);
      };
      return updater::check_for_system_update(opts, transport);
    });
  }

  // Construct in Download + Install mode after user accepts an available update
  explicit system_update_overlay(openxmb::desktop::updater::UpdateReleaseInfo release)
      : mode_(Mode::download), release_(std::move(release)) {
    stage_ = update_ui::tr("Downloading...");
    auto transfer = transfer_;
    const auto install_root = config::CONFIG.exe_directory;
    const auto work_root = openxmb::integrations::user_data_directory() / "updates";
    const auto rel = release_;
    stage_job_.start([rel, install_root, work_root, transfer](std::stop_token stop) {
      using namespace openxmb::desktop;
      HttpTransport transport = [stop](const HttpRequest& req) {
        HttpRequest r = req;
        r.progress = [stop, prev = req.progress](std::uint64_t d, std::uint64_t t) {
          return !stop.stop_requested() && (!prev || prev(d, t));
        };
        return http_get(r);
      };
      return updater::download_and_stage_update(
          rel, install_root, work_root, transport,
          [transfer, stop](const updater::UpdateProgress& p) {
            if(stop.stop_requested()) return false;
            std::lock_guard lock(transfer->mutex);
            transfer->stage = p.stage;
            transfer->downloaded = p.downloaded;
            transfer->total = p.total;
            transfer->fraction = p.fraction;
            return true;
          });
    });
  }

  struct PreviewSpec {
    std::string version;
    std::string stage;
    double fraction{-1.0};
    std::uint64_t downloaded{};
    std::uint64_t total{};
  };

  // Construct in Preview mode for headless visual harness verification
  explicit system_update_overlay(PreviewSpec spec)
      : mode_(Mode::preview), stage_(std::move(spec.stage)),
        downloaded_(spec.downloaded), total_(spec.total), fraction_(spec.fraction) {
    release_.version = std::move(spec.version);
    release_.using_delta = true;
  }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  float fade_zoom() const override { return 1.0F; }

  result tick(shell* host) override {
    if(mode_ == Mode::preview) return result::success;
    if(cancelled_) return result::close;

    if(mode_ == Mode::check) {
      if(!check_job_.ready()) return result::success;
      try {
        const auto res = check_job_.get();
        if(!res.ok) {
          const std::string body = res.error + "\n(" + std::string(openxmb::desktop::updater::error_code_string(res.error_code)) + ")";
          auto* dlg = host->emplace_overlay<message_overlay>(update_ui::tr("System Update"), body, std::vector<std::string>{update_ui::tr("OK")});
          dlg->set_icon(update_ui::update_icon_path());
          return result::close;
        }
        if(!res.update_available || !res.release) {
          auto* dlg = host->emplace_overlay<message_overlay>(
              update_ui::tr("System Update"),
              update_ui::tr("The system software is up to date.\n\nThe latest version of the system software has already been installed."),
              std::vector<std::string>{update_ui::tr("OK")});
          dlg->set_icon(update_ui::update_icon_path());
          return result::close;
        }
        const auto rel = *res.release;
        const std::string size_label = openxmb::desktop::updater::format_byte_size(rel.download_size);
        const std::string kind_label = rel.using_delta ? update_ui::tr("Delta update") : update_ui::tr("Full package");
        std::string body = update_ui::tr("The latest version of the system software is") + " " + rel.version + ".\n" +
                           update_ui::tr("Data size:") + " " + size_label + " (" + kind_label + ")";
        if(const auto summary = update_ui::trim_notes(rel.notes); !summary.empty()) {
          body += "\n\n" + summary;
        }
        body += "\n\n" + update_ui::tr("Do you want to download and install this update?");
        auto* dlg = host->emplace_overlay<message_overlay>(
            update_ui::tr("System Update"), body,
            std::vector<std::string>{update_ui::tr("Accept"), update_ui::tr("Cancel")},
            [host, rel](unsigned choice) {
              if(choice == 0) host->emplace_overlay<system_update_overlay>(rel);
            });
        dlg->set_icon(update_ui::update_icon_path());
      } catch(...) {
        auto* dlg = host->emplace_overlay<message_overlay>(
            update_ui::tr("System Update"),
            update_ui::tr("An error occurred while checking for updates.\n(8002F14E)"),
            std::vector<std::string>{update_ui::tr("OK")});
        dlg->set_icon(update_ui::update_icon_path());
      }
      return result::close;
    }

    // Mode::download
    {
      std::lock_guard lock(transfer_->mutex);
      stage_ = transfer_->stage;
      downloaded_ = transfer_->downloaded;
      total_ = transfer_->total;
      fraction_ = transfer_->fraction;
    }
    if(stage_job_.ready()) {
      try {
        const auto staged = stage_job_.get();
        if(!staged.ok) {
          if(staged.error_code != openxmb::desktop::updater::UpdateErrorCode::cancelled) {
            const std::string body = staged.error + "\n(" + std::string(openxmb::desktop::updater::error_code_string(staged.error_code)) + ")";
            auto* dlg = host->emplace_overlay<message_overlay>(update_ui::tr("System Update"), body, std::vector<std::string>{update_ui::tr("OK")});
            dlg->set_icon(update_ui::update_icon_path());
          }
          return result::close;
        }
        if(staged.requires_manual_package_install) {
          const std::string body = update_ui::tr("The update package has been downloaded to:") + "\n" +
                                   staged.downloaded_package.string() + "\n\n" +
                                   update_ui::tr("Install this package to complete the update.");
          auto* dlg = host->emplace_overlay<message_overlay>(update_ui::tr("System Update"), body, std::vector<std::string>{update_ui::tr("OK")});
          dlg->set_icon(update_ui::update_icon_path());
          return result::close;
        }
        auto* dlg = host->emplace_overlay<message_overlay>(
            update_ui::tr("System Update"),
            update_ui::tr("The system software update is complete.\nThe system will restart to apply the update."),
            std::vector<std::string>{update_ui::tr("Restart Now"), update_ui::tr("Later")},
            [host, staged](unsigned choice) {
              if(choice == 0) {
                std::string launch_err;
                if(openxmb::desktop::updater::launch_staged_update_and_restart(staged, config::CONFIG.exe_directory, launch_err)) {
                  host->request_quit();
                } else {
                  auto* err = host->emplace_overlay<message_overlay>(
                      update_ui::tr("System Update"), launch_err + "\n(8002F1F9)",
                      std::vector<std::string>{update_ui::tr("OK")});
                  err->set_icon(update_ui::update_icon_path());
                }
              }
            });
        dlg->set_icon(update_ui::update_icon_path());
      } catch(...) {
        auto* dlg = host->emplace_overlay<message_overlay>(
            update_ui::tr("System Update"),
            update_ui::tr("An error occurred during the update operation.\n(8002F157)"),
            std::vector<std::string>{update_ui::tr("OK")});
        dlg->set_icon(update_ui::update_icon_path());
      }
      return result::close;
    }
    return result::success;
  }

  result on_action(action input) override {
    if(input == action::cancel && mode_ != Mode::preview && stage_.find("Installing") == std::string::npos) {
      if(mode_ == Mode::check) check_job_.cancel();
      else stage_job_.cancel();
      cancelled_ = true;
      return result::success;
    }
    return result::unsupported;
  }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    const xmb_canvas c(renderer);
    c.rect(0, 0, 1920, 1080, {0, 0, 0, 0.24F});
    dialog_chrome::divider_frame(c, 1.0F);
    c.text(update_ui::tr("System Update"), 180, 171, 35);

    if(mode_ == Mode::check) {
      c.text(update_ui::tr("Update via Internet"), 960, 420, 30, {1, 1, 1, 1}, 0.0F, true);
      dialog_chrome::progress_block(c, stage_, std::nullopt, {}, 1.0F);
      c.text(update_ui::tr("Please wait..."), 960, 700, 24, {1, 1, 1, 0.78F}, 0.0F, true);
    } else {
      const std::string heading = update_ui::tr("System Software Version") + " " + release_.version;
      c.text(heading, 960, 412, 30, {1, 1, 1, 1}, 0.0F, true);
      std::optional<float> amount;
      std::string detail;
      if(fraction_ >= 0.0) {
        amount = static_cast<float>(std::clamp(fraction_, 0.0, 1.0));
      }
      if(total_ > 0 && stage_.find("Downloading") != std::string::npos) {
        detail = openxmb::desktop::updater::format_byte_size(downloaded_) + " / " +
                 openxmb::desktop::updater::format_byte_size(total_);
      }
      dialog_chrome::progress_block(c, update_ui::tr(stage_), amount, detail, 1.0F);
      const std::string hint = stage_.find("Installing") != std::string::npos
                                   ? update_ui::tr("Do not turn off the system.")
                                   : update_ui::tr("Please wait...");
      c.text(hint, 960, 700, 24, {1, 1, 1, 0.78F}, 0.0F, true);
    }

    if(stage_.find("Installing") == std::string::npos) {
      host->render_message_footer(renderer, std::array{std::pair{action::cancel, update_ui::tr("Cancel")}}, 1.0F);
    }
  }

private:
  system_update_overlay() = default;

  struct Transfer {
    std::mutex mutex;
    std::string stage{"Downloading..."};
    std::uint64_t downloaded{}, total{};
    double fraction{-1.0};
  };

  Mode mode_{Mode::check};
  openxmb::desktop::updater::UpdateChannel channel_{openxmb::desktop::updater::UpdateChannel::default_channel};
  openxmb::desktop::updater::UpdateReleaseInfo release_;
  std::shared_ptr<Transfer> transfer_ = std::make_shared<Transfer>();
  openxmb::desktop::AsyncJob<openxmb::desktop::updater::UpdateCheckResult> check_job_;
  openxmb::desktop::AsyncJob<openxmb::desktop::updater::UpdateStageResult> stage_job_;
  std::string stage_;
  std::uint64_t downloaded_{}, total_{};
  double fraction_{-1.0};
  bool cancelled_{};
};

} // namespace app
