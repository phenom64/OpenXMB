#include "openxmb/desktop/discs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <exception>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>

#include "openxmb/integrations/disc.hpp"
#include <zlib.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#include <sys/param.h>
#endif

namespace openxmb::desktop {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t max_metadata_bytes = 1024 * 1024;
constexpr std::size_t max_media_bytes = 32 * 1024 * 1024;
constexpr std::uint32_t sector_bytes = 2048;

std::string upper(std::string value) {
  std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return value;
}
std::string lower(std::string value) {
  std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}
std::string utf8(const fs::path& path) { const auto value = path.u8string(); return {value.begin(), value.end()}; }
fs::path from_utf8(const std::string& value) { return fs::path(std::u8string(value.begin(), value.end())); }
std::string trim(std::string value) {
  const auto first = value.find_first_not_of(" \t\r\n\0");
  if (first == std::string::npos) return {};
  const auto last = value.find_last_not_of(" \t\r\n\0");
  return value.substr(first, last - first + 1);
}
std::string identifier(std::string value) {
  for (auto& c : value) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '-';
  return value.substr(0, 96);
}

// Something a disc's files can be read from: a mounted folder or an ISO9660 image.
class Source {
public:
  virtual ~Source() = default;
  [[nodiscard]] virtual std::optional<std::vector<unsigned char>> read(std::initializer_list<std::string_view> parts, std::size_t limit) = 0;
  [[nodiscard]] virtual std::string label() { return {}; }
};

class FolderSource final : public Source {
  fs::path root_;
public:
  explicit FolderSource(fs::path root) : root_(std::move(root)) {}
  std::optional<std::vector<unsigned char>> read(std::initializer_list<std::string_view> parts, std::size_t limit) override {
    const auto path = find(parts);
    if (path.empty()) return std::nullopt;
    std::error_code error;
    if (!fs::is_regular_file(path, error)) return std::nullopt;
    const auto size = fs::file_size(path, error);
    if (error || size > limit) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (input.gcount() != static_cast<std::streamsize>(bytes.size())) return std::nullopt;
    return bytes;
  }
  [[nodiscard]] fs::path find(std::initializer_list<std::string_view> parts) const {
    auto current = root_;
    for (const auto part : parts) {
      const auto wanted = upper(std::string{part});
      fs::path next;
      std::error_code error;
      for (fs::directory_iterator it(current, error), end; !error && it != end; it.increment(error)) {
        if (upper(utf8(it->path().filename())) == wanted) { next = it->path(); break; }
      }
      if (next.empty()) return {};
      current = std::move(next);
    }
    return current;
  }
};

class IsoSource final : public Source {
  std::ifstream input_;
  std::uint64_t size_{};
  std::uint32_t stride_{sector_bytes}, offset_{};
  std::uint32_t root_lba_{}, root_size_{};
  std::string label_;
  bool read_sector(std::uint32_t lba, unsigned char* out) {
    const auto at = static_cast<std::uint64_t>(lba) * stride_ + offset_;
    if (at + sector_bytes > size_) return false;
    input_.clear();
    input_.seekg(static_cast<std::streamoff>(at));
    input_.read(reinterpret_cast<char*>(out), sector_bytes);
    return input_.gcount() == static_cast<std::streamsize>(sector_bytes);
  }
  static std::uint32_t u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
  }
  std::optional<std::vector<unsigned char>> extent(std::uint32_t lba, std::uint64_t bytes, std::size_t limit) {
    if (bytes > limit) return std::nullopt;
    std::vector<unsigned char> data(static_cast<std::size_t>(bytes));
    std::array<unsigned char, sector_bytes> sector{};
    for (std::uint64_t done = 0; done < bytes; done += sector_bytes) {
      if (!read_sector(lba + static_cast<std::uint32_t>(done / sector_bytes), sector.data())) return std::nullopt;
      std::memcpy(data.data() + done, sector.data(), static_cast<std::size_t>(std::min<std::uint64_t>(sector_bytes, bytes - done)));
    }
    return data;
  }
  struct Entry { std::uint32_t lba{}, size{}; bool directory{}; };
  std::optional<Entry> child(const Entry& directory, std::string_view name) {
    const auto records = extent(directory.lba, directory.size, 4 * 1024 * 1024);
    if (!records) return std::nullopt;
    const auto& d = *records;
    const auto wanted = upper(std::string{name});
    std::size_t at = 0;
    while (at < d.size()) {
      const auto length = d[at];
      if (length == 0) { at = (at / sector_bytes + 1) * sector_bytes; continue; }
      if (length < 34 || at + length > d.size()) break;
      const auto name_length = d[at + 32];
      if (33u + name_length > length) break;
      const bool dot = name_length == 1 && d[at + 33] <= 1;
      if (!dot) {
        std::string entry(reinterpret_cast<const char*>(&d[at + 33]), name_length);
        if (const auto version = entry.find(';'); version != std::string::npos) entry.resize(version);
        if (!entry.empty() && entry.back() == '.') entry.pop_back();
        if (upper(entry) == wanted) return Entry{u32(&d[at + 2]), u32(&d[at + 10]), (d[at + 25] & 2) != 0};
      }
      at += length;
    }
    return std::nullopt;
  }
public:
  explicit IsoSource(const fs::path& image) {
    std::error_code error;
    size_ = fs::file_size(image, error);
    if (error || size_ < 17ull * sector_bytes) return;
    input_.open(image, std::ios::binary);
    if (!input_) return;
    // Cooked ISO, then raw MODE1 and MODE2/XA sectors (sync + header [+ subheader]).
    for (const auto& [stride, offset] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{{2048, 0}, {2352, 16}, {2352, 24}}) {
      stride_ = stride; offset_ = offset;
      std::array<unsigned char, sector_bytes> pvd{};
      if (!read_sector(16, pvd.data())) continue;
      if (pvd[0] != 1 || std::memcmp(&pvd[1], "CD001", 5) != 0) continue;
      root_lba_ = u32(&pvd[156 + 2]); root_size_ = u32(&pvd[156 + 10]);
      label_ = trim(std::string(reinterpret_cast<const char*>(&pvd[40]), 32));
      return;
    }
    root_size_ = 0;
  }
  [[nodiscard]] bool valid() const { return root_size_ != 0; }
  std::string label() override { return label_; }
  std::optional<std::vector<unsigned char>> read(std::initializer_list<std::string_view> parts, std::size_t limit) override {
    if (!valid()) return std::nullopt;
    Entry current{root_lba_, root_size_, true};
    for (const auto part : parts) {
      if (!current.directory) return std::nullopt;
      const auto next = child(current, part);
      if (!next) return std::nullopt;
      current = *next;
    }
    if (current.directory) return std::nullopt;
    return extent(current.lba, current.size, limit);
  }
};

