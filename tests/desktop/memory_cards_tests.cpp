#include "openxmb/desktop/memory_cards.hpp"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace openxmb::desktop;

void require(bool cond, const char* msg) {
  if (!cond) throw std::runtime_error(msg);
}

fs::path make_temp_dir(const char* tag) {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const fs::path dir = fs::temp_directory_path() / ("openxmb-" + std::string(tag) + "-" + std::to_string(stamp));
  fs::create_directories(dir);
  return dir;
}

// Write a synthetic 2-block PS1 save into an existing formatted .mcd file for testing.
void inject_ps1_save(const fs::path& card, const std::string& id, const std::string& title) {
  std::ifstream in(card, std::ios::binary);
  std::vector<std::uint8_t> img((std::istreambuf_iterator<char>(in)), {});
  in.close();
  require(img.size() == 131072, "PS1 card must be 131072 bytes");

  auto xor_byte = [](const std::uint8_t* f) {
    std::uint8_t x = 0;
    for (int i = 0; i < 127; ++i) x ^= f[i];
    return x;
  };
  // Slot 1 (first block of 2-block save) -> links to slot 2 (index 1)
  std::uint8_t* f1 = img.data() + 1 * 128;
  std::memset(f1, 0, 128);
  f1[0] = 0x51;
  f1[4] = 0x00; f1[5] = 0x40; // 16384 bytes
  f1[8] = 1; f1[9] = 0;       // next slot = 2 (0-based index 1)
  std::memcpy(f1 + 10, id.data(), std::min<std::size_t>(id.size(), 20));
  f1[127] = xor_byte(f1);

  // Slot 2 (last block)
  std::uint8_t* f2 = img.data() + 2 * 128;
  std::memset(f2, 0, 128);
  f2[0] = 0x53;
  f2[8] = 0xFF; f2[9] = 0xFF;
  f2[127] = xor_byte(f2);

  // Block 1 header ("SC" + Shift-JIS/ASCII title + 16-color CLUT + 16x16 4bpp icon)
  std::uint8_t* b1 = img.data() + 1 * 8192;
  b1[0] = 'S'; b1[1] = 'C'; b1[2] = 0x11; b1[3] = 2;
  std::memcpy(b1 + 4, title.data(), std::min<std::size_t>(title.size(), 63));
  // Palette entry 1 = bright cyan (5-bit RGB: R=0, G=31, B=31 -> 0x7FE0)
  b1[96 + 2] = 0xE0;
  b1[96 + 3] = 0x7F;
  // Fill 16x16 icon frame (offset 128..255) with color index 1
  std::memset(b1 + 128, 0x11, 128);
  img[2 * 8192 + 50] = 0x99;

  std::ofstream out(card, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(img.data()), static_cast<std::streamsize>(img.size()));
}

