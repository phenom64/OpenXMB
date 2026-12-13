#include "openxmb/desktop/discs.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace openxmb::desktop;
using Bytes = std::vector<unsigned char>;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
Bytes bytes_of(const std::string& text) { return Bytes(text.begin(), text.end()); }

Bytes sfo(const std::map<std::string, std::string>& values) {
  Bytes keys, data, out;
  struct Entry { unsigned key, length, offset; };
  std::vector<Entry> entries;
  for (const auto& [key, value] : values) {
    entries.push_back({static_cast<unsigned>(keys.size()), static_cast<unsigned>(value.size() + 1), static_cast<unsigned>(data.size())});
    keys.insert(keys.end(), key.begin(), key.end()); keys.push_back(0);
    data.insert(data.end(), value.begin(), value.end()); data.push_back(0);
    while (data.size() % 4) data.push_back(0);
  }
  const unsigned key_offset = 20 + static_cast<unsigned>(entries.size()) * 16;
  const unsigned data_offset = (key_offset + static_cast<unsigned>(keys.size()) + 3) & ~3u;
  const auto word = [&](std::uint32_t value, unsigned size) { for (unsigned i = 0; i < size; ++i) out.push_back(static_cast<unsigned char>(value >> (i * 8))); };
  for (const char c : std::string("\0PSF", 4)) out.push_back(static_cast<unsigned char>(c));
  word(0x101, 4); word(key_offset, 4); word(data_offset, 4); word(static_cast<std::uint32_t>(entries.size()), 4);
  for (const auto& entry : entries) { word(entry.key, 2); word(0x0204, 2); word(entry.length, 4); word((entry.length + 3) & ~3u, 4); word(entry.offset, 4); }
  out.insert(out.end(), keys.begin(), keys.end());
  while (out.size() < data_offset) out.push_back(0);
  out.insert(out.end(), data.begin(), data.end());
  return out;
}

// Minimal ISO9660 writer: every directory fits one sector.
struct Iso {
  std::map<std::string, Bytes> files;  // "PS3_GAME/PARAM.SFO;1" style paths, '/' separated
  std::string volume{"TESTDISC"};
  unsigned stride{2048}, offset{0};
  void write(const fs::path& path) const {
    std::set<std::string> directories{""};
    for (const auto& [name, data] : files)
      for (auto slash = name.find('/'); slash != std::string::npos; slash = name.find('/', slash + 1)) directories.insert(name.substr(0, slash));
    std::map<std::string, std::uint32_t> directory_lba, file_lba;
    std::uint32_t next = 18;
    for (const auto& directory : directories) directory_lba[directory] = next++;
    for (const auto& [name, data] : files) { file_lba[name] = next; next += static_cast<std::uint32_t>((data.size() + 2047) / 2048); }
    std::vector<Bytes> sectors(next, Bytes(2048, 0));
    const auto put32 = [](Bytes& b, std::size_t at, std::uint32_t value) {
      for (unsigned i = 0; i < 4; ++i) { b[at + i] = static_cast<unsigned char>(value >> (i * 8)); b[at + 4 + (3 - i)] = static_cast<unsigned char>(value >> (i * 8)); }
    };
    const auto record = [&](std::uint32_t lba, std::uint32_t size, bool directory, const std::string& name) {
      Bytes r(33 + name.size() + ((33 + name.size()) % 2), 0);
      r[0] = static_cast<unsigned char>(r.size()); put32(r, 2, lba); put32(r, 10, size); r[25] = directory ? 2 : 0; r[32] = static_cast<unsigned char>(name.size());
      std::copy(name.begin(), name.end(), r.begin() + 33);
      return r;
    };
    auto& pvd = sectors[16];
    pvd[0] = 1; std::copy_n("CD001", 5, pvd.begin() + 1); pvd[6] = 1;
    std::fill(pvd.begin() + 40, pvd.begin() + 72, ' ');
    std::copy(volume.begin(), volume.end(), pvd.begin() + 40);
    const auto root = record(directory_lba[""], 2048, true, std::string(1, '\0'));
    std::copy(root.begin(), root.end(), pvd.begin() + 156);
    sectors[17][0] = 255; std::copy_n("CD001", 5, sectors[17].begin() + 1);
    for (const auto& directory : directories) {
      Bytes content;
      const auto add = [&](const Bytes& r) { content.insert(content.end(), r.begin(), r.end()); };
      add(record(directory_lba[directory], 2048, true, std::string(1, '\0')));
      add(record(directory_lba[directory], 2048, true, std::string(1, '\1')));
      const auto prefix = directory.empty() ? std::string{} : directory + "/";
      std::set<std::string> children;
      for (const auto& [name, data] : files) {
        if (!name.starts_with(prefix)) continue;
        const auto rest = name.substr(prefix.size());
        const auto slash = rest.find('/');
        if (slash == std::string::npos) add(record(file_lba.at(name), static_cast<std::uint32_t>(data.size()), false, rest));
        else if (children.insert(rest.substr(0, slash)).second) add(record(directory_lba.at(prefix + rest.substr(0, slash)), 2048, true, rest.substr(0, slash)));
      }
      std::copy(content.begin(), content.end(), sectors[directory_lba[directory]].begin());
    }
    for (const auto& [name, data] : files)
      for (std::size_t i = 0; i < data.size(); i += 2048)
        std::copy(data.begin() + static_cast<std::ptrdiff_t>(i), data.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(data.size(), i + 2048)), sectors[file_lba.at(name) + i / 2048].begin());
    std::ofstream output(path, std::ios::binary);
    for (const auto& sector : sectors) {
      Bytes frame(stride, 0);
      std::copy(sector.begin(), sector.end(), frame.begin() + offset);
      output.write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(frame.size()));
    }
  }
};

