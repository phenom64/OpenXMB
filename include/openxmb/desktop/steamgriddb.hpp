#pragma once

#include "openxmb/desktop/http.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::desktop {
enum class SteamGridDBRole { icon, horizontal_grid, logo, hero };
enum class SteamGridDBOverride { preserve_native, override_native };
struct SteamGridDBGame { std::uint64_t id{}; std::string name; bool exact_match{}; };
struct SteamGridDBAsset {
  std::uint64_t id{}, game_id{};
  SteamGridDBRole role{SteamGridDBRole::icon};
  std::string url, mime;
  unsigned width{}, height{};
};
// retry_later: the lookup failed for a transient reason (HTTP 429, a 5xx,
// a rejected key or no network) rather than a definitive answer. Automatic
// callers back off and try again instead of recording the game as attempted.
struct SteamGridDBSearchResult {
  bool success{}, from_cache{}, stale{};
  std::vector<SteamGridDBGame> games;
  std::string message;
  bool retry_later{};
  explicit operator bool() const noexcept { return success; }
};
struct SteamGridDBAssetsResult {
  bool success{}, from_cache{}, stale{};
  std::vector<SteamGridDBAsset> assets;
  std::string message;
  unsigned page{};
  bool has_more{}, retry_later{};
  explicit operator bool() const noexcept { return success; }
};
// Automatic identity. A Steam app ID is authoritative (official
// /games/steam endpoint). Otherwise exactly one search result must have the
// same match_title() key; ambiguous or approximate titles are never guessed.
struct SteamGridDBMatchQuery { std::string title; std::uint32_t steam_app_id{}; };
struct SteamGridDBMatchResult {
  bool success{}, from_cache{}, stale{}, by_steam_id{};
  SteamGridDBGame game;
  std::string message;
  bool retry_later{};
  explicit operator bool() const noexcept { return success; }
};
struct SteamGridDBDownloadResult {
  bool success{}, from_cache{}, used_native{};
  std::filesystem::path path;
  unsigned width{}, height{};
  std::string message;
  bool retry_later{};
  explicit operator bool() const noexcept { return success; }
};
// Call outside the render thread. Keys are passed transiently per request and
// never stored in this object or in cache files. Returned files retain native
// image dimensions/aspect; this backend never changes Library fields. Format
// signatures, container structure and header dimensions are checked before use;
// full compressed-image decoding remains the renderer's responsibility.
// Case/punctuation/trademark-insensitive comparison key: "Marvel's Spider-Man(TM)"
// and "marvels spider man" match; "&" equals "and"; apostrophes and dots join
// (S.T.A.L.K.E.R. is "stalker"); other punctuation separates words; non-ASCII
// bytes are kept verbatim.
[[nodiscard]] std::string steamgriddb_match_title(std::string_view title);
class SteamGridDB {
public:
  explicit SteamGridDB(std::filesystem::path cache_root, HttpTransport transport = http_get,
                      std::function<std::uint64_t()> clock = {});
  ~SteamGridDB();
  SteamGridDB(const SteamGridDB&) = delete;
  SteamGridDB& operator=(const SteamGridDB&) = delete;
  [[nodiscard]] SteamGridDBSearchResult search(const std::string& title, const std::string& api_key = {});
  [[nodiscard]] SteamGridDBMatchResult match(const SteamGridDBMatchQuery& query, const std::string& api_key = {});
  [[nodiscard]] SteamGridDBAssetsResult assets(std::uint64_t game_id, SteamGridDBRole role,
                                              const std::string& api_key = {}, unsigned page = 0);
  // Explicit game/asset IDs enable manual choices. Selection must be present
  // in the requested official result page; no undocumented asset-ID endpoint
  // or fuzzy match is used. Native preservation runs before any provider I/O.
  [[nodiscard]] SteamGridDBDownloadResult select(std::uint64_t game_id, std::uint64_t asset_id, SteamGridDBRole role,
    const std::filesystem::path& native_asset = {}, SteamGridDBOverride policy = SteamGridDBOverride::preserve_native,
    const std::string& api_key = {}, unsigned page = 0);
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace openxmb::desktop
