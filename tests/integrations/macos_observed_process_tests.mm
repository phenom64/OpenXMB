// macOS provider-observer tests. The fixture is this same binary copied into a
// fixture installation root and re-executed with --observed-fixture. Nothing
// in this file signals a process: fixtures end on a control file, on the
// standard quit Apple Event or on their own 25 second timeout.
#include "openxmb/integrations/observed_process.hpp"
#include "openxmb/integrations/session_window.hpp"
#include "macos_observed_process.hpp"
#import <AppKit/AppKit.h>
#include <mach-o/dyld.h>
#include <sys/wait.h>
#include <spawn.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

extern char** environ;
using namespace openxmb::integrations;
using namespace std::chrono_literals;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;

static void require(bool okay,const std::string& message){if(!okay)throw std::runtime_error(message);}

// ---------------------------------------------------------------- fixture child
static fs::path fixture_control;
static bool fixture_stopping=false;
static void touch(const char* name){std::ofstream(fixture_control/name)<<"1";}
static bool exists(const char* name){std::error_code error;return fs::exists(fixture_control/name,error);}

@interface OXMBFixtureDelegate : NSObject <NSApplicationDelegate>
@end
@implementation OXMBFixtureDelegate
- (void)applicationWillTerminate:(NSNotification*)notification { (void)notification; if(!fixture_stopping)touch("closed"); }
@end

