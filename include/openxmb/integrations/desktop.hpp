#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <memory>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::integrations {

struct Result {
  bool success{};
  std::string message;
  explicit operator bool() const noexcept { return success; }
};

struct ProcessResult {
  bool success{};
  std::int64_t process_id{-1};
  std::string message;
  explicit operator bool() const noexcept { return success; }
};

enum class ProcessStopMode { request_close, force_stop };
enum class ProcessState { running, exited, unknown };
struct ProcessObservation {
  ProcessState state{ProcessState::unknown};
  std::optional<int> exit_code;
  std::string message;
  // Windows creation identity or Linux /proc start ticks for the owned child.
  // Zero means unavailable; never substitute a query against a bare PID.
  std::uint64_t process_creation{};
};
struct OwnedProcessLaunch;
// A capability for one process actually launched by OpenXMB. Copies share the
// same native identity and cached exit observation; there is no PID adoption.
class OwnedProcess {
public:
  struct State;
  [[nodiscard]] std::int64_t id() const noexcept;
  [[nodiscard]] ProcessObservation observe() const;
  [[nodiscard]] Result stop(ProcessStopMode mode = ProcessStopMode::request_close) const;
private:
  explicit OwnedProcess(std::shared_ptr<State> state);
  std::shared_ptr<State> state_;
  friend OwnedProcessLaunch launch_owned_process(const std::vector<std::string>&, const std::filesystem::path&, const std::map<std::string,std::string>&, const std::vector<std::uintptr_t>&);
};
struct OwnedProcessLaunch {
  std::shared_ptr<OwnedProcess> process;
  std::string message;
  explicit operator bool() const noexcept { return bool(process); }
};
// Overrides affect only this child; an empty map inherits the environment
// unchanged. Empty values set an empty variable. Names are ASCII identifiers
// (128 bytes), values UTF-8 without NUL (32768 bytes); max 64 entries/256 KiB.
// Windows names merge case-insensitively; conflicting case variants fail.
// Windows may pass up to 16 explicitly selected file handles. They are duplicated
// for this child only; unrelated inheritable handles are excluded. Other
// platforms reject a nonempty handle list. Caller handles remain caller-owned.
[[nodiscard]] OwnedProcessLaunch launch_owned_process(const std::vector<std::string>& arguments,
                                                       const std::filesystem::path& working_directory = {},
                                                       const std::map<std::string,std::string>& environment_overrides = {},
                                                       const std::vector<std::uintptr_t>& inherited_handles = {});

// Arguments are passed directly to the program; no command shell is involved.
// Hands a steam:// or discord:// link to its registered handler (the
// service's own client). Other schemes are refused.
[[nodiscard]] Result open_client_link(std::string_view uri);
[[nodiscard]] ProcessResult launch_process(const std::vector<std::string>& arguments,
                                           const std::filesystem::path& working_directory = {});
[[nodiscard]] Result stop_process(std::int64_t process_id);
[[nodiscard]] std::optional<int> process_exit_status(std::int64_t process_id);
[[nodiscard]] std::optional<std::filesystem::path> find_executable(std::string_view name);
[[nodiscard]] std::filesystem::path executable_path();
[[nodiscard]] std::filesystem::path user_data_directory();

[[nodiscard]] Result validate_browser_url(std::string_view url);
// Resolve an address/search entry without invoking a shell or external browser.
[[nodiscard]] std::string browser_address_url(std::string_view text,std::string_view search_engine="duckduckgo");
struct BrowserSession {
  std::int64_t process_id{-1};
  bool dedicated_window{};
  std::string url;
  std::uintptr_t return_window{};
  std::shared_ptr<void> native_input;
  bool embedded_view{};
  std::filesystem::path state_file;
  // Keeps the Windows helper handle alive until its exit has been observed.
  std::shared_ptr<void> native_process;
};
struct BrowserPage {
  std::string title,url,hover;
  bool loading{},address_requested{};
  bool back{},forward{},ready{},options_requested{};
  std::string error,status;
  std::uint64_t edit_token{};
  bool edit_requested{},edit_password{},edit_multiline{};
  std::string edit_value,edit_label;
  // The "freeze" command captures the page to browser_snapshot_path(). The
  // token changes after every attempt; snapshot_ok says whether it succeeded.
  std::uint64_t snapshot_token{};
  bool snapshot_ok{};
};
[[nodiscard]] std::filesystem::path browser_snapshot_path(const BrowserSession& session);
[[nodiscard]] BrowserPage browser_page(const BrowserSession& session);
[[nodiscard]] Result browser_view_command(BrowserSession& session,std::string_view command,std::string_view value={});
enum class BrowserControl {
  pointer, click, context_click, scroll, tab, reverse_tab, back, forward,
  confirm, escape, address_bar, text, return_to_shell
};
struct BrowserInput {
  BrowserControl control{BrowserControl::pointer};
  // Pointer coordinates are normalized to the browser client area. Scroll uses y.
  double x{0.5};
  double y{0.5};
  std::string text;
};
[[nodiscard]] Result browser_input(BrowserSession& session, const BrowserInput& input);
[[nodiscard]] Result open_browser(std::string_view url, BrowserSession& session,
                                  const std::filesystem::path& profile_directory = {});
[[nodiscard]] Result close_browser(BrowserSession& session);
[[nodiscard]] Result capture_screenshot(const std::filesystem::path& destination);
[[nodiscard]] Result set_autostart(bool enabled, const std::filesystem::path& executable,
                                  const std::filesystem::path& configuration_root = {});
[[nodiscard]] bool autostart_enabled(const std::filesystem::path& configuration_root = {});

struct Preferences {
  std::string browser_url{"https://www.wikipedia.org/"};
  std::filesystem::path core;
  std::filesystem::path content;
};
[[nodiscard]] Preferences load_preferences(const std::filesystem::path& directory = {});
[[nodiscard]] Result save_preferences(const Preferences& preferences,
                                      const std::filesystem::path& directory = {});
// Directories searched for libretro cores, in priority order: OPENXMB_CORE_DIR
// (PATH-style list), OpenXMB's own data, the selected RetroArch's cores folder
// and each platform's usual RetroArch/distribution locations.
[[nodiscard]] std::vector<std::filesystem::path> libretro_core_directories(
    const std::filesystem::path& retroarch_executable = {});
// Loadable cores for this platform only, de-duplicated across directories.
[[nodiscard]] std::vector<std::filesystem::path> discover_libretro_cores(
    const std::filesystem::path& retroarch_executable = {});
[[nodiscard]] ProcessResult launch_libretro(const std::filesystem::path& core,
                                           const std::filesystem::path& content = {});

} // namespace openxmb::integrations