void test_ps1_lifecycle(const fs::path& root) {
  MemoryCardDirectoryOptions opts;
  opts.include_defaults = false;
  opts.extra_directories = {root};

  const auto c1 = create_memory_card(MemoryCardKind::ps1, "PS1 Card A", root, opts);
  const auto c2 = create_memory_card(MemoryCardKind::ps1, "PS1 Card B", root, opts);

  auto info1 = inspect_memory_card(c1);
  require(info1.kind == MemoryCardKind::ps1, "PS1 kind mismatch");
  require(info1.formatted && info1.free_blocks == 15 && info1.saves.empty(), "Fresh PS1 card should have 15 free blocks");

  inject_ps1_save(c1, "BASLUS-00594", "METAL GEAR SOLID");
  info1 = inspect_memory_card(c1);
  require(info1.saves.size() == 1, "PS1 card should list 1 save");
  require(info1.saves[0].id == "BASLUS-00594", "PS1 save ID mismatch");
  require(info1.saves[0].title == "METAL GEAR SOLID", "PS1 save title mismatch");
  require(info1.saves[0].blocks == 2 && info1.free_blocks == 13, "PS1 2-block accounting mismatch");
  require(!info1.saves[0].icon_path.empty() && fs::is_regular_file(info1.saves[0].icon_path),
          "PS1 save should rasterize a PNG icon");
  {
    std::ifstream png(info1.saves[0].icon_path, std::ios::binary);
    char sig[4]{};
    png.read(sig, 4);
    require(sig[0] == '\x89' && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G',
            "PS1 save icon must be a valid PNG");
  }

  // Pretty display name normalization for emulator default card names
  const auto shared_ps1 = create_memory_card(MemoryCardKind::ps1, "shared_card_1", root, opts);
  require(inspect_memory_card(shared_ps1).display_name == "Internal Memory Card (PS)",
          "shared_card_1 should pretty-print as Internal Memory Card (PS)");
  require(info1.display_name == "PS1 Card A", "custom card name should be preserved");

  // Copy save to Card B
  copy_memory_card_save(c1, "BASLUS-00594", c2);
  const auto info2 = inspect_memory_card(c2);
  require(info2.saves.size() == 1 && info2.saves[0].title == "METAL GEAR SOLID" && info2.free_blocks == 13,
          "PS1 save copy failed");

  // Delete save from Card A
  delete_memory_card_save(c1, "BASLUS-00594");
  info1 = inspect_memory_card(c1);
  require(info1.saves.empty() && info1.free_blocks == 15, "PS1 save deletion did not free all blocks");
}

void test_ps2_lifecycle(const fs::path& root) {
  MemoryCardDirectoryOptions opts;
  opts.include_defaults = false;
  opts.extra_directories = {root};

  const auto c1 = create_memory_card(MemoryCardKind::ps2, "PS2 Card A", root, opts);
  const auto c2 = create_memory_card(MemoryCardKind::ps2, "PS2 Card B", root, opts);

  require(fs::file_size(c1) == 8650752, "New PS2 card must be 8,650,752 bytes (8 MB + ECC)");
  const auto info1 = inspect_memory_card(c1);
  require(info1.kind == MemoryCardKind::ps2 && info1.formatted, "Fresh PS2 card should be formatted");
  require(info1.saves.empty() && info1.free_bytes > 8000000, "Fresh PS2 card should be empty with >8 MB free");

  // Unformatted card detection & in-place format
  const auto unfmt = root / "Unformatted.ps2";
  {
    std::vector<std::uint8_t> ff(8650752, 0xFF);
    std::ofstream out(unfmt, std::ios::binary);
    out.write(reinterpret_cast<const char*>(ff.data()), static_cast<std::streamsize>(ff.size()));
  }
  require(!inspect_memory_card(unfmt).formatted, "All-FF PS2 card should report unformatted");
  format_memory_card(unfmt, MemoryCardKind::ps2);
  require(inspect_memory_card(unfmt).formatted, "Formatted PS2 card should parse cleanly");

  // Rename & delete
  const auto renamed = rename_memory_card(c2, "PS2 Renamed");
  require(fs::exists(renamed) && !fs::exists(c2), "Rename failed");
  delete_memory_card(renamed);
  require(!fs::exists(renamed), "Delete failed");

  // Discovery in extra directory + pretty PCSX2 default names
  const auto mcd1 = create_memory_card(MemoryCardKind::ps2, "Mcd001", root, opts);
  const auto mcd2 = create_memory_card(MemoryCardKind::ps2, "Mcd002", root, opts);
  require(inspect_memory_card(mcd1).display_name == "Internal Memory Card (PS2)",
          "Mcd001 should pretty-print as Internal Memory Card (PS2)");
  require(inspect_memory_card(mcd2).display_name == "Internal Memory Card (PS2) 2",
          "Mcd002 should pretty-print as Internal Memory Card (PS2) 2");
  const auto cards = discover_memory_cards(opts);
  require(cards.size() >= 4, "discover_memory_cards missed created cards");
}

} // namespace

int main() {
  const auto root = make_temp_dir("memcards");
  try {
    test_ps1_lifecycle(root / "ps1");
    test_ps2_lifecycle(root / "ps2");
    fs::remove_all(root);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    fs::remove_all(root);
    return 1;
  }
}