// Compressed ISO (.cso / CISO v1): decompresses 2048-byte ISO9660 blocks on
// demand via raw deflate (zlib wbits=-15) and reuses the ISO9660 parser.
class CsoSource final : public Source {
  std::ifstream input_;
  std::uint64_t file_size_{};
  std::uint64_t total_bytes_{};
  std::uint32_t block_size_{};
  std::uint8_t index_shift_{};
  std::vector<std::uint32_t> index_;
  std::uint32_t root_lba_{}, root_size_{};
  std::string label_;

  static std::uint32_t u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
  }
  static std::uint64_t u64(const unsigned char* p) {
    return static_cast<std::uint64_t>(u32(p)) | (static_cast<std::uint64_t>(u32(p + 4)) << 32);
  }

  bool read_sector(std::uint32_t lba, unsigned char* out) {
    if (block_size_ != sector_bytes || static_cast<std::size_t>(lba) + 1 >= index_.size()) return false;
    const std::uint32_t entry = index_[lba];
    const std::uint32_t next = index_[lba + 1];
    const bool uncompressed = (entry & 0x80000000U) != 0U;
    const std::uint64_t offset = static_cast<std::uint64_t>(entry & 0x7FFFFFFFU) << index_shift_;
    const std::uint64_t next_off = static_cast<std::uint64_t>(next & 0x7FFFFFFFU) << index_shift_;
    if (offset >= file_size_) return false;
    const std::uint64_t read_len = next_off > offset ? (next_off - offset) : (file_size_ - offset);
    if (read_len == 0 || read_len > 65536 || offset + read_len > file_size_) return false;
    input_.clear();
    input_.seekg(static_cast<std::streamoff>(offset));
    if (uncompressed) {
      if (read_len < sector_bytes) return false;
      input_.read(reinterpret_cast<char*>(out), sector_bytes);
      return input_.gcount() == static_cast<std::streamsize>(sector_bytes);
    }
    std::vector<unsigned char> comp(static_cast<std::size_t>(read_len));
    input_.read(reinterpret_cast<char*>(comp.data()), static_cast<std::streamsize>(comp.size()));
    if (input_.gcount() != static_cast<std::streamsize>(comp.size())) return false;
    z_stream zs{};
    zs.next_in = comp.data();
    zs.avail_in = static_cast<uInt>(comp.size());
    zs.next_out = out;
    zs.avail_out = sector_bytes;
    if (inflateInit2(&zs, -15) != Z_OK) return false;
    const int rc = inflate(&zs, Z_FINISH);
    const bool ok = (rc == Z_STREAM_END || rc == Z_OK) && zs.total_out == sector_bytes;
    inflateEnd(&zs);
    return ok;
  }

  std::optional<std::vector<unsigned char>> extent(std::uint32_t lba, std::uint64_t bytes, std::size_t limit) {
    if (bytes > limit) return std::nullopt;
    std::vector<unsigned char> data(static_cast<std::size_t>(bytes));
    std::array<unsigned char, sector_bytes> sector{};
    for (std::uint64_t done = 0; done < bytes; done += sector_bytes) {
      if (!read_sector(lba + static_cast<std::uint32_t>(done / sector_bytes), sector.data())) return std::nullopt;
      std::memcpy(data.data() + done, sector.data(), static_cast<std::size_t>(std::min<std::uint64_t>(sector_bytes, bytes - done)));
    }
    return data;
  }

  struct Entry { std::uint32_t lba{}, size{}; bool directory{}; };
  std::optional<Entry> child(const Entry& directory, std::string_view name) {
    const auto records = extent(directory.lba, directory.size, 4 * 1024 * 1024);
    if (!records) return std::nullopt;
    const auto& d = *records;
    const auto wanted = upper(std::string{name});
    std::size_t at = 0;
    while (at < d.size()) {
      const auto length = d[at];
      if (length == 0) { at = (at / sector_bytes + 1) * sector_bytes; continue; }
      if (length < 34 || at + length > d.size()) break;
      const auto name_length = d[at + 32];
      if (33u + name_length > length) break;
      const bool dot = name_length == 1 && d[at + 33] <= 1;
      if (!dot) {
        std::string entry(reinterpret_cast<const char*>(&d[at + 33]), name_length);
        if (const auto version = entry.find(';'); version != std::string::npos) entry.resize(version);
        if (!entry.empty() && entry.back() == '.') entry.pop_back();
        if (upper(entry) == wanted) return Entry{u32(&d[at + 2]), u32(&d[at + 10]), (d[at + 25] & 2) != 0};
      }
      at += length;
    }
    return std::nullopt;
  }

