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
#include <string>
#include <vector>

namespace openxmb::desktop {

enum class MemoryCardKind {
  ps1,
  ps2,
};

struct MemoryCardSave {
  std::string id;
  std::string title;
  std::string subtitle;
  std::uint32_t size_bytes{};
  std::uint32_t blocks{};
  std::uint32_t file_count{};
  std::string modified;
  std::filesystem::path icon_path; // Cached rendered 3D PS2 (.ico) or 2D PS1 save icon PNG
  int first_block{-1};        // PS1: 1..15
  std::uint32_t dir_index{};  // PS2: root directory entry index
};

struct MemoryCardInfo {
  std::filesystem::path path;
  std::string name;
  std::string display_name;   // PS3-style pretty name (e.g. "Internal Memory Card (PS2)")
  MemoryCardKind kind{MemoryCardKind::ps2};
  bool formatted{false};
  std::uint64_t total_bytes{};
  std::uint64_t free_bytes{};
  int free_blocks{};          // PS1: 0..15
  int assigned_slot{0};       // 0 = unassigned, 1 = Slot 1, 2 = Slot 2
  std::vector<MemoryCardSave> saves;
};

struct MemoryCardDirectoryOptions {
  std::filesystem::path pcsx2_executable;
  std::filesystem::path duckstation_executable;
  std::vector<std::filesystem::path> extra_directories;
  bool include_defaults{true};
};

// Discover PS1 (.mcd/.mcr/.srm) and PS2 (.ps2) memory cards across PCSX2,
// DuckStation, and OpenXMB's user memory-card directory.
std::vector<MemoryCardInfo> discover_memory_cards(const MemoryCardDirectoryOptions& options = {});

// Inspect a single memory card image file (.mcd/.mcr/.srm or .ps2).
MemoryCardInfo inspect_memory_card(const std::filesystem::path& path);

// Default destination directory for creating a new PS1 or PS2 memory card.
std::filesystem::path default_memory_card_directory(
    MemoryCardKind kind, const MemoryCardDirectoryOptions& options = {});

// Create a brand-new spec-compliant formatted PS1 (128 KiB) or PS2 (8 MiB + ECC)
// memory card image inside `directory` (or the default emulator memcards dir).
std::filesystem::path create_memory_card(
    MemoryCardKind kind, const std::string& name,
    const std::filesystem::path& directory = {},
    const MemoryCardDirectoryOptions& options = {});

// Format an existing memory card image in-place (wipes all saves on that card).
void format_memory_card(const std::filesystem::path& path, MemoryCardKind kind);

// Rename or delete a memory card image file.
std::filesystem::path rename_memory_card(const std::filesystem::path& path,
                                         const std::string& new_name);
void delete_memory_card(const std::filesystem::path& path);

// Delete a save entry (identified by `save_id`) from a PS1 or PS2 memory card.
void delete_memory_card_save(const std::filesystem::path& card_path,
                             const std::string& save_id);

// Copy a save entry (identified by `save_id`) from `source_card` to `dest_card`.
// Both cards must be formatted and of the same MemoryCardKind.
void copy_memory_card_save(const std::filesystem::path& source_card,
                           const std::string& save_id,
                           const std::filesystem::path& dest_card);

// Assign a memory card to emulator Slot 1, Slot 2, or Unassigned (slot = 0)
// in PCSX2.ini (PS2) or DuckStation settings.ini (PS1).
void assign_memory_card_slot(const std::filesystem::path& card_path,
                             MemoryCardKind kind, int slot,
                             const MemoryCardDirectoryOptions& options = {});

} // namespace openxmb::desktop
