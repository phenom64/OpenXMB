#pragma once
#ifdef __APPLE__
// Private, read-only macOS process identity primitives for ObservedProcess.
// Nothing here can signal, reparent or otherwise manage another process.
#include "macos_support.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <libproc.h>
#include <optional>
#include <iterator>
#include <stop_token>
#include <string>
#include <string_view>
#include <sys/event.h>
#include <sys/param.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace openxmb::integrations::macos_observer {
namespace fs=std::filesystem;

// Owns one descriptor. Used for the retained kqueue process pin.
class Fd {
public:
  Fd()=default;
  explicit Fd(int value) noexcept:value_(value){}
  Fd(Fd&& other) noexcept:value_(std::exchange(other.value_,-1)){}
  Fd& operator=(Fd&& other) noexcept {if(this!=&other){reset();value_=std::exchange(other.value_,-1);}return *this;}
  Fd(const Fd&)=delete;Fd& operator=(const Fd&)=delete;
  ~Fd(){reset();}
  void reset() noexcept {if(value_>=0)::close(value_);value_=-1;}
  [[nodiscard]] int get() const noexcept {return value_;}
  explicit operator bool() const noexcept {return value_>=0;}
private:
  int value_{-1};
};

// The kernel's record of the running image (resolved from its text vnode).
inline std::optional<std::string> image_path(std::int64_t pid,int& error) {
  if(pid<=0||pid>INT_MAX){error=ESRCH;return {};}
  char buffer[PROC_PIDPATHINFO_MAXSIZE]{};
  errno=0;const auto count=::proc_pidpath(static_cast<pid_t>(pid),buffer,sizeof(buffer));
  if(count<=0){error=errno?errno:ESRCH;return {};}
  return std::string(buffer,static_cast<std::size_t>(count));
}

// Real, effective and saved uid must all be this effective user.
inline bool same_user(std::int64_t pid) {
  if(pid<=0||pid>INT_MAX)return false;
  proc_bsdinfo info{};
  if(::proc_pidinfo(static_cast<pid_t>(pid),PROC_PIDTBSDINFO,0,&info,sizeof(info))!=static_cast<int>(sizeof(info)))return false;
  const auto self=::geteuid();
  return info.pbi_uid==self&&info.pbi_ruid==self&&info.pbi_svuid==self;
}
// proc_name is a short command name; never an identity. It only reveals that
// a hidden same-user process may be the requested executable.
inline bool name_matches(std::int64_t pid,std::string_view executable_name) {
  if(pid<=0||pid>INT_MAX)return false;
  char buffer[2*MAXCOMLEN+1]{};
  const auto count=::proc_name(static_cast<pid_t>(pid),buffer,sizeof(buffer));
  if(count<=0)return false;
  const std::string_view name(buffer,static_cast<std::size_t>(count));
  return !name.empty()&&(name==executable_name||(name.size()>=MAXCOMLEN&&executable_name.starts_with(name)));
}

// Wall-clock microseconds, the unit of macos_detail::process_creation.
inline std::optional<std::uint64_t> now_microseconds() {
  timeval now{};if(::gettimeofday(&now,nullptr))return {};
  return static_cast<std::uint64_t>(now.tv_sec)*1000000u+static_cast<std::uint64_t>(now.tv_usec);
}

// An EVFILT_PROC/NOTE_EXIT registration binds to the process itself, not its
// PID number: it reports that exact process' exit even after PID reuse.
inline Fd pin_process(std::int64_t pid,int& error) {
  if(pid<=0||pid>INT_MAX){error=ESRCH;return {};}
  Fd queue(::kqueue());
  if(!queue){error=errno;return {};}
  struct kevent change{};
  EV_SET(&change,static_cast<uintptr_t>(pid),EVFILT_PROC,EV_ADD|EV_ENABLE,NOTE_EXIT,0,nullptr);
  if(::kevent(queue.get(),&change,1,nullptr,0,nullptr)<0){error=errno;return {};}
  return queue;
}
enum class PinState { running, exited, failed };
inline PinState pin_state(int queue) {
  struct kevent event{};const timespec immediately{0,0};
  int ready;do ready=::kevent(queue,nullptr,0,&event,1,&immediately);while(ready<0&&errno==EINTR);
  if(ready<0)return PinState::failed;
  if(!ready)return PinState::running;
  if(event.flags&EV_ERROR)return PinState::failed;
  return event.filter==EVFILT_PROC&&(event.fflags&NOTE_EXIT)?PinState::exited:PinState::running;
}

