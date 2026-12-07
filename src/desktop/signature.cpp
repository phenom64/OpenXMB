#include "openxmb/desktop/signature.hpp"

#include <cstring>
#include <fstream>
#include <vector>

// The Ed25519 field and group arithmetic follows TweetNaCl (Bernstein, van
// Gastel, Janssen, Lange, Schwabe, Smetsers), which is in the public domain.

namespace openxmb::desktop::signature {
namespace {
using u8 = std::uint8_t;
using u64 = std::uint64_t;
using i64 = std::int64_t;

constexpr std::array<u64, 80> K{
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538, 0x59f111f1b605d019,
    0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
    0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3,
    0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65, 0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
    0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
    0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b, 0xa2bfe8a14cf10364, 0xa81a664bbc423001,
    0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
    0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb,
    0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c, 0xd186b8c721c0c207,
    0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
    0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a,
    0x5fcb6fab3ad6faec, 0x6c44198c4a475817};

constexpr u64 rotr(u64 x, int c) { return (x >> c) | (x << (64 - c)); }

// ---- GF(2^255-19) as 16 signed 16-bit limbs ----
using gf = std::array<i64, 16>;
constexpr gf gf0{};
constexpr gf gf1{1};
constexpr gf D{0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203};
constexpr gf D2{0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406};
constexpr gf X{0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169};
constexpr gf Y{0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666};
constexpr gf I{0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};

void car(gf& o) {
  for(std::size_t i = 0; i < 16; ++i) {
    o[i] += i64{1} << 16;
    const i64 c = o[i] >> 16;
    if(i < 15) o[i + 1] += c - 1;
    else o[0] += 38 * (c - 1);
    o[i] -= c * 65536;
  }
}
void sel(gf& p, gf& q, int b) {
  const i64 c = ~(i64{b} - 1);
  for(std::size_t i = 0; i < 16; ++i) {
    const i64 t = c & (p[i] ^ q[i]);
    p[i] ^= t;
    q[i] ^= t;
  }
}
void pack25519(u8* o, const gf& n) {
  gf m{}, t = n;
  car(t);
  car(t);
  car(t);
  for(int j = 0; j < 2; ++j) {
    m[0] = t[0] - 0xffed;
    for(std::size_t i = 1; i < 15; ++i) {
      m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
      m[i - 1] &= 0xffff;
    }
    m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
    const int b = static_cast<int>((m[15] >> 16) & 1);
    m[14] &= 0xffff;
    sel(t, m, 1 - b);
  }
  for(std::size_t i = 0; i < 16; ++i) {
    o[2 * i] = static_cast<u8>(t[i] & 0xff);
    o[2 * i + 1] = static_cast<u8>(t[i] >> 8);
  }
}
bool equal32(const u8* a, const u8* b) {
  unsigned d = 0;
  for(std::size_t i = 0; i < 32; ++i) d |= static_cast<unsigned>(a[i] ^ b[i]);
  return d == 0;
}
bool neq(const gf& a, const gf& b) {
  std::array<u8, 32> c{}, d{};
  pack25519(c.data(), a);
  pack25519(d.data(), b);
  return !equal32(c.data(), d.data());
}
u8 parity(const gf& a) {
  std::array<u8, 32> d{};
  pack25519(d.data(), a);
  return d[0] & 1;
}
void unpack25519(gf& o, const u8* n) {
  for(std::size_t i = 0; i < 16; ++i) o[i] = n[2 * i] + (i64{n[2 * i + 1]} << 8);
  o[15] &= 0x7fff;
}
void add_(gf& o, const gf& a, const gf& b) {
  for(std::size_t i = 0; i < 16; ++i) o[i] = a[i] + b[i];
}
void sub_(gf& o, const gf& a, const gf& b) {
  for(std::size_t i = 0; i < 16; ++i) o[i] = a[i] - b[i];
}
void mul(gf& o, const gf& a, const gf& b) {
  std::array<i64, 31> t{};
  for(std::size_t i = 0; i < 16; ++i)
    for(std::size_t j = 0; j < 16; ++j) t[i + j] += a[i] * b[j];
  for(std::size_t i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
  for(std::size_t i = 0; i < 16; ++i) o[i] = t[i];
  car(o);
  car(o);
}
void sq(gf& o, const gf& a) { mul(o, a, a); }
void inv(gf& o, const gf& in) {
  gf c = in;
  for(int a = 253; a >= 0; --a) {
    sq(c, c);
    if(a != 2 && a != 4) mul(c, c, in);
  }
  o = c;
}
void pow2523(gf& o, const gf& in) {
  gf c = in;
  for(int a = 250; a >= 0; --a) {
    sq(c, c);
    if(a != 1) mul(c, c, in);
  }
  o = c;
}

using point = std::array<gf, 4>;
void padd(point& p, const point& q) {
  gf a, b, c, d, t, e, f, g, h;
  sub_(a, p[1], p[0]);
  sub_(t, q[1], q[0]);
  mul(a, a, t);
  add_(b, p[0], p[1]);
  add_(t, q[0], q[1]);
  mul(b, b, t);
  mul(c, p[3], q[3]);
  mul(c, c, D2);
  mul(d, p[2], q[2]);
  add_(d, d, d);
  sub_(e, b, a);
  sub_(f, d, c);
  add_(g, d, c);
  add_(h, b, a);
  mul(p[0], e, f);
  mul(p[1], h, g);
  mul(p[2], g, f);
  mul(p[3], e, h);
}
void cswap(point& p, point& q, int b) {
  for(std::size_t i = 0; i < 4; ++i) sel(p[i], q[i], b);
}
void pack(u8* r, const point& p) {
  gf tx, ty, zi;
  inv(zi, p[2]);
  mul(tx, p[0], zi);
  mul(ty, p[1], zi);
  pack25519(r, ty);
  r[31] ^= static_cast<u8>(parity(tx) << 7);
}
void scalarmult(point& p, point& q, const u8* s) {
  p = {gf0, gf1, gf1, gf0};
  for(int i = 255; i >= 0; --i) {
    const int b = (s[i / 8] >> (i & 7)) & 1;
    cswap(p, q, b);
    padd(q, p);
    padd(p, p);
    cswap(p, q, b);
  }
}
void scalarbase(point& p, const u8* s) {
  point q{X, Y, gf1, gf{}};
  mul(q[3], X, Y);
  scalarmult(p, q, s);
}

constexpr std::array<i64, 32> L{0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                                0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10};
void modL(u8* r, std::array<i64, 64>& x) {
  for(std::size_t i = 63; i >= 32; --i) {
    i64 carry = 0;
    std::size_t j = i - 32;
    for(; j < i - 12; ++j) {
      x[j] += carry - 16 * x[i] * L[j - (i - 32)];
      carry = (x[j] + 128) >> 8;
      x[j] -= carry * 256;
    }
    x[j] += carry;
    x[i] = 0;
  }
  i64 carry = 0;
  for(std::size_t j = 0; j < 32; ++j) {
    x[j] += carry - (x[31] >> 4) * L[j];
    carry = x[j] >> 8;
    x[j] &= 255;
  }
  for(std::size_t j = 0; j < 32; ++j) x[j] -= carry * L[j];
  for(std::size_t i = 0; i < 32; ++i) {
    x[i + 1] += x[i] >> 8;
    r[i] = static_cast<u8>(x[i] & 255);
  }
}
void reduce(u8* r) {
  std::array<i64, 64> x{};
  for(std::size_t i = 0; i < 64; ++i) x[i] = r[i];
  std::memset(r, 0, 64);
  modL(r, x);
}
bool unpackneg(point& r, const u8* p) {
  gf t, chk, num, den, den2, den4, den6;
  r[2] = gf1;
  unpack25519(r[1], p);
  sq(num, r[1]);
  mul(den, num, D);
  sub_(num, num, r[2]);
  add_(den, r[2], den);
  sq(den2, den);
  sq(den4, den2);
  mul(den6, den4, den2);
  mul(t, den6, num);
  mul(t, t, den);
  pow2523(t, t);
  mul(t, t, num);
  mul(t, t, den);
  mul(t, t, den);
  mul(r[0], t, den);
  sq(chk, r[0]);
  mul(chk, chk, den);
  if(neq(chk, num)) mul(r[0], r[0], I);
  sq(chk, r[0]);
  mul(chk, chk, den);
  if(neq(chk, num)) return false;
  if(parity(r[0]) == (p[31] >> 7)) sub_(r[0], gf0, r[0]);
  mul(r[3], r[0], r[1]);
  return true;
}
// S must be below the group order, or the signature is malleable.
bool canonical_scalar(const u8* s) {
  for(std::size_t i = 32; i-- > 0;) {
    if(s[i] < L[i]) return true;
    if(s[i] > L[i]) return false;
  }
  return false;
}
} // namespace

Sha512::Sha512()
    : state_{0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
             0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179} {}

void Sha512::block(const u8* data) {
  std::array<u64, 80> w{};
  for(std::size_t i = 0; i < 16; ++i)
    for(std::size_t b = 0; b < 8; ++b) w[i] = (w[i] << 8) | data[i * 8 + b];
  for(std::size_t i = 16; i < 80; ++i) {
    const u64 s0 = rotr(w[i - 15], 1) ^ rotr(w[i - 15], 8) ^ (w[i - 15] >> 7);
    const u64 s1 = rotr(w[i - 2], 19) ^ rotr(w[i - 2], 61) ^ (w[i - 2] >> 6);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  auto s = state_;
  for(std::size_t i = 0; i < 80; ++i) {
    const u64 t1 = s[7] + (rotr(s[4], 14) ^ rotr(s[4], 18) ^ rotr(s[4], 41)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
    const u64 t2 = (rotr(s[0], 28) ^ rotr(s[0], 34) ^ rotr(s[0], 39)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
    s[7] = s[6];
    s[6] = s[5];
    s[5] = s[4];
    s[4] = s[3] + t1;
    s[3] = s[2];
    s[2] = s[1];
    s[1] = s[0];
    s[0] = t1 + t2;
  }
  for(std::size_t i = 0; i < 8; ++i) state_[i] += s[i];
}

void Sha512::update(const void* data, std::size_t size) {
  const auto* bytes = static_cast<const u8*>(data);
  length_ += size;
  while(size > 0) {
    const std::size_t take = std::min(size, buffer_.size() - used_);
    std::memcpy(buffer_.data() + used_, bytes, take);
    used_ += take;
    bytes += take;
    size -= take;
    if(used_ == buffer_.size()) {
      block(buffer_.data());
      used_ = 0;
    }
  }
}

std::array<u8, 64> Sha512::finish() {
  const u64 bits = length_ * 8;
  const u8 one = 0x80;
  update(&one, 1);
  const u8 zero = 0;
  while(used_ != 112) update(&zero, 1);
  std::array<u8, 16> size{};
  for(std::size_t i = 0; i < 8; ++i) size[15 - i] = static_cast<u8>(bits >> (8 * i));
  update(size.data(), size.size());
  std::array<u8, 64> out{};
  for(std::size_t i = 0; i < 8; ++i)
    for(std::size_t b = 0; b < 8; ++b) out[i * 8 + b] = static_cast<u8>(state_[i] >> (56 - 8 * b));
  return out;
}

std::array<u8, 64> sha512(std::string_view data) {
  Sha512 h;
  h.update(data);
  return h.finish();
}

std::string to_hex(const u8* data, std::size_t size) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string out;
  out.reserve(size * 2);
  for(std::size_t i = 0; i < size; ++i) {
    out.push_back(digits[data[i] >> 4]);
    out.push_back(digits[data[i] & 15]);
  }
  return out;
}

std::optional<std::string> sha512_file(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if(!in) return std::nullopt;
  Sha512 h;
  std::vector<char> buffer(1 << 16);
  while(in) {
    in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const auto got = in.gcount();
    if(got > 0) h.update(buffer.data(), static_cast<std::size_t>(got));
  }
  if(in.bad()) return std::nullopt;
  const auto digest = h.finish();
  return to_hex(digest.data(), digest.size());
}

bool ed25519_verify(const std::array<u8, 64>& sig, std::string_view message, const std::array<u8, 32>& public_key) {
  point q{};
  if(!canonical_scalar(sig.data() + 32) || !unpackneg(q, public_key.data())) return false;
  Sha512 h;
  h.update(sig.data(), 32);
  h.update(public_key.data(), 32);
  h.update(message);
  auto digest = h.finish();
  reduce(digest.data());
  point p{};
  scalarmult(p, q, digest.data());
  point base{};
  scalarbase(base, sig.data() + 32);
  padd(p, base);
  std::array<u8, 32> t{};
  pack(t.data(), p);
  return equal32(sig.data(), t.data());
}

std::optional<std::string> base64_decode(std::string_view text) {
  std::string out;
  unsigned value = 0;
  int bits = 0;
  std::size_t padding = 0;
  for(const char c : text) {
    int v;
    if(c >= 'A' && c <= 'Z') v = c - 'A';
    else if(c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if(c >= '0' && c <= '9') v = c - '0' + 52;
    else if(c == '+') v = 62;
    else if(c == '/') v = 63;
    else if(c == '=') {
      ++padding;
      continue;
    } else if(c == '\r' || c == '\n' || c == ' ') continue;
    else return std::nullopt;
    if(padding) return std::nullopt;
    value = (value << 6) | static_cast<unsigned>(v);
    bits += 6;
    if(bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((value >> bits) & 0xff));
    }
  }
  if(padding > 2) return std::nullopt;
  return out;
}

namespace {
// The first line that is neither empty nor a comment.
std::vector<std::string_view> lines(std::string_view text) {
  std::vector<std::string_view> out;
  while(!text.empty()) {
    const auto end = text.find('\n');
    auto line = text.substr(0, end);
    if(!line.empty() && line.back() == '\r') line.remove_suffix(1);
    out.push_back(line);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
  }
  return out;
}
} // namespace

std::optional<MinisignKey> parse_minisign_key(std::string_view text) {
  for(const auto line : lines(text)) {
    if(line.empty() || line.starts_with("untrusted comment:")) continue;
    const auto raw = base64_decode(line);
    if(!raw || raw->size() != 42 || (*raw)[0] != 'E' || (*raw)[1] != 'd') return std::nullopt;
    MinisignKey key;
    std::memcpy(key.id.data(), raw->data() + 2, 8);
    std::memcpy(key.key.data(), raw->data() + 10, 32);
    return key;
  }
  return std::nullopt;
}

MinisignResult minisign_verify(const MinisignKey& key, std::string_view message, std::string_view signature_file) {
  const auto all = lines(signature_file);
  std::vector<std::string_view> body;
  for(const auto line : all)
    if(!line.empty()) body.push_back(line);
  // untrusted comment, signature, trusted comment, global signature
  if(body.size() < 4 || !body[0].starts_with("untrusted comment:") || !body[2].starts_with("trusted comment: ")) return {};
  const auto raw = base64_decode(body[1]);
  // Only "Ed" (whole-message) signatures: "ED" needs BLAKE2b prehashing.
  if(!raw || raw->size() != 74 || (*raw)[0] != 'E' || (*raw)[1] != 'd') return {};
  if(std::memcmp(raw->data() + 2, key.id.data(), 8) != 0) return {};
  std::array<u8, 64> sig{};
  std::memcpy(sig.data(), raw->data() + 10, 64);
  if(!ed25519_verify(sig, message, key.key)) return {};
  const auto trusted = body[2].substr(17);
  const auto global = base64_decode(body[3]);
  if(!global || global->size() != 64) return {};
  std::array<u8, 64> global_sig{};
  std::memcpy(global_sig.data(), global->data(), 64);
  std::string signed_comment(reinterpret_cast<const char*>(sig.data()), sig.size());
  signed_comment += trusted;
  if(!ed25519_verify(global_sig, signed_comment, key.key)) return {};
  return {true, std::string(trusted)};
}

} // namespace openxmb::desktop::signature