void write_file(const fs::path& path, const Bytes& data) {
  fs::create_directories(path.parent_path());
  std::ofstream output(path, std::ios::binary);
  output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}
Bytes ps3_sfo() { return sfo({{"CATEGORY", "DG"}, {"TITLE", "Test Disc Game"}, {"TITLE_ID", "BLUS30001"}}); }

void images(const fs::path& root) {
  fs::create_directories(root);
  Iso ps3; ps3.files["PS3_GAME/PARAM.SFO;1"] = ps3_sfo(); ps3.files["PS3_GAME/ICON0.PNG;1"] = bytes_of("png-bytes"); ps3.files["PS3_DISC.SFB;1"] = bytes_of("SFB");
  ps3.write(root / "ps3.iso");
  const auto found = identify_disc_image(root / "ps3.iso");
  require(found && found->system == DiscSystem::ps3 && found->title == "Test Disc Game" && found->title_id == "BLUS30001" && found->label == "TESTDISC", "PS3 ISO was not identified from PS3_GAME/PARAM.SFO");

  Iso ps2; ps2.files["SYSTEM.CNF;1"] = bytes_of("BOOT2 = cdrom0:\\SLUS_200.62;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n"); ps2.write(root / "Some PS2 Game.iso");
  const auto two = identify_disc_image(root / "Some PS2 Game.iso");
  require(two && two->system == DiscSystem::ps2 && two->title_id == "SLUS-20062" && two->title == "Some PS2 Game", "PS2 ISO serial/title was not derived from BOOT2 and the file name");

  Iso ps1; ps1.files["SYSTEM.CNF;1"] = bytes_of("BOOT = cdrom:\\SCUS_941.63;1\nTCB = 4\n"); ps1.stride = 2352; ps1.offset = 16; ps1.write(root / "raw.bin");
  { std::ofstream cue(root / "raw.cue"); cue << "FILE \"raw.bin\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n"; }
  const auto one = identify_disc_image(root / "raw.cue");
  require(one && one->system == DiscSystem::ps1 && one->title_id == "SCUS-94163", "PS1 raw MODE1 image through a .cue was not identified");
  Iso xa; xa.files["SYSTEM.CNF;1"] = bytes_of("BOOT = cdrom:\\SLES_123.45;1\n"); xa.stride = 2352; xa.offset = 24; xa.write(root / "xa.bin");
  require(identify_disc_image(root / "xa.bin") && identify_disc_image(root / "xa.bin")->title_id == "SLES-12345", "MODE2/XA raw sectors were not identified");

  Iso psp; psp.files["PSP_GAME/PARAM.SFO;1"] = sfo({{"TITLE", "Portable"}, {"DISC_ID", "ULUS10041"}, {"CATEGORY", "UG"}}); psp.write(root / "psp.iso");
  const auto portable = identify_disc_image(root / "psp.iso");
  require(portable && portable->system == DiscSystem::psp && portable->title == "Portable" && portable->title_id == "ULUS10041", "PSP ISO was not identified");

  Iso data; data.files["README.TXT;1"] = bytes_of("hello"); data.write(root / "data.iso");
  require(!identify_disc_image(root / "data.iso"), "an ordinary data ISO was reported as a game");
  write_file(root / "random.iso", Bytes(40000, 0x5a));
  require(!identify_disc_image(root / "random.iso") && !identify_disc_image(root / "missing.iso"), "non-ISO or missing files must not identify");
  write_file(root / "tiny.iso", bytes_of("CD001"));
  require(!identify_disc_image(root / "tiny.iso"), "truncated image was identified");
  Iso homebrew; homebrew.files["PS3_GAME/PARAM.SFO;1"] = sfo({{"CATEGORY", "GD"}, {"TITLE", "Game Data"}, {"TITLE_ID", "NPUA00001"}}); homebrew.write(root / "gamedata.iso");
  require(!identify_disc_image(root / "gamedata.iso"), "PS3 game-data category must not become a bootable game");
  Iso hostile; hostile.files["SYSTEM.CNF;1"] = bytes_of("BOOT2 = " + std::string(70000, 'A')); hostile.write(root / "hostile.iso");
  (void)identify_disc_image(root / "hostile.iso");  // oversized SYSTEM.CNF must be refused, not crash
}