public:
  explicit CsoSource(const fs::path& image) {
    std::error_code error;
    file_size_ = fs::file_size(image, error);
    if (error || file_size_ < 24) return;
    input_.open(image, std::ios::binary);
    if (!input_) return;
    std::array<unsigned char, 24> hdr{};
    input_.read(reinterpret_cast<char*>(hdr.data()), 24);
    if (input_.gcount() != 24 || std::memcmp(hdr.data(), "CISO", 4) != 0) return;
    total_bytes_ = u64(&hdr[8]);
    block_size_ = u32(&hdr[16]);
    index_shift_ = hdr[21];
    if (block_size_ != sector_bytes || total_bytes_ < 17ull * sector_bytes) return;
    const std::uint64_t total_blocks = (total_bytes_ + block_size_ - 1) / block_size_;
    if (total_blocks > 2000000ull || 24 + (total_blocks + 1) * 4 > file_size_) return;
    index_.resize(static_cast<std::size_t>(total_blocks + 1));
    input_.read(reinterpret_cast<char*>(index_.data()), static_cast<std::streamsize>(index_.size() * 4));
    if (input_.gcount() != static_cast<std::streamsize>(index_.size() * 4)) { index_.clear(); return; }
    std::array<unsigned char, sector_bytes> pvd{};
    if (!read_sector(16, pvd.data())) return;
    if (pvd[0] != 1 || std::memcmp(&pvd[1], "CD001", 5) != 0) return;
    root_lba_ = u32(&pvd[156 + 2]);
    root_size_ = u32(&pvd[156 + 10]);
    label_ = trim(std::string(reinterpret_cast<const char*>(&pvd[40]), 32));
  }
  [[nodiscard]] bool valid() const { return root_size_ != 0; }
  std::string label() override { return label_; }
  std::optional<std::vector<unsigned char>> read(std::initializer_list<std::string_view> parts, std::size_t limit) override {
    if (!valid()) return std::nullopt;
    Entry current{root_lba_, root_size_, true};
    for (const auto part : parts) {
      if (!current.directory) return std::nullopt;
      const auto next = child(current, part);
      if (!next) return std::nullopt;
      current = *next;
    }
    if (current.directory) return std::nullopt;
    return extent(current.lba, current.size, limit);
  }
};

