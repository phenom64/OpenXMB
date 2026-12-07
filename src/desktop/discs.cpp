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
  auto data = image;
  if (lower(utf8(image.extension())) == ".cue") data = first_cue_track(image);
  if (data.empty()) return std::nullopt;
  IsoSource source(data);
  if (!source.valid()) return std::nullopt;
  return identify(source, source.label(), utf8(image.stem()));
}

Game disc_image_game(const fs::path& image, const DiscIdentity& identity, const fs::path& media_directory) {
  Game game = base_game(identity);
  game.content = image;
  game.working_directory = image.parent_path();
  if (identity.system == DiscSystem::ps3 && !media_directory.empty() && !identity.title_id.empty()) {
    auto data = image;
    if (lower(utf8(image.extension())) == ".cue") data = first_cue_track(image);
    IsoSource source(data);
    const auto directory = media_directory / identifier(identity.title_id);
    for (const auto& [name, target] : std::initializer_list<std::pair<const char*, fs::path Game::*>>{
             {"ICON0.PNG", &Game::icon}, {"PIC1.PNG", &Game::background}, {"ICON1.PAM", &Game::preview}, {"SND0.AT3", &Game::music}}) {
      const auto destination = directory / name;
      std::error_code error;
      if (fs::is_regular_file(destination, error)) { game.*target = destination; continue; }
      const auto bytes = source.valid() ? source.read({"PS3_GAME", name}, max_media_bytes) : std::nullopt;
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
  return "disc_unknown";
}

std::string_view missing_artwork_icon(const Game& game) noexcept {
  if (game.runner == "rpcs3") return "default_ps3";
  if (game.runner == "pcsx2") return "default_ps2";
  return {};
}

bool reveals_disc_icon(const Game& game) noexcept {
  return is_inserted_disc_game(game) && game.runner == "rpcs3";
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
