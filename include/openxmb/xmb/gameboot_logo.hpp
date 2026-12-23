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
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace openxmb::xmb {

// Identifies which console/platform identity the gameboot displays.
enum class GamebootBrand {
  openxmb,
  ps3,
  psp,
  // Emulator-native PS2 (PCSX2) and PS1 (DuckStation): OpenXMB runs a fast
  // logo-less wave/sparkle/underglow fade to black and hands off immediately
  // so the emulator plays the authentic BIOS disc logo animation.
  ps2_native,
  ps1_native,
};

[[nodiscard]] constexpr bool gameboot_is_emulator_native(GamebootBrand brand) noexcept {
  return brand == GamebootBrand::ps2_native || brand == GamebootBrand::ps1_native;
}

[[nodiscard]] GamebootBrand resolve_gameboot_brand(
    std::string_view runner, std::string_view platform) noexcept;

[[nodiscard]] std::string_view gameboot_fallback_wordmark(
    GamebootBrand brand) noexcept;

struct DecodedGamebootLogo {
  std::uint32_t width{};
  std::uint32_t height{};
  std::vector<std::uint8_t> rgba;
};

// Decodes the highest-resolution ps3logo GIM image embedded in a user's
// local PS3 firmware custom_render_plugin.rco (FRP/zlib/big-endian GIM).
// Returns std::nullopt if the buffer is invalid or contains no supported logo.
[[nodiscard]] std::optional<DecodedGamebootLogo> decode_ps3_gameboot_logo_rco(
    std::span<const std::uint8_t> rco_bytes);

[[nodiscard]] std::optional<DecodedGamebootLogo> load_ps3_gameboot_logo_from_rco_file(
    const std::filesystem::path& rco_path);

// Searches candidate RPCS3 roots for dev_flash/vsh/resource/custom_render_plugin.rco.
[[nodiscard]] std::optional<std::filesystem::path> find_ps3_gameboot_rco(
    const std::vector<std::filesystem::path>& candidate_roots);

// Searches candidate PPSSPP memstick/NAND roots for PSP/NAND/flash0/vsh/resource/gameboot.pmf.
[[nodiscard]] std::optional<std::filesystem::path> find_psp_gameboot_pmf(
    const std::vector<std::filesystem::path>& candidate_roots);

// Searches candidate PPSSPP memstick/NAND roots for PSP/NAND/flash0/vsh/resource/opening_plugin.rco.
[[nodiscard]] std::optional<std::filesystem::path> find_psp_opening_rco(
    const std::vector<std::filesystem::path>& candidate_roots);

// Decodes the genuine Sony tex_psp_logo GIM embedded in a user's local PSP
// firmware opening_plugin.rco (\0PRF + LZRC + little-endian MIG.00.1PSP GIM).
[[nodiscard]] std::optional<DecodedGamebootLogo> decode_psp_gameboot_logo_rco(
    std::span<const std::uint8_t> rco_bytes);

[[nodiscard]] std::optional<DecodedGamebootLogo> load_psp_gameboot_logo_from_rco_file(
    const std::filesystem::path& rco_path);

// Decrypts and decodes the genuine Sony PlayStation 2 disc logo embedded in
// sector 0..13 of a PS2 ISO image (auto-detecting NTSC 384x64 vs PAL 344x71)
// and upscales 4x to soft-edged RGBA white-on-transparent.
[[nodiscard]] std::optional<DecodedGamebootLogo> decode_ps2_gameboot_logo_sectors(
    std::span<const std::uint8_t> raw_sectors);

[[nodiscard]] std::optional<DecodedGamebootLogo> load_ps2_gameboot_logo_from_iso(
    const std::filesystem::path& iso_path);

} // namespace openxmb::xmb
