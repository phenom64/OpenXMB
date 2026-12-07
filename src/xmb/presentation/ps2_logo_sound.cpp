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

#include "openxmb/xmb/ps2_logo_sound.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <zlib.h>

namespace openxmb::xmb {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kBiosMinBytes = 512U * 1024U;
constexpr std::size_t kBiosMaxBytes = 32U * 1024U * 1024U;
constexpr std::size_t kMaxProgramBytes = 4U * 1024U * 1024U;
constexpr int kRate = 48000;
// The PS2LOGO voice table states pitch relative to a 44.1 kHz sample clock
// (both console footage and PCSX2 sound 1.48 semitones below pitch/4096 at
// the SPU2's 48 kHz).
constexpr double kPitchClock = 44100.0 / 48000.0;
constexpr double kSeconds = 1.75;
// Reverb send measured against PCSX2's SPU2 output for the same voices.
constexpr double kWetLevel = 0.09;

[[nodiscard]] std::uint16_t le16(std::span<const std::uint8_t> b, std::size_t o) noexcept {
  return static_cast<std::uint16_t>(b[o] | (b[o + 1] << 8));
}
[[nodiscard]] std::uint32_t le32(std::span<const std::uint8_t> b, std::size_t o) noexcept {
  return static_cast<std::uint32_t>(b[o]) | (static_cast<std::uint32_t>(b[o + 1]) << 8) |
         (static_cast<std::uint32_t>(b[o + 2]) << 16) | (static_cast<std::uint32_t>(b[o + 3]) << 24);
}

struct RomEntry { std::size_t offset{}, size{}; };

// ROMDIR: 16-byte records {name[10], ext_info_size u16, file_size u32}; files
// follow one another from offset 0, each padded to 16 bytes.
[[nodiscard]] std::optional<RomEntry> find_rom_file(std::span<const std::uint8_t> rom, std::string_view wanted) {
  static constexpr std::array<std::uint8_t, 10> kReset{'R', 'E', 'S', 'E', 'T', 0, 0, 0, 0, 0};
  const std::size_t scan = std::min<std::size_t>(rom.size(), 0x10000);
  for(std::size_t dir = 0; dir + 16 <= scan; dir += 16) {
    if(!std::equal(kReset.begin(), kReset.end(), rom.begin() + static_cast<std::ptrdiff_t>(dir))) continue;
    std::size_t offset = 0;
    for(std::size_t rec = dir; rec + 16 <= rom.size(); rec += 16) {
      const char* name = reinterpret_cast<const char*>(rom.data() + rec);
      const std::string_view entry(name, strnlen(name, 10));
      if(entry.empty()) break;
      const std::size_t size = le32(rom, rec + 12);
      if(entry == wanted) {
        if(offset > rom.size() || size > rom.size() - offset) return std::nullopt;
        return RomEntry{offset, size};
      }
      offset += (size + 15U) & ~std::size_t{15};
      if(offset > rom.size()) break;
    }
  }
  return std::nullopt;
}

[[nodiscard]] std::optional<std::vector<std::uint8_t>> gunzip(std::span<const std::uint8_t> in) {
  z_stream z{};
  if(inflateInit2(&z, 15 + 16) != Z_OK) return std::nullopt;
  std::vector<std::uint8_t> out(256U * 1024U);
  z.next_in = const_cast<Bytef*>(in.data());
  z.avail_in = static_cast<uInt>(in.size());
  int status = Z_OK;
  while(status == Z_OK) {
    if(z.total_out == out.size()) {
      if(out.size() >= kMaxProgramBytes) break;
      out.resize(std::min(out.size() * 2, kMaxProgramBytes));
    }
    z.next_out = out.data() + z.total_out;
    z.avail_out = static_cast<uInt>(out.size() - z.total_out);
    status = inflate(&z, Z_NO_FLUSH);
  }
  const auto produced = static_cast<std::size_t>(z.total_out);
  inflateEnd(&z);
  if(status != Z_STREAM_END || produced == 0) return std::nullopt;
  out.resize(produced);
  return out;
}

struct Voice {
  double left{}, right{}, pitch{};
  std::uint16_t adsr1{}, adsr2{};
  bool reverb{};
};

struct Bank {
  std::vector<Voice> voices;
  std::span<const std::uint8_t> adpcm;
};

// The logo bank is an SShd header whose file 7 is a sound-effect table:
// u16 master volume, u16 0, u16 count-1, then 0x40-byte entries from +0x20,
// each opening with SPU2 voice registers VOLL, VOLR, PITCH, (fine), ADSR1,
// ADSR2, then flags (0x80 at +0xE routes the voice to the reverb unit).
// The ADPCM body follows the table, starting with its silent lead-in block.
[[nodiscard]] std::optional<Bank> parse_bank(std::span<const std::uint8_t> program) {
  static constexpr std::array<std::uint8_t, 4> kMagic{'S', 'S', 'h', 'd'};
  for(std::size_t at = 12; at + 4 <= program.size(); at += 4) {
    if(!std::equal(kMagic.begin(), kMagic.end(), program.begin() + static_cast<std::ptrdiff_t>(at))) continue;
    const std::size_t base = at - 12;
    if(base + 0x80 > program.size()) return std::nullopt;
    const std::size_t body_size = le32(program, base + 4);
    const std::uint32_t table_rel = le32(program, base + 0x10 + 7 * 4);
    if(table_rel == 0xFFFFFFFFU || base + table_rel + 0x20 > program.size()) return std::nullopt;
    const std::size_t table = base + table_rel;
    const std::size_t count = static_cast<std::size_t>(le16(program, table + 4)) + 1;
    if(count > 32 || table + 0x20 + count * 0x40 > program.size()) return std::nullopt;
    Bank bank;
    for(std::size_t i = 0; i < count; ++i) {
      const std::size_t e = table + 0x20 + i * 0x40;
      Voice v;
      v.left = le16(program, e + 0) / 32767.0;
      v.right = le16(program, e + 2) / 32767.0;
      v.pitch = le16(program, e + 4) / 4096.0;
      v.adsr1 = le16(program, e + 8);
      v.adsr2 = le16(program, e + 10);
      v.reverb = (program[e + 14] & 0x80U) != 0;
      if(v.pitch > 0.0) bank.voices.push_back(v);
    }
    std::size_t body = (table + 0x20 + count * 0x40 + 15U) & ~std::size_t{15};
    while(body + 16 <= program.size() &&
          std::all_of(program.begin() + static_cast<std::ptrdiff_t>(body),
                      program.begin() + static_cast<std::ptrdiff_t>(body + 16), [](std::uint8_t b) { return b == 0; }))
      body += 16;
    if(body < 16) return std::nullopt;
    body -= 16;
    if(body_size == 0 || body + body_size > program.size() || bank.voices.empty()) return std::nullopt;
    bank.adpcm = program.subspan(body, body_size);
    return bank;
  }
  return std::nullopt;
}

// SPU-ADPCM: 16-byte blocks {shift|filter<<4, flags, 14 data bytes}; flag
// bit 0 ends the sample.
[[nodiscard]] std::vector<double> decode_adpcm(std::span<const std::uint8_t> data) {
  static constexpr std::array<std::array<int, 2>, 5> kFilter{{{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}}};
  std::vector<double> out;
  int h1 = 0, h2 = 0;
  for(std::size_t b = 0; b + 16 <= data.size(); b += 16) {
    const int shift = data[b] & 15;
    const auto& f = kFilter[std::min(data[b] >> 4, 4)];
    for(std::size_t j = 2; j < 16; ++j) {
      for(int nib : {data[b + j] & 15, data[b + j] >> 4}) {
        int s = static_cast<std::int16_t>(static_cast<std::uint16_t>(nib << 12)) >> shift;
        s += (h1 * f[0] + h2 * f[1] + 32) >> 6;
        s = std::clamp(s, -32768, 32767);
        out.push_back(s);
        h2 = h1;
        h1 = s;
      }
    }
    if(data[b + 1] & 1U) break;
  }
  return out;
}

// SPU2 ADSR envelope, one step per output sample (48 kHz).
class Envelope {
public:
  Envelope(std::uint16_t a1, std::uint16_t a2) noexcept
      : attack_exp_(a1 >> 15), attack_(static_cast<int>((a1 >> 8) & 0x7F)), decay_(static_cast<int>(((a1 >> 4) & 0xF) << 2)),
        sustain_level_(static_cast<int>(((a1 & 0xF) + 1) * 0x800)), sustain_exp_(a2 >> 15), sustain_dec_((a2 >> 14) & 1),
        sustain_(static_cast<int>((a2 >> 6) & 0x7F)) {}
  [[nodiscard]] double next() noexcept {
    int cycles = 1, step = 0;
    switch(phase_) {
    case 0: rate(attack_, false, attack_exp_, cycles, step); break;
    case 1: rate(decay_, true, true, cycles, step); break;
    default: rate(sustain_, sustain_dec_, sustain_exp_, cycles, step); break;
    }
    if(++counter_ >= cycles) {
      counter_ = 0;
      level_ = std::clamp(level_ + step, 0, 0x7FFF);
      if(phase_ == 0 && level_ >= 0x7FFF) phase_ = 1;
      else if(phase_ == 1 && level_ <= sustain_level_) phase_ = 2;
    }
    return level_ / 32767.0;
  }

private:
  void rate(int r, bool decrease, bool exponential, int& cycles, int& step) const noexcept {
    const int shift = r >> 2;
    step = decrease ? -8 + (r & 3) : 7 - (r & 3);
    cycles = 1 << std::max(0, shift - 11);
    step <<= std::max(0, 11 - shift);
    if(exponential && !decrease && level_ > 0x6000) cycles *= 4;
    if(exponential && decrease) step = (step * level_) >> 15;
  }
  bool attack_exp_;
  int attack_, decay_, sustain_level_;
  bool sustain_exp_, sustain_dec_;
  int sustain_;
  int phase_{0}, counter_{0}, level_{0};
};

// SPU2 reverb (nocash psx-spx formula) with the "Studio Large" preset, run at
// half rate (24 kHz) like the hardware. Offsets are in 8-byte units.
std::vector<std::array<double, 2>> studio_large_reverb(const std::vector<std::array<double, 2>>& in) {
  static constexpr std::array<std::uint16_t, 32> kPreset{
      0x00E3, 0x00A9, 0x6F60, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xA680, 0x5680, 0x52C0, 0x0DFB,
      0x0B58, 0x0D09, 0x0A3C, 0x0BD9, 0x0973, 0x0B59, 0x08DA, 0x08D9, 0x05E9, 0x07EC, 0x04B0,
      0x06EF, 0x03D2, 0x05EA, 0x031D, 0x031C, 0x0238, 0x0154, 0x00AA, 0x8000, 0x8000};
  enum : std::size_t { dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2, mLSAME, mRSAME,
                       mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF, mLCOMB3, mRCOMB3,
                       mLCOMB4, mRCOMB4, dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2, vLIN, vRIN };
  const auto vol = [](std::size_t r) { return static_cast<std::int16_t>(kPreset[r]) / 32768.0; };
  const auto adr = [](std::size_t r) { return static_cast<long>(kPreset[r]) * 4L; };
  const long size = 0x6FE0 / 2;
  std::vector<double> buf(static_cast<std::size_t>(size), 0.0);
  long p = 0;
  const auto at = [&](long a) -> double& { return buf[static_cast<std::size_t>(((p + a) % size + size) % size)]; };
  const auto sat = [](double v) { return std::clamp(v, -32768.0, 32767.0); };
  std::vector<std::array<double, 2>> out(in.size(), {0.0, 0.0});
  for(std::size_t i = 0; i + 1 < in.size(); i += 2) {
    const double lin = vol(vLIN) * 0.5 * (in[i][0] + in[i + 1][0]);
    const double rin = vol(vRIN) * 0.5 * (in[i][1] + in[i + 1][1]);
    const auto reflect = [&](double input, std::size_t m, std::size_t d) {
      const double prev = at(adr(m) - 1);
      at(adr(m)) = sat((input + at(adr(d)) * vol(vWALL) - prev) * vol(vIIR) + prev);
    };
    reflect(lin, mLSAME, dLSAME);
    reflect(rin, mRSAME, dRSAME);
    reflect(lin, mLDIFF, dRDIFF);
    reflect(rin, mRDIFF, dLDIFF);
    std::array<double, 2> o{};
    const std::array<std::array<std::size_t, 6>, 2> side{{{mLCOMB1, mLCOMB2, mLCOMB3, mLCOMB4, mLAPF1, mLAPF2},
                                                          {mRCOMB1, mRCOMB2, mRCOMB3, mRCOMB4, mRAPF1, mRAPF2}}};
    for(std::size_t s = 0; s < 2; ++s) {
      const auto& r = side[s];
      double v = vol(vCOMB1) * at(adr(r[0])) + vol(vCOMB2) * at(adr(r[1])) + vol(vCOMB3) * at(adr(r[2])) +
                 vol(vCOMB4) * at(adr(r[3]));
      double t = at(adr(r[4]) - adr(dAPF1));
      v -= vol(vAPF1) * t;
      at(adr(r[4])) = sat(v);
      v = v * vol(vAPF1) + t;
      t = at(adr(r[5]) - adr(dAPF2));
      v -= vol(vAPF2) * t;
      at(adr(r[5])) = sat(v);
      v = v * vol(vAPF2) + t;
      o[s] = v;
    }
    out[i] = o;
    out[i + 1] = o;
    p = (p + 1) % size;
  }
  return out;
}

void put16(std::vector<std::uint8_t>& w, std::uint16_t v) { w.push_back(v & 0xFF); w.push_back(v >> 8); }
void put32(std::vector<std::uint8_t>& w, std::uint32_t v) { put16(w, v & 0xFFFF); put16(w, v >> 16); }

[[nodiscard]] std::optional<std::vector<std::uint8_t>> read_file(const fs::path& path, std::size_t max_bytes) {
  std::error_code error;
  const auto size = fs::file_size(path, error);
  if(error || size < kBiosMinBytes || size > max_bytes) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if(!in) return std::nullopt;
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  if(!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return std::nullopt;
  return bytes;
}

[[nodiscard]] fs::path utf8_path(std::string_view text) {
  return fs::path(std::u8string(text.begin(), text.end()));
}

[[nodiscard]] std::string trim(std::string_view s) {
  const auto b = s.find_first_not_of(" \t\r\n");
  if(b == std::string_view::npos) return {};
  const auto e = s.find_last_not_of(" \t\r\n");
  return std::string(s.substr(b, e - b + 1));
}

[[nodiscard]] bool is_ps2_bios(const fs::path& path) {
  const auto bytes = read_file(path, kBiosMaxBytes);
  return bytes && find_rom_file(*bytes, "PS2LOGO").has_value();
}

} // namespace

std::optional<std::vector<std::uint8_t>> extract_ps2_logo_program(std::span<const std::uint8_t> bios) {
  const auto entry = find_rom_file(bios, "PS2LOGO");
  if(!entry) return std::nullopt;
  const auto module = bios.subspan(entry->offset, entry->size);
  for(std::size_t i = 0; i + 3 <= module.size(); ++i) {
    if(module[i] != 0x1F || module[i + 1] != 0x8B || module[i + 2] != 0x08) continue;
    if(auto program = gunzip(module.subspan(i))) return program;
  }
  return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> render_ps2_logo_sound_wav(std::span<const std::uint8_t> logo_program) {
  const auto bank = parse_bank(logo_program);
  if(!bank) return std::nullopt;
  const auto sample = decode_adpcm(bank->adpcm);
  if(sample.size() < 64) return std::nullopt;
  const std::size_t frames = static_cast<std::size_t>(kSeconds * kRate);
  std::vector<std::array<double, 2>> dry(frames, {0.0, 0.0}), send(frames, {0.0, 0.0});
  for(const auto& v : bank->voices) {
    Envelope env(v.adsr1, v.adsr2);
    const double step = v.pitch * kPitchClock;
    for(std::size_t i = 0; i < frames; ++i) {
      const double pos = static_cast<double>(i) * step;
      const auto idx = static_cast<std::size_t>(pos);
      if(idx + 1 >= sample.size()) break;
      const double frac = pos - static_cast<double>(idx);
      const double x = (sample[idx] * (1.0 - frac) + sample[idx + 1] * frac) * env.next();
      dry[i][0] += x * v.left;
      dry[i][1] += x * v.right;
      if(v.reverb) {
        send[i][0] += x * v.left;
        send[i][1] += x * v.right;
      }
    }
  }
  const auto wet = studio_large_reverb(send);
  double peak = 1.0;
  for(std::size_t i = 0; i < frames; ++i)
    for(std::size_t c = 0; c < 2; ++c) {
      dry[i][c] += wet[i][c] * kWetLevel;
      peak = std::max(peak, std::abs(dry[i][c]));
    }
  // Normalise to -3 dBFS; the overlay applies the user's effects volume.
  const double gain = 0.707 * 32767.0 / peak;
  std::vector<std::uint8_t> wav;
  const auto data_bytes = static_cast<std::uint32_t>(frames * 4);
  wav.reserve(44 + data_bytes);
  for(char c : std::string_view("RIFF")) wav.push_back(static_cast<std::uint8_t>(c));
  put32(wav, 36 + data_bytes);
  for(char c : std::string_view("WAVEfmt ")) wav.push_back(static_cast<std::uint8_t>(c));
  put32(wav, 16); put16(wav, 1); put16(wav, 2); put32(wav, kRate); put32(wav, kRate * 4); put16(wav, 4); put16(wav, 16);
  for(char c : std::string_view("data")) wav.push_back(static_cast<std::uint8_t>(c));
  put32(wav, data_bytes);
  for(const auto& f : dry)
    for(double s : f) put16(wav, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(std::clamp(s * gain, -32768.0, 32767.0)))));
  return wav;
}