static int fixture_main(const fs::path& control,const std::string& mode) {
  fixture_control=control;
  if(mode=="nowindow") {
    touch("ready");
    const auto deadline=Clock::now()+25s;
    while(Clock::now()<deadline&&!exists("stop"))std::this_thread::sleep_for(10ms);
    return 0;
  }
  @autoreleasepool {
    (void)[NSApplication sharedApplication];
    // An accessory application never takes the Dock or the active state.
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    OXMBFixtureDelegate* delegate=[[OXMBFixtureDelegate alloc] init];
    NSApp.delegate=delegate;
    NSWindow* window=[[NSWindow alloc] initWithContentRect:NSMakeRect(40,40,220,160)
      styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed=NO;
    [window orderFrontRegardless];
    const auto started=Clock::now();
    [NSTimer scheduledTimerWithTimeInterval:0.01 repeats:YES block:^(NSTimer* timer) {
      (void)timer;
      static bool ready=false;
      if(!ready){ready=true;touch("ready");}
      if(exists("stop")||Clock::now()-started>25s){fixture_stopping=true;[window orderOut:nil];std::exit(0);}
    }];
    [NSApp run];
  }
  return 0;
}

// ------------------------------------------------------------------- test world
struct Child {
  pid_t pid{};fs::path control;bool reaped{};
  [[nodiscard]] bool ready() const {std::error_code error;return fs::exists(control/"ready",error);}
  [[nodiscard]] bool marker(const char* name) const {std::error_code error;return fs::exists(control/name,error);}
  void command(const char* name) const {std::ofstream(control/name)<<"1";}
  bool alive() {
    if(reaped)return false;
    int status{};const auto result=waitpid(pid,&status,WNOHANG);
    if(result==pid){reaped=true;return false;}
    return result==0;
  }
  bool wait_exit(std::chrono::milliseconds limit) {
    const auto deadline=Clock::now()+limit;
    while(alive()){if(Clock::now()>deadline)return false;std::this_thread::sleep_for(10ms);}
    return true;
  }
};
static fs::path self_image() {
  std::uint32_t size=0;_NSGetExecutablePath(nullptr,&size);
  std::string buffer(size,'\0');require(_NSGetExecutablePath(buffer.data(),&size)==0,"executable path");
  return fs::canonical(buffer.c_str());
}
struct Spawner {
  fs::path base;std::vector<std::unique_ptr<Child>> children;unsigned serial{};
  ~Spawner(){for(auto& child:children){child->command("stop");(void)child->wait_exit(5s);}}
  // Copies the fixture binary into an installation root as an executable image.
  static fs::path install(const fs::path& directory,const std::string& name) {
    fs::create_directories(directory);
    fs::copy_file(self_image(),directory/name,fs::copy_options::overwrite_existing);
    fs::permissions(directory/name,fs::perms::owner_all|fs::perms::group_read|fs::perms::group_exec|fs::perms::others_read|fs::perms::others_exec);
    return fs::canonical(directory/name);
  }
  Child& start(const fs::path& image,const std::string& mode="window") {
    auto child=std::make_unique<Child>();
    child->control=base/("control-"+std::to_string(++serial));fs::create_directories(child->control);
    const auto control=child->control.string(),program=image.string();
    std::vector<char*> argv{const_cast<char*>(program.c_str()),const_cast<char*>("--observed-fixture"),const_cast<char*>(control.c_str()),const_cast<char*>(mode.c_str()),nullptr};
    pid_t pid{};require(posix_spawn(&pid,program.c_str(),nullptr,nullptr,argv.data(),environ)==0,"posix_spawn failed");
    child->pid=pid;children.push_back(std::move(child));return *children.back();
  }
  Child& start_ready(const fs::path& image,const std::string& mode="window") {
    auto& child=start(image,mode);const auto deadline=Clock::now()+15s;
    while(!child.ready()){require(Clock::now()<deadline&&child.alive(),"fixture child never became ready");std::this_thread::sleep_for(10ms);}
    return child;
  }
};

static ExecutableMatch settle(ExecutableObservation& watch,std::stop_token stop={},std::chrono::milliseconds limit=10s) {
  const auto deadline=Clock::now()+limit;
  for(;;) {
    auto match=watch.poll(stop);if(match.state!=ExecutableMatchState::pending)return match;
    require(Clock::now()<deadline,"observation stayed pending");std::this_thread::sleep_for(25ms);
  }
}
static void stays_pending(ExecutableObservation& watch,std::chrono::milliseconds duration,const char* message) {
  const auto deadline=Clock::now()+duration;
  do {
    const auto match=watch.poll();
    require(match.state==ExecutableMatchState::pending&&!match.process,std::string(message)+" ["+match.message+"]");
    std::this_thread::sleep_for(25ms);
  } while(Clock::now()<deadline);
}
template<class F>static void expect_throw(F&& call,const std::string& message){
  try{call();}catch(const std::runtime_error&){return;}
  throw std::runtime_error(message);
}
static bool contains(const std::string& text,std::string_view needle){return text.find(needle)!=text.npos;}
static bool wait_for(auto&& condition,std::chrono::milliseconds limit=5s){
  const auto deadline=Clock::now()+limit;
  while(!condition()){if(Clock::now()>deadline)return false;std::this_thread::sleep_for(10ms);}
  return true;
}

// ---------------------------------------------------------------------- cases
static void private_unit_checks() {
  namespace mo=macos_observer;
  require(mo::within("/g/Game","/g/Game/bin/x"),"A contained image must be within the root");
  require(!mo::within("/g/Game","/g/Game"),"The root itself is not an image inside the root");
  require(!mo::within("/g/Game","/g/Game2/x"),"A string-prefix sibling must be outside the root");
  for(const auto* helper:{"launcher","UnityCrashHandler64","crashpad_handler","MyGameLauncher","setup","steamwebhelper","steam_osx"})
    require(mo::helper_image("/g/Game",std::string("/g/Game/")+helper),std::string(helper)+" must be a helper image");
  require(mo::helper_image("/g/Game","/g/Game/Game.app/Contents/Frameworks/Game Helper (Renderer).app/Contents/MacOS/Game Helper (Renderer)"),"Nested helper applications are helpers");
  require(mo::helper_image("/g/Game","/g/Game/Game.app/Contents/XPCServices/x.xpc/Contents/MacOS/x"),"XPC services are helpers");
  require(!mo::helper_image("/g/Game","/g/Game/Game.app/Contents/MacOS/Game"),"The bundle executable is the game");
  require(!mo::helper_image("/g/Game","/g/Game/bin/CrashBandicoot"),"A game merely named Crash... is not a crash helper");
  require(!mo::helper_image("/g/redist/Game","/g/redist/Game/game"),"Folders above the root are not inspected");
  std::stop_source stopped;stopped.request_stop();
  require(mo::enumerate_processes(stopped.get_token(),Clock::now()+10s,[](std::int64_t){return true;})==mo::Enumeration::stopped,"A stop request must end enumeration");
  require(mo::enumerate_processes({},Clock::now()-1s,[](std::int64_t){return true;})==mo::Enumeration::limit,"The deadline must bound enumeration");
  require(mo::enumerate_processes({},Clock::now()+10s,[](std::int64_t){return true;},1)==mo::Enumeration::limit,"The entry limit must bound enumeration");
  std::size_t visited=0;bool found_self=false;
  require(mo::enumerate_processes({},Clock::now()+10s,[&](std::int64_t pid){++visited;found_self|=pid==::getpid();return true;})==mo::Enumeration::complete&&visited>1&&found_self,"Enumeration must list this process");
  require(mo::same_user(::getpid()),"The current process must satisfy its own identity predicate");
  int error{};const auto image=mo::image_path(::getpid(),error);require(image&&fs::path(*image)==self_image(),"proc_pidpath must report this image");
  auto pin=mo::pin_process(::getpid(),error);require(pin&&mo::pin_state(pin.get())==mo::PinState::running,"kqueue must pin a live process");
}

static void unsafe_paths(Spawner& spawn) {
  const auto base=spawn.base;
  fs::create_directories(base/"unsafe/library/steamapps");fs::create_directories(base/"unsafe/world");
  fs::permissions(base/"unsafe/world",fs::perms::all);
  std::error_code error;fs::create_directory_symlink("/usr",base/"unsafe/usr-link",error);require(!error,"symlink fixture");
  std::ofstream(base/"unsafe/data.txt")<<"data";
  const auto* home=std::getenv("HOME");require(home&&*home,"HOME required");
  const std::vector<fs::path> roots{"/","/usr/share","/System/Applications","/Applications",home,fs::path(home).parent_path(),fs::temp_directory_path(),
    base/"unsafe/library",base/"unsafe/world",base/"unsafe/usr-link",base/"unsafe/missing","relative/dir"};
  for(const auto& root:roots)expect_throw([&]{ExecutableObservation watch(root,true);},"Unsafe installation root accepted: "+root.string());
  expect_throw([&]{ExecutableObservation watch(base/"unsafe/library",false);},"A directory is not an executable image");
  expect_throw([&]{ExecutableObservation watch(base/"unsafe/data.txt",false);},"A non-executable file is not a game image");
}

static void exact_baseline_and_ambiguity(Spawner& spawn) {
  const auto image=Spawner::install(spawn.base/"exact-windowless/Game","game");
  { // A preexisting matching process, even without a window, is never adopted.
    auto& old=spawn.start_ready(image,"nowindow");
    ExecutableObservation watch(image);
    const auto match=watch.poll();
    require(match.state==ExecutableMatchState::rejected&&!match.process&&contains(match.message,"already running"),"A preexisting game must be rejected: "+match.message);
    require(watch.poll().state==ExecutableMatchState::rejected,"Rejection is terminal");
    old.command("stop");require(old.wait_exit(5s),"old fixture ended");
  }
  { // A process without a window has no display identity.
    ExecutableObservation watch(image);
    auto& hidden=spawn.start_ready(image,"nowindow");
    stays_pending(watch,700ms,"A windowless process must not associate");
    hidden.command("stop");require(hidden.wait_exit(5s),"windowless fixture ended");
  }
  { // Two matching processes are ambiguous.
    ExecutableObservation watch(image);
    spawn.start_ready(image,"nowindow");spawn.start_ready(image,"nowindow");
    const auto match=settle(watch);
    require(match.state==ExecutableMatchState::rejected&&!match.process&&contains(match.message,"ambiguous"),"Two matching games must be ambiguous: "+match.message);
  }
}

static void exact_lifecycle(Spawner& spawn) {
  const auto image=Spawner::install(spawn.base/"exact/Game","game");
  { // The forwarded launcher PID is never a candidate.
    ExecutableObservation excluded(image);
    auto& other=spawn.start_ready(image);excluded.exclude_process(other.pid);
    stays_pending(excluded,700ms,"An excluded launcher PID must not be adopted");
    other.command("stop");require(other.wait_exit(5s),"excluded fixture ended");
  }
  ExecutableObservation fresh(image);
  auto& game=spawn.start_ready(image);
  const auto match=settle(fresh);
  require(match.state==ExecutableMatchState::matched&&match.process,"A new unique game must associate: "+match.message);
  const auto process=match.process;
  require(process->id()==game.pid,"The associated PID must be the fixture child");
  require(process->creation_time()&&process->creation_time()==macos_detail::process_creation(game.pid).value_or(0),"The capability must carry the process start time");
  const auto running=process->observe();
  require(running.state==ProcessState::running&&running.process_creation==process->creation_time(),"A live observed game is running");
  const auto window=process->window();
  require(window&&window->pid==game.pid&&window->process_creation==process->creation_time(),"The game window must be exposed");
  auto stale=*window;++stale.process_creation;
  require(!validate_session_window(stale),"A changed process creation token was accepted");
  require(fresh.poll().process==process,"A second poll must return the same pinned capability");
  std::stop_source stopped;stopped.request_stop();
  require(fresh.poll(stopped.get_token()).process==process,"Cancellation applies only to discovery");
  // Close: the standard quit Apple Event only.
  const auto closed=process->request_close();
  if(closed.success&&wait_for([&]{return game.marker("closed");},8s)) {
    require(wait_for([&]{return process->observe().state==ProcessState::exited;}),"A quit fixture must be observed as exited");
  } else {
    std::cout<<"NOTE quit Apple Event not delivered here ("<<closed.message<<"); ending the fixture through its control file\n";
    game.command("stop");
    require(wait_for([&]{return process->observe().state==ProcessState::exited;},8s),"An ended fixture must be observed as exited");
  }
  const auto ended=process->observe();
  require(ended.state==ProcessState::exited&&!ended.exit_code&&ended.process_creation==process->creation_time(),"A non-child exit must not invent an exit code");
  require(game.wait_exit(5s),"fixture reaped");
  require(!process->window()&&!process->request_close().success,"An exited game has no window or close capability");
  // No rebinding: a later instance of the same image is never rediscovered.
  auto& later=spawn.start_ready(image);
  for(int i=0;i<12;++i){
    const auto again=fresh.poll();
    require(again.state==ExecutableMatchState::matched&&again.process==process&&again.process->id()==game.pid,"The pinned capability must not rebind");
    std::this_thread::sleep_for(25ms);
  }
  require(process->observe().state==ProcessState::exited,"An exited capability stays exited");
  later.command("stop");require(later.wait_exit(5s),"later fixture ended");
}

static void directory_mode(Spawner& spawn) {
  const auto root=spawn.base/"dir/Game";
  const auto game=Spawner::install(root/"Game.app/Contents/MacOS","Game");
  const auto crash=Spawner::install(root,"UnityCrashHandler64");
  const auto nested=Spawner::install(root/"Game.app/Contents/Frameworks/Game Helper.app/Contents/MacOS","Game Helper");
  const auto sibling=Spawner::install(spawn.base/"dir/Game2","game");
  const auto outside=Spawner::install(spawn.base/"dir/Outside","game-outside");
  fs::create_symlink(outside,root/"linked");
  { // An old game inside the root is never adopted.
    auto& old=spawn.start_ready(game);
    require(wait_for([&]{return find_session_window(old.pid).has_value();},8s),"old directory fixture window");
    ExecutableObservation watch(root,true);
    const auto match=watch.poll();
    require(match.state==ExecutableMatchState::rejected&&contains(match.message,"already running"),"A preexisting directory game must be rejected: "+match.message);
    old.command("stop");require(old.wait_exit(5s),"old directory fixture ended");
  }
  ExecutableObservation watch(root,true);
  auto& helper=spawn.start_ready(crash);
  auto& inner=spawn.start_ready(nested);
  auto& neighbour=spawn.start_ready(sibling);
  auto& escaped=spawn.start_ready(root/"linked"); // a symlink in the root that resolves outside it
  auto& background=spawn.start_ready(game,"nowindow");
  stays_pending(watch,800ms,"Helpers, prefix siblings, symlink escapes and windowless processes must not associate");
  background.command("stop");require(background.wait_exit(5s),"background fixture ended");
  auto& real=spawn.start_ready(game);
  const auto match=settle(watch);
  require(match.state==ExecutableMatchState::matched&&match.process&&match.process->id()==real.pid,"The contained non-helper game must associate: "+match.message);
  require(match.process->window()&&match.process->window()->pid==real.pid,"Directory mode requires the game window");
  require(helper.alive()&&inner.alive()&&neighbour.alive()&&escaped.alive(),"Excluded fixtures were not touched");
  real.command("stop");require(real.wait_exit(5s),"directory game ended");
  require(wait_for([&]{return match.process->observe().state==ProcessState::exited;}),"directory game exit observed");
  require(watch.poll().process==match.process,"Directory observation keeps the pinned identity after exit");
  for(auto* other:{&helper,&inner,&neighbour,&escaped}){other->command("stop");require(other->wait_exit(5s),"directory neighbour ended");}
  { // An application bundle chosen as the executable is its own root.
    ExecutableObservation bundle(root/"Game.app");
    auto& again=spawn.start_ready(game);
    const auto result=settle(bundle);
    require(result.state==ExecutableMatchState::matched&&result.process&&result.process->id()==again.pid,"An application bundle must associate its executable: "+result.message);
    again.command("stop");require(again.wait_exit(5s),"bundle fixture ended");
  }
  { // Two valid new games are ambiguous.
    const auto second=Spawner::install(root,"game-b");
    ExecutableObservation ambiguous(root,true);
    spawn.start_ready(game);spawn.start_ready(second);
    const auto result=settle(ambiguous);
    require(result.state==ExecutableMatchState::rejected&&contains(result.message,"ambiguous"),"Two directory games are ambiguous: "+result.message);
  }
}

static void cancellation(Spawner& spawn) {
  const auto image=Spawner::install(spawn.base/"cancel/Game","game");
  { // A pre-requested stop is prompt and terminal.
    ExecutableObservation watch(image);
    std::stop_source source;source.request_stop();
    const auto started=Clock::now();const auto match=watch.poll(source.get_token());
    require(match.state==ExecutableMatchState::unavailable&&contains(match.message,"stopped")&&Clock::now()-started<200ms,"A stopped poll must return promptly: "+match.message);
    require(watch.poll().state==ExecutableMatchState::unavailable,"Cancelled discovery stays unavailable");
  }
  { // A stop issued while a worker is polling.
    ExecutableObservation watch(image);
    std::stop_source source;std::atomic<int> result{-1};std::atomic<bool> finished{};
    std::thread worker([&]{for(;;){const auto match=watch.poll(source.get_token());if(match.state!=ExecutableMatchState::pending){result=static_cast<int>(match.state);break;}std::this_thread::sleep_for(5ms);}finished=true;});
    std::this_thread::sleep_for(100ms);const auto asked=Clock::now();source.request_stop();
    const bool prompt=wait_for([&]{return finished.load();},1s);worker.join();
    require(prompt&&Clock::now()-asked<1s&&result==static_cast<int>(ExecutableMatchState::unavailable),"A running discovery must stop promptly");
  }
}

// Window-server sessions are optional on build machines; window-dependent
// cases run only when a fixture window is observable.
static bool windows_available(Spawner& spawn) {
  const auto image=Spawner::install(spawn.base/"probe/Probe","probe");
  auto& probe=spawn.start_ready(image);
  const bool found=wait_for([&]{return find_session_window(probe.pid).has_value();},8s);
  probe.command("stop");require(probe.wait_exit(5s),"probe fixture ended");
  return found;
}

int main(int argc,char** argv) try {
  if(argc==4&&std::string(argv[1])=="--observed-fixture")return fixture_main(argv[2],argv[3]);
  const auto base=fs::canonical(fs::temp_directory_path())/("openxmb-macos-observed-"+std::to_string(::getpid()));
  fs::remove_all(base);fs::create_directories(base);
  {
    Spawner spawn;spawn.base=base;
    private_unit_checks();
    unsafe_paths(spawn);
    exact_baseline_and_ambiguity(spawn);
    cancellation(spawn);
    if(windows_available(spawn)) {
      exact_lifecycle(spawn);
      directory_mode(spawn);
      std::cout<<"macOS provider observation with windows passed\n";
    } else std::cout<<"SKIP window-dependent observation cases: no window-server session for fixture windows\n";
  }
  std::error_code ignored;fs::remove_all(base,ignored);
  std::cout<<"macOS provider observation identity, pinning, safety and cancellation passed\n";
  return 0;
} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
