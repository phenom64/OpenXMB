// macOS in-game XMB host, session shortcut and process identity.
#include "macos_support.hpp"
#include "overlay_backend.hpp"
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <Carbon/Carbon.h>
#include <libproc.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using openxmb::integrations::OverlayBounds;
using openxmb::integrations::OverlayCallback;
using openxmb::integrations::OverlayInput;
using openxmb::integrations::OverlayInputKind;
using openxmb::integrations::OverlayStats;
using openxmb::integrations::Result;

namespace openxmb::integrations::macos_detail {
std::optional<std::uint64_t> process_creation(std::int64_t pid) {
  if(pid<=0||pid>std::numeric_limits<pid_t>::max())return {};
  proc_bsdinfo info{};
  if(proc_pidinfo(static_cast<pid_t>(pid),PROC_PIDTBSDINFO,0,&info,sizeof(info))!=static_cast<int>(sizeof(info)))return {};
  if(info.pbi_uid!=geteuid()||info.pbi_status==SZOMB)return {};
  const auto value=static_cast<std::uint64_t>(info.pbi_start_tvsec)*1000000u+static_cast<std::uint64_t>(info.pbi_start_tvusec);
  return value?std::optional{value}:std::nullopt;
}
} // namespace openxmb::integrations::macos_detail

// ---------------------------------------------------------------- overlay
@interface OXMBOverlayPanel : NSPanel
@property(nonatomic) BOOL interactive;
@end
@implementation OXMBOverlayPanel
// Borderless panels refuse key status by default; only the interactive
// host accepts it. Neither ever becomes the main window.
- (BOOL)canBecomeKeyWindow { return self.interactive; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface OXMBOverlayView : NSView
- (void)emit:(OverlayInput)input;
@end
@implementation OXMBOverlayView {
@public
  OverlayCallback callback;
}
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }
- (BOOL)isFlipped { return YES; }
- (void)emit:(OverlayInput)input { if(callback) { try { callback(input); } catch(...) {} } }
static unsigned oxmb_modifiers(NSEventModifierFlags flags) {
  unsigned value=0;
  if(flags&NSEventModifierFlagShift)value|=1u;
  if(flags&NSEventModifierFlagControl)value|=2u;
  if(flags&NSEventModifierFlagOption)value|=4u;
  if(flags&NSEventModifierFlagCommand)value|=8u;
  return value;
}
// Command key equivalents reach the key window before keyDown and, when it
// declines them, OpenXMB's main menu (whose Quit item would end the shell).
// The overlay owns every Command chord while it is key.
- (BOOL)performKeyEquivalent:(NSEvent*)event {
  if(event.type!=NSEventTypeKeyDown||!(event.modifierFlags&NSEventModifierFlagCommand))return [super performKeyEquivalent:event];
  // Command-Q and Command-W close the overlay, matching Alt+F4 on Windows.
  if(event.keyCode==kVK_ANSI_Q||event.keyCode==kVK_ANSI_W){[self emit:OverlayInput{OverlayInputKind::close}];return YES;}
  // AppKit sends no keyUp for a Command chord; report a complete press.
  const unsigned modifiers=oxmb_modifiers(event.modifierFlags);
  [self emit:OverlayInput{OverlayInputKind::key_down,event.keyCode,event.keyCode,modifiers,0,0,static_cast<bool>(event.ARepeat)}];
  [self emit:OverlayInput{OverlayInputKind::key_up,event.keyCode,event.keyCode,modifiers,0,0,false}];
  return YES;
}
- (void)keyDown:(NSEvent*)event {
  if((event.modifierFlags&NSEventModifierFlagCommand)&&(event.keyCode==kVK_ANSI_Q||event.keyCode==kVK_ANSI_W)) {[self emit:OverlayInput{OverlayInputKind::close}];return;}
  [self emit:OverlayInput{OverlayInputKind::key_down,event.keyCode,event.keyCode,oxmb_modifiers(event.modifierFlags),0,0,static_cast<bool>(event.ARepeat)}];
}
- (void)keyUp:(NSEvent*)event { [self emit:OverlayInput{OverlayInputKind::key_up,event.keyCode,event.keyCode,oxmb_modifiers(event.modifierFlags),0,0,false}]; }
- (OverlayInput)pointer:(NSEvent*)event kind:(OverlayInputKind)kind button:(unsigned)button {
  const NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
  return OverlayInput{kind,button,0,oxmb_modifiers(event.modifierFlags),static_cast<int>(point.x),static_cast<int>(point.y),false};
}
- (void)mouseMoved:(NSEvent*)event { [self emit:[self pointer:event kind:OverlayInputKind::mouse_move button:0]]; }
- (void)mouseDragged:(NSEvent*)event { [self mouseMoved:event]; }
- (void)mouseDown:(NSEvent*)event { [self emit:[self pointer:event kind:OverlayInputKind::mouse_down button:1]]; }
- (void)mouseUp:(NSEvent*)event { [self emit:[self pointer:event kind:OverlayInputKind::mouse_up button:1]]; }
- (void)rightMouseDown:(NSEvent*)event { [self emit:[self pointer:event kind:OverlayInputKind::mouse_down button:3]]; }
- (void)rightMouseUp:(NSEvent*)event { [self emit:[self pointer:event kind:OverlayInputKind::mouse_up button:3]]; }
- (void)otherMouseDown:(NSEvent*)event { if(event.buttonNumber==2)[self emit:[self pointer:event kind:OverlayInputKind::mouse_down button:2]]; }
- (void)otherMouseUp:(NSEvent*)event { if(event.buttonNumber==2)[self emit:[self pointer:event kind:OverlayInputKind::mouse_up button:2]]; }
@end

