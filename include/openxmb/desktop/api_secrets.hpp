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

#include "openxmb/integrations/desktop.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace openxmb::desktop {

inline std::filesystem::path api_secrets_path() {
  return openxmb::integrations::user_data_directory() / "secrets.json";
}

inline bool is_valid_env_var_name(std::string_view name) noexcept {
  if (name.empty() || name.size() > 128) return false;
  const auto first = static_cast<unsigned char>(name.front());
  if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') || first == '_')) return false;
  return std::ranges::all_of(name, [](unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

// Heuristic to detect when a user pastes an actual API token (e.g. a 32-char
// hex SteamGridDB or Steam Web API key) into an environment variable field.
inline bool looks_like_api_key(std::string_view text) noexcept {
  if (text.size() < 24 || text.size() > 128) return false;
  if (text.find('_') != std::string_view::npos) return false;
  bool has_digit = false;
  bool has_alpha = false;
  for (unsigned char c : text) {
    if (c >= '0' && c <= '9') has_digit = true;
    else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) has_alpha = true;
    else if (c != '-' && c != '.') return false;
  }
  return has_digit && has_alpha;
}

inline std::string load_api_secret(std::string_view slot) {
  std::error_code ec;
  const auto path = api_secrets_path();
  if (!std::filesystem::is_regular_file(path, ec) || ec) return {};
  try {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    const auto data = nlohmann::json::parse(in, nullptr, false);
    if (!data.is_object()) return {};
    const std::string key(slot);
    if (data.contains(key) && data[key].is_string()) return data[key].get<std::string>();
  } catch (...) {}
  return {};
}

inline bool save_api_secret(std::string_view slot, std::string_view value) {
  try {
    const auto path = api_secrets_path();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) return false;
    nlohmann::json data = nlohmann::json::object();
    if (std::filesystem::is_regular_file(path, ec) && !ec) {
      std::ifstream in(path, std::ios::binary);
      if (in) {
        auto parsed = nlohmann::json::parse(in, nullptr, false);
        if (parsed.is_object()) data = std::move(parsed);
      }
    }
    const std::string key(slot);
    if (value.empty()) data.erase(key);
    else data[key] = std::string(value);
    const auto tmp = path.parent_path() / "secrets.json.tmp";
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      if (!out) return false;
      const auto serialized = data.dump(2);
      out.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
      if (!out) return false;
    }
#ifndef _WIN32
    ::chmod(tmp.c_str(), 0600);
#endif
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
      std::filesystem::remove(path, ec);
      ec.clear();
      std::filesystem::rename(tmp, path, ec);
      if (ec) return false;
    }
    return true;
  } catch (...) {
    return false;
  }
}

// Resolves an API key from the configured environment variable first, falling
// back to the local user-only secrets store.
inline std::string resolve_api_key(std::string_view slot, std::string_view env_var_name) {
  if (is_valid_env_var_name(env_var_name)) {
    const std::string var(env_var_name);
    if (const char* env_val = std::getenv(var.c_str()); env_val && *env_val) {
      return std::string(env_val);
    }
  }
  return load_api_secret(slot);
}

} // namespace openxmb::desktop