void volumes(const fs::path& root) {
  // Linux maps ISO9660 names to lower case; the PS3 layout must still be found.
  write_file(root / "ps3/ps3_game/param.sfo", ps3_sfo());
  write_file(root / "ps3/ps3_game/icon0.png", bytes_of("icon"));
  write_file(root / "ps3/ps3_game/usrdir/eboot.bin", bytes_of("x"));
  const auto identity = identify_disc_volume(root / "ps3");
  require(identity && identity->system == DiscSystem::ps3 && identity->title_id == "BLUS30001", "mounted PS3 disc with lower-case names was not identified");
  write_file(root / "ps2/SYSTEM.CNF", bytes_of("BOOT2 = cdrom0:\\SCES_500.01;1"));
  write_file(root / "psp/PSP_GAME/PARAM.SFO", sfo({{"TITLE", "PSP Disc"}, {"DISC_ID", "UCES00001"}}));
  write_file(root / "dvd/VIDEO_TS/VTS_01_1.VOB", bytes_of("vob"));
  require(!identify_disc_volume(root / "dvd") && !identify_disc_volume(root / "missing"), "a video DVD or missing folder was reported as a game disc");

  std::vector<OpticalVolume> drives;
  drives.push_back({root / "ps3", "/dev/sr0", "PS3DISC"});
  drives.push_back({root / "ps2", "/dev/sr1", "PS2DISC"});
  drives.push_back({root / "psp", "/dev/sr2", "PSPDISC"});
  drives.push_back({root / "dvd", "/dev/sr3", "MOVIE"});
  drives.push_back({root / "ps3", "/dev/sr4", "PS3DISC"});  // the same disc seen twice
  const auto discs = discover_inserted_game_discs(drives);
  require(discs.size() == 3, "expected PS3, PS2 and PSP discs; video and duplicate media must be dropped");
  const auto& ps3 = discs[0].game;
  require(is_inserted_disc_game(ps3) && ps3.id == "disc-blus30001" && ps3.runner == "rpcs3" && ps3.content == root / "ps3" && ps3.title == "Test Disc Game" &&
          ps3.executable.empty() && ps3.arguments.empty() && ps3.platform == "PlayStation 3 (RPCS3)", "PS3 disc must launch RPCS3 on the disc root with default arguments");
  require(ps3.game_directory.filename() == "ps3_game" && ps3.icon.filename() == "icon0.png", "PS3 disc did not expose its own artwork");
  require(discs[1].game.runner == "pcsx2" && discs[1].game.content == fs::path("/dev/sr1") && discs[1].game.title_id == "SCES-50001", "PS2 disc must be read from the raw device");
  require(discs[2].game.runner == "ppsspp" && discs[2].game.content == root / "psp", "PSP disc must boot from its mounted folder");
  auto no_device = drives[1]; no_device.device.clear();
  require(discover_inserted_game_discs({no_device}).front().game.content == root / "ps2", "without a device address the mounted root is used");
  require(!is_inserted_disc_game(Game{}), "a library game is not an inserted disc");
}

