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
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace openxmb::integrations {
namespace {
// Windows smaller than this are splash/helper surfaces, not a session client.
constexpr double minimum_side=96;
struct WindowFacts { std::uint32_t number{}; std::int64_t pid{}; CGRect bounds{}; bool onscreen{}; double alpha{1}; long layer{}; };

template<class T> T number(NSDictionary* info,const void* key,T fallback) {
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
} // namespace

std::optional<SessionWindowTarget> find_session_window(std::int64_t pid) {
  const auto creation=macos_detail::process_creation(pid);
  if(!creation)return {};
  @autoreleasepool {
    // All windows, not only the current Space: a full-screen game owns its own
    // Space and is off screen while OpenXMB is frontmost.
    std::optional<WindowFacts> chosen;unsigned count{};
    for(const auto& w:windows(kCGWindowListOptionAll|kCGWindowListExcludeDesktopElements))
      if(w.pid==pid&&eligible(w)){
        // Prefer an on-screen window; among equals require uniqueness.
        if(!chosen||(w.onscreen&&!chosen->onscreen)){chosen=w;count=1;}
        else if(w.onscreen==chosen->onscreen)++count;
      }
    if(!chosen||count!=1)return {};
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
  // Activation completes asynchronously through the window server; pump the
  // run loop briefly so the observation reflects it.
  for(int attempt=0;attempt<25;++attempt) {
    if(session_window_focused(target))return {true,"The session application is frontmost."};
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
  }
  return {false,"macOS did not bring the session application to the front. Switch to it with Command-Tab."};
}
bool session_window_covers(const SessionWindowTarget& target,std::uintptr_t own_window) {
  @autoreleasepool {
    WindowFacts facts;if(!valid_target(target,&facts)||!facts.onscreen)return false;
    const auto own=own_bounds(own_window);
    return own&&CGRectContainsRect(facts.bounds,*own);
  }
}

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
    __block SCWindow* window=nil;__block NSString* failure=nil;
    dispatch_semaphore_t listed=dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES completionHandler:^(SCShareableContent* content,NSError* error) {
      if(error)failure=error.localizedDescription;
      for(SCWindow* candidate in content.windows)
        if(candidate.windowID==static_cast<CGWindowID>(target.handle)&&candidate.owningApplication.processID==static_cast<pid_t>(target.pid)){window=candidate;break;}
      dispatch_semaphore_signal(listed);
    }];
    if(dispatch_semaphore_wait(listed,dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC))!=0)return {CaptureState::unavailable,"ScreenCaptureKit did not list windows in time."};
    if(!window)return {CaptureState::pending,failure?std::string("The game window cannot be captured: ")+failure.UTF8String:"The game window is not capturable yet."};
    if(cancellation.stop_requested())return {CaptureState::unavailable,"Screenshot capture cancelled."};
    SCContentFilter* filter=[[SCContentFilter alloc] initWithDesktopIndependentWindow:window];
    SCStreamConfiguration* configuration=[[SCStreamConfiguration alloc] init];
    const CGFloat scale=filter.pointPixelScale>0?filter.pointPixelScale:1;
    configuration.width=static_cast<size_t>(std::lround(filter.contentRect.size.width*scale));
    configuration.height=static_cast<size_t>(std::lround(filter.contentRect.size.height*scale));
    configuration.showsCursor=NO;configuration.ignoreShadowsSingleWindow=YES;
    configuration.colorSpaceName=kCGColorSpaceSRGB;
    if(!configuration.width||!configuration.height)return {CaptureState::pending,"The game window has no visible area yet."};
    __block CGImageRef image=nullptr;__block NSString* capture_error=nil;
    dispatch_semaphore_t captured=dispatch_semaphore_create(0);
    [SCScreenshotManager captureImageWithFilter:filter configuration:configuration completionHandler:^(CGImageRef result,NSError* error) {
      if(result)image=CGImageRetain(result);
      if(error)capture_error=error.localizedDescription;
      dispatch_semaphore_signal(captured);
    }];
    if(dispatch_semaphore_wait(captured,dispatch_time(DISPATCH_TIME_NOW,4*NSEC_PER_SEC))!=0)return {CaptureState::unavailable,"ScreenCaptureKit did not return the screenshot in time."};
    if(!image)return {CaptureState::unavailable,capture_error?std::string("The screenshot failed: ")+capture_error.UTF8String:"The screenshot failed."};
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
