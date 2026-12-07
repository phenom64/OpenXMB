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
#include <vector>

namespace openxmb::xmb {

// The PlayStation 2 disc-logo chime, rendered from the user's own PS2 BIOS.
//
// The BIOS module rom0:PS2LOGO carries a gzip'd program (cex.bin) that embeds a
// small SShd sound-effect bank: one SPU-ADPCM sample and five voice entries
// (left/right volume, pitch, ADSR1/ADSR2, reverb send). When the logo appears
// the console keys all five voices at once; the reverb-flagged voice feeds the
// SPU2 "Studio Large" reverb. Nothing from the BIOS ships with OpenXMB: the
// sound is synthesised at launch from the file PCSX2 is configured to use.

// Locates rom0:PS2LOGO in a raw BIOS image (ROMDIR filesystem) and returns
// the gunzipped cex.bin program, or nullopt if the image is not a PS2 BIOS.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> extract_ps2_logo_program(std::span<const std::uint8_t> bios);

// Renders the logo chime from a cex.bin program as a 48 kHz 16-bit stereo
// RIFF/WAVE file held in memory (ready for SDL_mixer's LoadWAV_RW).
[[nodiscard]] std::optional<std::vector<std::uint8_t>> render_ps2_logo_sound_wav(std::span<const std::uint8_t> logo_program);

// BIOS image PCSX2 boots with: the [Filenames] BIOS of inis/PCSX2.ini inside
// its [Folders] Bios directory, else the first readable PS2 BIOS found there.
// OPENXMB_PS2_BIOS (a file or folder) takes precedence.
[[nodiscard]] std::optional<std::filesystem::path> find_ps2_bios(std::span<const std::filesystem::path> pcsx2_data_directories);

// find_ps2_bios + extract + render, cached per BIOS path for the session.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> load_ps2_logo_sound_wav(std::span<const std::filesystem::path> pcsx2_data_directories);

} // namespace openxmb::xmb