void icons() {
  constexpr std::uint64_t mib = 1024ull * 1024;
  require(disc_medium_for_capacity(0) == DiscMedium::unknown, "unknown capacity has no medium");
  require(disc_medium_for_capacity(650 * mib) == DiscMedium::cd && disc_medium_for_capacity(870 * mib) == DiscMedium::cd, "CD capacities are CDs");
  require(disc_medium_for_capacity(4482 * mib) == DiscMedium::dvd && disc_medium_for_capacity(8100 * mib) == DiscMedium::dvd, "single- and dual-layer DVDs are DVDs");
  require(disc_medium_for_capacity(23866ull * mib) == DiscMedium::blu_ray, "a BD-25 is a Blu-ray");
  require(inserted_disc_icon("duckstation", DiscMedium::cd) == "disc_ps1", "PS1 discs use the black-bottom CD");
  require(inserted_disc_icon("pcsx2", DiscMedium::cd) == "disc_ps2_cd", "PS2 CD-ROM titles use the blue-bottom CD");
  require(inserted_disc_icon("pcsx2", DiscMedium::dvd) == "disc_dvd" && inserted_disc_icon("pcsx2", DiscMedium::unknown) == "disc_dvd", "PS2 DVD titles (and unmeasured PS2 discs) use the DVD");
  require(inserted_disc_icon("rpcs3", DiscMedium::blu_ray) == "disc_bd", "PS3 discs rest on the Blu-ray icon");
  require(inserted_disc_icon("ppsspp", DiscMedium::unknown) == "disc_psp", "PSP discs use the UMD disc icon");
  require(inserted_disc_icon("", DiscMedium::cd) == "disc_unknown", "other discs are unknown");
  Game ps3; ps3.runner = "rpcs3";
  Game ps2; ps2.runner = "pcsx2";
  Game psp; psp.runner = "ppsspp";
  Game steam; steam.runner = "steam";
  require(missing_artwork_icon(ps3) == "default_ps3" && missing_artwork_icon(ps2) == "default_ps2" && missing_artwork_icon(psp) == "default_psp" && missing_artwork_icon(steam).empty(), "installed games fall back by platform");
  Game disc = ps3; disc.id = "disc-blus30001";
  require(reveals_disc_icon(disc) && !reveals_disc_icon(ps3), "only an inserted PS3 disc morphs to its ICON0; installed PS3 games show it at once");
  Game psp_disc = psp; psp_disc.id = "disc-ulus10041";
  require(reveals_disc_icon(psp_disc) && !reveals_disc_icon(psp), "inserted PSP UMD reveals its ICON0");
  Game ps2_disc = ps2; ps2_disc.id = "disc-slus20062";
  require(!reveals_disc_icon(ps2_disc), "PS2 discs keep their disc icon");
}