@interface OXMBOverlayDelegate : NSObject <NSWindowDelegate>
@property(nonatomic, weak) OXMBOverlayView* view;
@end
@implementation OXMBOverlayDelegate
- (void)windowDidResignKey:(NSNotification*)notification { (void)notification; [self.view emit:OverlayInput{OverlayInputKind::focus_lost}]; }
- (BOOL)windowShouldClose:(NSWindow*)sender { (void)sender; [self.view emit:OverlayInput{OverlayInputKind::close}]; return NO; }
@end

namespace openxmb::integrations::detail {
namespace {
constexpr unsigned dimension_limit=16384;
NSRect cocoa_frame(OverlayBounds bounds) {
  // Global top-left points (CG/SDL) -> Cocoa bottom-left points. The primary
  // screen (index 0) anchors both coordinate systems.
  NSArray<NSScreen*>* screens=NSScreen.screens;
  const CGFloat primary=screens.count?screens[0].frame.size.height:0;
  return NSMakeRect(bounds.x,primary-bounds.y-static_cast<CGFloat>(bounds.height),bounds.width,bounds.height);
}
NSRect screen_signature(NSScreen* screen) { return screen?screen.frame:NSZeroRect; }

class MacOverlay final : public OverlayBackend {
public:
  OXMBOverlayPanel* panel{};
  OXMBOverlayView* view{};
  OXMBOverlayDelegate* delegate{};
  OverlayBounds bounds{};
  NSRect screen{};
  CGFloat scale{1};
  std::vector<std::uint8_t> pixels;
  OverlayStats counters{};
  bool has_frame{},passive{};