enum class Enumeration { complete, stopped, limit, failed };
// Snapshot every PID with bounded work. `visit` returns false to end early.
// Stop requests are honored between entries.
template<class Visit>
Enumeration enumerate_processes(std::stop_token stop,std::chrono::steady_clock::time_point deadline,Visit&& visit,std::size_t entry_limit=65536) {
  if(stop.stop_requested())return Enumeration::stopped;
  const auto estimate=::proc_listallpids(nullptr,0);
  if(estimate<0)return Enumeration::failed;
  std::vector<pid_t> pids(static_cast<std::size_t>(estimate)+256);
  const auto bytes=static_cast<int>(std::min<std::size_t>(pids.size()*sizeof(pid_t),INT_MAX));
  const auto count=::proc_listallpids(pids.data(),bytes);
  if(count<0)return Enumeration::failed;
  pids.resize(std::min<std::size_t>(static_cast<std::size_t>(count),pids.size()));
  std::size_t entries=0;
  for(const auto pid:pids) {
    if(stop.stop_requested())return Enumeration::stopped;
    if(++entries>entry_limit||std::chrono::steady_clock::now()>deadline)return Enumeration::limit;
    if(pid<=0)continue;
    if(!visit(static_cast<std::int64_t>(pid)))return Enumeration::complete;
  }
  return Enumeration::complete;
}

inline std::string lower(std::string value) {
  for(auto& c:value)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;
}
// Component-wise strict containment; "/games/Game2/x" is not within "/games/Game".
inline bool within(const fs::path& root,const fs::path& path) {
  auto part=path.begin();
  for(const auto& component:root) {
    if(part==path.end()||component!=*part)return false;
    ++part;
  }
  return part!=path.end();
}
// Bootstrap, launcher, crash, installer and redistributable images are not the
// game process even when they live in its installation root. Inside an
// application bundle, nested helper applications, XPC services, plug-ins and
// framework executables are never the game.
inline bool helper_image(const fs::path& root,const fs::path& image) {
  auto name=lower(image.filename().string());
  name=name.substr(0,name.find('.'));
  for(const auto* exact:{"steam","steam_osx","steamwebhelper","gameoverlayui","launcher","setup","install","installer","bootstrap","bootstrapper","updater","uninstall","reaper","start_protected_game","eac_launcher","eosbootstrapper"})
    if(name==exact)return true;
  for(const auto* prefix:{"unitycrashhandler","crashpad","crashreport","crashsender","crashhandler","easyanticheat","unins","gameoverlay","steamerrorreporter"})
    if(name.starts_with(prefix))return true;
  for(const auto* suffix:{"launcher","bootstrap","bootstrapper","crashhandler","crashreporter","installer","updater","helper"})
    if(name.ends_with(suffix))return true;
  if(name.find(" helper (")!=std::string::npos)return true; // Chromium/Electron "Helper (Renderer)" apps
  auto part=image.begin();
  for(const auto& ignored:root){(void)ignored;if(part!=image.end())++part;}
  bool contents=false;
  for(;part!=image.end();++part) {
    const auto folder=lower(part->string());
    for(const auto* helper:{"_commonredist","redist","redistributables","installers","crashpad","vcredist","directx"})
      if(folder==helper)return true;
    if(contents)for(const auto* nested:{"frameworks","helpers","xpcservices","plugins","library"})
      if(folder==nested)return true;
    contents=folder=="contents";
  }
  return false;
}

// Directory mode never accepts a broad location. `root` MUST be canonical.
inline bool safe_root(const fs::path& root) {
  if(!root.is_absolute()||root.native().size()>PATH_MAX||root.native().find('\0')!=std::string::npos)return false;
  const auto relative=root.relative_path();
  const auto depth=std::distance(relative.begin(),relative.end());
  if(depth<2)return false;
  const auto first=lower(relative.begin()->string());
  for(const auto* system:{"system","library","usr","bin","sbin","etc","dev","cores","opt"})
    if(first==system)return false;
  if(first=="private") {
    // Only per-user and shared temporary trees live below /private.
    const auto second=lower(std::next(relative.begin())->string());
    if(second=="var"){if(depth<4||lower(std::next(relative.begin(),2)->string())!="folders")return false;}
    else if(second!="tmp"||depth<3)return false;
  }
  if(first=="volumes"&&depth<3)return false;
  const auto name=lower(root.filename().string());
  for(const auto* broad:{"steam","steamlibrary","steamapps","common","games","applications","home","users","volumes","library","application support","desktop","documents","downloads","tmp","var","shared",".steam",".local",".config",".cache"})
    if(name==broad)return false;
  std::error_code error;
  if(fs::exists(root/"steamapps",error)||error)return false;
  for(const char* variable:{"HOME","TMPDIR"}) {
    const auto* value=std::getenv(variable);if(!value||!*value)continue;
    const auto location=fs::canonical(fs::path(value),error);
    if(error){error.clear();continue;}
    if(root==location||within(root,location))return false;
  }
  struct stat info{},parent{};
  if(::stat(root.c_str(),&info)||!S_ISDIR(info.st_mode)||::stat(root.parent_path().c_str(),&parent))return false;
  if(info.st_dev!=parent.st_dev)return false;                       // a mount point is a volume/share root
  if(info.st_uid!=::geteuid()&&info.st_uid!=0)return false;       // another user's tree
  if(info.st_mode&S_IWOTH)return false;                             // anyone could plant an image
  return true;
}
}
#endif