// PlayStation PBP container (.pbp / EBOOT.PBP): extracts embedded PARAM.SFO
// and XMB media directly, disambiguating PS1 POPS ("ME") from PSP EBOOTs.
class PbpSource final : public Source {
  std::ifstream input_;
  std::uint64_t file_size_{};
  std::array<std::uint32_t, 9> offsets_{};
  bool valid_{};

  static std::uint32_t u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
  }

  std::optional<std::vector<unsigned char>> read_slot(std::size_t slot, std::size_t limit) {
    if (!valid_ || slot >= 8) return std::nullopt;
    const std::uint32_t begin = offsets_[slot];
    const std::uint32_t end = offsets_[slot + 1];
    if (end <= begin || end > file_size_) return std::nullopt;
    const std::size_t len = static_cast<std::size_t>(end - begin);
    if (len > limit) return std::nullopt;
    std::vector<unsigned char> buf(len);
    input_.clear();
    input_.seekg(static_cast<std::streamoff>(begin));
    input_.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(len));
    if (input_.gcount() != static_cast<std::streamsize>(len)) return std::nullopt;
    return buf;
  }

public:
  explicit PbpSource(const fs::path& image) {
    std::error_code error;
    file_size_ = fs::file_size(image, error);
    if (error || file_size_ < 40) return;
    input_.open(image, std::ios::binary);
    if (!input_) return;
    std::array<unsigned char, 40> hdr{};
    input_.read(reinterpret_cast<char*>(hdr.data()), 40);
    if (input_.gcount() != 40 || hdr[0] != 0x00 || hdr[1] != 'P' || hdr[2] != 'B' || hdr[3] != 'P') return;
    for (std::size_t i = 0; i < 8; ++i) offsets_[i] = u32(&hdr[8 + i * 4]);
    offsets_[8] = static_cast<std::uint32_t>(std::min<std::uint64_t>(file_size_, 0xFFFFFFFFULL));
    for (std::size_t i = 0; i < 8; ++i) {
      if (offsets_[i] > offsets_[i + 1]) return;
    }
    valid_ = true;
  }
  [[nodiscard]] bool valid() const { return valid_; }
  std::optional<std::vector<unsigned char>> read(std::initializer_list<std::string_view> parts, std::size_t limit) override {
    if (!valid_ || parts.size() == 0) return std::nullopt;
    const std::string leaf = upper(std::string{*(parts.end() - 1)});
    if (leaf == "PARAM.SFO") return read_slot(0, limit);
    if (leaf == "ICON0.PNG") return read_slot(1, limit);
    if (leaf == "ICON1.PMF") return read_slot(2, limit);
    if (leaf == "PIC0.PNG") return read_slot(3, limit);
    if (leaf == "PIC1.PNG") return read_slot(4, limit);
    if (leaf == "SND0.AT3") return read_slot(5, limit);
    return std::nullopt;
  }
  [[nodiscard]] bool has_ps1_psar() {
    if (!valid_) return false;
    const auto begin = offsets_[7];
    const auto end = offsets_[8];
    if (end <= begin + 8) return false;
    std::array<char, 8> sig{};
    input_.clear();
    input_.seekg(static_cast<std::streamoff>(begin));
    input_.read(sig.data(), 8);
    return std::memcmp(sig.data(), "PSISOIMG", 8) == 0 || std::memcmp(sig.data(), "PSTITLEI", 8) == 0;
  }
};

std::string text_of(const std::vector<unsigned char>& bytes) { return {bytes.begin(), bytes.end()}; }

// "SLUS_200.62" -> "SLUS-20062"; anything else keeps its upper-case file name.
std::string serial_from_boot(std::string value) {
  value = trim(std::move(value));
  if (const auto semicolon = value.find(';'); semicolon != std::string::npos) value.resize(semicolon);
  if (const auto slash = value.find_last_of("\\/:"); slash != std::string::npos) value.erase(0, slash + 1);
  value = upper(trim(std::move(value)));
  if (value.size() == 11 && value[4] == '_' && value[8] == '.' &&
      std::ranges::all_of(value.substr(0, 4), [](unsigned char c) { return std::isalpha(c) != 0; }) &&
      std::ranges::all_of(value.substr(5, 3), [](unsigned char c) { return std::isdigit(c) != 0; }) &&
      std::ranges::all_of(value.substr(9, 2), [](unsigned char c) { return std::isdigit(c) != 0; }))
    return value.substr(0, 4) + "-" + value.substr(5, 3) + value.substr(9, 2);
  return value;
}