std::optional<fs::path> find_ps2_bios(std::span<const fs::path> pcsx2_data_directories) {
  std::error_code error;
  if(const char* env = std::getenv("OPENXMB_PS2_BIOS"); env && *env) {
    const fs::path chosen = utf8_path(env);
    if(fs::is_regular_file(chosen, error) && is_ps2_bios(chosen)) return chosen;
    if(fs::is_directory(chosen, error))
      for(const auto& item : fs::directory_iterator(chosen, fs::directory_options::skip_permission_denied, error))
        if(item.is_regular_file(error) && is_ps2_bios(item.path())) return item.path();
  }
  for(const auto& dir : pcsx2_data_directories) {
    fs::path folder = dir / "bios";
    std::string configured;
    std::ifstream ini(dir / "inis/PCSX2.ini");
    std::string line, section;
    while(std::getline(ini, line)) {
      const auto text = trim(line);
      if(text.size() > 2 && text.front() == '[' && text.back() == ']') { section = text.substr(1, text.size() - 2); continue; }
      const auto eq = text.find('=');
      if(eq == std::string::npos) continue;
      const auto key = trim(std::string_view(text).substr(0, eq));
      const auto value = trim(std::string_view(text).substr(eq + 1));
      if(section == "Folders" && key == "Bios" && !value.empty()) {
        const fs::path p = utf8_path(value);
        folder = p.is_absolute() ? p : dir / p;
      } else if(section == "Filenames" && key == "BIOS") {
        configured = value;
      }
    }
    if(!configured.empty() && is_ps2_bios(folder / utf8_path(configured))) return folder / utf8_path(configured);
    if(!fs::is_directory(folder, error)) continue;
    std::vector<fs::path> files;
    for(const auto& item : fs::directory_iterator(folder, fs::directory_options::skip_permission_denied, error))
      if(item.is_regular_file(error)) files.push_back(item.path());
    std::ranges::sort(files);
    for(const auto& file : files)
      if(is_ps2_bios(file)) return file;
  }
  return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> load_ps2_logo_sound_wav(std::span<const fs::path> pcsx2_data_directories) {
  static std::mutex mutex;
  static std::map<fs::path, std::vector<std::uint8_t>> cache;
  const auto bios = find_ps2_bios(pcsx2_data_directories);
  if(!bios) return std::nullopt;
  std::scoped_lock lock(mutex);
  if(const auto hit = cache.find(*bios); hit != cache.end()) return hit->second;
  const auto bytes = read_file(*bios, kBiosMaxBytes);
  if(!bytes) return std::nullopt;
  const auto program = extract_ps2_logo_program(*bytes);
  if(!program) return std::nullopt;
  auto wav = render_ps2_logo_sound_wav(*program);
  if(!wav) return std::nullopt;
  cache.emplace(*bios, *wav);
  return wav;
}

} // namespace openxmb::xmb
