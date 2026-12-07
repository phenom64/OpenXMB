#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace openxmb::desktop::signature {

// Streaming SHA-512 (FIPS 180-4). Used to check downloaded update files.
class Sha512 {
public:
  Sha512();
  void update(const void* data, std::size_t size);
  void update(std::string_view text) { update(text.data(), text.size()); }
  [[nodiscard]] std::array<std::uint8_t, 64> finish();

private:
  void block(const std::uint8_t* data);
  std::array<std::uint64_t, 8> state_{};
  std::array<std::uint8_t, 128> buffer_{};
  std::size_t used_{};
  std::uint64_t length_{};
};
[[nodiscard]] std::array<std::uint8_t, 64> sha512(std::string_view data);
// Lower-case hex of a file's SHA-512, or nullopt if it cannot be read.
[[nodiscard]] std::optional<std::string> sha512_file(const std::filesystem::path& file);
[[nodiscard]] std::string to_hex(const std::uint8_t* data, std::size_t size);

// Ed25519 (RFC 8032) verification only; OpenXMB never holds a signing key.
[[nodiscard]] bool ed25519_verify(const std::array<std::uint8_t, 64>& signature, std::string_view message,
                                  const std::array<std::uint8_t, 32>& public_key);

[[nodiscard]] std::optional<std::string> base64_decode(std::string_view text);

// minisign keys and signatures ("Ed" algorithm, created with minisign -S -l
// or scripts/ci/update_manifest.py). Both the file signature and the global
// signature over the trusted comment must verify.
struct MinisignKey {
  std::array<std::uint8_t, 8> id{};
  std::array<std::uint8_t, 32> key{};
};
// Accepts a .pub file or just its base64 line.
[[nodiscard]] std::optional<MinisignKey> parse_minisign_key(std::string_view text);
struct MinisignResult {
  bool valid{};
  std::string trusted_comment;
};
[[nodiscard]] MinisignResult minisign_verify(const MinisignKey& key, std::string_view message, std::string_view signature_file);

} // namespace openxmb::desktop::signature