void scan(const fs::path& root) {
  const auto data = root / "data";
#ifdef _WIN32
  _putenv_s("OPENXMB_DATA_DIR", data.string().c_str());
#else
  setenv("OPENXMB_DATA_DIR", data.c_str(), 1);
#endif
  const auto library = root / "library";
  Iso ps3; ps3.files["PS3_GAME/PARAM.SFO;1"] = ps3_sfo(); ps3.files["PS3_GAME/ICON0.PNG;1"] = bytes_of("png-bytes"); ps3.files["PS3_GAME/PIC1.PNG;1"] = bytes_of("pic");
  fs::create_directories(library);
  ps3.write(library / "Image.iso");
  fs::create_directories(library / "nested");
  Iso ps2; ps2.files["SYSTEM.CNF;1"] = bytes_of("BOOT2 = cdrom0:\\SLUS_200.62;1\n"); ps2.write(library / "nested" / "PS2.iso");
  Iso other; other.files["A.TXT;1"] = bytes_of("a"); other.write(library / "backup.iso");
  GameDiscoveryOptions options; options.registered_rpcs3 = false; options.installed_steam = false;
  const auto found = discover_games({library}, options);
  require(found.size() == 2, "scan must list the PS3 and PS2 images and ignore the data ISO");
  const auto& first = found[0].game.runner == "rpcs3" ? found[0].game : found[1].game;
  const auto& second = found[0].game.runner == "rpcs3" ? found[1].game : found[0].game;
  require(first.content == library / "Image.iso" && first.title == "Test Disc Game" && first.title_id == "BLUS30001" && first.executable.empty() && first.arguments.empty(), "PS3 ISO entry must use RPCS3 with default arguments");
  require(fs::is_regular_file(first.icon) && fs::is_regular_file(first.background) && first.icon.parent_path().parent_path() == data / "disc-media", "PS3 ISO artwork must be extracted beside the library data");
  { std::ifstream icon(first.icon, std::ios::binary); std::string text((std::istreambuf_iterator<char>(icon)), {}); require(text == "png-bytes", "extracted ICON0 differs from the image"); }
  require(second.runner == "pcsx2" && second.title_id == "SLUS-20062" && second.title == "PS2", "PS2 ISO entry must use PCSX2 and its serial");

  // A second scan imports nothing new and keeps the same identities.
  Library store(root / "store");
  require(store.import_games(found) == 2, "images were not imported");
  require(store.import_games(discover_games({library}, options)) == 0, "rescanning duplicated the disc images");
  require(store.games().size() == 2, "library does not hold both images");

  // RPCS3 lists disc images it has booted by their .iso in games.yml; such a
  // game is found from the registry alone, outside any scanned folder.
  const auto rpcs3 = root / "rpcs3";
  const auto elsewhere = root / "Elsewhere";
  fs::create_directories(elsewhere);
  ps3.write(elsewhere / "Registered Disc.iso");
  write_file(rpcs3 / "config" / "games.yml", bytes_of("BLUS30001: " + (elsewhere / "Registered Disc.iso").generic_string() + "\n"));
  write_file(rpcs3 / "games.yml", bytes_of("BLUS30001: " + (elsewhere / "Registered Disc.iso").generic_string() + "\n"));
#ifdef _WIN32
  _putenv_s("RPCS3_DATA_DIR", rpcs3.string().c_str());
#else
  setenv("RPCS3_DATA_DIR", rpcs3.c_str(), 1);
#endif
  GameDiscoveryOptions registered; registered.installed_steam = false; registered.registered_pcsx2 = false; registered.registered_duckstation = false; registered.registered_ppsspp = false;
  const auto listed = discover_games({}, registered);
  const auto disc = std::ranges::find_if(listed, [&](const auto& entry) { return entry.game.content == elsewhere / "Registered Disc.iso"; });
  require(disc != listed.end() && disc->game.runner == "rpcs3" && disc->game.title == "Test Disc Game" && disc->game.title_id == "BLUS30001",
          "a PS3 ISO registered in RPCS3's games.yml must be listed");

  // Emulator executables (such as PPSSPPWindows.exe / PPSSPPWindows64.exe)
  // placed inside a scanned folder must never be imported as native games.
  const auto emu_dir = root / "emu_scan";
  fs::create_directories(emu_dir);
  write_file(emu_dir / "PPSSPPWindows.exe", bytes_of("MZ"));
  write_file(emu_dir / "PPSSPPWindows64.exe", bytes_of("MZ"));
  const auto emu_listed = discover_games({emu_dir}, registered);
  for (const auto& entry : emu_listed) {
    require(entry.game.title != "PPSSPPWindows" && entry.game.title != "PPSSPPWindows64",
            "PPSSPP emulator executables must never appear as games in the Games column");
  }
}
}

int main() {
  const auto root = fs::weakly_canonical(fs::temp_directory_path()) / ("openxmb-discs-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  try {
    fs::create_directories(root);
    images(root / "images"); volumes(root / "volumes"); scan(root / "scan"); icons();
    fs::remove_all(root);
    std::cout << "Disc identification checks passed\n";
  } catch (const std::exception& error) { fs::remove_all(root); std::cerr << error.what() << '\n'; return 1; }
}