std::optional<DiscIdentity> identify(Source& source, const std::string& label_hint, const std::string& fallback_title) {
  const auto title_for = [&](std::string preferred) {
    if (!trim(preferred).empty()) return trim(std::move(preferred));
    return fallback_title.empty() ? label_hint : fallback_title;
  };
  const auto sfo = [&](std::string_view directory) -> std::optional<std::map<std::string, std::string>> {
    if (const auto bytes = source.read({directory, "PARAM.SFO"}, max_metadata_bytes)) {
      try { return parse_param_sfo(*bytes); } catch (const std::exception&) {}
    }
    return std::nullopt;
  };
  const auto field = [](const std::map<std::string, std::string>& values, const char* key) {
    const auto found = values.find(key);
    return found == values.end() ? std::string{} : found->second;
  };
  DiscIdentity identity;
  identity.label = label_hint;
  if (const auto values = sfo("PS3_GAME")) {
    // Only bootable disc/HDD game categories identify a PS3 game disc.
    const auto category = field(*values, "CATEGORY");
    if ((category == "DG" || category == "HG") && !field(*values, "TITLE_ID").empty()) {
      identity.system = DiscSystem::ps3;
      identity.title = title_for(field(*values, "TITLE"));
      identity.title_id = upper(field(*values, "TITLE_ID"));
      return identity;
    }
  }
  if (const auto values = sfo("PSP_GAME")) {
    const auto category = upper(field(*values, "CATEGORY"));
    // Disambiguate PS1 POPS EBOOTs ("ME") so PS1 always stays on DuckStation!
    if (category == "ME") {
      identity.system = DiscSystem::ps1;
      identity.title = title_for(field(*values, "TITLE"));
      identity.title_id = upper(field(*values, "DISC_ID"));
      return identity;
    }
    identity.system = DiscSystem::psp;
    identity.title = title_for(field(*values, "TITLE"));
    identity.title_id = upper(field(*values, "DISC_ID"));
    return identity;
  }
  if (const auto bytes = source.read({"SYSTEM.CNF"}, 64 * 1024)) {
    std::istringstream lines(text_of(*bytes));
    std::string line;
    while (std::getline(lines, line)) {
      const auto equals = line.find('=');
      if (equals == std::string::npos) continue;
      const auto key = upper(trim(line.substr(0, equals)));
      if (key != "BOOT2" && key != "BOOT") continue;
      identity.system = key == "BOOT2" ? DiscSystem::ps2 : DiscSystem::ps1;
      identity.title_id = serial_from_boot(line.substr(equals + 1));
      identity.title = title_for({});
      if (identity.title.empty()) identity.title = identity.title_id;
      return identity;
    }
  }
  return std::nullopt;
}

fs::path first_cue_track(const fs::path& cue) {
  std::error_code error;
  if (!fs::is_regular_file(cue, error) || fs::file_size(cue, error) > 1024 * 1024) return {};
  std::ifstream input(cue);
  std::string line;
  while (std::getline(input, line)) {
    const auto start = line.find_first_not_of(" \t\xef\xbb\xbf");
    if (start == std::string::npos || upper(line.substr(start, 4)) != "FILE") continue;
    const auto open = line.find('"', start);
    const auto close = open == std::string::npos ? std::string::npos : line.find('"', open + 1);
    if (close == std::string::npos) return {};
    const auto track = line.substr(open + 1, close - open - 1);
    if (track.empty() || track.find('\0') != std::string::npos) return {};
    const auto path = from_utf8(track);
    return path.is_absolute() ? path : cue.parent_path() / path;
  }
  return {};
}

std::string system_platform(DiscSystem system) {
  switch (system) {
  case DiscSystem::ps1: return "PlayStation (DuckStation)";
  case DiscSystem::ps2: return "PlayStation 2 (PCSX2)";
  case DiscSystem::ps3: return "PlayStation 3 (RPCS3)";
  case DiscSystem::psp: return "PlayStation Portable (PPSSPP)";
  }
  return {};
}
std::string system_category(DiscSystem system) {
  switch (system) {
  case DiscSystem::ps1: return "PlayStation";
  case DiscSystem::ps2: return "PlayStation 2";
  case DiscSystem::ps3: return "PlayStation 3";
  case DiscSystem::psp: return "PlayStation Portable";
  }
  return {};
}
Game base_game(const DiscIdentity& identity) {
  Game game;
  game.title = identity.title;
  game.title_id = identity.title_id;
  game.platform = system_platform(identity.system);
  game.category = system_category(identity.system);
  game.runner = std::string{disc_system_runner(identity.system)};
  game.description = game.platform + (identity.title_id.empty() ? "" : "  " + identity.title_id);
  return game;
}

#ifdef __linux__
std::optional<std::string> read_text(const fs::path& path) {
  std::ifstream input(path);
  if (!input) return std::nullopt;
  return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}
#endif
} // namespace

