module;
#include "openxmb/desktop/library.hpp"
#include "openxmb/desktop/remote_play.hpp"
#include "openxmb/desktop/runners.hpp"
#include "openxmb/desktop/steam.hpp"
#include "openxmb/setup/model.hpp"
#include "openxmb/setup/value_motion.hpp"
#include "../../localization/shell_locale.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

export module openxmb.app:initial_setup;
import :component;
import :main;
import :xmb_presentation;
import :dialog_chrome;
import :setup_controls;
import :text_entry;
import auroreengine;
import glm;
import openxmb.config;
import openxmb.utils;

namespace app::setup_probe {
using openxmb::setup::Detail;
std::string tr(std::string_view value) {return openxmb::localization::shell_locale::translate(value);}
std::string count_text(std::size_t count) {
    if(count==1)return tr("1 game");
    const auto pattern=tr("{} games");
    return std::vformat(pattern,std::make_format_args(count));
}
// The runners Initial Setup reports, in Game column order.
constexpr std::array<std::string_view,5> runner_ids{"steam","rpcs3","pcsx2","duckstation","retroarch"};
struct Inputs {
    std::vector<std::filesystem::path> roots;
    openxmb::desktop::GameDiscoveryOptions games;
    openxmb::desktop::RunnerDiscoveryOptions runners;
    std::filesystem::path exe;
    std::string steam_key_variable;
    bool steam_key_set{};
};
struct Result {
    std::vector<Detail> games,online;
    bool sunshine_installed{},sunshine_registered{};
};
// Read-only probes of local files, run off the render thread. Nothing is
// launched, installed or imported here.
Result run(const Inputs& in) {
    Result out;
    std::map<std::string,std::size_t> counts;
    try {for(const auto& found:openxmb::desktop::discover_games(in.roots,in.games))++counts[found.game.runner];} catch(...) {}
    std::vector<openxmb::desktop::RunnerDescriptor> runners;
    try {runners=openxmb::desktop::discover_runners(in.runners);} catch(...) {}
    for(const auto id:runner_ids) {
        const auto runner=std::ranges::find_if(runners,[&](const auto& r){return r.id==id;});
        const std::string name=runner!=runners.end()&&!runner->name.empty()?runner->name:std::string(id);
        const auto count=counts[std::string(id)];
        const bool installed=runner!=runners.end()&&static_cast<bool>(*runner);
        out.games.push_back({name,count>0?count_text(count):tr(installed?"Installed":"Not found")});
    }
    std::optional<openxmb::desktop::SteamAccount> account;
    try {account=openxmb::desktop::steam_signed_in_account();} catch(...) {}
    out.online.push_back({"Steam Account",account?(account->persona.empty()?account->id:account->persona):tr("Not signed in")});
    out.online.push_back({"Steam Friends",in.steam_key_set?tr("Ready"):
        std::vformat(tr("Set {} to show friends"),std::make_format_args(in.steam_key_variable))});
    namespace rp=openxmb::desktop::remote_play;
    try {
        const auto sunshine=rp::detect_sunshine(in.exe);
        out.sunshine_installed=sunshine.installed;out.sunshine_registered=sunshine.openxmb_registered;
        out.online.push_back({"Sunshine",tr(!sunshine.installed?"Not installed":sunshine.openxmb_registered?"OpenXMB added":sunshine.running?"Running":"Installed")});
    } catch(...) {out.online.push_back({"Sunshine",tr("Not installed")});}
    try {out.online.push_back({"Moonlight",tr(rp::detect_moonlight().installed?"Installed":"Not installed")});}
    catch(...) {out.online.push_back({"Moonlight",tr("Not installed")});}
    return out;
}
// Shared with a detached worker so closing setup never waits on a scan.
struct Job {
    std::mutex mutex;
    std::optional<Result> result;
};
}

