#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openxmb::setup {

using Instant = std::chrono::system_clock::time_point;
// Pages in the order they are shown. Every page after Language moves on with
// a single Right; the device, games and online pages hold optional choices.
enum class Page { brand, company, language, controller, display, time_zone, date_time, user_name, games, online, summary, complete };
enum class Command { left, right, up, down, confirm, back, extra };

struct Language { std::string code, label; };
struct Zone {
    std::string id, cities;
    int standard_minutes{};
    bool observes_daylight{}, rules_available{};
    [[nodiscard]] std::string label() const;
};
struct CivilTime {
    int year{2000}, month{1}, day{1}, hour{}, minute{}, second{};
    bool operator==(const CivilTime&) const = default;
};
// One optional setting on a choice page. `options` are the stored values
// (written to the preference `key` on completion); `labels`, when present,
// are what the page shows for each value. `original` is the value in effect
// before setup, so unchanged choices are never re-applied.
struct Choice {
    std::string key, label, note;
    std::vector<std::string> options, labels;
    std::size_t selected{};
    std::string original;
    [[nodiscard]] const std::string& value() const;
    [[nodiscard]] const std::string& shown() const;
    [[nodiscard]] bool changed() const { return value()!=original; }
};
// Read-only facts a choice page reports, such as a detected controller.
struct Detail { std::string label, value; };
struct ChoicePage {
    std::vector<Detail> details;
    std::vector<Choice> choices;
    std::size_t focus{};
};
[[nodiscard]] bool is_choice_page(Page page);
// A choice whose selected entry is `value`, or the first entry when absent.
[[nodiscard]] Choice make_choice(std::string key, std::string label, std::vector<std::string> options,
                                 std::string current, std::vector<std::string> labels = {}, std::string note = {});

struct Draft {
    std::string language, region, user_name;
    std::size_t language_index{}, zone_index{};
    bool automatic_daylight{}, automatic_time{true};
    std::chrono::seconds clock_offset{};
    std::map<Page, ChoicePage> choices{};
    [[nodiscard]] const Choice* find(std::string_view key) const;
};

[[nodiscard]] bool requires_setup(bool saved_profile, std::optional<bool> completed);
[[nodiscard]] bool valid(CivilTime value);
[[nodiscard]] CivilTime adjust_segment(CivilTime value, int segment, int delta);
[[nodiscard]] std::vector<Language> supported_languages();
[[nodiscard]] std::vector<Zone> time_zones();
[[nodiscard]] Draft detect_defaults(const std::vector<Language>& languages, const std::vector<Zone>& zones,
                                    std::string detected_locale = {});
[[nodiscard]] CivilTime local_time(const Zone& zone, Instant now, bool automatic_daylight);
[[nodiscard]] std::optional<Instant> to_instant(const Zone& zone, CivilTime value, bool automatic_daylight);
[[nodiscard]] std::string format_time(CivilTime value, bool seconds = false);

// The draft is committed by the shell only after Summary is accepted.
// Clock and time-zone choices affect OpenXMB, never the host OS.
class Model {
public:
    Model();
    Model(std::vector<Language> languages, std::vector<Zone> zones, Draft draft);
    [[nodiscard]] Page page() const { return page_; }
    [[nodiscard]] const std::vector<Language>& languages() const { return languages_; }
    [[nodiscard]] const std::vector<Zone>& zones() const { return zones_; }
    [[nodiscard]] Draft& draft() { return draft_; }
    [[nodiscard]] const Draft& draft() const { return draft_; }
    [[nodiscard]] bool editing() const { return editing_; }
    [[nodiscard]] int segment() const { return segment_; }
    [[nodiscard]] bool daylight_focused() const { return daylight_focused_; }
    [[nodiscard]] bool confirmation() const { return confirmation_; }
    [[nodiscard]] bool confirmation_yes() const { return confirmation_yes_; }
    [[nodiscard]] const std::string& error() const { return error_; }
    [[nodiscard]] CivilTime current_time(Instant now) const;
    void command(Command command, Instant now = std::chrono::system_clock::now());
    void advance_intro();
    void set_name(std::string name);
    // Choice pages are filled by the shell from the running system. Details
    // can be refreshed (an asynchronous scan finishing) without losing focus.
    void set_choices(Page page, ChoicePage content);
    void set_details(Page page, std::vector<Detail> details);
    [[nodiscard]] const ChoicePage* choices(Page page) const;
    // Deterministic scene selection used by the native capture harness.
    void show_page(Page page);
private:
    std::vector<Language> languages_;
    std::vector<Zone> zones_;
    Draft draft_;
    Page page_{Page::brand};
    bool editing_{}, daylight_focused_{}, confirmation_{}, confirmation_yes_{};
    int segment_{};
    CivilTime edited_{};
    std::string error_;
};

}