  ~MacOverlay() override {
    if(panel){[panel orderOut:nil];panel.delegate=nil;[panel close];}
    if(view)view->callback={};
    panel=nil;view=nil;delegate=nil;
  }
  Result create(OverlayBounds value,OverlayCallback callback,bool is_passive) {
    if(!NSThread.isMainThread)return {false,"The macOS overlay must be created on the main thread."};
    if(!value.width||!value.height||value.width>dimension_limit||value.height>dimension_limit)return {false,"The overlay size is invalid."};
    (void)[NSApplication sharedApplication];
    passive=is_passive;bounds=value;
    const NSRect frame=cocoa_frame(value);
    panel=[[OXMBOverlayPanel alloc] initWithContentRect:frame
      styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    if(!panel)return {false,"macOS could not create the overlay panel."};
    panel.interactive=!passive;
    panel.releasedWhenClosed=NO;
    panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;panel.hasShadow=NO;
    // Above full-screen applications, the menu bar and the Dock; present in
    // every Space (including a game's full-screen Space) without switching.
    panel.level=NSScreenSaverWindowLevel;
    panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|
      NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
    panel.hidesOnDeactivate=NO;panel.floatingPanel=YES;panel.becomesKeyOnlyIfNeeded=NO;
    panel.ignoresMouseEvents=passive;panel.acceptsMouseMovedEvents=!passive;
    panel.animationBehavior=NSWindowAnimationBehaviorNone;
    view=[[OXMBOverlayView alloc] initWithFrame:NSMakeRect(0,0,frame.size.width,frame.size.height)];
    view.wantsLayer=YES;view.layer.opaque=NO;view.layer.contentsGravity=kCAGravityResize;
    view.layer.actions=@{@"contents":[NSNull null],@"bounds":[NSNull null],@"position":[NSNull null]};
    if(!passive)view->callback=std::move(callback);
    panel.contentView=view;
    delegate=[[OXMBOverlayDelegate alloc] init];delegate.view=view;panel.delegate=delegate;
    screen=screen_signature(panel.screen);
    scale=panel.backingScaleFactor>0?panel.backingScaleFactor:1;
    return {true,{}};
  }
  Result resize(OverlayBounds value) override {
    if(!NSThread.isMainThread||!panel)return {false,"The overlay is not prepared on this UI thread."};
    if(!value.width||!value.height||value.width>dimension_limit||value.height>dimension_limit)return {false,"The overlay size is invalid."};
    bounds=value;has_frame=false;
    [panel setFrame:cocoa_frame(value) display:NO];
    screen=screen_signature(panel.screen);
    return {true,{}};
  }
  Result present(std::span<const std::uint8_t> bgra,unsigned width,unsigned height,std::size_t stride) override {
    if(!NSThread.isMainThread||!panel)return {false,"The overlay is not prepared on this UI thread."};
    const auto begin=std::chrono::steady_clock::now();
    const auto row=static_cast<std::size_t>(width)*4;
    pixels.resize(row*height);
    if(auto converted=convert_overlay_bgra(bgra,width,height,stride,pixels,row);!converted)return converted;
    const auto ready=std::chrono::steady_clock::now();
    CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFDataRef data=CFDataCreate(nullptr,pixels.data(),static_cast<CFIndex>(pixels.size()));
    CGDataProviderRef provider=data?CGDataProviderCreateWithCFData(data):nullptr;
    CGImageRef image=provider&&space?CGImageCreate(width,height,8,32,row,space,
      static_cast<CGBitmapInfo>(static_cast<std::uint32_t>(kCGImageAlphaPremultipliedFirst)|static_cast<std::uint32_t>(kCGBitmapByteOrder32Little)),provider,nullptr,false,kCGRenderingIntentDefault):nullptr;
    if(provider)CGDataProviderRelease(provider);
    if(data)CFRelease(data);
    if(space)CGColorSpaceRelease(space);
    if(!image)return {false,"macOS could not wrap the overlay frame in a CGImage."};
    [CATransaction begin];[CATransaction setDisableActions:YES];
    view.layer.contents=(__bridge id)image;
    // A frame rendered at backing resolution keeps Retina sharpness.
    view.layer.contentsScale=static_cast<CGFloat>(width)/std::max<CGFloat>(1,view.bounds.size.width);
    [CATransaction commit];
    CGImageRelease(image);
    if(panel.visible&&passive)[panel orderFrontRegardless];
    const auto end=std::chrono::steady_clock::now();
    ++counters.frames;
    counters.conversion_ns+=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(ready-begin).count());
    counters.present_ns+=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(end-ready).count());
    has_frame=true;return {true,{}};
  }
  Result show(bool activate) override {
    if(!NSThread.isMainThread||!panel)return {false,"The overlay is not prepared on this UI thread."};
    if(!has_frame)return {false,"The overlay needs a rendered frame before it can be shown."};
    if(activate&&passive)return {false,"A passive notification host cannot take focus."};
    if(!activate){[panel orderFrontRegardless];return {true,{}};}
    // A non-activating panel becomes key without activating OpenXMB, so the
    // game's Space stays current and its application stays frontmost.
    [panel makeKeyAndOrderFront:nil];
    [panel makeFirstResponder:view];
    if(!panel.keyWindow) {
      [NSApp activateIgnoringOtherApps:YES];
      [panel makeKeyAndOrderFront:nil];
      [panel makeFirstResponder:view];
    }
    if(!panel.visible){return {false,"macOS did not show the overlay panel."};}
    if(!panel.keyWindow){[panel orderOut:nil];return {false,"macOS did not give the overlay keyboard focus."};}
    return {true,"Overlay focus: non-activating panel is the key window."};
  }
  void hide() override { if(NSThread.isMainThread&&panel)[panel orderOut:nil]; }
  bool visible() const override { return panel&&panel.visible; }
  bool focused() const override { return panel&&panel.visible&&panel.keyWindow; }
  bool display_changed() const override {
    if(!panel)return false;
    return !NSEqualRects(screen_signature(panel.screen),screen)||(panel.backingScaleFactor>0&&panel.backingScaleFactor!=scale);
  }
  std::uintptr_t native_handle() const override { return static_cast<std::uintptr_t>(panel?panel.windowNumber:0); }
  OverlayStats stats() const override { return counters; }
};
} // namespace

