#include "openxmb/desktop/signature.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace openxmb::desktop::signature;

namespace {
void require(bool cond, const char* msg) {
  if(!cond) throw std::runtime_error(msg);
}

void test_sha512() {
  const auto empty = sha512("");
  require(to_hex(empty.data(), empty.size()) ==
              "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
              "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e",
          "SHA-512 empty vector mismatch");
  const auto abc = sha512("abc");
  require(to_hex(abc.data(), abc.size()) ==
              "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
          "SHA-512 abc vector mismatch");
}

void test_minisign_cross_check() {
  // Vector signed by scripts/ci/update_manifest.py (seed = 0x00..0x1f)
  constexpr std::string_view pub =
      "untrusted comment: OpenXMB update key\n"
      "RWTtQkLq1KxpSAOhB7/zzhC+HXDdGOdLwJln5NYwm6UNXx3chmQSVTG4\n";
  constexpr std::string_view sig =
      "untrusted comment: signature from OpenXMB update key\n"
      "RWTtQkLq1KxpSCglbblfkboPwyRB368u0edIKALoqwn1G1OvFhIfq0GOk4BeYMHSwB2tCwAKuey4RzfZHQLBxoOqnqnMuOE/2A4=\n"
      "trusted comment: timestamp:1700000000\tfile:openxmb-update-windows-x86_64.json\tversion:0.4.0-beta.5\n"
      "JJQYDHHUNfyOazRQCBqgMmsEAQZuLEj+qZQcu0Odaf49uXjXxLemtGvyzwdMre5slc0yyHh3CJZQplHYd/kaAg==\n";
  constexpr std::string_view msg =
      "{\"format\":1,\"version\":\"0.4.0-beta.5\",\"prerelease\":true,\"platform\":\"windows-x86_64\",\"notes\":\"Bug fixes\","
      "\"full\":{\"url\":\"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/OpenXMB-0.4.0-beta.5-windows-x86_64.zip\","
      "\"size\":1234,\"sha512\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"},\"deltas\":[]}\n";

  const auto key = parse_minisign_key(pub);
  require(key.has_value(), "minisign public key failed to parse");

  const auto ok = minisign_verify(*key, msg, sig);
  require(ok.valid, "valid minisign signature from update_manifest.py failed to verify");
  require(ok.trusted_comment.find("version:0.4.0-beta.5") != std::string::npos, "trusted comment missing");

  // Tampered message must fail
  std::string tampered_msg(msg);
  tampered_msg[12] = '2';
  require(!minisign_verify(*key, tampered_msg, sig).valid, "tampered message must be rejected");

  // Tampered trusted comment must fail global signature check
  std::string tampered_sig(sig);
  const auto at = tampered_sig.find("beta.5");
  require(at != std::string::npos, "expected version in trusted comment");
  tampered_sig[at + 5] = '9';
  require(!minisign_verify(*key, msg, tampered_sig).valid, "tampered trusted comment must be rejected");

  // Wrong public key must fail
  auto wrong_key = *key;
  wrong_key.key[0] ^= 0x01;
  require(!minisign_verify(wrong_key, msg, sig).valid, "signature must fail under wrong public key");
}
} // namespace

int main() {
  try {
    test_sha512();
    test_minisign_cross_check();
    std::cout << "Signature & minisign verification tests passed\n";
    return 0;
  } catch(const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