std::string_view disc_system_name(DiscSystem system) noexcept {
  switch (system) {
  case DiscSystem::ps1: return "PlayStation";
  case DiscSystem::ps2: return "PlayStation 2";
  case DiscSystem::ps3: return "PlayStation 3";
  case DiscSystem::psp: return "PlayStation Portable";
  }
  return {};
}
std::string_view disc_system_runner(DiscSystem system) noexcept {
  switch (system) {
  case DiscSystem::ps1: return "duckstation";
  case DiscSystem::ps2: return "pcsx2";
  case DiscSystem::ps3: return "rpcs3";
  case DiscSystem::psp: return "ppsspp";
  }
  return {};
}

std::optional<DiscIdentity> identify_disc_volume(const fs::path& root) {
  std::error_code error;
  if (!fs::is_directory(root, error)) return std::nullopt;
  FolderSource source(root);
  auto label = utf8(root.filename());
  if (label.empty()) label = utf8(root.root_name());
  return identify(source, label, {});
}

std::optional<DiscIdentity> identify_disc_image(const fs::path& image) {
  std::error_code ec;
  if (fs::is_directory(image, ec) && !ec) return identify_disc_volume(image);
  auto data = image;
  const auto ext = lower(utf8(image.extension()));
  if (ext == ".cue") data = first_cue_track(image);
  if (data.empty()) return std::nullopt;
  if (ext == ".cso") {
    CsoSource source(data);
    if (!source.valid()) return std::nullopt;
    return identify(source, source.label(), utf8(image.stem()));
  }
  if (ext == ".pbp") {
    PbpSource source(data);
    if (!source.valid()) return std::nullopt;
    auto id = identify(source, {}, utf8(image.stem()));
    if (id && source.has_ps1_psar()) id->system = DiscSystem::ps1;
    return id;
  }
  IsoSource source(data);
  if (!source.valid()) return std::nullopt;
  return identify(source, source.label(), utf8(image.stem()));
}

std::optional<UmdMediaIdentity> identify_umd_media(const fs::path& path) {
  std::unique_ptr<Source> source;
  std::error_code ec;
  if (fs::is_directory(path, ec) && !ec) {
    source = std::make_unique<FolderSource>(path);
  } else {
    const auto ext = lower(utf8(path.extension()));
    if (ext == ".cso") {
      auto cso = std::make_unique<CsoSource>(path);
      if (cso->valid()) source = std::move(cso);
    } else if (ext == ".iso") {
      auto iso = std::make_unique<IsoSource>(path);
      if (iso->valid()) source = std::move(iso);
    }
  }
  if (!source) return std::nullopt;
  // Game UMDs belong to the Games column, never Video/Music.
  if (source->read({"PSP_GAME", "PARAM.SFO"}, max_metadata_bytes)) return std::nullopt;
  const auto parse_umd_dir = [&](std::string_view dir, UmdMediaKind kind) -> std::optional<UmdMediaIdentity> {
    const auto sfo_bytes = source->read({dir, "PARAM.SFO"}, max_metadata_bytes);
    if (!sfo_bytes) return std::nullopt;
    UmdMediaIdentity out;
    out.kind = kind;
    out.label = source->label();
    try {
      const auto vals = parse_param_sfo(*sfo_bytes);
      if (auto it = vals.find("TITLE"); it != vals.end()) out.title = trim(it->second);
      if (auto it = vals.find("DISC_ID"); it != vals.end()) out.title_id = upper(trim(it->second));
    } catch (const std::exception&) {}
    if (out.title.empty()) out.title = out.label.empty() ? utf8(path.stem()) : out.label;
    return out;
  };
  if (auto vid = parse_umd_dir("UMD_VIDEO", UmdMediaKind::video)) return vid;
  if (auto mus = parse_umd_dir("UMD_AUDIO", UmdMediaKind::music)) return mus;
  return std::nullopt;
}

