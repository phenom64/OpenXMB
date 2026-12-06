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
#pragma once

#include "openxmb/integrations/guide_input.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace openxmb::integrations {

// Windows background Guide / PlayStation button listener using XInputGetStateEx
// (ordinal #100) and Win32 Raw Input HID (RIDEV_INPUTSINK for DualShock 4 and
// DualSense), so Guide presses reliably reach OpenXMB while fullscreen Steam
// or DirectX games own foreground focus.
class BackgroundGuideWatcher {
public:
  BackgroundGuideWatcher() noexcept;
  ~BackgroundGuideWatcher();
  BackgroundGuideWatcher(const BackgroundGuideWatcher&) = delete;
  BackgroundGuideWatcher& operator=(const BackgroundGuideWatcher&) = delete;

  bool start() noexcept;
  void stop() noexcept;
  [[nodiscard]] bool running() const noexcept;
  [[nodiscard]] std::vector<GuideButtonEvent> drain();
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

struct GuideTakeoverStatus {
  bool supported{false};
  bool game_bar_claims_guide{false};
  bool steam_found{false};
  bool steam_running{false};
  bool steam_claims_guide{false};
  bool backup_present{false};
  [[nodiscard]] bool needs_setup() const noexcept {
    return supported && (game_bar_claims_guide || steam_claims_guide);
  }
};

struct GuideTakeoverResult {
  bool success{false};
  bool steam_restarted{false};
  std::string message;
};

// Pure text helper for updating or inserting a quoted key/value inside a named
// VDF section (e.g. "system" or "Steam") without disturbing surrounding entries.
[[nodiscard]] std::string patch_vdf_section_key(
    const std::string& content, const std::string& section_name,
    const std::string& key, const std::string& value);

[[nodiscard]] GuideTakeoverStatus inspect_guide_takeover();

// Disables Windows Game Bar Guide hook immediately and patches Steam's VDF
// configs (creating .openxmb-backup files first). If Steam is running and
// restart_steam_if_running is true, cleanly shuts Steam down before patching
// (so Steam does not overwrite localconfig.vdf on exit) and restarts it with -silent.
[[nodiscard]] GuideTakeoverResult apply_guide_takeover(bool restart_steam_if_running = true);

// Restores Windows Game Bar Guide hook and any .openxmb-backup Steam VDF files.
[[nodiscard]] GuideTakeoverResult restore_guide_takeover(bool restart_steam_if_running = false);

} // namespace openxmb::integrations
