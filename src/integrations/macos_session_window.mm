// macOS session-window identity, focus and ScreenCaptureKit capture.
#include "openxmb/integrations/session_window.hpp"
#include "macos_support.hpp"
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace openxmb::integrations {
namespace {
// Windows smaller than this are splash/helper surfaces, not a session client.
constexpr double minimum_side=96;
struct WindowFacts { std::uint32_t number{}; std::int64_t pid{}; CGRect bounds{}; bool onscreen{}; double alpha{1}; long layer{}; };

template<class T> T number(NSDictionary* info,CFStringRef key,T fallback) {
  NSNumber* value=info[(__bridge NSString*)key];
  return [value isKindOfClass:NSNumber.class]?static_cast<T>(value.longLongValue):fallback;
}
std::vector<WindowFacts> windows(CGWindowListOption options,CGWindowID relative=kCGNullWindowID) {
  std::vector<WindowFacts> out;
  CFArrayRef list=CGWindowListCopyWindowInfo(options,relative);
  if(!list)return out;
  NSArray* items=CFBridgingRelease(list);
  for(NSDictionary* info in items) {
    if(![info isKindOfClass:NSDictionary.class])continue;
    WindowFacts facts;
    facts.number=number<std::uint32_t>(info,kCGWindowNumber,0);
    facts.pid=number<std::int64_t>(info,kCGWindowOwnerPID,0);
    facts.layer=number<long>(info,kCGWindowLayer,-1);
    NSNumber* alpha=info[(__bridge NSString*)kCGWindowAlpha];facts.alpha=[alpha isKindOfClass:NSNumber.class]?alpha.doubleValue:1;
    NSNumber* onscreen=info[(__bridge NSString*)kCGWindowIsOnscreen];facts.onscreen=[onscreen isKindOfClass:NSNumber.class]&&onscreen.boolValue;
    NSDictionary* rect=info[(__bridge NSString*)kCGWindowBounds];
    if(![rect isKindOfClass:NSDictionary.class]||!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)rect,&facts.bounds))continue;
    if(facts.number&&facts.pid>0)out.push_back(facts);
  }
  return out;
}
bool eligible(const WindowFacts& w) {
  return w.layer==0&&w.alpha>0&&w.bounds.size.width>=minimum_side&&w.bounds.size.height>=minimum_side;
}
std::optional<WindowFacts> lookup(std::uint32_t number) {
  for(const auto& w:windows(kCGWindowListOptionIncludingWindow,number))if(w.number==number)return w;
  return std::nullopt;
}
bool valid_target(const SessionWindowTarget& target,WindowFacts* facts=nullptr) {
  if(target.pid<=0||!target.handle||target.handle>std::numeric_limits<std::uint32_t>::max())return false;
  const auto creation=macos_detail::process_creation(target.pid);
  if(!creation||*creation!=target.process_creation)return false;
  const auto found=lookup(static_cast<std::uint32_t>(target.handle));
  if(!found||found->pid!=target.pid||!eligible(*found))return false;
  if(facts)*facts=*found;
  return true;
}
NSRunningApplication* application(const SessionWindowTarget& target) {
  return [NSRunningApplication runningApplicationWithProcessIdentifier:static_cast<pid_t>(target.pid)];
}
// The shell window: CG window number from its NSWindow (SDL's cocoa.window).
std::optional<CGRect> own_bounds(std::uintptr_t own_window) {
  if(!own_window)return std::nullopt;
  NSWindow* window=(__bridge NSWindow*)reinterpret_cast<void*>(own_window);
  if(![window isKindOfClass:NSWindow.class]||!window.visible||window.miniaturized)return std::nullopt;
  if(const auto facts=lookup(static_cast<std::uint32_t>(window.windowNumber));facts&&facts->onscreen)return facts->bounds;
  return std::nullopt;
}
// ScreenCaptureKit delivers completions on its own queue. A worker thread
// blocks; the main thread keeps its run loop turning so a completion that
// AppKit routes through it cannot deadlock.
bool wait_for_completion(dispatch_semaphore_t semaphore,double seconds) {
  if(!NSThread.isMainThread)return dispatch_semaphore_wait(semaphore,dispatch_time(DISPATCH_TIME_NOW,static_cast<std::int64_t>(seconds*NSEC_PER_SEC)))==0;
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::duration<double>(seconds);
  while(dispatch_semaphore_wait(semaphore,DISPATCH_TIME_NOW)!=0) {
    if(std::chrono::steady_clock::now()>=deadline)return false;
    [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
  }
  return true;
}
// Completion state outlives an abandoned wait: a late handler still releases
// what it received.
struct Listed { std::mutex mutex; SCWindow* window; std::string failure; };
struct Captured {
  std::mutex mutex; CGImageRef image{}; std::string failure;
  ~Captured(){ if(image)CGImageRelease(image); }
};
std::string text(NSString* value) { const char* utf8=value.UTF8String; return utf8?utf8:""; }
} // namespace