Game disc_image_game(const fs::path& image, const DiscIdentity& identity, const fs::path& media_directory) {
  Game game = base_game(identity);
  game.content = image;
  game.working_directory = image.parent_path();
  const bool extract_ps3 = (identity.system == DiscSystem::ps3);
  const bool extract_psp = (identity.system == DiscSystem::psp);
  if ((extract_ps3 || extract_psp) && !media_directory.empty()) {
    const std::string cache_key = identifier(identity.title_id.empty() ? utf8(image.stem()) : identity.title_id);
    if (!cache_key.empty()) {
      std::unique_ptr<Source> source;
      std::error_code ec;
      if (fs::is_directory(image, ec) && !ec) {
        source = std::make_unique<FolderSource>(image);
      } else {
        auto data = image;
        const auto ext = lower(utf8(image.extension()));
        if (ext == ".cue") data = first_cue_track(image);
        if (ext == ".cso") {
          auto s = std::make_unique<CsoSource>(data);
          if (s->valid()) source = std::move(s);
        } else if (ext == ".pbp") {
          auto s = std::make_unique<PbpSource>(data);
          if (s->valid()) source = std::move(s);
        } else {
          auto s = std::make_unique<IsoSource>(data);
          if (s->valid()) source = std::move(s);
        }
      }
      const char* root_dir = extract_ps3 ? "PS3_GAME" : "PSP_GAME";
      const char* preview_name = extract_ps3 ? "ICON1.PAM" : "ICON1.PMF";
      const auto directory = media_directory / cache_key;
      for (const auto& [name, target] : std::initializer_list<std::pair<const char*, fs::path Game::*>>{
               {"ICON0.PNG", &Game::icon}, {"PIC1.PNG", &Game::background}, {preview_name, &Game::preview}, {"SND0.AT3", &Game::music}}) {
        const auto destination = directory / name;
        std::error_code error;
        if (fs::is_regular_file(destination, error)) { game.*target = destination; continue; }
        auto bytes = source ? source->read({root_dir, name}, max_media_bytes) : std::nullopt;
        if ((!bytes || bytes->empty()) && std::string_view(name) == "PIC1.PNG" && source) {
          bytes = source->read({root_dir, "PIC0.PNG"}, max_media_bytes);
        }
        if (!bytes || bytes->empty()) continue;
        fs::create_directories(directory, error);
        // Publish whole files only: write beside, then rename.
        const auto partial = directory / (std::string(name) + ".partial");
        {
          std::ofstream output(partial, std::ios::binary | std::ios::trunc);
          output.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
          if (!output) { output.close(); fs::remove(partial, error); continue; }
        }
        fs::rename(partial, destination, error);
        if (error) { fs::remove(partial, error); continue; }
        game.*target = destination;
      }
    }
  }
  return game;
}

std::vector<OpticalVolume> optical_volumes() {
  std::vector<OpticalVolume> volumes;
#ifdef _WIN32
  // An empty drive otherwise raises "There is no disk in the drive".
  DWORD previous = 0;
  const bool restore = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous) != 0;
  const auto drives = GetLogicalDrives();
  for (unsigned index = 0; index < 26; ++index) {
    if ((drives & (1UL << index)) == 0) continue;
    const std::wstring root{static_cast<wchar_t>(L'A' + index), L':', L'\\'};
    if (GetDriveTypeW(root.c_str()) != DRIVE_CDROM) continue;
    std::wstring label(MAX_PATH + 1, L'\0');
    DWORD serial = 0;
    if (!GetVolumeInformationW(root.c_str(), label.data(), static_cast<DWORD>(label.size()), &serial, nullptr, nullptr, nullptr, 0)) continue;
    label.resize(std::wcslen(label.c_str()));
    OpticalVolume volume;
    volume.root = root;
    volume.device = std::wstring{L"\\\\.\\"} + root.substr(0, 2);
    const auto narrow = fs::path(label).u8string();
    volume.label.assign(narrow.begin(), narrow.end());
    volume.serial = std::to_string(serial);
    volumes.push_back(std::move(volume));
  }
  if (restore) SetThreadErrorMode(previous, nullptr);
#elif defined(__APPLE__)
  struct statfs* mounts = nullptr;
  const int count = getmntinfo(&mounts, MNT_NOWAIT);
  for (int index = 0; index < count; ++index) {
    const std::string type = mounts[index].f_fstypename;
    if (type != "cd9660" && type != "udf") continue;
    OpticalVolume volume;
    volume.root = mounts[index].f_mntonname;
    volume.device = mounts[index].f_mntfromname;
    volume.label = volume.root.filename().string();
    volumes.push_back(std::move(volume));
  }
#else
  if (const auto table = read_text("/proc/self/mounts")) {
    for (const auto& entry : integrations::parse_mount_table(*table)) {
      const auto name = fs::path(entry.device).filename().string();
      if (!entry.device.starts_with("/dev/") || (!name.starts_with("sr") && !name.starts_with("scd"))) continue;
      OpticalVolume volume;
      volume.root = entry.mount_point;
      volume.device = entry.device;
      volume.label = entry.mount_point.filename().string();
      volumes.push_back(std::move(volume));
    }
  }
#endif
  return volumes;
}

