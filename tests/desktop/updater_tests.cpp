#include "openxmb/desktop/updater.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace openxmb::desktop;
using namespace openxmb::desktop::updater;
namespace fs = std::filesystem;

namespace {
void require(bool cond, const char* msg) {
  if(!cond) throw std::runtime_error(msg);
}

void test_semver_ordering() {
  const auto b4 = parse_semver("0.4.0-beta.4");
  const auto b5 = parse_semver("v0.4.0-beta.5");
  const auto b10 = parse_semver("0.4.0-beta.10");
  const auto rc1 = parse_semver("0.4.0-rc.1");
  const auto stable = parse_semver("0.4.0");
  const auto next = parse_semver("0.5.0");
  require(b4 && b5 && b10 && rc1 && stable && next, "valid semver failed to parse");
  require(*b4 < *b5, "beta.4 < beta.5");
  require(*b5 < *b10, "numeric prerelease ordering: beta.5 < beta.10");
  require(*b10 < *rc1, "beta.10 < rc.1");
  require(*rc1 < *stable, "prerelease < stable");
  require(*stable < *next, "0.4.0 < 0.5.0");
  require(!parse_semver("not-a-version").has_value(), "invalid semver accepted");
}

void test_channels_and_prerelease_fallback() {
  const std::string releases_list = R"([
    {"tag_name":"v0.4.0-beta.5","name":"OpenXMB 0.4.0 Beta 5","prerelease":true,"draft":false,"body":"Beta 5 fixes","published_at":"2026-12-08T00:00:00Z","assets":[
      {"name":"OpenXMB-0.4.0-beta.5-windows-x86_64.zip","size":123456,"browser_download_url":"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/OpenXMB-0.4.0-beta.5-windows-x86_64.zip"},
      {"name":"OpenXMB-0.4.0-beta.5-linux-x86_64.tar.gz","size":98765,"browser_download_url":"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/OpenXMB-0.4.0-beta.5-linux-x86_64.tar.gz"}
    ]},
    {"tag_name":"v0.4.0-beta.4","name":"OpenXMB 0.4.0 Beta 4","prerelease":true,"draft":false,"body":"Beta 4","assets":[]}
  ])";

  // 1. Default channel when NO stable release exists (404 on /releases/latest) must fall back to newest prerelease!
  HttpTransport prerelease_only = [&](const HttpRequest& req) {
    HttpResponse r;
    if(req.url.ends_with("/releases/latest")) { r.success = false; r.status = 404; return r; }
    if(req.url.find("/releases?") != std::string::npos) { r.success = true; r.status = 200; r.body = releases_list; return r; }
    r.status = 404;
    return r;
  };
  UpdateCheckOptions opts;
  opts.current_version = "0.4.0-beta.4";
  opts.platform = "windows-x86_64";
  opts.channel = UpdateChannel::default_channel;
  const auto fallback = check_for_system_update(opts, prerelease_only);
  require(fallback.ok && fallback.update_available && fallback.release, "Default channel must fall back to prerelease when no stable exists");
  require(fallback.release->version == "0.4.0-beta.5", "wrong fallback version");
  require(fallback.release->asset_name == "OpenXMB-0.4.0-beta.5-windows-x86_64.zip", "wrong windows asset");

  // 2. Same check when already on 0.4.0-beta.5 reports up to date
  opts.current_version = "0.4.0-beta.5";
  const auto up_to_date = check_for_system_update(opts, prerelease_only);
  require(up_to_date.ok && !up_to_date.update_available, "matching version must report up to date");

  // 3. Once a stable 0.4.0 release exists, Default picks 0.4.0 while Prerelease picks 0.5.0-beta.1
  const std::string stable_latest = R"({
    "tag_name":"v0.4.0","name":"OpenXMB 0.4.0","prerelease":false,"draft":false,"body":"Stable","assets":[
      {"name":"OpenXMB-0.4.0-linux-x86_64.tar.gz","size":5555,"browser_download_url":"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0/OpenXMB-0.4.0-linux-x86_64.tar.gz"}
    ]
  })";
  const std::string mixed_list = R"([
    {"tag_name":"v0.5.0-beta.1","name":"OpenXMB 0.5.0 Beta 1","prerelease":true,"draft":false,"assets":[
      {"name":"OpenXMB-0.5.0-beta.1-linux-x86_64.tar.gz","size":6666,"browser_download_url":"https://github.com/phenom64/OpenXMB/releases/download/v0.5.0-beta.1/OpenXMB-0.5.0-beta.1-linux-x86_64.tar.gz"}
    ]},
    {"tag_name":"v0.4.0","name":"OpenXMB 0.4.0","prerelease":false,"draft":false,"assets":[]}
  ])";
  HttpTransport mixed = [&](const HttpRequest& req) {
    HttpResponse r;
    if(req.url.ends_with("/releases/latest")) { r.success = true; r.status = 200; r.body = stable_latest; return r; }
    if(req.url.find("/releases?") != std::string::npos) { r.success = true; r.status = 200; r.body = mixed_list; return r; }
    return r;
  };
  opts.current_version = "0.4.0-beta.4";
  opts.platform = "linux-x86_64";
  opts.channel = UpdateChannel::default_channel;
  const auto def_res = check_for_system_update(opts, mixed);
  require(def_res.ok && def_res.update_available && def_res.release->version == "0.4.0", "Default channel should stop at stable 0.4.0 once stable ships");

  opts.channel = UpdateChannel::prerelease;
  const auto pre_res = check_for_system_update(opts, mixed);
  require(pre_res.ok && pre_res.update_available && pre_res.release->version == "0.5.0-beta.1", "Prerelease channel should track 0.5.0-beta.1");
}