std::optional<SessionWindowTarget> find_session_window(std::int64_t pid) {
  const auto creation=macos_detail::process_creation(pid);
  if(!creation)return {};
  @autoreleasepool {
    // All windows, not only the current Space: a full-screen game owns its own
    // Space and is off screen while OpenXMB is frontmost.
    std::vector<WindowFacts> onscreen, offscreen;
    for(const auto& w:windows(kCGWindowListOptionAll|kCGWindowListExcludeDesktopElements))
      if(w.pid==pid&&eligible(w)) (w.onscreen ? onscreen : offscreen).push_back(w);
    const auto& pool = !onscreen.empty() ? onscreen : offscreen;
    std::optional<WindowFacts> chosen;
    if(pool.size()==1) chosen=pool.front();
    else if(pool.size()>1) {
      // If one substantial main window coexists only with small (<200x150) helper surfaces, pick it.
      std::vector<WindowFacts> substantial;
      for(const auto& w:pool)
        if(w.bounds.size.width>=200&&w.bounds.size.height>=150)substantial.push_back(w);
      if(substantial.size()==1)chosen=substantial.front();
    }
    if(!chosen)return {};
    return SessionWindowTarget{pid,chosen->number,*creation};
  }
}
Result validate_session_window(const SessionWindowTarget& target) {
  @autoreleasepool {
    return valid_target(target)?Result{true,"macOS window identity is current."}:Result{false,"The session window identity is unavailable or no longer valid."};
  }
}
std::optional<SessionWindowBounds> session_window_bounds(const SessionWindowTarget& target) {
  @autoreleasepool {
    WindowFacts facts;if(!valid_target(target,&facts))return {};
    return SessionWindowBounds{static_cast<int>(std::lround(facts.bounds.origin.x)),static_cast<int>(std::lround(facts.bounds.origin.y)),
      static_cast<unsigned>(std::lround(facts.bounds.size.width)),static_cast<unsigned>(std::lround(facts.bounds.size.height))};
  }
}
Result request_session_window_focus(const SessionWindowTarget& target) {
  @autoreleasepool {
    if(!valid_target(target))return {false,"The session window identity is unavailable or no longer valid."};
    NSRunningApplication* app=application(target);
    if(!app)return {false,"The session application is no longer running."};
    // macOS 14 cooperative activation: the active app yields, then the target
    // activates from it. A background caller may be refused by the system.
    [NSApp yieldActivationToApplication:app];
    const BOOL requested=[app activateFromApplication:NSRunningApplication.currentApplication options:NSApplicationActivateAllWindows];
    return requested?Result{true,"macOS activation requested."}:Result{false,"macOS refused to activate the session application."};
  }
}
bool session_window_focused(const SessionWindowTarget& target) {
  @autoreleasepool {
    if(!valid_target(target))return false;
    NSRunningApplication* front=NSWorkspace.sharedWorkspace.frontmostApplication;
    return front&&front.processIdentifier==static_cast<pid_t>(target.pid);
  }
}
Result focus_session_window(const SessionWindowTarget& target) {
  auto requested=request_session_window_focus(target);
  if(!requested)return requested;
  // Activation completes asynchronously through the window server; keep the
  // main run loop turning briefly so the observation reflects it.
  for(int attempt=0;attempt<25;++attempt) {
    if(session_window_focused(target))return {true,"The session application is frontmost."};
    if(NSThread.isMainThread)[[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    else std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return {false,"macOS did not bring the session application to the front. Switch to it with Command-Tab."};
}
namespace macos_detail {
Result request_application_quit(const SessionWindowTarget& target) {
  @autoreleasepool {
    if(!valid_target(target))return {false,"The observed game window changed."};
    NSRunningApplication* app=application(target);
    if(!app||app.terminated)return {false,"The observed game is no longer running."};
    // The standard quit Apple Event: the game may prompt, save or decline.
    // It never signals the process.
    const BOOL sent=[app terminate];
    return {static_cast<bool>(sent),sent?"Quit requested; the game may prompt or remain running.":"macOS could not deliver the quit request to the game."};
  }
}
} // namespace macos_detail
bool session_window_covers(const SessionWindowTarget& target,std::uintptr_t own_window) {
  @autoreleasepool {
    WindowFacts facts;if(!valid_target(target,&facts)||!facts.onscreen)return false;
    const auto own=own_bounds(own_window);
    return own&&CGRectContainsRect(facts.bounds,*own);
  }
}

bool place_session_window_with(const SessionWindowTarget&,std::uintptr_t,std::optional<bool>&,bool) {return false;}

SessionCaptureResult capture_session_window(const SessionWindowTarget& target,const std::filesystem::path& destination,std::uintptr_t,std::stop_token cancellation) {
  if(cancellation.stop_requested())return {CaptureState::unavailable,"Screenshot capture cancelled."};
  @autoreleasepool {
    WindowFacts facts;
    if(!valid_target(target,&facts))return {CaptureState::unavailable,"The game window is no longer available."};
    if(!facts.onscreen)return {CaptureState::pending,"The game window is not on screen yet."};
    if(!CGPreflightScreenCaptureAccess()) {
      CGRequestScreenCaptureAccess();
      return {CaptureState::unavailable,"Allow Screen Recording for OpenXMB in System Settings > Privacy & Security, then try again."};
    }
    // ScreenCaptureKit captures the exact window, excluding every other
    // window and overlay, at its backing resolution.
    const auto wanted_window=static_cast<CGWindowID>(target.handle);const auto wanted_pid=static_cast<pid_t>(target.pid);
    auto listing=std::make_shared<Listed>();
    dispatch_semaphore_t listed=dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES completionHandler:^(SCShareableContent* content,NSError* error) {
      {
        std::lock_guard lock(listing->mutex);
        if(error)listing->failure=text(error.localizedDescription);
        for(SCWindow* candidate in content.windows)
          if(candidate.windowID==wanted_window&&candidate.owningApplication.processID==wanted_pid){listing->window=candidate;break;}
      }
      dispatch_semaphore_signal(listed);
    }];
    if(!wait_for_completion(listed,3))return {CaptureState::unavailable,"ScreenCaptureKit did not list windows in time."};
    SCWindow* window=nil;std::string failure;
    {std::lock_guard lock(listing->mutex);window=listing->window;failure=listing->failure;}
    if(!window)return {CaptureState::pending,failure.empty()?std::string("The game window is not capturable yet."):"The game window cannot be captured: "+failure};
    if(cancellation.stop_requested())return {CaptureState::unavailable,"Screenshot capture cancelled."};
    SCContentFilter* filter=[[SCContentFilter alloc] initWithDesktopIndependentWindow:window];
    SCStreamConfiguration* configuration=[[SCStreamConfiguration alloc] init];
    const CGFloat scale=filter.pointPixelScale>0?filter.pointPixelScale:1;
    configuration.width=static_cast<size_t>(std::lround(filter.contentRect.size.width*scale));
    configuration.height=static_cast<size_t>(std::lround(filter.contentRect.size.height*scale));
    configuration.showsCursor=NO;configuration.ignoreShadowsSingleWindow=YES;
    configuration.colorSpaceName=kCGColorSpaceSRGB;
    if(!configuration.width||!configuration.height)return {CaptureState::pending,"The game window has no visible area yet."};
    auto capture=std::make_shared<Captured>();
    dispatch_semaphore_t captured=dispatch_semaphore_create(0);
    [SCScreenshotManager captureImageWithFilter:filter configuration:configuration completionHandler:^(CGImageRef result,NSError* error) {
      {
        std::lock_guard lock(capture->mutex);
        if(result&&!capture->image)capture->image=CGImageRetain(result);
        if(error)capture->failure=text(error.localizedDescription);
      }
      dispatch_semaphore_signal(captured);
    }];
    if(!wait_for_completion(captured,4))return {CaptureState::unavailable,"ScreenCaptureKit did not return the screenshot in time."};
    CGImageRef image=nullptr;std::string capture_error;
    {std::lock_guard lock(capture->mutex);image=capture->image?CGImageRetain(capture->image):nullptr;capture_error=capture->failure;}
    if(!image)return {CaptureState::unavailable,capture_error.empty()?std::string("The screenshot failed."):"The screenshot failed: "+capture_error};
    struct Release {CGImageRef image;~Release(){CGImageRelease(image);}} release{image};
    if(cancellation.stop_requested())return {CaptureState::unavailable,"Screenshot capture cancelled."};
    if(!valid_target(target))return {CaptureState::unavailable,"The game window changed during capture."};
    // Publish atomically and never replace an existing screenshot.
    static std::atomic<std::uint64_t> serial{};
    auto temporary=destination;temporary+=".tmp-"+std::to_string(getpid())+"-"+std::to_string(++serial);
    NSURL* url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:temporary.c_str()]];
    CGImageDestinationRef output=CGImageDestinationCreateWithURL((__bridge CFURLRef)url,(__bridge CFStringRef)UTTypePNG.identifier,1,nullptr);
    if(!output)return {CaptureState::unavailable,"Cannot create the screenshot file."};
    CGImageDestinationAddImage(output,image,nullptr);
    const bool written=CGImageDestinationFinalize(output);CFRelease(output);
    std::error_code ignored;
    if(!written){std::filesystem::remove(temporary,ignored);return {CaptureState::unavailable,"Cannot write the screenshot file."};}
    if(cancellation.stop_requested()){std::filesystem::remove(temporary,ignored);return {CaptureState::unavailable,"Screenshot capture cancelled."};}
    if(::link(temporary.c_str(),destination.c_str())!=0){std::filesystem::remove(temporary,ignored);return {CaptureState::unavailable,"Cannot publish the screenshot without replacing an existing file."};}
    std::filesystem::remove(temporary,ignored);
    return {CaptureState::saved,"Screenshot saved."};
  }
}
} // namespace openxmb::integrations
