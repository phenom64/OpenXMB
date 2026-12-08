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
#include "openxmb/desktop/updater.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <nlohmann/json.hpp>
#ifdef OPENXMB_HAVE_ZSTD
#include <zstd.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef OPENXMB_VERSION_STRING
#define OPENXMB_VERSION_STRING "0.4.1-beta.4.1"
#endif

namespace openxmb::desktop::updater {
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr std::size_t kMaxMetadataBytes = 4u * 1024u * 1024u;
constexpr std::size_t kMaxPackageBytes = 256u * 1024u * 1024u;

std::string lower_ascii(std::string_view text) {
  std::string out(text);
  for(char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

bool is_all_digits(std::string_view s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
}

bool is_safe_relative_path(std::string_view rel) {
  if(rel.empty() || rel.front() == '/' || rel.front() == '\\' || rel.find('\0') != std::string_view::npos) return false;
  if(rel.size() >= 2 && rel[1] == ':') return false;
  fs::path p(rel);
  if(p.is_absolute()) return false;
  for(const auto& part : p) {
    if(part == "..") return false;
  }
  return true;
}

bool safe_https_url(std::string_view url) {
  return url.starts_with("https://") && url.size() <= 4096 &&
         url.find('\r') == std::string_view::npos && url.find('\n') == std::string_view::npos;
}

// Compact FIPS 180-4 SHA-256 for verifying `.sha256` release sidecars when a
// release does not yet include a signed SHA-512 update manifest.
class Sha256 {
  std::array<std::uint32_t, 8> h_{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  std::array<std::uint8_t, 64> block_{};
  std::size_t used_{};
  std::uint64_t bits_{};
  static std::uint32_t rotr(std::uint32_t x, unsigned n) { return (x >> n) | (x << (32u - n)); }
  void compress(const std::uint8_t* p) {
    static constexpr std::uint32_t k[64]{
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    std::uint32_t w[64]{};
    for(unsigned i = 0; i < 16; ++i)
      w[i] = (std::uint32_t(p[i * 4]) << 24) | (std::uint32_t(p[i * 4 + 1]) << 16) |
             (std::uint32_t(p[i * 4 + 2]) << 8) | std::uint32_t(p[i * 4 + 3]);
    for(unsigned i = 16; i < 64; ++i) {
      const auto s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const auto s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    auto s = h_;
    for(unsigned i = 0; i < 64; ++i) {
      const auto s1 = rotr(s[4], 6) ^ rotr(s[4], 11) ^ rotr(s[4], 25);
      const auto ch = (s[4] & s[5]) ^ (~s[4] & s[6]);
      const auto t1 = s[7] + s1 + ch + k[i] + w[i];
      const auto s0 = rotr(s[0], 2) ^ rotr(s[0], 13) ^ rotr(s[0], 22);
      const auto maj = (s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]);
      const auto t2 = s0 + maj;
      s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + t1;
      s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = t1 + t2;
    }
    for(unsigned i = 0; i < 8; ++i) h_[i] += s[i];
  }
public:
  void update(const void* data, std::size_t len) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    bits_ += static_cast<std::uint64_t>(len) * 8u;
    while(len > 0) {
      const std::size_t take = std::min(len, block_.size() - used_);
      std::memcpy(block_.data() + used_, bytes, take);
      used_ += take; bytes += take; len -= take;
      if(used_ == 64) { compress(block_.data()); used_ = 0; }
    }
  }
  std::string hex() {
    const std::uint8_t one = 0x80u, zero = 0x00u;
    const std::uint64_t total_bits = bits_;
    update(&one, 1);
    while(used_ != 56) update(&zero, 1);
    std::array<std::uint8_t, 8> len_be{};
    for(unsigned i = 0; i < 8; ++i) len_be[7 - i] = static_cast<std::uint8_t>(total_bits >> (8u * i));
    update(len_be.data(), len_be.size());
    std::array<std::uint8_t, 32> out{};
    for(unsigned i = 0; i < 8; ++i) {
      out[i * 4 + 0] = static_cast<std::uint8_t>(h_[i] >> 24);
      out[i * 4 + 1] = static_cast<std::uint8_t>(h_[i] >> 16);
      out[i * 4 + 2] = static_cast<std::uint8_t>(h_[i] >> 8);
      out[i * 4 + 3] = static_cast<std::uint8_t>(h_[i]);
    }
    return signature::to_hex(out.data(), out.size());
  }
};

std::string sha256_bytes(std::string_view data) {
  Sha256 h;
  h.update(data.data(), data.size());
  return h.hex();
}

std::string sha512_bytes(std::string_view data) {
  const auto d = signature::sha512(data);
  return signature::to_hex(d.data(), d.size());
}

struct AssetEntry {
  std::string name;
  std::string url;
  std::uint64_t size{};
};

std::vector<AssetEntry> parse_release_assets(const json& rel) {
  std::vector<AssetEntry> out;
  if(!rel.contains("assets") || !rel["assets"].is_array()) return out;
  for(const auto& a : rel["assets"]) {
    if(!a.is_object()) continue;
    const std::string name = a.value("name", "");
    const std::string url = a.value("browser_download_url", "");
    const std::uint64_t size = a.value("size", std::uint64_t{0});
    if(!name.empty() && safe_https_url(url)) out.push_back({name, url, size});
  }
  return out;
}

std::optional<AssetEntry> find_asset_exact(const std::vector<AssetEntry>& assets, std::string_view name) {
  for(const auto& a : assets)
    if(a.name == name) return a;
  return std::nullopt;
}

std::optional<AssetEntry> pick_platform_package(const std::vector<AssetEntry>& assets, std::string_view platform) {
  const std::string plat = lower_ascii(platform);
  auto matches_ext = [&](const std::string& lower_name) -> int {
    if(lower_name.ends_with(".sha256") || lower_name.ends_with(".minisig") || lower_name.ends_with(".json")) return 0;
    if(plat == "windows-x86_64") {
      if(lower_name.find("windows") != std::string::npos && lower_name.ends_with(".zip")) return 3;
      if(lower_name.find("win") != std::string::npos && lower_name.ends_with(".zip")) return 2;
    } else if(plat == "linux-x86_64") {
      if(lower_name.find("linux") != std::string::npos && lower_name.ends_with(".tar.gz")) return 3;
      if(lower_name.ends_with(".deb") && (lower_name.find("amd64") != std::string::npos || lower_name.find("x86_64") != std::string::npos)) return 2;
    } else if(plat == "macos-arm64") {
      if(lower_name.find("arm64") != std::string::npos && (lower_name.ends_with(".tar.gz") || lower_name.ends_with(".zip"))) return 3;
      if(lower_name.find("arm64") != std::string::npos && lower_name.ends_with(".dmg")) return 2;
    } else if(plat == "macos-x86_64") {
      if((lower_name.find("x86_64") != std::string::npos || lower_name.find("intel") != std::string::npos) &&
         (lower_name.ends_with(".tar.gz") || lower_name.ends_with(".zip"))) return 3;
      if((lower_name.find("x86_64") != std::string::npos || lower_name.find("intel") != std::string::npos) && lower_name.ends_with(".dmg")) return 2;
    }
    return 0;
  };
  int best_score = 0;
  std::optional<AssetEntry> best;
  for(const auto& a : assets) {
    const int s = matches_ext(lower_ascii(a.name));
    if(s > best_score) { best_score = s; best = a; }
  }
  return best;
}

std::string parse_sha256_sidecar(std::string_view body) {
  std::string token;
  for(char c : body) {
    if(std::isxdigit(static_cast<unsigned char>(c))) token.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    else if(!token.empty()) break;
  }
  return token.size() == 64 ? token : std::string{};
}

HttpRequest github_api_request(std::string url) {
  HttpRequest req;
  req.url = std::move(url);
  req.headers = {"Accept: application/vnd.github+json", "X-GitHub-Api-Version: 2022-11-28"};
  req.max_bytes = kMaxMetadataBytes;
  req.timeout_seconds = 20;
  req.max_redirects = 3;
  return req;
}

bool extract_archive_bytes(std::string_view archive_bytes, const fs::path& dest, std::string& error) {
  std::error_code ec;
  fs::create_directories(dest, ec);
  if(ec) { error = "Cannot create staging directory."; return false; }

  struct archive* a = archive_read_new();
  if(!a) { error = "Could not initialize archive reader."; return false; }
  archive_read_support_format_all(a);
  archive_read_support_filter_all(a);
  if(archive_read_open_memory(a, archive_bytes.data(), archive_bytes.size()) != ARCHIVE_OK) {
    error = "Downloaded archive could not be opened.";
    archive_read_free(a);
    return false;
  }

  std::vector<fs::path> created_top;
  struct archive_entry* entry = nullptr;
  std::vector<char> buf(64 * 1024);
  bool ok = true;
  while(true) {
    const int r = archive_read_next_header(a, &entry);
    if(r == ARCHIVE_EOF) break;
    if(r != ARCHIVE_OK) { error = "Archive header is corrupted."; ok = false; break; }
    const char* raw_path = archive_entry_pathname(entry);
    if(!raw_path || !*raw_path) continue;
    std::string rel(raw_path);
    std::replace(rel.begin(), rel.end(), '\\', '/');
    while(!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
    if(rel.empty()) continue;
    if(!is_safe_relative_path(rel)) { error = "Archive contains an unsafe path."; ok = false; break; }

    const fs::path target = dest / fs::u8path(rel);
    const auto ftype = archive_entry_filetype(entry);
    if(ftype == AE_IFDIR) {
      fs::create_directories(target, ec);
      if(ec) { error = "Could not create directory while extracting update."; ok = false; break; }
    } else if(ftype == AE_IFREG) {
      fs::create_directories(target.parent_path(), ec);
      std::ofstream out(target, std::ios::binary | std::ios::trunc);
      if(!out) { error = "Could not write extracted update file."; ok = false; break; }
      while(true) {
        const la_ssize_t n = archive_read_data(a, buf.data(), buf.size());
        if(n < 0) { error = "Error reading compressed update data."; ok = false; break; }
        if(n == 0) break;
        out.write(buf.data(), n);
        if(!out) { error = "Disk write failed while extracting update."; ok = false; break; }
      }
      if(!ok) break;
#ifndef _WIN32
      const auto perm = archive_entry_perm(entry);
      if((perm & 0111) != 0) {
        fs::permissions(target, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                        fs::perm_options::add, ec);
      }
#endif
    }
  }
  archive_read_free(a);
  if(!ok) return false;

  // Unwrap a single top-level wrapper folder (standard GitHub portable archives).
  std::vector<fs::directory_entry> top;
  for(const auto& e : fs::directory_iterator(dest, ec)) top.push_back(e);
  if(top.size() == 1 && top[0].is_directory()) {
    const fs::path wrapper = top[0].path();
    const fs::path tmp_wrap = dest.parent_path() / (dest.filename().string() + "_unwrap");
    fs::remove_all(tmp_wrap, ec);
    fs::rename(wrapper, tmp_wrap, ec);
    if(!ec) {
      for(const auto& e : fs::directory_iterator(tmp_wrap, ec)) {
        fs::rename(e.path(), dest / e.path().filename(), ec);
      }
      fs::remove_all(tmp_wrap, ec);
    }
  }
  return true;
}

bool read_file_bytes(const fs::path& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if(!in) return false;
  in.seekg(0, std::ios::end);
  const auto sz = in.tellg();
  if(sz < 0 || static_cast<std::uint64_t>(sz) > kMaxPackageBytes) return false;
  in.seekg(0, std::ios::beg);
  out.resize(static_cast<std::size_t>(sz));
  if(sz > 0) in.read(out.data(), sz);
  return !in.bad();
}

bool write_swap_helper(const fs::path& script_path, const fs::path& install_root,
                       const fs::path& staged_dir, const fs::path& exe_path) {
  std::error_code ec;
  fs::create_directories(script_path.parent_path(), ec);
#ifdef _WIN32
  std::ofstream out(script_path, std::ios::binary | std::ios::trunc);
  if(!out) return false;
  // Wait for running XMS.bin.exe to exit, swap files safely with rollback backup, relaunch.
  out << "@echo off\r\n"
      << "setlocal enabledelayedexpansion\r\n"
      << "set \"PID=%~1\"\r\n"
      << "set \"INSTALL=" << install_root.string() << "\"\r\n"
      << "set \"STAGED=" << staged_dir.string() << "\"\r\n"
      << "set \"BACKUP=" << (install_root / ".update-backup").string() << "\"\r\n"
      << "set \"EXE=" << exe_path.string() << "\"\r\n"
      << ":waitloop\r\n"
      << "if not \"%PID%\"==\"\" (\r\n"
      << "  tasklist /FI \"PID eq %PID%\" 2>NUL | find /I \"%PID%\" >NUL\r\n"
      << "  if not errorlevel 1 (timeout /t 1 /nobreak >NUL & goto waitloop)\r\n"
      << ")\r\n"
      << "if exist \"%BACKUP%\" rmdir /S /Q \"%BACKUP%\" >NUL 2>&1\r\n"
      << "mkdir \"%BACKUP%\" >NUL 2>&1\r\n"
      << "robocopy \"%INSTALL%\" \"%BACKUP%\" /E /XD \".update-backup\" \".update-staging\" /NFL /NDL /NJH /NJS >NUL\r\n"
      << "echo pending>\"%INSTALL%\\.update-pending\"\r\n"
      << "robocopy \"%STAGED%\" \"%INSTALL%\" /E /NFL /NDL /NJH /NJS >NUL\r\n"
      << "if errorlevel 8 (\r\n"
      << "  robocopy \"%BACKUP%\" \"%INSTALL%\" /E /NFL /NDL /NJH /NJS >NUL\r\n"
      << "  exit /b 1\r\n"
      << ")\r\n"
      << "rmdir /S /Q \"%STAGED%\" >NUL 2>&1\r\n"
      << "start \"\" \"%EXE%\"\r\n";
  return static_cast<bool>(out);
#else
  std::ofstream out(script_path, std::ios::binary | std::ios::trunc);
  if(!out) return false;
  out << "#!/usr/bin/env sh\n"
      << "PID=\"$1\"\n"
      << "INSTALL='" << install_root.string() << "'\n"
      << "STAGED='" << staged_dir.string() << "'\n"
      << "BACKUP=\"$INSTALL/.update-backup\"\n"
      << "EXE='" << exe_path.string() << "'\n"
      << "if [ -n \"$PID\" ]; then\n"
      << "  while kill -0 \"$PID\" 2>/dev/null; do sleep 0.25; done\n"
      << "fi\n"
      << "rm -rf \"$BACKUP\" && mkdir -p \"$BACKUP\"\n"
      << "for f in \"$INSTALL\"/*; do\n"
      << "  base=$(basename \"$f\")\n"
      << "  [ \"$base\" = \".update-backup\" ] || [ \"$base\" = \".update-staging\" ] && continue\n"
      << "  cp -a \"$f\" \"$BACKUP/\" 2>/dev/null || true\n"
      << "done\n"
      << "printf 'pending\\n' > \"$INSTALL/.update-pending\"\n"
      << "if cp -a \"$STAGED\"/. \"$INSTALL\"/; then\n"
      << "  rm -rf \"$STAGED\"\n"
      << "  \"$EXE\" &\n"
      << "else\n"
      << "  cp -a \"$BACKUP\"/. \"$INSTALL\"/ 2>/dev/null || true\n"
      << "  exit 1\n"
      << "fi\n";
  out.close();
  fs::permissions(script_path, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write, ec);
  return true;
#endif
}

} // namespace

UpdateChannel parse_update_channel(std::string_view value) noexcept {
  const auto l = lower_ascii(value);
  if(l == "prerelease" || l == "beta" || l == "pre-release") return UpdateChannel::prerelease;
  return UpdateChannel::default_channel;
}

std::string_view update_channel_label(UpdateChannel channel) noexcept {
  return channel == UpdateChannel::prerelease ? "Prerelease" : "Default";
}

std::optional<SemVer> parse_semver(std::string_view text) {
  while(!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
  while(!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
  if(!text.empty() && (text.front() == 'v' || text.front() == 'V')) text.remove_prefix(1);
  if(const auto plus = text.find('+'); plus != std::string_view::npos) text = text.substr(0, plus);
  if(text.empty()) return std::nullopt;

  std::string_view core = text;
  std::string_view pre;
  if(const auto dash = text.find('-'); dash != std::string_view::npos) {
    core = text.substr(0, dash);
    pre = text.substr(dash + 1);
  }

  std::array<std::uint32_t, 3> nums{};
  std::size_t part = 0;
  std::size_t pos = 0;
  while(pos <= core.size() && part < 3) {
    const auto dot = core.find('.', pos);
    const auto tok = dot == std::string_view::npos ? core.substr(pos) : core.substr(pos, dot - pos);
    if(!is_all_digits(tok)) return std::nullopt;
    std::uint32_t v = 0;
    const auto res = std::from_chars(tok.data(), tok.data() + tok.size(), v);
    if(res.ec != std::errc{} || res.ptr != tok.data() + tok.size()) return std::nullopt;
    nums[part++] = v;
    if(dot == std::string_view::npos) break;
    pos = dot + 1;
  }
  if(part < 2) return std::nullopt;

  SemVer out;
  out.major = nums[0];
  out.minor = nums[1];
  out.patch = nums[2];
  out.valid = true;

  if(!pre.empty()) {
    std::size_t p = 0;
    while(p <= pre.size()) {
      const auto dot = pre.find('.', p);
      const auto tok = dot == std::string_view::npos ? pre.substr(p) : pre.substr(p, dot - p);
      if(tok.empty()) return std::nullopt;
      out.prerelease.emplace_back(tok);
      if(dot == std::string_view::npos) break;
      p = dot + 1;
    }
  }
  return out;
}

int compare_semver(const SemVer& a, const SemVer& b) noexcept {
  if(a.major != b.major) return a.major < b.major ? -1 : 1;
  if(a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if(a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  // Release version > prerelease version (SemVer 2.0.0 §11.3)
  if(a.prerelease.empty() && b.prerelease.empty()) return 0;
  if(a.prerelease.empty()) return 1;
  if(b.prerelease.empty()) return -1;
  const std::size_t n = std::min(a.prerelease.size(), b.prerelease.size());
  for(std::size_t i = 0; i < n; ++i) {
    const auto& x = a.prerelease[i];
    const auto& y = b.prerelease[i];
    if(x == y) continue;
    const bool xnum = is_all_digits(x), ynum = is_all_digits(y);
    if(xnum && ynum) {
      std::uint64_t xv = 0, yv = 0;
      std::from_chars(x.data(), x.data() + x.size(), xv);
      std::from_chars(y.data(), y.data() + y.size(), yv);
      if(xv != yv) return xv < yv ? -1 : 1;
    } else if(xnum != ynum) {
      return xnum ? -1 : 1; // numeric identifiers have lower precedence than non-numeric
    } else {
      return x < y ? -1 : 1;
    }
  }
  if(a.prerelease.size() != b.prerelease.size())
    return a.prerelease.size() < b.prerelease.size() ? -1 : 1;
  return 0;
}

std::string_view error_code_string(UpdateErrorCode code) noexcept {
  switch(code) {
    case UpdateErrorCode::none: return "00000000";
    case UpdateErrorCode::network_unreachable: return "80710092";
    case UpdateErrorCode::download_failed: return "8002F14E";
    case UpdateErrorCode::verification_failed: return "8002F169";
    case UpdateErrorCode::extract_failed: return "8002F157";
    case UpdateErrorCode::install_permission: return "8002F1F9";
    case UpdateErrorCode::cancelled: return "8002F156";
    case UpdateErrorCode::unsupported_platform: return "8002F147";
  }
  return "8002F14E";
}

std::string current_update_platform() {
#if defined(_WIN32)
  return "windows-x86_64";
#elif defined(__APPLE__)
#if defined(__aarch64__) || defined(__arm64__)
  return "macos-arm64";
#else
  return "macos-x86_64";
#endif
#else
  return "linux-x86_64";
#endif
}

std::string current_installed_version() { return OPENXMB_VERSION_STRING; }

std::string format_byte_size(std::uint64_t bytes) {
  std::ostringstream oss;
  oss << std::fixed;
  if(bytes >= 1024ull * 1024ull * 1024ull) {
    oss << std::setprecision(2) << (static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0)) << " GB";
  } else if(bytes >= 1024ull * 1024ull) {
    oss << std::setprecision(1) << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << " MB";
  } else if(bytes >= 1024ull) {
    oss << std::setprecision(0) << (static_cast<double>(bytes) / 1024.0) << " KB";
  } else {
    oss << bytes << " B";
  }
  return oss.str();
}

UpdateCheckResult check_for_system_update(const UpdateCheckOptions& options, HttpTransport transport) {
  UpdateCheckResult result;
  if(!transport) transport = http_get;
  const std::string cur_ver_str = options.current_version.empty() ? current_installed_version() : options.current_version;
  const auto cur_ver = parse_semver(cur_ver_str);
  const std::string platform = options.platform.empty() ? current_update_platform() : options.platform;
  const std::string repo = options.repository.empty() ? "phenom64/OpenXMB" : options.repository;

  const auto fail = [&](UpdateErrorCode code, std::string msg) {
    result.ok = false;
    result.error_code = code;
    result.error = std::move(msg);
    return result;
  };

  json chosen_release;
  bool found_release = false;

  if(options.channel == UpdateChannel::default_channel) {
    const auto latest = transport(github_api_request("https://api.github.com/repos/" + repo + "/releases/latest"));
    if(latest.success && latest.status == 200) {
      const auto parsed = json::parse(latest.body, nullptr, false);
      if(parsed.is_object() && !parsed.value("draft", false)) {
        chosen_release = parsed;
        found_release = true;
      }
    } else if(latest.status == 0) {
      return fail(UpdateErrorCode::network_unreachable, "A connection to the update server could not be established.");
    }
    // Status 404 means no non-prerelease release exists yet; fall through to
    // the prerelease list so Default and Prerelease both track betas until
    // the first stable release ships.
  }

  if(!found_release) {
    const auto list = transport(github_api_request("https://api.github.com/repos/" + repo + "/releases?per_page=15"));
    if(list.status == 0 && !list.success) {
      return fail(UpdateErrorCode::network_unreachable, "A connection to the update server could not be established.");
    }
    if(!list.success || list.status != 200) {
      return fail(UpdateErrorCode::download_failed, "Unable to retrieve release information from GitHub.");
    }
    const auto arr = json::parse(list.body, nullptr, false);
    if(!arr.is_array()) {
      return fail(UpdateErrorCode::download_failed, "The update server returned malformed release metadata.");
    }
    std::optional<SemVer> best_ver;
    for(const auto& item : arr) {
      if(!item.is_object() || item.value("draft", false)) continue;
      const auto tag = item.value("tag_name", std::string{});
      const auto parsed_v = parse_semver(tag);
      if(!parsed_v) continue;
      if(!best_ver || *parsed_v > *best_ver) {
        best_ver = parsed_v;
        chosen_release = item;
        found_release = true;
      }
    }
  }

  if(!found_release) {
    result.ok = true;
    result.update_available = false;
    return result;
  }

  const std::string tag = chosen_release.value("tag_name", std::string{});
  const auto remote_ver = parse_semver(tag);
  if(!remote_ver) {
    return fail(UpdateErrorCode::download_failed, "The latest release version could not be parsed.");
  }

  UpdateReleaseInfo info;
  info.tag = tag;
  info.version = (!tag.empty() && (tag.front() == 'v' || tag.front() == 'V')) ? tag.substr(1) : tag;
  info.name = chosen_release.value("name", info.version);
  info.notes = chosen_release.value("body", std::string{});
  info.released_at = chosen_release.value("published_at", std::string{});
  info.prerelease = chosen_release.value("prerelease", false);

  const bool newer = !cur_ver || (*remote_ver > *cur_ver);
  if(!newer) {
    result.ok = true;
    result.update_available = false;
    result.release = std::move(info);
    return result;
  }

  const auto assets = parse_release_assets(chosen_release);

  // 1. Check for a signed OpenXMB update manifest (`openxmb-update-<platform>.json` + `.minisig`).
  const std::string manifest_name = "openxmb-update-" + platform + ".json";
  const auto manifest_asset = find_asset_exact(assets, manifest_name);
  const auto sig_asset = find_asset_exact(assets, manifest_name + ".minisig");

  if(manifest_asset) {
    HttpRequest mreq;
    mreq.url = manifest_asset->url;
    mreq.max_bytes = kMaxMetadataBytes;
    mreq.timeout_seconds = 20;
    mreq.max_redirects = 5;
    const auto mresp = transport(mreq);
    if(!mresp.success) {
      return fail(UpdateErrorCode::download_failed, "Failed to download the update manifest.");
    }

    if(options.public_key) {
      if(!sig_asset) {
        return fail(UpdateErrorCode::verification_failed, "The update manifest signature is missing.");
      }
      HttpRequest sreq;
      sreq.url = sig_asset->url;
      sreq.max_bytes = 64u * 1024u;
      sreq.timeout_seconds = 15;
      sreq.max_redirects = 5;
      const auto sresp = transport(sreq);
      if(!sresp.success) {
        return fail(UpdateErrorCode::verification_failed, "Could not download the update signature.");
      }
      const auto verified = signature::minisign_verify(*options.public_key, mresp.body, sresp.body);
      if(!verified.valid) {
        return fail(UpdateErrorCode::verification_failed, "The update manifest signature failed verification.");
      }
      info.manifest_verified = true;
    } else if(options.require_signature) {
      return fail(UpdateErrorCode::verification_failed, "No trusted update signing key is configured.");
    }

    const auto manifest = json::parse(mresp.body, nullptr, false);
    if(!manifest.is_object() || manifest.value("format", 0) != 1) {
      return fail(UpdateErrorCode::verification_failed, "The update manifest format is invalid.");
    }
    if(const auto mnotes = manifest.value("notes", std::string{}); !mnotes.empty()) info.notes = mnotes;
    if(manifest.contains("full") && manifest["full"].is_object()) {
      const auto& full = manifest["full"];
      info.full_url = full.value("url", std::string{});
      info.full_size = full.value("size", std::uint64_t{0});
      info.full_sha512 = lower_ascii(full.value("sha512", std::string{}));
      info.full_asset_name = fs::path(info.full_url).filename().string();
    }

    // Prefer a direct zstd delta patch matching our installed version.
#ifdef OPENXMB_HAVE_ZSTD
    if(manifest.contains("deltas") && manifest["deltas"].is_array()) {
      for(const auto& d : manifest["deltas"]) {
        if(!d.is_object()) continue;
        const std::string from = d.value("from", std::string{});
        const auto from_v = parse_semver(from);
        if(!from_v || !cur_ver || *from_v != *cur_ver) continue;
        UpdateDelta delta;
        delta.from_version = from;
        delta.url = d.value("url", std::string{});
        delta.size = d.value("size", std::uint64_t{0});
        delta.sha512 = lower_ascii(d.value("sha512", std::string{}));
        if(!safe_https_url(delta.url) || delta.sha512.size() != 128) continue;
        if(d.contains("files") && d["files"].is_array()) {
          for(const auto& f : d["files"]) {
            if(!f.is_object()) continue;
            UpdateDeltaFile df;
            df.path = f.value("path", std::string{});
            df.size = f.value("size", std::uint64_t{0});
            df.sha512 = lower_ascii(f.value("sha512", std::string{}));
            df.from_sha512 = lower_ascii(f.value("from_sha512", std::string{}));
            if(is_safe_relative_path(df.path) && df.sha512.size() == 128) delta.files.push_back(std::move(df));
          }
        }
        if(d.contains("removed") && d["removed"].is_array()) {
          for(const auto& rm : d["removed"]) {
            if(rm.is_string() && is_safe_relative_path(rm.get<std::string>()))
              delta.removed.push_back(rm.get<std::string>());
          }
        }
        info.using_delta = true;
        info.download_url = delta.url;
        info.asset_name = fs::path(delta.url).filename().string();
        info.download_size = delta.size;
        info.expected_sha512 = delta.sha512;
        info.delta = std::move(delta);
        break;
      }
    }
#endif
    if(!info.using_delta && safe_https_url(info.full_url)) {
      info.download_url = info.full_url;
      info.asset_name = info.full_asset_name;
      info.download_size = info.full_size;
      info.expected_sha512 = info.full_sha512;
    }
  } else if(options.require_signature) {
    return fail(UpdateErrorCode::verification_failed, "This release does not provide a signed update manifest.");
  }

  // 2. Fallback to standard GitHub platform package asset (works with existing releases).
  if(info.download_url.empty()) {
    const auto pkg = pick_platform_package(assets, platform);
    if(!pkg) {
      return fail(UpdateErrorCode::unsupported_platform, "No update package was found for this system (" + platform + ").");
    }
    info.download_url = pkg->url;
    info.asset_name = pkg->name;
    info.download_size = pkg->size;
    info.full_url = pkg->url;
    info.full_asset_name = pkg->name;
    info.full_size = pkg->size;
    // Fetch optional .sha256 sidecar published alongside every CI artifact.
    if(const auto sha_asset = find_asset_exact(assets, pkg->name + ".sha256")) {
      HttpRequest hreq;
      hreq.url = sha_asset->url;
      hreq.max_bytes = 16u * 1024u;
      hreq.timeout_seconds = 15;
      hreq.max_redirects = 5;
      if(const auto hresp = transport(hreq); hresp.success) {
        info.expected_sha256 = parse_sha256_sidecar(hresp.body);
        info.full_sha256 = info.expected_sha256;
      }
    }
  }

  result.ok = true;
  result.update_available = true;
  result.release = std::move(info);
  return result;
}

bool apply_zstd_payload(std::string_view compressed, const fs::path& old_file,
                        const fs::path& out_file, std::string& error) {
#ifndef OPENXMB_HAVE_ZSTD
  (void)compressed; (void)old_file; (void)out_file;
  error = "Zstandard delta patching is not enabled in this build.";
  return false;
#else
  std::string dict_bytes;
  if(!old_file.empty()) {
    if(!read_file_bytes(old_file, dict_bytes)) {
      error = "Could not read installed source file for delta patching.";
      return false;
    }
  }

  ZSTD_DCtx* dctx = ZSTD_createDCtx();
  if(!dctx) { error = "Could not allocate zstd decompression context."; return false; }

  const auto cleanup = [&]() { ZSTD_freeDCtx(dctx); };
  // Allow window sizes matching `zstd --long=27` used in scripts/ci/update_manifest.py.
  ZSTD_DCtx_setParameter(dctx, ZSTD_d_windowLogMax, 28);
  if(!old_file.empty()) {
    const std::size_t rc = ZSTD_DCtx_refPrefix(dctx, dict_bytes.data(), dict_bytes.size());
    if(ZSTD_isError(rc)) {
      error = std::string("Failed to attach delta reference file: ") + ZSTD_getErrorName(rc);
      cleanup();
      return false;
    }
  }

  std::error_code ec;
  fs::create_directories(out_file.parent_path(), ec);
  std::ofstream out(out_file, std::ios::binary | std::ios::trunc);
  if(!out) { error = "Could not open output file for delta patch."; cleanup(); return false; }

  ZSTD_inBuffer input{compressed.data(), compressed.size(), 0};
  std::vector<char> chunk(ZSTD_DStreamOutSize());
  while(input.pos < input.size) {
    ZSTD_outBuffer output{chunk.data(), chunk.size(), 0};
    const std::size_t ret = ZSTD_decompressStream(dctx, &output, &input);
    if(ZSTD_isError(ret)) {
      error = std::string("Delta decompression failed: ") + ZSTD_getErrorName(ret);
      cleanup();
      return false;
    }
    if(output.pos > 0) {
      out.write(chunk.data(), static_cast<std::streamsize>(output.pos));
      if(!out) { error = "Disk write failed while applying delta patch."; cleanup(); return false; }
    }
  }
  cleanup();
  return true;
#endif
}

UpdateStageResult download_and_stage_update(
    const UpdateReleaseInfo& release,
    const fs::path& install_root,
    const fs::path& work_root,
    HttpTransport transport,
    UpdateProgressCallback progress) {
  UpdateStageResult res;
  if(!transport) transport = http_get;

  auto report = [&](std::string stage, std::uint64_t done, std::uint64_t total, double frac) -> bool {
    if(!progress) return true;
    return progress(UpdateProgress{std::move(stage), done, total, frac});
  };
  auto fail = [&](UpdateErrorCode code, std::string msg) {
    res.ok = false;
    res.error_code = code;
    res.error = std::move(msg);
    return res;
  };

  std::error_code ec;
  const fs::path staging = work_root / "staging";
  fs::remove_all(staging, ec);
  fs::create_directories(staging, ec);
  if(ec) return fail(UpdateErrorCode::install_permission, "Cannot prepare update staging directory.");

  auto download_payload = [&](const std::string& url, std::uint64_t expected_size, std::string& out_body) -> UpdateErrorCode {
    if(!safe_https_url(url)) return UpdateErrorCode::download_failed;
    bool cancelled = false;
    HttpRequest req;
    req.url = url;
    req.max_bytes = kMaxPackageBytes;
    req.timeout_seconds = 120;
    req.max_redirects = 5;
    req.progress = [&](std::uint64_t done, std::uint64_t total) {
      const std::uint64_t denom = total > 0 ? total : expected_size;
      const double frac = denom > 0 ? std::clamp(static_cast<double>(done) / static_cast<double>(denom), 0.0, 1.0) : -1.0;
      if(!report("Downloading...", done, denom, frac)) { cancelled = true; return false; }
      return true;
    };
    const auto resp = transport(req);
    if(cancelled) return UpdateErrorCode::cancelled;
    if(!resp.success) return resp.status == 0 ? UpdateErrorCode::network_unreachable : UpdateErrorCode::download_failed;
    out_body = resp.body;
    return UpdateErrorCode::none;
  };

  // Attempt 1: Efficient zstd delta patch when available.
  bool delta_succeeded = false;
  if(release.using_delta && release.delta.has_value()) {
    const auto& delta = *release.delta;
    if(!report("Downloading delta update...", 0, delta.size, 0.0)) {
      return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
    }
    std::string tar_bytes;
    const auto dl_err = download_payload(delta.url, delta.size, tar_bytes);
    if(dl_err == UpdateErrorCode::cancelled) return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
    if(dl_err == UpdateErrorCode::none) {
      if(!report("Verifying update data...", delta.size, delta.size, 1.0)) {
        return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
      }
      if(sha512_bytes(tar_bytes) != delta.sha512) {
        return fail(UpdateErrorCode::verification_failed, "The downloaded delta patch failed integrity verification.");
      }

      // Extract delta tar into temp directory, then apply each .zst / .zstpatch entry.
      const fs::path delta_tmp = work_root / "delta-tmp";
      fs::remove_all(delta_tmp, ec);
      std::string ex_err;
      if(extract_archive_bytes(tar_bytes, delta_tmp, ex_err)) {
        bool all_files_ok = true;
        if(!report("Preparing to install...", 0, delta.files.size(), 0.0)) {
          fs::remove_all(delta_tmp, ec);
          return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
        }
        // Copy unchanged installed files into staging first (skipping removed files and update dirs).
        if(fs::is_directory(install_root, ec)) {
          for(const auto& entry : fs::recursive_directory_iterator(install_root, fs::directory_options::skip_permission_denied, ec)) {
            if(!entry.is_regular_file()) continue;
            const auto rel = fs::relative(entry.path(), install_root, ec).generic_string();
            if(ec || rel.starts_with(".update-")) continue;
            if(std::find(delta.removed.begin(), delta.removed.end(), rel) != delta.removed.end()) continue;
            const fs::path dst = staging / fs::u8path(rel);
            fs::create_directories(dst.parent_path(), ec);
            fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
          }
        }
        std::size_t idx = 0;
        for(const auto& df : delta.files) {
          ++idx;
          const double frac = static_cast<double>(idx) / static_cast<double>(std::max<std::size_t>(1, delta.files.size()));
          if(!report("Installing... Do not turn off the system.", idx, delta.files.size(), frac)) {
            fs::remove_all(delta_tmp, ec);
            return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
          }
          const fs::path zst_patch = delta_tmp / fs::u8path(df.path + ".zstpatch");
          const fs::path zst_full = delta_tmp / fs::u8path(df.path + ".zst");
          const fs::path dst = staging / fs::u8path(df.path);
          std::string payload, zerr;
          if(fs::is_regular_file(zst_patch, ec)) {
            const fs::path src = install_root / fs::u8path(df.path);
            const auto cur_hash = signature::sha512_file(src);
            if(!df.from_sha512.empty() && (!cur_hash || *cur_hash != df.from_sha512)) {
              all_files_ok = false; break;
            }
            if(!read_file_bytes(zst_patch, payload) || !apply_zstd_payload(payload, src, dst, zerr)) {
              all_files_ok = false; break;
            }
          } else if(fs::is_regular_file(zst_full, ec)) {
            if(!read_file_bytes(zst_full, payload) || !apply_zstd_payload(payload, {}, dst, zerr)) {
              all_files_ok = false; break;
            }
          } else {
            all_files_ok = false; break;
          }
          const auto out_hash = signature::sha512_file(dst);
          if(!out_hash || *out_hash != df.sha512) {
            all_files_ok = false; break;
          }
        }
        fs::remove_all(delta_tmp, ec);
        if(all_files_ok) {
          delta_succeeded = true;
          res.used_delta = true;
        }
      }
    }
    // If delta could not apply cleanly (e.g. modified local file), clear staging
    // and fall through automatically to the full package archive!
    if(!delta_succeeded) {
      fs::remove_all(staging, ec);
      fs::create_directories(staging, ec);
    }
  }

  // Attempt 2: Full package archive fallback.
  if(!delta_succeeded) {
    const std::string url = !release.full_url.empty() ? release.full_url : release.download_url;
    const std::uint64_t expected_size = release.full_size > 0 ? release.full_size : release.download_size;
    const std::string asset_name = !release.full_asset_name.empty() ? release.full_asset_name : release.asset_name;
    if(!report("Downloading...", 0, expected_size, 0.0)) {
      return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
    }
    std::string pkg_bytes;
    const auto dl_err = download_payload(url, expected_size, pkg_bytes);
    if(dl_err != UpdateErrorCode::none) {
      return fail(dl_err, dl_err == UpdateErrorCode::cancelled ? "The update was cancelled." : "An error occurred during the download operation.");
    }

    if(!report("Verifying update data...", expected_size, expected_size, 1.0)) {
      return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
    }
    const std::string want512 = !release.full_sha512.empty() ? release.full_sha512 : (!release.using_delta ? release.expected_sha512 : std::string{});
    const std::string want256 = !release.full_sha256.empty() ? release.full_sha256 : release.expected_sha256;
    if(!want512.empty() && sha512_bytes(pkg_bytes) != want512) {
      return fail(UpdateErrorCode::verification_failed, "The downloaded update data is corrupted.");
    }
    if(!want256.empty() && sha256_bytes(pkg_bytes) != want256) {
      return fail(UpdateErrorCode::verification_failed, "The downloaded update data is corrupted.");
    }

    // Debian / macOS DMG packages cannot be unpacked directly over a running install.
    const auto lname = lower_ascii(asset_name);
    if(lname.ends_with(".deb") || lname.ends_with(".dmg")) {
      const fs::path pkg_path = work_root / fs::u8path(asset_name);
      std::ofstream out(pkg_path, std::ios::binary | std::ios::trunc);
      if(!out) return fail(UpdateErrorCode::install_permission, "Could not save the downloaded installer package.");
      out.write(pkg_bytes.data(), static_cast<std::streamsize>(pkg_bytes.size()));
      if(!out) return fail(UpdateErrorCode::install_permission, "Disk write failed while saving the installer package.");
      res.ok = true;
      res.requires_manual_package_install = true;
      res.downloaded_package = pkg_path;
      return res;
    }

    if(!report("Installing... Do not turn off the system.", 0, 100, -1.0)) {
      return fail(UpdateErrorCode::cancelled, "The update was cancelled.");
    }
    std::string ex_err;
    if(!extract_archive_bytes(pkg_bytes, staging, ex_err)) {
      return fail(UpdateErrorCode::extract_failed, ex_err);
    }
  }

  // Write the platform swap script beside staging so restart can replace files atomically.
#ifdef _WIN32
  const fs::path helper = work_root / "apply_update.cmd";
  const fs::path exe_target = install_root / "XMS.bin.exe";
#else
  const fs::path helper = work_root / "apply_update.sh";
  const fs::path exe_target = install_root / "XMS.bin";
#endif
  if(!write_swap_helper(helper, install_root, staging, exe_target)) {
    return fail(UpdateErrorCode::install_permission, "Could not prepare the update installer script.");
  }

  res.ok = true;
  res.staged_directory = staging;
  res.swap_helper_script = helper;
  return res;
}

bool launch_staged_update_and_restart(const UpdateStageResult& staged, const fs::path& exe_path, std::string& error) {
  if(!staged.ok || staged.swap_helper_script.empty()) {
    error = "No staged update is ready to apply.";
    return false;
  }
  (void)exe_path;
#ifdef _WIN32
  const DWORD pid = GetCurrentProcessId();
  std::wstring cmd = L"cmd.exe /C \"\"" + staged.swap_helper_script.wstring() + L"\" " + std::to_wstring(pid) + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
  mutable_cmd.push_back(L'\0');
  if(!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                     CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
    error = "Could not start the update installer process.";
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
#else
  const pid_t self = getpid();
  const pid_t child = fork();
  if(child < 0) { error = "Could not start the update installer process."; return false; }
  if(child == 0) {
    setsid();
    const std::string pid_str = std::to_string(self);
    execl("/bin/sh", "sh", staged.swap_helper_script.c_str(), pid_str.c_str(), static_cast<char*>(nullptr));
    _exit(1);
  }
  return true;
#endif
}

void finalize_post_update_cleanup(const fs::path& install_root) {
  if(install_root.empty()) return;
  std::error_code ec;
  const fs::path pending = install_root / ".update-pending";
  if(fs::exists(pending, ec)) {
    fs::remove(pending, ec);
    fs::remove_all(install_root / ".update-backup", ec);
    fs::remove_all(install_root / ".update-staging", ec);
  }
}

} // namespace openxmb::desktop::updater