void test_signed_manifest_and_rejection() {
  constexpr std::string_view pub =
      "untrusted comment: OpenXMB update key\n"
      "RWTtQkLq1KxpSAOhB7/zzhC+HXDdGOdLwJln5NYwm6UNXx3chmQSVTG4\n";
  constexpr std::string_view sig =
      "untrusted comment: signature from OpenXMB update key\n"
      "RWTtQkLq1KxpSCglbblfkboPwyRB368u0edIKALoqwn1G1OvFhIfq0GOk4BeYMHSwB2tCwAKuey4RzfZHQLBxoOqnqnMuOE/2A4=\n"
      "trusted comment: timestamp:1700000000\tfile:openxmb-update-windows-x86_64.json\tversion:0.4.0-beta.5\n"
      "JJQYDHHUNfyOazRQCBqgMmsEAQZuLEj+qZQcu0Odaf49uXjXxLemtGvyzwdMre5slc0yyHh3CJZQplHYd/kaAg==\n";
  constexpr std::string_view manifest =
      "{\"format\":1,\"version\":\"0.4.0-beta.5\",\"prerelease\":true,\"platform\":\"windows-x86_64\",\"notes\":\"Bug fixes\","
      "\"full\":{\"url\":\"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/OpenXMB-0.4.0-beta.5-windows-x86_64.zip\","
      "\"size\":1234,\"sha512\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"},\"deltas\":[]}\n";

  const std::string rel_json = R"([{
    "tag_name":"v0.4.0-beta.5","prerelease":true,"draft":false,"assets":[
      {"name":"openxmb-update-windows-x86_64.json","size":300,"browser_download_url":"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/openxmb-update-windows-x86_64.json"},
      {"name":"openxmb-update-windows-x86_64.json.minisig","size":250,"browser_download_url":"https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/openxmb-update-windows-x86_64.json.minisig"}
    ]
  }])";

  bool tamper = false;
  HttpTransport transport = [&](const HttpRequest& req) {
    HttpResponse r;
    r.success = true;
    r.status = 200;
    if(req.url.find("/releases?") != std::string::npos) r.body = rel_json;
    else if(req.url.ends_with(".minisig")) r.body = std::string(sig);
    else if(req.url.ends_with(".json")) {
      r.body = std::string(manifest);
      if(tamper) r.body[12] = '9';
    }
    return r;
  };

  UpdateCheckOptions opts;
  opts.current_version = "0.4.0-beta.4";
  opts.platform = "windows-x86_64";
  opts.channel = UpdateChannel::prerelease;
  opts.public_key = signature::parse_minisign_key(pub);
  opts.require_signature = true;

  const auto valid = check_for_system_update(opts, transport);
  require(valid.ok && valid.update_available && valid.release->manifest_verified, "valid signed manifest should verify");

  tamper = true;
  const auto invalid = check_for_system_update(opts, transport);
  require(!invalid.ok && invalid.error_code == UpdateErrorCode::verification_failed, "tampered signed manifest must fail with 8002F169");
}

void test_hash_rejection_on_download() {
  UpdateReleaseInfo rel;
  rel.version = "0.4.0-beta.5";
  rel.download_url = "https://github.com/phenom64/OpenXMB/releases/download/v0.4.0-beta.5/OpenXMB-0.4.0-beta.5-windows-x86_64.zip";
  rel.asset_name = "OpenXMB-0.4.0-beta.5-windows-x86_64.zip";
  rel.full_url = rel.download_url;
  rel.full_asset_name = rel.asset_name;
  rel.expected_sha512 = std::string(128, 'f');
  rel.full_sha512 = rel.expected_sha512;

  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const fs::path root = fs::temp_directory_path() / ("openxmb-upd-test-" + std::to_string(stamp));
  fs::create_directories(root);

  HttpTransport transport = [](const HttpRequest&) {
    HttpResponse r;
    r.success = true;
    r.status = 200;
    r.body = "corrupted zip payload";
    return r;
  };
  const auto staged = download_and_stage_update(rel, root / "install", root / "work", transport);
  fs::remove_all(root);
  require(!staged.ok && staged.error_code == UpdateErrorCode::verification_failed, "corrupted download must fail hash verification");
}
} // namespace

int main() {
  try {
    test_semver_ordering();
    test_channels_and_prerelease_fallback();
    test_signed_manifest_and_rejection();
    test_hash_rejection_on_download();
    std::cout << "System Update tests passed\n";
    return 0;
  } catch(const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
