// Pure and offline checks for libretro core download/update. The transport is a
// fixture; nothing here touches the network.
#include "openxmb/desktop/libretro_cores.hpp"
#include "openxmb/desktop/runners.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
namespace fs = std::filesystem;
using namespace openxmb::desktop;
void require(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
std::string zip_of(const std::vector<std::pair<std::string, std::string>>& entries) {
  std::string bytes(1 << 20, '\0'); std::size_t used{}; auto* a = archive_write_new(); archive_write_set_format_zip(a);
  require(archive_write_open_memory(a, bytes.data(), bytes.size(), &used) == ARCHIVE_OK, "zip open");
  for (const auto& [name, data] : entries) {
    auto* e = archive_entry_new(); archive_entry_set_pathname(e, name.c_str()); archive_entry_set_filetype(e, AE_IFREG); archive_entry_set_perm(e, 0644); archive_entry_set_size(e, static_cast<la_int64_t>(data.size()));
    require(archive_write_header(a, e) == ARCHIVE_OK, "zip header");
    if (!data.empty()) require(archive_write_data(a, data.data(), data.size()) == static_cast<la_ssize_t>(data.size()), "zip data");
    archive_entry_free(e);
  }
  archive_write_close(a); archive_write_free(a); bytes.resize(used); return bytes;
}
std::string slurp(const fs::path& p) { std::ifstream in(p, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}}; }
std::string library_bytes(CorePlatform platform, const std::string& tag) {
  return (platform == CorePlatform::windows ? std::string("MZ") : platform == CorePlatform::gnu_linux ? std::string("\x7f" "ELF") : std::string("\xcf\xfa\xed\xfe")) + tag;
}
void pure_functions() {
  require(libretro_core_base_name("SNES9X_libretro") == "snes9x" && libretro_core_base_name("snes9x") == "snes9x" && libretro_core_base_name("mednafen_pce_fast") == "mednafen_pce_fast" && libretro_core_base_name("mesen-s") == "mesen-s", "core names must normalise");
  for (const char* bad : {"", "..", "a/b", "a\\b", "a b", "../x", "C:x", ".hidden", "a..b", "x\n"}) require(libretro_core_base_name(bad).empty(), "unsafe core name accepted");
  require(libretro_core_base_name(std::string(65, 'a')).empty(), "overlong core name accepted");
  require(libretro_core_file_name("snes9x", CorePlatform::windows) == "snes9x_libretro.dll" && libretro_core_file_name("Snes9x_libretro", CorePlatform::gnu_linux) == "snes9x_libretro.so" && libretro_core_file_name("snes9x", CorePlatform::macos) == "snes9x_libretro.dylib" && libretro_core_file_name("..", CorePlatform::windows).empty(), "core file names are per platform");
  const std::string root = "https://buildbot.libretro.com/nightly/";
  require(libretro_core_url("mgba", {CorePlatform::windows, CoreArch::x86_64}) == root + "windows/x86_64/latest/mgba_libretro.dll.zip", "Windows URL");
  require(libretro_core_url("mgba", {CorePlatform::gnu_linux, CoreArch::x86_64}) == root + "linux/x86_64/latest/mgba_libretro.so.zip", "Linux URL");
  require(libretro_core_url("mgba", {CorePlatform::macos, CoreArch::x86_64}) == root + "apple/osx/x86_64/latest/mgba_libretro.dylib.zip", "macOS Intel URL");
  require(libretro_core_url("mgba", {CorePlatform::macos, CoreArch::arm64}) == root + "apple/osx/arm64/latest/mgba_libretro.dylib.zip", "macOS Apple silicon URL");
  require(libretro_core_url("mgba", {CorePlatform::windows, CoreArch::arm64}).empty() && libretro_core_url("mgba", {CorePlatform::gnu_linux, CoreArch::unknown}).empty() && libretro_core_url("../mgba", {CorePlatform::windows, CoreArch::x86_64}).empty(), "unsupported targets and unsafe names must not produce URLs");
  require(libretro_core_info_archive_url() == "https://buildbot.libretro.com/assets/frontend/info.zip", "info archive URL");
  const auto infos = detail::read_zip_entries(zip_of({{"a_libretro.info", "display_name = \"A\"\n"}, {"b_libretro.info", "x"}}), {"a_libretro.info", "missing.info"});
  require(infos.size() == 1 && infos.at("a_libretro.info").find("\"A\"") != std::string::npos, "info archive entries are read by exact name only");
  require(detail::read_zip_entries("garbage", {"a"}).empty(), "garbage info archive");
  require(libretro_core_display_name("authors = \"x\"\ndisplay_name = \"Nintendo - SNES / SFC (Snes9x - Current)\"\r\ncorename = \"Snes9x\"\n") == "Nintendo - SNES / SFC (Snes9x - Current)", "display_name parsing");
  require(libretro_core_display_name("display_name = unquoted\n").empty() && libretro_core_display_name("").empty() && libretro_core_display_name("display_name = \"\"\n").empty() && libretro_core_display_name("display_name = \"a\x01 b\"\n").empty(), "malformed display names must be ignored");
  require(!recommended_libretro_core("a.sfc").value_or("").empty() && recommended_libretro_core("A.GBA") == "mgba" && recommended_libretro_core("a.nes") == "fceumm" && recommended_libretro_core("a.n64") == "mupen64plus_next", "recommended cores follow the matching table");
  require(!recommended_libretro_core("a.iso") && !recommended_libretro_core("a.cue") && !recommended_libretro_core("noextension"), "ambiguous content has no recommendation");
  for (const char* sample : {"a.nes", "a.sfc", "a.gb", "a.gba", "a.md", "a.32x", "a.pce", "a.n64", "a.nds", "a.a26", "a.a78", "a.lnx", "a.ngp", "a.ws", "a.vb", "a.pbp"})
    for (const auto& core : libretro_core_candidates(sample)) require(libretro_core_base_name(core) == core, "every table core must be a valid downloadable name");
}
void archive_rules(const fs::path& root) {
  fs::create_directories(root);
  const auto out = root / "out.bin";
  detail::extract_libretro_core_archive(zip_of({{"mgba_libretro.dll", "MZpayload"}}), "mgba_libretro.dll", out);
  require(slurp(out) == "MZpayload", "expected entry extracted");
  for (const auto& bad : {zip_of({{"other_libretro.dll", "MZ"}}), zip_of({{"../mgba_libretro.dll", "MZ"}}), zip_of({{"dir/mgba_libretro.dll", "MZ"}}), zip_of({{"mgba_libretro.dll", "MZ"}, {"extra.txt", "x"}}), zip_of({}), zip_of({{"mgba_libretro.dll", ""}}), std::string("not a zip at all"), std::string{}}) {
    fs::remove(out); bool refused = false;
    try { detail::extract_libretro_core_archive(bad, "mgba_libretro.dll", out); } catch (const std::runtime_error&) { refused = true; }
    require(refused && !fs::exists(root / "escape") && !fs::exists(root.parent_path() / "mgba_libretro.dll"), "hostile or malformed archive accepted");
  }
  auto truncated = zip_of({{"mgba_libretro.dll", std::string(4096, 'M')}}); truncated.resize(truncated.size() / 2);
  bool refused = false; try { detail::extract_libretro_core_archive(truncated, "mgba_libretro.dll", out); } catch (const std::runtime_error&) { refused = true; }
  require(refused, "truncated archive accepted");
  require(detail::looks_like_native_library("MZ\x90", CorePlatform::windows) && !detail::looks_like_native_library("\x7f" "ELF", CorePlatform::windows) && detail::looks_like_native_library("\x7f" "ELF", CorePlatform::gnu_linux) && !detail::looks_like_native_library("#!/bin/sh", CorePlatform::gnu_linux) && detail::looks_like_native_library("\xcf\xfa\xed\xfe", CorePlatform::macos) && !detail::looks_like_native_library("MZ", CorePlatform::macos), "native header check");
}
void installs(const fs::path& root) {
  const auto target = host_core_target();
  const auto platform = target.platform;
  const auto file = libretro_core_file_name("mgba", platform);
  const auto dir = root / "cores";
  std::vector<std::string> requested; std::map<std::string, HttpResponse> routes;
  const auto stub_target = CoreTarget{platform, target.arch == CoreArch::unknown ? CoreArch::x86_64 : target.arch};
  HttpTransport transport = [&](const HttpRequest& request) {
    requested.push_back(request.url);
    require(request.url.starts_with("https://buildbot.libretro.com/"), "download left the official host");
    require(request.max_bytes <= 256u * 1024 * 1024 && request.max_redirects <= 3, "request limits");
    const auto found = routes.find(request.url); return found == routes.end() ? HttpResponse{true, 404, {}, {}} : found->second;
  };
  const auto url = libretro_core_url("mgba", stub_target);
  require(!url.empty(), "host target must be supported by the buildbot for this test");
  routes[url] = {true, 200, zip_of({{file, library_bytes(platform, "v1")}}), {}};
  std::vector<std::string> stages;
  const auto first = install_libretro_core(dir, "mgba", stub_target, transport, [&](std::string_view stage, std::uint64_t, std::uint64_t) { stages.emplace_back(stage); return true; });
  require(bool(first) && first.path == dir / file && slurp(first.path) == library_bytes(platform, "v1"), "first install failed");
  require(first.title == "mgba" && libretro_core_title(first.path) == "mgba", "without an info file the title is the tidied core name");
  require(stages == std::vector<std::string>{"Downloading", "Verifying", "Installing", "Ready"}, "progress stages");
  require(!fs::exists(dir / (file + ".previous")), "no previous copy on a first install");
  require(installed_libretro_core_names(dir, platform) == std::vector<std::string>{"mgba"}, "installed names");
  // Update: the previous library survives beside the new one.
  routes[url] = {true, 200, zip_of({{file, library_bytes(platform, "v2")}}), {}};
  const auto second = install_libretro_core(dir, "MGBA_libretro", stub_target, transport);
  require(bool(second) && slurp(second.path) == library_bytes(platform, "v2") && slurp(dir / (file + ".previous")) == library_bytes(platform, "v1"), "update keeps the previous version");
  // Failures never disturb the installed core and leave no staging folders.
  const auto before = slurp(dir / file);
  routes[url] = {true, 200, zip_of({{file, "not a library"}}), {}};
  require(!install_libretro_core(dir, "mgba", stub_target, transport), "non-library payload installed");
  routes[url] = {true, 200, zip_of({{file, library_bytes(platform, "x")}, {"extra.bin", "x"}}), {}};
  require(!install_libretro_core(dir, "mgba", stub_target, transport), "multi-entry archive installed");
  routes[url] = {true, 200, "garbage", {}};
  require(!install_libretro_core(dir, "mgba", stub_target, transport), "garbage installed");
  routes.erase(url);
  const auto missing = install_libretro_core(dir, "mgba", stub_target, transport);
  require(!missing && missing.error.find("no build") != std::string::npos, "404 must explain the buildbot has no build");
  routes[url] = {false, 0, {}, "offline"};
  require(!install_libretro_core(dir, "mgba", stub_target, transport), "network failure installed");
  routes[url] = {true, 200, zip_of({{file, library_bytes(platform, "v3")}}), {}};
  require(!install_libretro_core(dir, "mgba", stub_target, transport, [](std::string_view, std::uint64_t, std::uint64_t) { return false; }), "cancel installed");
  require(slurp(dir / file) == before, "a failed update changed the installed core");
  for (const auto& entry : fs::directory_iterator(dir)) require(!entry.path().filename().string().starts_with(".stage-"), "staging folder left behind");
  require(!install_libretro_core(dir, "../evil", stub_target, transport) && !install_libretro_core(dir, "", stub_target, transport) && !install_libretro_core({}, "mgba", stub_target, transport) && !install_libretro_core(dir, "mgba", {platform, CoreArch::unknown}, transport), "invalid requests must be refused");
  // A stale staging folder from an interrupted install is cleaned up.
  fs::create_directories(dir / ".stage-old"); fs::last_write_time(dir / ".stage-old", fs::file_time_type::clock::now() - std::chrono::hours(3));
  routes[url] = {true, 200, zip_of({{file, library_bytes(platform, "v4")}}), {}};
  require(bool(install_libretro_core(dir, "mgba", stub_target, transport)) && !fs::exists(dir / ".stage-old"), "stale staging folder not pruned");
  // Batch: one failure does not stop the others; cancel stops the batch.
  const auto other = libretro_core_url("snes9x", stub_target);
  routes[other] = {true, 200, zip_of({{libretro_core_file_name("snes9x", platform), library_bytes(platform, "s")}}), {}};
  routes[libretro_core_info_archive_url()] = {true, 200, zip_of({{"mgba_libretro.info", "display_name = \"Nintendo - Game Boy Advance (mGBA)\"\n"}, {"unrelated_libretro.info", "display_name = \"Other\"\n"}}), {}};
  const auto batch = install_libretro_cores(dir, {"nope", "snes9x", "mgba"}, stub_target, transport);
  require(batch.done.size() == 2 && batch.failed.size() == 1 && !batch.cancelled && batch.failed.front().name == "nope", "batch install");
  require(batch.done[1].title == "Nintendo - Game Boy Advance (mGBA)" && batch.done[0].title == "snes9x" && libretro_core_title(dir / file) == batch.done[1].title, "display names come from one info archive fetch");
  routes[libretro_core_info_archive_url()] = {true, 500, {}, {}};
  require(install_libretro_cores(dir, {"mgba"}, stub_target, transport).done.size() == 1, "a failing info download must not fail the install");
  const auto cancelled = install_libretro_cores(dir, {"mgba", "snes9x"}, stub_target, transport, [](std::string_view, std::uint64_t, std::uint64_t) { return false; });
  require(cancelled.cancelled && cancelled.done.empty() && cancelled.failed.size() == 1, "batch cancel stops after the first core");
  require((installed_libretro_core_names(dir, platform) == std::vector<std::string>{"mgba", "snes9x"}), "installed names after batch");
}
int main() {
  const auto root = fs::temp_directory_path() / ("openxmb-core-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  try { pure_functions(); archive_rules(root / "archive"); installs(root); fs::remove_all(root); std::cout << "Libretro core download checks passed\n"; }
  catch (const std::exception& error) { std::error_code e; fs::remove_all(root, e); std::cerr << error.what() << '\n'; return 1; }
}
