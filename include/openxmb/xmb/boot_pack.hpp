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

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::xmb {

enum class BootStyle : std::uint8_t {
  standard = 0,
  prototype_090 = 1,
};

enum class BootPackKind : std::uint8_t {
  coldboot = 0,
  gameboot = 1,
};

// Describes a swappable coldboot or gameboot pack. Built-in packs ("Standard"
// and "Prototype 0.90") are always available; users can drop custom packs into
// <config>/boot/coldboot/<name>/ or <config>/boot/gameboot/<name>/ (or the
// asset directory's boot/ folder) with an optional manifest.json and drop-in
// sound/logo assets.
struct BootPack {
  std::string id;
  std::string label;
  BootStyle style{BootStyle::standard};
  std::string identity_text;
  std::string wordmark;
  std::filesystem::path audio_path;
  std::filesystem::path logo_path;
  std::filesystem::path directory;
  bool builtin{false};
};

[[nodiscard]] std::vector<BootPack> discover_boot_packs(
    BootPackKind kind, const std::vector<std::filesystem::path>& roots);

[[nodiscard]] BootPack resolve_boot_pack(
    BootPackKind kind, std::string_view selection,
    const std::vector<std::filesystem::path>& roots);

[[nodiscard]] std::vector<std::string> boot_pack_labels(
    BootPackKind kind, const std::vector<std::filesystem::path>& roots);

} // namespace openxmb::xmb