DiscMedium disc_medium_for_capacity(std::uint64_t bytes) noexcept {
  constexpr std::uint64_t mib = 1024ull * 1024;
  // CD-R tops out near 870 MiB (99 min); dual-layer DVD at ~8.5 GB.
  if (bytes == 0) return DiscMedium::unknown;
  if (bytes <= 900 * mib) return DiscMedium::cd;
  if (bytes <= 8700 * mib) return DiscMedium::dvd;
  return DiscMedium::blu_ray;
}

std::string_view inserted_disc_icon(std::string_view runner, DiscMedium medium) noexcept {
  if (runner == "duckstation") return "disc_ps1";
  if (runner == "pcsx2") return medium == DiscMedium::cd ? "disc_ps2_cd" : "disc_dvd";
  if (runner == "rpcs3") return "disc_bd";
  if (runner == "ppsspp") return "disc_psp";
  return "disc_unknown";
}

std::string_view missing_artwork_icon(const Game& game) noexcept {
  if (game.runner == "rpcs3") return "default_ps3";
  if (game.runner == "pcsx2") return "default_ps2";
  if (game.runner == "ppsspp") return "default_psp";
  return {};
}

bool reveals_disc_icon(const Game& game) noexcept {
  return is_inserted_disc_game(game) && (game.runner == "rpcs3" || game.runner == "ppsspp");
}

std::vector<InsertedDisc> discover_inserted_game_discs(std::vector<OpticalVolume> volumes) {
  // Reading metadata wakes the drive; remember each medium (including "not a
  // game") until it leaves, keyed by everything that identifies it.
  struct Cached { std::optional<InsertedDisc> disc; };
  static std::mutex cache_mutex;
  static std::map<std::string, Cached> cache;
  const bool polling = volumes.empty();
  if (polling) volumes = optical_volumes();
  const auto key_of = [](const OpticalVolume& v) { return utf8(v.root) + '|' + utf8(v.device) + '|' + v.label + '|' + v.serial; };
  std::vector<InsertedDisc> result;
  std::set<std::string> seen;
  std::set<std::string> live;
  for (auto& volume : volumes) {
    const auto cache_key = key_of(volume);
    if (polling) {
      live.insert(cache_key);
      std::lock_guard lock(cache_mutex);
      if (const auto known = cache.find(cache_key); known != cache.end()) {
        if (known->second.disc && seen.insert(known->second.disc->game.id).second) result.push_back(*known->second.disc);
        continue;
      }
    }
    FolderSource source(volume.root);
    auto identity = identify(source, volume.label, {});
    if (!identity) {
      if (polling) { std::lock_guard lock(cache_mutex); cache[cache_key] = {}; }
      continue;
    }
    Game game = base_game(*identity);
    std::error_code space_error;
    const auto space = fs::space(volume.root, space_error);
    const auto medium = space_error ? DiscMedium::unknown : disc_medium_for_capacity(space.capacity);
    const auto key = identifier(identity->title_id.empty() ? volume.label : identity->title_id);
    game.id = "disc-" + lower(key);
    game.working_directory = volume.root;
    if (identity->system == DiscSystem::ps3) {
      // RPCS3 boots a disc from its root so that PS3_GAME mounts as /dev_bdvd.
      game.content = volume.root;
      if (const auto game_dir = source.find({"PS3_GAME"}); !game_dir.empty()) {
        game.game_directory = game_dir;
        FolderSource inner(game_dir);
        for (const auto& [name, target] : std::initializer_list<std::pair<const char*, fs::path Game::*>>{
                 {"ICON0.PNG", &Game::icon}, {"PIC1.PNG", &Game::background}, {"ICON1.PAM", &Game::preview}, {"SND0.AT3", &Game::music}}) {
          if (const auto found = inner.find({name}); !found.empty()) game.*target = found;
        }
        if (game.background.empty())
          if (const auto found = inner.find({"PIC0.PNG"}); !found.empty()) game.background = found;
      }
    } else if (identity->system == DiscSystem::psp || volume.device.empty()) {
      game.content = volume.root;
    } else {
      // PS1/PS2 emulators read the raw drive, not the mounted file system.
      game.content = volume.device;
    }
    game.description += game.description.empty() ? "Disc" : "  Disc";
    InsertedDisc disc{std::move(game), volume, medium};
    if (polling) { std::lock_guard lock(cache_mutex); cache[cache_key] = Cached{disc}; }
    if (seen.insert(disc.game.id).second) result.push_back(std::move(disc));
  }
  if (polling) {
    std::lock_guard lock(cache_mutex);
    std::erase_if(cache, [&](const auto& entry) { return !live.contains(entry.first); });
  }
  return result;
}

bool is_inserted_disc_game(const Game& game) noexcept { return game.id.starts_with("disc-"); }

} // namespace openxmb::desktop
