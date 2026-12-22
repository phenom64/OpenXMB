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
#include "openxmb/xmb/boot_pack.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <optional>
#include <sstream>

namespace openxmb::xmb {
namespace fs = std::filesystem;

namespace {

[[nodiscard]] std::string lower_ascii(std::string_view s) {
  std::string out(s);
  for(char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

[[nodiscard]] bool iequals(std::string_view a, std::string_view b) {
  return lower_ascii(a) == lower_ascii(b);
}

[[nodiscard]] std::optional<std::string> read_small_file(const fs::path& path) {
  std::error_code ec;
  if(!fs::is_regular_file(path, ec) || ec) return std::nullopt;
  const auto sz = fs::file_size(path, ec);
  if(ec || sz == 0 || sz > 256u * 1024u) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if(!in) return std::nullopt;
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// Lightweight JSON string-field extractor for simple flat manifest.json files
// (avoids pulling nlohmann_json into the backend-neutral shell core library).
[[nodiscard]] std::optional<std::string> json_string_field(std::string_view json, std::string_view key) {
  const std::string needle = "\"" + std::string(key) + "\"";
  std::size_t pos = 0;
  while((pos = json.find(needle, pos)) != std::string_view::npos) {
    pos += needle.size();
    while(pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if(pos >= json.size() || json[pos] != ':') continue;
    ++pos;
    while(pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if(pos >= json.size() || json[pos] != '"') continue;
    ++pos;
    std::string value;
    while(pos < json.size()) {
      const char ch = json[pos++];
      if(ch == '"') return value;
      if(ch == '\\' && pos < json.size()) {
        const char esc = json[pos++];
        switch(esc) {
          case '"': case '\\': case '/': value.push_back(esc); break;
          case 'n': value.push_back('\n'); break;
          case 't': value.push_back('\t'); break;
          default: value.push_back(esc); break;
        }
      } else {
        value.push_back(ch);
      }
    }
  }
  return std::nullopt;
}

[[nodiscard]] std::optional<fs::path> resolve_contained_file(const fs::path& dir, std::string_view rel) {
  if(rel.empty()) return std::nullopt;
  fs::path rel_path = fs::path(std::u8string(rel.begin(), rel.end()));
  if(rel_path.is_absolute()) return std::nullopt;
  std::error_code ec;
  const auto canonical_root = fs::weakly_canonical(dir, ec);
  if(ec) return std::nullopt;
  const auto candidate = fs::weakly_canonical(canonical_root / rel_path, ec);
  if(ec || !fs::is_regular_file(candidate, ec) || ec) return std::nullopt;
  const auto relative = candidate.lexically_relative(canonical_root);
  if(relative.empty() || relative.is_absolute() || *relative.begin() == "..") return std::nullopt;
  return candidate;
}

[[nodiscard]] BootStyle parse_style(std::string_view raw) {
  const auto low = lower_ascii(raw);
  if(low == "prototype_090" || low == "prototype 0.90" || low == "0.90" || low == "0.89" || low == "prototype") {
    return BootStyle::prototype_090;
  }
  return BootStyle::standard;
}

[[nodiscard]] std::optional<BootPack> load_pack_directory(BootPackKind kind, const fs::path& dir) {
  std::error_code ec;
  if(!fs::is_directory(dir, ec) || ec) return std::nullopt;
  BootPack pack;
  pack.id = dir.filename().string();
  pack.label = pack.id;
  pack.directory = dir;
  pack.builtin = false;

  if(const auto manifest = read_small_file(dir / "manifest.json")) {
    if(const auto name = json_string_field(*manifest, "name"); name && !name->empty()) pack.label = *name;
    if(const auto style = json_string_field(*manifest, "style"); style && !style->empty()) pack.style = parse_style(*style);
    if(const auto id_text = json_string_field(*manifest, "identity_text"); id_text && !id_text->empty()) pack.identity_text = *id_text;
    if(const auto wm = json_string_field(*manifest, "wordmark"); wm && !wm->empty()) pack.wordmark = *wm;
    if(const auto audio = json_string_field(*manifest, "audio")) {
      if(const auto resolved = resolve_contained_file(dir, *audio)) pack.audio_path = *resolved;
    }
    if(const auto logo = json_string_field(*manifest, "logo")) {
      if(const auto resolved = resolve_contained_file(dir, *logo)) pack.logo_path = *resolved;
    }
  }

  // Drop-in audio convention so users can swap coldboots/gameboots without editing JSON.
  if(pack.audio_path.empty()) {
    const std::array<const char*, 6> audio_names = kind == BootPackKind::coldboot
        ? std::array<const char*, 6>{"coldboot.ogg", "coldboot.wav", "sound.ogg", "sound.wav", "startup.ogg", "startup.wav"}
        : std::array<const char*, 6>{"gameboot.ogg", "gameboot.wav", "sound.ogg", "sound.wav", "cue.ogg", "cue.wav"};
    for(const char* name : audio_names) {
      if(const auto resolved = resolve_contained_file(dir, name)) {
        pack.audio_path = *resolved;
        break;
      }
    }
  }

  // Drop-in logo convention; only gameboots can read a PS3 custom_render_plugin.rco.
  if(pack.logo_path.empty()) {
    for(const std::string_view name : {"logo.svg", "logo.png", "logo.webp", "logo.jpg", "logo.jpeg", "custom_render_plugin.rco"}) {
      if(kind == BootPackKind::coldboot && name.ends_with(".rco")) continue;
      if(const auto resolved = resolve_contained_file(dir, name)) {
        pack.logo_path = *resolved;
        break;
      }
    }
  }

  const bool has_manifest = fs::is_regular_file(dir / "manifest.json", ec) && !ec;
  if(!has_manifest && pack.audio_path.empty() && pack.logo_path.empty()) return std::nullopt;
  return pack;
}

} // namespace

std::vector<BootPack> discover_boot_packs(
    BootPackKind kind, const std::vector<fs::path>& roots) {
  std::vector<BootPack> packs;
  packs.push_back(BootPack{
      .id = "standard",
      .label = "Standard",
      .style = BootStyle::standard,
      .builtin = true,
  });
  packs.push_back(BootPack{
      .id = "prototype_090",
      .label = "Prototype 0.90",
      .style = BootStyle::prototype_090,
      .builtin = true,
  });

  const char* sub = kind == BootPackKind::coldboot ? "coldboot" : "gameboot";
  for(const auto& root : roots) {
    if(root.empty()) continue;
    const auto base = root / "boot" / sub;
    std::error_code ec;
    if(!fs::is_directory(base, ec) || ec) continue;
    std::vector<fs::path> entries;
    for(const auto& entry : fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
      if(!ec && entry.is_directory(ec)) entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    for(const auto& dir : entries) {
      auto loaded = load_pack_directory(kind, dir);
      if(!loaded) continue;
      // User roots listed later can override earlier custom packs of the same id.
      const auto existing = std::find_if(packs.begin(), packs.end(), [&](const BootPack& p) {
        return !p.builtin && iequals(p.id, loaded->id);
      });
      if(existing != packs.end()) *existing = std::move(*loaded);
      else packs.push_back(std::move(*loaded));
    }
  }
  return packs;
}

BootPack resolve_boot_pack(
    BootPackKind kind, std::string_view selection,
    const std::vector<fs::path>& roots) {
  const auto packs = discover_boot_packs(kind, roots);
  if(!selection.empty()) {
    for(const auto& pack : packs) {
      if(iequals(pack.id, selection) || iequals(pack.label, selection)) return pack;
    }
    if(parse_style(selection) == BootStyle::prototype_090 && packs.size() > 1) {
      return packs[1];
    }
  }
  return packs.front();
}

std::vector<std::string> boot_pack_labels(
    BootPackKind kind, const std::vector<fs::path>& roots) {
  std::vector<std::string> labels;
  for(const auto& pack : discover_boot_packs(kind, roots)) {
    labels.push_back(pack.label);
  }
  return labels;
}

void apply_boot_branding(BootPack& pack, BootPackKind kind,
                         std::span<const BootBranding> sources) {
  for(const auto& source : sources) {
    std::error_code ec;
    const bool has_logo = !source.logo.empty() && fs::is_regular_file(source.logo, ec) && !ec;
    if(!has_logo && source.text.empty()) continue;
    pack.logo_path = has_logo ? source.logo : fs::path{};
    if(!source.text.empty())
      (kind == BootPackKind::coldboot ? pack.identity_text : pack.wordmark) = source.text;
    pack.branded = true;
    return;
  }
}

} // namespace openxmb::xmb