export namespace app {
class initial_setup_overlay final : public component, public action_receiver {
    using Page=openxmb::setup::Page;
    using Command=openxmb::setup::Command;
    using Clock=std::chrono::steady_clock;
public:
    explicit initial_setup_overlay(std::function<void(const openxmb::setup::Draft&,const openxmb::setup::Zone&)> accept)
        : accept_(std::move(accept)) {
        if(const char* raw=std::getenv("OPENXMB_FIXED_UNIX_SECONDS")) {
            char* end=nullptr;const auto value=std::strtoll(raw,&end,10);
            if(end!=raw&&*end=='\0') fixed_now_=openxmb::setup::Instant{std::chrono::seconds{value}};
        }
        if(const char* raw=std::getenv("OPENXMB_FIXED_SETUP_SECONDS")) {
            char* end=nullptr;const double value=std::strtod(raw,&end);
            if(end!=raw&&*end=='\0'&&value>=0&&std::isfinite(value)) fixed_intro_=static_cast<float>(value);
        }
        if(const char* raw=std::getenv("OPENXMB_FIXED_VALUE_SECONDS")) {
            char* end=nullptr;const double value=std::strtod(raw,&end);
            if(end!=raw&&*end=='\0'&&value>=0&&std::isfinite(value)) fixed_value_age_=static_cast<float>(value);
        }
        if(const char* raw=std::getenv("OPENXMB_SETUP_PAGE")) requested_page_=raw;
        if(const char* raw=std::getenv("OPENXMB_SETUP_EDIT");raw&&std::string_view(raw)=="1") {
            model_.show_page(Page::date_time);model_.command(Command::confirm,now());
        }
        previous_=model_.page();
        if(model_.page()==Page::date_time)date_value_=model_.current_time(now());
    }
    void preload(auroreengine::resource_loader& loader,shell* host) {
        host_=host;
        icons_.load(loader,"branding/syndromatic");
        for(const auto* name:{"bar_init","bar_device","bar_display","bar_time","bar_game","bar_network",
                              "controller_usb_pair","cable_hdmi","cable_spdif","lan_cable"})
            icons_.load(loader,std::string("../setup/")+name);
    }
    // The shell fills the choice pages from the running system, then setup
    // opens on the requested capture page (if any) with those choices in place.
    [[nodiscard]] openxmb::setup::Model& model() {return model_;}
    void set_input_probe(std::function<std::string()> probe) {input_probe_=std::move(probe);refresh_input();}
    // Called with (key, value) whenever cycling changes a choice, so its
    // effect shows straight away (button prompts, window mode, monitor...).
    void set_live_apply(std::function<void(const std::string&,const std::string&)> apply) {live_apply_=std::move(apply);}
    void start_probes(setup_probe::Inputs inputs) {
        model_.set_details(Page::games,searching_rows());
        auto job=std::make_shared<setup_probe::Job>();job_=job;
        std::thread([job,inputs=std::move(inputs)] {
            auto result=setup_probe::run(inputs);
            std::lock_guard lock(job->mutex);job->result=std::move(result);
        }).detach();
    }
    void open_requested_page() {
        if(requested_page_.empty()) return;
        const std::string_view name(requested_page_);
        static constexpr std::array<std::pair<std::string_view,Page>,11> pages{{
            {"brand",Page::brand},{"company",Page::company},{"language",Page::language},{"controller",Page::controller},
            {"display",Page::display},{"time-zone",Page::time_zone},{"date-time",Page::date_time},{"name",Page::user_name},
            {"games",Page::games},{"online",Page::online},{"summary",Page::summary}}};
        for(const auto& [key,page]:pages) if(name==key) model_.show_page(page);
        if(name=="confirmation") {model_.show_page(Page::summary);model_.command(Command::confirm,now());}
        previous_=model_.page();
        if(model_.page()==Page::date_time)date_value_=model_.current_time(now());
    }
    [[nodiscard]] bool is_opaque() const override { return true; }
    // Setup fades out over the coldboot that follows it.
    [[nodiscard]] bool do_fade_out() const override { return true; }
    result tick(shell* host) override {
        host_=host;
        const auto page=model_.page();
        if((page==Page::brand||page==Page::company)&&!fixed_intro_&&elapsed()>3.0F) {
            model_.advance_intro();changed_page(page);
        }
        if(name_requested_) {
            name_requested_=false;
            host->emplace_overlay<text_entry_overlay>("User Name",model_.draft().user_name,
                [this](std::string value){model_.set_name(std::move(value));},std::function<void()>{},keyboard_context::message);
        }
        refresh_input();
        collect_probes();
        if(model_.page()==Page::date_time)update_date(model_.current_time(now()),0);
        if(model_.page()==Page::complete) return finish();
        return result::success;
    }
    result finish() {
        try {
            const auto& zones=model_.zones();
            if(zones.empty()||model_.draft().zone_index>=zones.size()) throw std::runtime_error("No time zone is available.");
            accept_(model_.draft(),zones[model_.draft().zone_index]);
            return result::close;
        } catch(const std::exception& e) {
            error_=e.what();model_.show_page(Page::summary);previous_=Page::summary;
        } catch(...) {
            error_="Could not save settings. Please try again.";model_.show_page(Page::summary);previous_=Page::summary;
        }
        return result::success;
    }
    result on_action(action input) override {
        if(name_requested_) return result::success;
        const auto page=model_.page();
        if(page==Page::brand||page==Page::company) {
            if(input==action::ok) {model_.advance_intro();changed_page(page);}
            return result::success;
        }
        if(page==Page::user_name&&input==action::ok&&!model_.confirmation()) {
            name_requested_=true;return result::success|result::ok_sound;
        }
        std::optional<Command> command;
        switch(input) {
        case action::left:command=Command::left;break;
        case action::right:command=Command::right;break;
        case action::up:command=Command::up;break;
        case action::down:command=Command::down;break;
        case action::ok:command=Command::confirm;break;
        case action::cancel:command=Command::back;break;
        case action::extra:case action::options:command=Command::extra;break;
        default:return result::unsupported;
        }
        const bool reverse=input==action::left||input==action::cancel;
        if(!error_.empty()&&input==action::ok) error_.clear();
        const auto old_language=model_.draft().language;
        const auto prior_time=model_.current_time(now());
        const bool was_confirming=model_.confirmation();
        const auto prior_device=choice_value("audio.device");
        std::vector<std::pair<std::string,std::string>> prior_values;
        if(const auto* content=model_.choices(page))
            for(const auto& choice:content->choices) prior_values.emplace_back(choice.key,choice.value());
        model_.command(*command,now());changed_page(page,reverse);
        if(page==Page::date_time&&model_.page()==Page::date_time) {
            if(!date_value_)date_value_=prior_time;
            update_date(model_.current_time(now()),input==action::up?1:input==action::down?-1:0);
        }
        if(!was_confirming&&model_.confirmation()) confirmation_opened_=Clock::now();
        if(page==Page::language&&old_language!=model_.draft().language&&host_) {
            config::CONFIG.setLanguage(model_.draft().language);
        }
        // Cycling the output device switches to it at once, so the chime
        // that confirms the change plays on the device just chosen.
        if(const auto device=choice_value("audio.device");host_&&device!=prior_device&&!device.empty())
            static_cast<void>(host_->set_audio_device(device=="System Default"?std::string{}:device));
        if(live_apply_)
            for(const auto& [key,before]:prior_values)
                if(key!="audio.device")
                    if(const auto after=choice_value(key);after!=before) live_apply_(key,after);
        // Setup finishes on the button press itself, while input is being
        // handled: settings that rebuild the swapchain must not run while a
        // frame is being recorded.
        if(model_.page()==Page::complete) return finish()|result::ok_sound;
        return result::success|result::ok_sound;
    }
    void render(auroreengine::gui_renderer& renderer,shell* host) override {
        renderer.draw_rect({0,0},{1,1},{0,0,0,1});
        xmb_canvas c(renderer);const auto page=model_.page();
        if(page==Page::brand||page==Page::company) { render_intro(c,page);return; }
        const float progress=std::clamp(elapsed()/0.25F,0.0F,1.0F);
        const float eased=dialog_chrome::smooth01(progress);
        if(previous_!=page&&progress<1) render_page(c,previous_,-direction_*530*eased,1-eased);
        render_page(c,page,previous_==page?0:direction_*530*(1-eased),previous_==page?1:eased);
        if(page!=Page::language&&!model_.editing()&&!model_.confirmation()) setup_controls::page_arrow(c,true);
        if(page!=Page::summary&&!model_.editing()&&!model_.confirmation()) setup_controls::page_arrow(c,false);
        if(model_.confirmation()) render_confirmation(c);
        // The header and rules stay bright above the confirmation shade.
        dialog_chrome::divider_frame(c,1);
        icons_.box(c,std::string("../setup/")+header_icon(page),110,150,46,46,1);
        c.text("Initial Setup",168,188,26);
        if(!error_.empty()) setup_controls::text(c,error_,960,765,20,false,1,true);
        if(!model_.error().empty()) setup_controls::text(c,model_.error(),960,795,20,false,1,true);
        render_footer(renderer,host,page);
    }
private:
    static const char* header_icon(Page page) {
        switch(page) {
        case Page::controller:return "bar_device";
        case Page::display:return "bar_display";
        case Page::time_zone:case Page::date_time:return "bar_time";
        case Page::games:return "bar_game";
        case Page::online:return "bar_network";
        default:return "bar_init";
        }
    }
    void render_footer(auroreengine::gui_renderer& renderer,shell* host,Page page) const {
        using A=std::pair<action,const char*>;
        const auto footer=[&](auto... buttons){host->render_message_footer(renderer,std::array<A,sizeof...(buttons)>{buttons...},1);};
        if(model_.confirmation()||model_.editing()) footer(A{action::ok,"Enter"},A{action::cancel,"Back"});
        else if(page==Page::language) footer(A{action::ok,"Enter"});
        else if(page==Page::time_zone)
            footer(A{action::ok,model_.daylight_focused()?"Toggle":"Enter"},A{action::extra,"Daylight saving"},A{action::cancel,"Back"});
        else if(page==Page::date_time) footer(A{action::ok,"Edit"},A{action::extra,"Automatic"},A{action::cancel,"Back"});
        else if(page==Page::user_name) footer(A{action::ok,"Edit"},A{action::cancel,"Back"});
        else if(openxmb::setup::is_choice_page(page)) {
            const auto* content=model_.choices(page);
            if(content&&!content->choices.empty()) footer(A{action::ok,"Change"},A{action::cancel,"Back"});
            else footer(A{action::cancel,"Back"});
        }
        else if(page==Page::summary) footer(A{action::ok,"Enter"},A{action::cancel,"Back"});
    }
    std::string choice_value(std::string_view key) const {
        const auto* choice=model_.draft().find(key);
        return choice?choice->value():std::string{};
    }
    static std::vector<openxmb::setup::Detail> searching_rows() {
        std::vector<openxmb::setup::Detail> rows;
        for(const auto* name:{"Steam","RPCS3","PCSX2","DuckStation","RetroArch"}) rows.push_back({name,setup_probe::tr("Searching…")});
        return rows;
    }
    void refresh_input() {
        if(!input_probe_) return;
        auto device=input_probe_();
        if(device==input_device_) return;
        input_device_=std::move(device);
        model_.set_details(Page::controller,{{"Input Device",input_device_}});
    }
    void collect_probes() {
        if(!job_) return;
        std::optional<setup_probe::Result> ready;
        {std::lock_guard lock(job_->mutex);if(job_->result) ready=std::move(job_->result);}
        if(!ready) return;
        job_.reset();
        model_.set_details(Page::games,std::move(ready->games));
        model_.set_details(Page::online,std::move(ready->online));
        // Offer to register OpenXMB with Sunshine only where Sunshine is
        // installed and does not list it yet.
        if(ready->sunshine_installed&&!ready->sunshine_registered&&!model_.draft().find("remoteplay.sunshine.add_app")) {
            auto& choices=model_.draft().choices[Page::online].choices;
            const auto at=std::min<std::size_t>(1,choices.size());
            choices.insert(choices.begin()+static_cast<std::ptrdiff_t>(at),openxmb::setup::make_choice(
                "remoteplay.sunshine.add_app","Add OpenXMB to Sunshine",{"Off","On"},"Off",{},
                "Lets Moonlight devices stream the XMB directly. Restart Sunshine afterwards if it is running."));
        }
    }
    openxmb::setup::Instant now() const {return fixed_now_.value_or(std::chrono::system_clock::now());}
    float elapsed() const {return std::chrono::duration<float>(Clock::now()-changed_).count();}
    void changed_page(Page old,bool reverse=false) {
        if(old!=model_.page()) {
            previous_=old;direction_=reverse?-1.0F:1.0F;changed_=Clock::now();
            date_value_.reset();date_change_.reset();
        }
    }
    void update_date(openxmb::setup::CivilTime value,int direction) {
        if(date_value_&&*date_value_!=value) {
            if(direction==0) {
                const auto& old=*date_value_;
                direction=std::tie(value.year,value.month,value.day,value.hour,value.minute,value.second)<
                    std::tie(old.year,old.month,old.day,old.hour,old.minute,old.second)?-1:1;
            }
            date_change_=DateChange{*date_value_,Clock::now(),direction};
        }
        date_value_=value;
    }
    static std::array<std::string,11> date_parts(openxmb::setup::CivilTime t) {
        char day[8],month[8],year[12],hour[8],minute[8],second[8];
        std::snprintf(day,sizeof(day),"%02d",t.day);std::snprintf(month,sizeof(month),"%02d",t.month);
        std::snprintf(year,sizeof(year),"%04d",t.year);std::snprintf(hour,sizeof(hour),"%02d",t.hour);
        std::snprintf(minute,sizeof(minute),"%02d",t.minute);std::snprintf(second,sizeof(second),"%02d",t.second);
        return {day,"/",month,"/",year," ",hour,":",minute,":",second};
    }
    void render_intro(const xmb_canvas& c,Page page) const {
        const float t=fixed_intro_.value_or(elapsed());
        const float alpha=std::clamp(std::min(t/0.6F,(3.0F-t)/0.6F),0.0F,1.0F);
        if(page==Page::brand) icons_.draw(c,"branding/syndromatic",960,540,240,alpha);
        else setup_controls::text(c,"Syndromatic Limited Bharat Britannia",960,550,24,false,alpha,true);
    }
    // Left edge of the time zone list: the widest label is centred on the
    // stage so long city names balance across the frame.
    float zone_list_left(const xmb_canvas& c) const {
        if(!zone_left_) {
            float widest=0;
            for(const auto& zone:model_.zones()) widest=std::max(widest,setup_controls::width(c,zone.label(),26,false));
            zone_left_=std::round(960-widest*0.5F);
        }
        return *zone_left_;
    }
    static const char* page_prompt(Page page) {
        switch(page) {
        case Page::controller:return "Set up your controller.";
        case Page::display:return "Set up the display and sound.";
        case Page::games:return "Add your games.";
        case Page::online:return "Set up online features.";
        default:return "";
        }
    }
    void render_illustration(const xmb_canvas& c,Page page,float dx,float alpha) const {
        if(page==Page::controller) icons_.box(c,"../setup/controller_usb_pair",345+dx,392,190,384,alpha);
        else if(page==Page::display) {
            icons_.box(c,"../setup/cable_hdmi",272+dx,440,156,250,alpha);
            icons_.box(c,"../setup/cable_spdif",452+dx,440,156,250,alpha);
        } else if(page==Page::online) icons_.box(c,"../setup/lan_cable",289+dx,598,302,34,alpha);
    }
    void render_choices(const xmb_canvas& c,Page page,float dx,float alpha) const {
        using namespace setup_controls;
        const auto* content=model_.choices(page);
        constexpr float label_right=1000,value_left=1036,pitch=40,size=24,value_limit=700;
        float y=430;
        const auto value_text=[&](std::string_view value,float baseline,bool focused,float a,bool localize) {
            const float natural=width(c,value,size,localize);
            const float fitted=natural>value_limit?size*value_limit/natural:size;
            selectable_text(c,value,value_left+dx,baseline,fitted,focused,a,false,localize);
        };
        if(content) {
            for(const auto& detail:content->details) {
                text(c,detail.label,label_right+dx-width(c,detail.label,size),y,size,false,alpha*0.62F);
                value_text(detail.value,y,false,alpha*0.62F,false);
                y+=pitch;
            }
            if(!content->details.empty()&&!content->choices.empty()) y+=16;
            for(std::size_t i=0;i<content->choices.size();++i) {
                const auto& choice=content->choices[i];
                const bool focused=i==content->focus&&!model_.confirmation();
                text(c,choice.label,label_right+dx-width(c,choice.label,size),y,size,false,alpha);
                // Option labels are translated; device and file names are shown as-is.
                const bool localize=!choice.labels.empty()||choice.key!="audio.device";
                value_text(choice.shown(),y,focused,alpha,localize&&choice.key!="display.monitor");
                y+=pitch;
            }
            if(content->focus<content->choices.size()&&!content->choices[content->focus].note.empty())
                text(c,content->choices[content->focus].note,960+dx,812,20,false,alpha*0.75F,true);
        }
        if(host_) host_->render_input_instruction(c.renderer,content&&!content->choices.empty()?
            "Use {up} and {down} to select an item. Press {ok} to change it. Press {right} to continue.":
            "Press {right} to continue.",960+dx,866,22,alpha);
    }
    void render_page(const xmb_canvas& c,Page page,float dx,float alpha) const {
        using namespace setup_controls;
        if(alpha<=0) return;
        const auto prompt=[&](std::string_view s){text(c,s,960+dx,325,26,false,alpha,true);};
        const auto instruction=[&](std::string_view s){if(host_)host_->render_input_instruction(c.renderer,s,960+dx,866,22,alpha);};
        const auto& d=model_.draft();
        if(openxmb::setup::is_choice_page(page)) {
            prompt(page_prompt(page));render_illustration(c,page,dx,alpha);render_choices(c,page,dx,alpha);
        } else if(page==Page::language||page==Page::time_zone) {
            const bool language=page==Page::language;
            prompt(language?"Select a language.":"Select a time zone.");
            const auto count=language?model_.languages().size():model_.zones().size();
            const auto index=language?d.language_index:d.zone_index;
            constexpr std::size_t visible=6;
            const auto first=count<=visible?std::size_t{0}:std::min(index>2?index-2:std::size_t{0},count-visible);
            const float left=language?829:zone_list_left(c);
            scrollbar(c,left-29+dx,432,215,count,visible,first,alpha);
            for(std::size_t row=0;row<visible&&first+row<count;++row) {
                const auto i=first+row;
                const auto label=language?model_.languages()[i].label:model_.zones()[i].label();
                selectable_text(c,label,left+dx,450+40*static_cast<float>(row),26,i==index&&(language||!model_.daylight_focused()),alpha,false,false);
            }
            if(!language) {
                checkbox(c,left+1+dx,706,"Automatically adjust for daylight saving time",d.automatic_daylight,model_.daylight_focused(),alpha);
                if(model_.daylight_focused()&&d.zone_index<model_.zones().size()) {
                    const auto& zone=model_.zones()[d.zone_index];
                    if(!zone.rules_available) text(c,"Daylight saving rules are unavailable.",left+1+dx,765,20,false,alpha);
                    else if(!zone.observes_daylight) text(c,"This time zone does not observe daylight saving time.",left+1+dx,765,20,false,alpha);
                }
            }
            instruction(language?"Use {up} and {down} to select. Press {right} to continue.":
                model_.daylight_focused()?"Press {ok} to adjust daylight saving time. Press {extra} to return to the time zone list.":
                "Use {up} and {down} to select. Press {extra} to adjust daylight saving time. Press {right} to continue.");
        } else if(page==Page::date_time) {
            prompt("Set the time and date.");render_date(c,dx,alpha);
            if(!model_.editing()) checkbox(c,830+dx,650,"Use the system clock automatically",d.automatic_time,false,alpha);
            instruction(model_.editing()?"Use {up} and {down} to adjust the setting value and use {left} and {right} to select setting items. Press {ok} to accept your selections.":
                "Press {ok} to set the date and time. Press {extra} to set automatically. Press {right} to continue.");
        } else if(page==Page::user_name) {
            prompt("Enter your user name.");field(c,556+dx,520,808,40,d.user_name,alpha);
            instruction("Press {ok} to enter a user name. Press {right} to continue.");
        } else if(page==Page::summary||page==Page::complete) {
            prompt("Finish initial setup.");
            text(c,"Settings List",960+dx,474,26,false,alpha,true);
            const auto language=d.language_index<model_.languages().size()?model_.languages()[d.language_index].label:d.language;
            const auto zone=d.zone_index<model_.zones().size()?model_.zones()[d.zone_index].label():std::string{};
            struct Row {std::string label,value;bool localize;};
            std::vector<Row> rows{{"System Language",language,false},{"Time Zone",zone,false},
                {"Date and Time",openxmb::setup::format_time(model_.current_time(now()),true),false},
                {"User Name",d.user_name,false},{"Region",d.region,false}};
            // Then every optional choice the user changed, while there is room.
            constexpr std::size_t room=8;
            for(const auto& [owner,content]:d.choices)
                for(const auto& choice:content.choices)
                    if(choice.changed()&&rows.size()<room)
                        rows.push_back({choice.label,choice.shown(),!choice.labels.empty()||(choice.key!="audio.device"&&choice.key!="display.monitor")});
            for(std::size_t i=0;i<rows.size();++i) {
                // A full row pitch below the heading, as between rows.
                const float y=522+40*static_cast<float>(i);
                text(c,rows[i].label,942+dx-width(c,rows[i].label,26),y,26,false,alpha);
                const float natural_width=width(c,rows[i].value,26,rows[i].localize);
                const float value_size=natural_width>832.0F?26.0F*832.0F/natural_width:26.0F;
                text(c,rows[i].value,978+dx,y,value_size,false,alpha,false,rows[i].localize);
            }
        }
    }
    void render_date(const xmb_canvas& c,float dx,float alpha) const {
        using namespace setup_controls;
        // The reference sets the line in fixed character cells, measured on
        // the 1080p editing still as digit 17 px, slash 13 px, colon
        // 8.5 px and a 12 px date/time gap; digits keep still as values
        // change. A wider glyph keeps its natural width.
        constexpr float size=28,baseline=549;
        const auto pieces=date_parts(model_.current_time(now()));
        const auto previous=date_change_?date_parts(date_change_->from):pieces;
        const auto motion=date_change_?openxmb::setup::value_motion(
            fixed_value_age_.value_or(std::chrono::duration<float>(Clock::now()-date_change_->started).count()),
            date_change_->direction,config::CONFIG.enabled("power.reduced.motion",false)):openxmb::setup::ValueMotion{};
        const float em=size*static_cast<float>(config::CONFIG.textScale);
        const auto cell=[&](char ch) {
            const float tabular=(ch=='/'?13.0F:ch==':'?8.5F:ch==' '?12.0F:17.0F)*em/size;
            return std::max(tabular,width(c,std::string_view(&ch,1),size,false));
        };
        const auto piece_width=[&](std::string_view piece) {float w=0;for(const char ch:piece) w+=cell(ch);return w;};
        float total=0;for(auto p:pieces) total+=piece_width(p);
        const float start=960+dx-total*0.5F;
        const bool editing=model_.editing();
        const auto active=[&](std::size_t i) {
            const int segment=i==0?0:i==2?1:i==4?2:i==6?3:i==8?4:-1;
            return editing?segment==model_.segment():true;
        };
        if(!editing) focus_glow(c,start,baseline,total,size,alpha);
        float x=start;
        for(std::size_t i=0;i<pieces.size();++i) {
            const float w=piece_width(pieces[i]);
            if(editing&&active(i)) {
                // Spinner marks sit ~6 px clear of the cap band, inside its light.
                focus_glow(c,x,baseline,w,size,alpha);
                spin_arrow(c,x+w*0.5F,baseline-cap_height(size)-6.5F,true,alpha);
                spin_arrow(c,x+w*0.5F,baseline+5.0F,false,alpha);
            }
            x+=w;
        }
        x=start;
        for(std::size_t i=0;i<pieces.size();++i) {
            for(std::size_t j=0;j<pieces[i].size();++j) {
                const char ch=pieces[i][j],old=previous[i][j];
                const float w=cell(ch);
                changing_text(c,std::string_view(&old,1),std::string_view(&ch,1),x+w*0.5F,baseline,size,motion,active(i),alpha);
                x+=w;
            }
        }
    }
    void render_confirmation(const xmb_canvas& c) const {
        using namespace setup_controls;
        // Traced on the 25 fps recording: within ~0.25 s the whole stage lifts
        // to ~0.04 sRGB and the page beneath falls to ~0.11 of its brightness,
        // while the header, rules and footer stay bright.
        const float fade=dialog_chrome::smooth01(fixed_intro_.value_or(dialog_chrome::seconds_since(confirmation_opened_))/
            std::chrono::duration<float>(dialog_chrome::message_fade).count());
        // Match both endpoints in the sRGB framebuffer, including its linear
        // toe: a gamma-2.2 approximation makes these near-black levels too dark.
        const float shade=1-(srgb_linear(0.11F)-srgb_linear(0.04F));
        const float lift=srgb_linear(0.04F)/shade;
        c.rect(0,0,1920,1080,{lift,lift,lift,shade*fade});
        text(c,"Finish initial setup?",348,478,26,false,fade);
        text(c,"Your choices will be saved for OpenXMB.",348,512,26,false,fade);
        selectable_text(c,"Yes",883,619,26,model_.confirmation_yes(),fade,true);
        selectable_text(c,"No",1040,619,26,!model_.confirmation_yes(),fade,true);
    }
    openxmb::setup::Model model_;
    std::function<void(const openxmb::setup::Draft&,const openxmb::setup::Zone&)> accept_;
    std::function<std::string()> input_probe_;
    std::function<void(const std::string&,const std::string&)> live_apply_;
    std::string input_device_;
    std::shared_ptr<setup_probe::Job> job_;
    std::string requested_page_;
    media_icons icons_;
    shell* host_{};
    Clock::time_point changed_{Clock::now()};
    Clock::time_point confirmation_opened_{Clock::now()};
    struct DateChange {openxmb::setup::CivilTime from;Clock::time_point started;int direction;};
    std::optional<openxmb::setup::CivilTime> date_value_;
    std::optional<DateChange> date_change_;
    std::optional<float> fixed_value_age_;
    mutable std::optional<float> zone_left_;
    Page previous_{Page::brand};
    float direction_{1};
    bool name_requested_{};
    std::optional<openxmb::setup::Instant> fixed_now_;
    std::optional<float> fixed_intro_;
    std::string error_;
};
}