std::unique_ptr<OverlayBackend> make_macos_overlay(OverlayBounds bounds,OverlayCallback callback,bool passive,Result& error) {
  @autoreleasepool {
    auto host=std::make_unique<MacOverlay>();
    error=host->create(bounds,std::move(callback),passive);
    if(!error)return {};
    return host;
  }
}
} // namespace openxmb::integrations::detail

// ---------------------------------------------------------------- hotkey
namespace openxmb::integrations::macos_detail {
namespace {
std::atomic<std::uint32_t> next_identifier{1};
class CarbonHotkey final : public Hotkey {
public:
  EventHotKeyRef reference{};
  EventHandlerRef handler{};
  std::uint32_t identifier{};
  unsigned presses{};
  bool held{};
  static OSStatus received(EventHandlerCallRef,EventRef event,void* context) {
    auto* self=static_cast<CarbonHotkey*>(context);
    EventHotKeyID id{};
    if(GetEventParameter(event,kEventParamDirectObject,typeEventHotKeyID,nullptr,sizeof(id),nullptr,&id)!=noErr||id.id!=self->identifier)
      return eventNotHandledErr;
    // Held keys deliver no repeated pressed events; pressed/released pairs
    // keep genuine rapid taps separate.
    if(GetEventKind(event)==kEventHotKeyPressed){if(!self->held)++self->presses;self->held=true;}
    else self->held=false;
    return noErr;
  }
  ~CarbonHotkey() override {
    if(reference)UnregisterEventHotKey(reference);
    if(handler)RemoveEventHandler(handler);
  }
  unsigned take_presses() override { return std::exchange(presses,0u); }
};
} // namespace
std::unique_ptr<Hotkey> make_hotkey(unsigned key,Result& error) {
  if(!NSThread.isMainThread){error={false,"Configure the session shortcut on the main thread."};return {};}
  static constexpr UInt32 codes[]{kVK_F1,kVK_F2,kVK_F3,kVK_F4};
  if(key<1||key>4){error={false,"Choose a session shortcut from Ctrl+Shift+F1 through Ctrl+Shift+F4."};return {};}
  auto hotkey=std::make_unique<CarbonHotkey>();
  hotkey->identifier=next_identifier++;
  const EventTypeSpec kinds[]{{kEventClassKeyboard,kEventHotKeyPressed},{kEventClassKeyboard,kEventHotKeyReleased}};
  if(InstallEventHandler(GetApplicationEventTarget(),&CarbonHotkey::received,2,kinds,hotkey.get(),&hotkey->handler)!=noErr) {
    error={false,"macOS could not install the session shortcut handler."};return {};
  }
  const EventHotKeyID id{'OXMB',hotkey->identifier};
  const auto status=RegisterEventHotKey(codes[key-1],controlKey|shiftKey,id,GetApplicationEventTarget(),0,&hotkey->reference);
  if(status!=noErr) {
    error={false,status==eventHotKeyExistsErr?"The session shortcut is already in use. Choose another shortcut.":"macOS could not register the session shortcut."};
    return {};
  }
  error={true,"macOS session shortcut registered."};
  return hotkey;
}
std::unique_ptr<Hotkey> make_home_hotkey(Result& error) {
  if(!NSThread.isMainThread){error={false,"Configure the session shortcut on the main thread."};return {};}
  auto hotkey=std::make_unique<CarbonHotkey>();
  hotkey->identifier=next_identifier++;
  const EventTypeSpec kinds[]{{kEventClassKeyboard,kEventHotKeyPressed},{kEventClassKeyboard,kEventHotKeyReleased}};
  if(InstallEventHandler(GetApplicationEventTarget(),&CarbonHotkey::received,2,kinds,hotkey.get(),&hotkey->handler)!=noErr) {
    error={false,"macOS could not install the session shortcut handler."};return {};
  }
  const EventHotKeyID id{'OXMB',hotkey->identifier};
  const auto status=RegisterEventHotKey(kVK_Home,0,id,GetApplicationEventTarget(),0,&hotkey->reference);
  if(status!=noErr) {
    error={false,status==eventHotKeyExistsErr?"The Home shortcut is already in use. Choose another shortcut.":"macOS could not register the Home shortcut."};
    return {};
  }
  error={true,"macOS Home session shortcut registered."};
  return hotkey;
}
} // namespace openxmb::integrations::macos_detail
