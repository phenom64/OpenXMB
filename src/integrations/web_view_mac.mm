// Process-isolated macOS web surface for OpenXMB's browser protocol.
//
// Same contract as the Windows (web_view_win.cpp) and Linux (web_view.cpp)
// helpers: `openxmb-web <url> <shell-pid> <profile-dir> <state-file>`. The helper
// publishes page state to <state-file> and reads queued commands from
// page-command.json beside it. Everything here runs on the main thread (AppKit,
// WebKit and every callback), so no locking is needed.
//
// Presentation: a borderless, non-activating NSPanel holding a WKWebView is
// laid over the shell window at the same 1094x928 viewport the other backends
// use. A separate process cannot add a view to the shell's NSWindow, so the
// panel tracks the shell window's frame (CGWindowList) and is ordered out
// whenever the shell is not the frontmost application. The panel never becomes
// key, so keyboard focus stays with the shell exactly like the Windows child:
// the shell forwards controller input (pointer, click, scroll, tab, Enter) as
// "input" commands that this process turns into events for the web view.
//
// Compile with ARC (-fobjc-arc), C++23, macOS 15.0 SDK; link AppKit and WebKit.
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <WebKit/WebKit.h>
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "openxmb/integrations/desktop.hpp"
#include "browser_document.hpp"
#include "browser_keys.hpp"

using openxmb::integrations::BrowserControl;
namespace oxmb { struct Browser; }

namespace {
std::string utf8(NSString* text) {
  const char* bytes = text ? text.UTF8String : nullptr;
  return bytes ? std::string(bytes) : std::string();
}
NSString* ns(const std::string& text) {
  NSString* value = [NSString stringWithUTF8String:text.c_str()];
  return value ? value : @"";
}
bool web_uri(const std::string& uri) { return bool(openxmb::integrations::validate_browser_url(uri)); }
// WKWebView cannot place its data in an arbitrary directory. A persistent
// store identified by a UUID derived from the profile path gives every profile
// its own cookies and storage, kept across launches.
NSUUID* store_identifier(const std::string& profile) {
  unsigned char digest[CC_SHA256_DIGEST_LENGTH]{};
  CC_SHA256(profile.data(), static_cast<CC_LONG>(profile.size()), digest);
  uuid_t bytes{};
  std::copy_n(digest, sizeof(bytes), bytes);
  bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0f) | 0x50);  // version 5 layout
  bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3f) | 0x80);  // RFC 4122 variant
  return [[NSUUID alloc] initWithUUIDBytes:bytes];
}
// Focus traversal for the controller Tab / reverse-Tab buttons (as on Windows).
std::string traversal_script(int direction) {
  return std::string("(()=>{const a=[...document.querySelectorAll('a[href],button,input,select,textarea,[tabindex]')]"
                     ".filter(e=>!e.disabled&&e.tabIndex>=0&&e.getClientRects().length);"
                     "a.sort((x,y)=>(x.tabIndex||32768)-(y.tabIndex||32768));const n=a.length;"
                     "if(n)a[(a.indexOf(document.activeElement)+") + std::to_string(direction) + "+n)%n].focus();})();";
}
// window.chrome.webview is what browser_document_script() talks to; map it onto
// WebKit message handlers. Replies from the shell arrive through __dispatch.
const char* const bridge_script = R"JS((()=>{
if(window.chrome&&window.chrome.webview&&window.chrome.webview.__openxmb)return;
const listeners=[];
const handlers=window.webkit&&window.webkit.messageHandlers;
window.chrome=window.chrome||{};
window.chrome.webview={__openxmb:true,
  postMessage(message){if(handlers&&handlers.openxmb)handlers.openxmb.postMessage(message);},
  addEventListener(type,listener){if(type==='message')listeners.push(listener);},
  __dispatch(data){for(const listener of listeners){try{listener({data});}catch(_){}}}};
if(window===top&&handlers&&handlers.openxmbHover){
  let last='';
  const report=value=>{if(value!==last){last=value;handlers.openxmbHover.postMessage(value);}};
  addEventListener('mouseover',e=>{const a=e.target&&e.target.closest?e.target.closest('a[href]'):null;report(a?a.href:'');},true);
  addEventListener('mouseout',e=>{if(!e.relatedTarget)report('');},true);
}
})();
)JS";
}  // namespace

@interface OXMBPanel : NSPanel
@end
@implementation OXMBPanel
// Never key or main: keyboard focus stays with the shell window.
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface OXMBDelegate : NSObject <WKNavigationDelegate, WKUIDelegate, WKScriptMessageHandler, WKDownloadDelegate>
@property(nonatomic, assign) oxmb::Browser* owner;
@end

namespace oxmb {
struct Browser {
  pid_t parent{};
  std::filesystem::path state_path, profile, downloads;
  std::string uri, title{"Opening Internet Browser"}, hover, error, status, clear_token;
  bool loading{true}, address_requested{}, back{}, forward{}, visible{true}, closing{}, ready{};
  bool menu_active{}, clearing{}, pending_clear{}, options_requested{};
  bool osk_enabled{true}, edit_requested{}, edit_password{}, edit_multiline{};
  bool snapshot_ok{}, snapshot_pending{}, parent_found{};
  std::uint64_t edit_token{}, snapshot_token{};
  std::string edit_id, last_edit_id, edit_value, edit_label, edit_diagnostic;
  unsigned script_messages{}, editable_messages{}, ticks{};
  int options_scancode{43}, parent_layer{};
  double zoom{1.0}, pointer_x{0.5}, pointer_y{0.5};
  std::int64_t sequence{};
  std::string last_published;
  std::chrono::steady_clock::time_point last_write{};

  OXMBPanel* panel{};
  WKWebView* view{};
  WKWebsiteDataStore* store{};
  OXMBDelegate* delegate{};
  WKFrameInfo* edit_frame{};

  // ------------------------------------------------------------ state
  void publish(bool force = false) {
    nlohmann::json output{{"uri", uri}, {"title", title}, {"hover", hover}, {"loading", loading},
      {"address_requested", address_requested}, {"back", back}, {"forward", forward}, {"error", error},
      {"ready", ready}, {"command_sequence", sequence}, {"window", 0}, {"status", status},
      {"clearing_site_data", clearing}, {"site_data_token", clear_token}, {"zoom", zoom * 100},
      {"snapshot_token", snapshot_token}, {"snapshot_ok", snapshot_ok}, {"options_requested", options_requested},
      {"edit_token", edit_token}, {"edit_requested", edit_requested}, {"edit_password", edit_password},
      {"edit_multiline", edit_multiline}, {"edit_value", edit_password ? std::string{} : edit_value},
      {"edit_label", edit_label}, {"osk_enabled", osk_enabled}};
    output["edit_debug"] = {{"messages", script_messages}, {"editable", editable_messages}, {"result", edit_diagnostic}};
    const auto text = output.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    const auto now = std::chrono::steady_clock::now();
    if(!force && text == last_published && now - last_write < std::chrono::seconds(1)) return;
    last_published = text;
    last_write = now;
    auto pending = state_path;
    pending += ".tmp";
    {
      std::ofstream file(pending, std::ios::binary | std::ios::trunc);
      file << text;
      file.close();
      if(!file) return;
    }
    std::error_code ignored;
    std::filesystem::rename(pending, state_path, ignored);
  }
  void fail(const std::string& operation, const std::string& detail) {
    error = operation + ". " + detail;
    title = "Internet Browser: " + error;
    loading = false;
    ready = false;
    apply_presentation();
    publish(true);
  }
  void refresh() {
    if(!view) return;
    if(NSURL* url = view.URL; url.absoluteString.length) uri = utf8(url.absoluteString);
    if(NSString* page_title = view.title; page_title.length) title = utf8(page_title);
    loading = view.loading;
    back = view.canGoBack;
    forward = view.canGoForward;
  }

  // ------------------------------------------------------- presentation
  // Follows the shell window. Content layout is the shared 1920x1080 design
  // space letterboxed into the window; the panel covers its page viewport.
  void update_frame(bool force) {
    CGRect bounds{};
    int layer = 0;
    bool found = false;
    double best = 0;
    NSArray* windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
      kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for(NSDictionary* info in windows) {
      if([info[(__bridge NSString*)kCGWindowOwnerPID] intValue] != parent) continue;
      const int window_layer = [info[(__bridge NSString*)kCGWindowLayer] intValue];
      if(window_layer > 24) continue;  // the shell window, windowed or full screen
      CGRect candidate{};
      if(!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(__bridge NSString*)kCGWindowBounds], &candidate)) continue;
      const double area = candidate.size.width * candidate.size.height;
      if(candidate.size.width < 200 || candidate.size.height < 200 || area <= best) continue;
      best = area; bounds = candidate; layer = window_layer; found = true;
    }
    parent_found = found;
    parent_layer = layer;
    if(!found || !panel) return;
    NSArray<NSScreen*>* screens = NSScreen.screens;
    const CGFloat primary = screens.count ? screens[0].frame.size.height : bounds.size.height;
    bool full_screen = false;
    for(NSScreen* screen in screens) {
      const NSRect f = screen.frame;
      const CGRect cg = CGRectMake(f.origin.x, primary - f.origin.y - f.size.height, f.size.width, f.size.height);
      if(std::fabs(cg.origin.x - bounds.origin.x) < 2 && std::fabs(cg.origin.y - bounds.origin.y) < 2 &&
         std::fabs(cg.size.width - bounds.size.width) < 2 && std::fabs(cg.size.height - bounds.size.height) < 2) full_screen = true;
    }
    CGRect content = bounds;
    if(!full_screen) {  // CGWindowList bounds include the standard title bar
      constexpr CGFloat title_bar = 28;
      content.origin.y += title_bar;
      content.size.height -= title_bar;
    }
    const double scale = std::min(content.size.width / 1920.0, content.size.height / 1080.0);
    const double ox = (content.size.width - 1920 * scale) / 2, oy = (content.size.height - 1080 * scale) / 2;
    const double w = std::max(1.0, std::floor(1094 * scale)), h = std::max(1.0, std::floor(928 * scale));
    const double x = content.origin.x + ox + std::floor(414 * scale);
    const double top = content.origin.y + oy + std::floor(76 * scale);
    const NSRect frame = NSMakeRect(x, primary - top - h, w, h);
    if(force || !NSEqualRects(frame, panel.frame)) [panel setFrame:frame display:YES];
    const NSWindowLevel level = layer > 0 ? layer + 1 : NSFloatingWindowLevel;
    if(panel.level != level) panel.level = level;
  }
  bool parent_frontmost() const {
    NSRunningApplication* front = NSWorkspace.sharedWorkspace.frontmostApplication;
    return front && (front.processIdentifier == parent || front.processIdentifier == getpid());
  }
  void apply_presentation() {
    if(!panel) return;
    const bool show = visible && error.empty() && parent_found && parent_frontmost();
    if(show && !panel.visible) [panel orderFrontRegardless];
    else if(!show && panel.visible) [panel orderOut:nil];
    panel.ignoresMouseEvents = menu_active;
  }
  void reveal() {
    menu_active = false;
    visible = true;
    apply_presentation();
  }
  void return_focus() {
    NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:parent];
    if(!app || app.active) return;
    // macOS 14+ cooperative activation: this process yields, the shell activates.
    [NSApp yieldActivationToApplication:app];
    [app activateFromApplication:NSRunningApplication.currentApplication options:NSApplicationActivateAllWindows];
  }

  // -------------------------------------------------------- navigation
  void navigate(const std::string& value) {
    if(!web_uri(value)) return;
    uri = value;
    if(!view) return;
    error.clear();
    hover.clear();
    NSURL* url = [NSURL URLWithString:ns(value)];
    if(!url) { fail("Unable to navigate", "The address is not valid."); return; }
    [view loadRequest:[NSURLRequest requestWithURL:url]];
  }
  void run_script(const std::string& script) {
    if(view) [view evaluateJavaScript:ns(script) completionHandler:nil];
  }
  void install_script() {
    const auto document = openxmb::integrations::detail::browser_document_script(
      openxmb::integrations::detail::browser_key_code(options_scancode), osk_enabled);
    const auto source = ns(std::string(bridge_script) + document);
    WKUserContentController* controller = view.configuration.userContentController;
    [controller removeAllUserScripts];
    [controller addUserScript:[[WKUserScript alloc] initWithSource:source
      injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:NO]];
    // Apply to the page that is already loaded (also relays config to frames).
    [view evaluateJavaScript:source completionHandler:nil];
  }
  void configure(const std::string& encoded) {
    const auto settings = nlohmann::json::parse(encoded, nullptr, false);
    if(!settings.is_object()) return;
    const int scancode = settings.value("options_scancode", 43);
    const bool osk = settings.value("osk", true);
    if(scancode != options_scancode || osk != osk_enabled) {
      options_scancode = scancode;
      osk_enabled = osk;
      if(!osk && edit_requested) finish_edit(false, {});
      if(view) install_script();
    }
    const double percent = settings.value("zoom", 100.0);
    if(!std::isfinite(percent) || percent < 25 || percent > 500) { status = "Browser zoom must be between 25% and 500%."; return; }
    zoom = percent / 100.0;
    if(view) view.pageZoom = zoom;
    const auto directory = settings.value("downloads", std::string{});
    downloads = directory.empty() ? std::filesystem::path{} : std::filesystem::path(directory);
    if(!downloads.empty()) {
      std::error_code ec;
      if(!downloads.is_absolute()) { status = "Choose an absolute browser download folder."; downloads.clear(); return; }
      std::filesystem::create_directories(downloads, ec);
      if(ec) { status = "Cannot use the browser download folder: " + ec.message(); downloads.clear(); return; }
    }
  }
  void clear_data() {
    if(!store || clearing || !pending_clear) return;
    pending_clear = false;
    clearing = true;
    status = "Clearing browser cookies, site storage and cache…";
    publish(true);
    // The request token is persisted only after the data was removed. A clear
    // requested while no browser is open runs on the next launch.
    const auto requested = clear_token;
    [store removeDataOfTypes:WKWebsiteDataStore.allWebsiteDataTypes
               modifiedSince:[NSDate dateWithTimeIntervalSince1970:0]
           completionHandler:^{
      clearing = false;
      status = "Browser site data cleared.";
      std::ofstream(profile / "cleared-site-data-token", std::ios::binary | std::ios::trunc) << requested;
      publish(true);
      if(pending_clear) clear_data();
    }];
  }

  // ----------------------------------------------------------- snapshot
  // Capture the visible page so the shell can keep drawing it after this panel
  // is hidden (see browser_freeze.hpp). The token changes after every attempt.
  void capture_snapshot() {
    if(snapshot_pending) return;
    const auto finish_capture = [this](bool ok) { snapshot_pending = false; snapshot_ok = ok; ++snapshot_token; publish(true); };
    if(!view || !error.empty() || !visible || !panel.visible) { finish_capture(false); return; }
    snapshot_pending = true;
    WKSnapshotConfiguration* configuration = [[WKSnapshotConfiguration alloc] init];
    configuration.afterScreenUpdates = YES;
    [view takeSnapshotWithConfiguration:configuration completionHandler:^(NSImage* image, NSError* snapshot_error) {
      bool ok = false;
      if(image && !snapshot_error) {
        CGImageRef raw = [image CGImageForProposedRect:nil context:nil hints:nil];
        if(raw) {
          NSBitmapImageRep* representation = [[NSBitmapImageRep alloc] initWithCGImage:raw];
          NSData* png = [representation representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
          const auto destination = state_path.parent_path() / "page-snapshot.png";
          auto pending = destination;
          pending += ".tmp";
          if(png && [png writeToFile:ns(pending.string()) atomically:NO]) {
            std::error_code ec;
            std::filesystem::rename(pending, destination, ec);
            ok = !ec;
          }
        }
      }
      finish_capture(ok);
    }];
  }

  // -------------------------------------------------------------- input
  NSPoint window_point(double x, double y) const {
    const NSSize size = view.bounds.size;
    return NSMakePoint(std::clamp(x, 0.0, 1.0) * std::max<CGFloat>(0, size.width - 1),
                       size.height - std::clamp(y, 0.0, 1.0) * std::max<CGFloat>(0, size.height - 1));
  }
  NSEvent* mouse_event(NSEventType type, NSPoint point, NSInteger clicks) const {
    return [NSEvent mouseEventWithType:type location:point modifierFlags:0
                             timestamp:NSProcessInfo.processInfo.systemUptime
                          windowNumber:panel.windowNumber context:nil eventNumber:0
                            clickCount:clicks pressure:(type == NSEventTypeMouseMoved ? 0.0F : 1.0F)];
  }
  void press_return() {
    if(!view) return;
    [panel makeFirstResponder:view];
    for(const bool down : {true, false}) {
      NSEvent* event = [NSEvent keyEventWithType:down ? NSEventTypeKeyDown : NSEventTypeKeyUp location:NSZeroPoint
                                   modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                                    windowNumber:panel.windowNumber context:nil characters:@"\r"
                     charactersIgnoringModifiers:@"\r" isARepeat:NO keyCode:36];
      if(down) [view keyDown:event]; else [view keyUp:event];
    }
  }
  void input(const std::string& encoded) {
    if(!visible || menu_active || !view || !error.empty() || !panel.visible) return;
    const auto data = nlohmann::json::parse(encoded, nullptr, false);
    if(!data.is_object() || !data.contains("control")) return;
    const auto control = static_cast<BrowserControl>(data.value("control", 0));
    const double x = data.value("x", 0.5), y = data.value("y", 0.5);
    if(!std::isfinite(x) || !std::isfinite(y)) return;
    if(control == BrowserControl::pointer) {
      pointer_x = std::clamp(x, 0.0, 1.0);
      pointer_y = std::clamp(y, 0.0, 1.0);
      [view mouseMoved:mouse_event(NSEventTypeMouseMoved, window_point(pointer_x, pointer_y), 0)];
      return;
    }
    if(control == BrowserControl::tab || control == BrowserControl::reverse_tab) {
      run_script(traversal_script(control == BrowserControl::reverse_tab ? -1 : 1));
      return;
    }
    if(control == BrowserControl::confirm) { press_return(); return; }
    if(control == BrowserControl::escape) { shutdown(); return; }
    const NSPoint point = window_point(pointer_x, pointer_y);
    if(control == BrowserControl::scroll) {
      // Scroll the nearest scrollable ancestor under the pointer, else the page.
      const double css_x = pointer_x * view.bounds.size.width / zoom, css_y = pointer_y * view.bounds.size.height / zoom;
      const double delta = (y < 0 ? -100.0 : 100.0);
      char script[640];
      std::snprintf(script, sizeof(script),
        "(()=>{const dy=%g;let e=document.elementFromPoint(%g,%g);"
        "const ok=n=>/(auto|scroll)/.test(getComputedStyle(n).overflowY)&&n.scrollHeight>n.clientHeight;"
        "while(e&&e!==document.body&&e!==document.documentElement&&!ok(e))e=e.parentElement;"
        "(e&&e!==document.body&&e!==document.documentElement?e:(document.scrollingElement||document.documentElement)).scrollBy({top:dy,behavior:'auto'});})();",
        delta, css_x, css_y);
      run_script(script);
    } else if(control == BrowserControl::click) {
      [panel makeFirstResponder:view];
      [view mouseDown:mouse_event(NSEventTypeLeftMouseDown, point, 1)];
      [view mouseUp:mouse_event(NSEventTypeLeftMouseUp, point, 1)];
    } else if(control == BrowserControl::context_click) {
      [view rightMouseDown:mouse_event(NSEventTypeRightMouseDown, point, 1)];
      [view rightMouseUp:mouse_event(NSEventTypeRightMouseUp, point, 1)];
    }
  }

  // ----------------------------------------------- on-screen keyboard bridge
  void post_to_page(WKFrameInfo* frame, const nlohmann::json& message) {
    if(!view) return;
    const auto script = "window.chrome&&window.chrome.webview&&window.chrome.webview.__dispatch(" +
      message.dump(-1, ' ', true) + ");";
    if(frame) [view evaluateJavaScript:ns(script) inFrame:frame inContentWorld:WKContentWorld.pageWorld completionHandler:nil];
    else [view evaluateJavaScript:ns(script) completionHandler:nil];
  }
  void receive_message(const std::string& message, WKFrameInfo* frame) {
    ++script_messages;
    if(message == "openxmb-options") { options_requested = true; publish(true); return; }
    if(closing || message.size() > 24000) return;
    const auto request = nlohmann::json::parse(message, nullptr, false);
    if(!request.is_object()) { edit_diagnostic = "invalid JSON"; return; }
    if(request.value("type", std::string{}) != "openxmb-edit") return;
    ++editable_messages;
    edit_diagnostic = "received";
    const auto id = request.value("id", std::string{});
    if(id.empty() || id.size() > 128 || id == last_edit_id) return;
    if(!osk_enabled || !visible || menu_active || edit_requested) {
      edit_diagnostic = !osk_enabled ? "disabled" : !visible ? "hidden" : menu_active ? "menu" : "pending";
      post_to_page(frame, {{"openxmbEditReply", {{"id", id}, {"accepted", false}}}});
      return;
    }
    edit_frame = frame;
    edit_id = id;
    last_edit_id = id;
    ++edit_token;
    edit_password = request.value("password", false);
    edit_multiline = request.value("multiline", false);
    edit_value = edit_password ? std::string{} : request.value("value", std::string{});
    edit_label = request.value("label", std::string{});
    if(edit_value.size() > 16384 || edit_label.size() > 1024) { edit_value.clear(); edit_label.clear(); return; }
    edit_requested = true;
    publish(true);
  }
  void finish_edit(bool accepted, const std::string& text) {
    if(!edit_requested || !view) return;
    const nlohmann::json reply{{"openxmbEditReply", {{"id", edit_id}, {"accepted", accepted}, {"text", accepted ? text : std::string{}}}}};
    edit_requested = false;
    edit_value.clear();
    edit_label.clear();
    post_to_page(edit_frame, reply);
    edit_frame = nil;
    publish(true);
  }
  void reset_edit() {
    edit_requested = false;
    edit_value.clear();
    edit_label.clear();
    edit_id.clear();
    edit_frame = nil;
  }

  // ------------------------------------------------------------ commands
  void command(const nlohmann::json& message) {
    const auto next = message.value("sequence", std::int64_t{});
    if(next <= sequence) return;
    sequence = next;
    const auto name = message.value("command", std::string{}), value = message.value("value", std::string{});
    if(name == "hide" || name == "show" || name == "navigate" || name == "menu") { address_requested = false; options_requested = false; }
    if(name == "close") { shutdown(); return; }
    if(name == "hide") { visible = false; apply_presentation(); }
    else if(name == "show") reveal();
    else if(name == "freeze") capture_snapshot();
    else if(name == "return") return_focus();
    else if(name == "menu") { menu_active = true; apply_presentation(); return_focus(); }
    else if(name == "address") { address_requested = true; return_focus(); }
    else if(name == "configure") configure(value);
    else if(name == "edit") {
      const auto response = nlohmann::json::parse(value, nullptr, false);
      if(response.is_object() && response.value("token", std::uint64_t{}) == edit_token && edit_requested)
        finish_edit(response.value("accepted", false), response.value("text", std::string{}));
    }
    else if(name == "clear_site_data") {
      std::ifstream saved(profile / "cleared-site-data-token", std::ios::binary);
      const std::string previous((std::istreambuf_iterator<char>(saved)), {});
      if(value.empty() || value != previous) { clear_token = value; pending_clear = true; clear_data(); }
    }
    else if(name == "navigate") { navigate(value); reveal(); }
    else if(view) {
      if(name == "back") [view goBack];
      else if(name == "forward") [view goForward];
      else if(name == "reload") { error.clear(); [view reload]; reveal(); }
      else if(name == "input") input(value);
      else if(name == "text") {
        // JSON encoding prevents typed text from becoming executable script.
        run_script("document.execCommand('insertText',false," + nlohmann::json(value).dump(-1, ' ', true) + ");");
        reveal();
      }
    }
  }
  void tick() {
    if(closing) return;
    ++ticks;
    if(kill(parent, 0) != 0 && errno == ESRCH) { shutdown(); return; }  // shell is gone
    if(ticks % 3 == 1) update_frame(false);
    apply_presentation();
    try {
      const auto path = state_path.parent_path() / "page-command.json";
      std::error_code ec;
      const auto size = std::filesystem::file_size(path, ec);
      if(!ec && size <= 262144) {
        std::ifstream file(path, std::ios::binary);
        const auto message = nlohmann::json::parse(file, nullptr, false);
        if(message.is_object()) {
          if(message.contains("commands") && message.at("commands").is_array()) {
            for(const auto& item : message.at("commands")) if(item.is_object()) command(item);
          } else command(message);
        }
      }
    } catch(const nlohmann::json::exception&) {}  // the next atomic write recovers malformed IPC
    refresh();
    publish();
  }

  // ------------------------------------------------------------ lifetime
  void start() {
    store = [WKWebsiteDataStore dataStoreForIdentifier:store_identifier(profile.string())];
    WKWebViewConfiguration* configuration = [[WKWebViewConfiguration alloc] init];
    configuration.websiteDataStore = store;
    // Sites key their layout on a Safari token; the default WKWebView omits it.
    configuration.applicationNameForUserAgent = @"Version/18.0 Safari/605.1.15";
    delegate = [[OXMBDelegate alloc] init];
    delegate.owner = this;
    [configuration.userContentController addScriptMessageHandler:delegate name:@"openxmb"];
    [configuration.userContentController addScriptMessageHandler:delegate name:@"openxmbHover"];

    panel = [[OXMBPanel alloc] initWithContentRect:NSMakeRect(0, 0, 1094, 928)
      styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    panel.releasedWhenClosed = NO;
    panel.opaque = YES;
    panel.backgroundColor = NSColor.blackColor;
    panel.hasShadow = NO;
    panel.hidesOnDeactivate = NO;
    panel.floatingPanel = YES;
    panel.becomesKeyOnlyIfNeeded = YES;
    panel.acceptsMouseMovedEvents = YES;
    panel.animationBehavior = NSWindowAnimationBehaviorNone;
    panel.level = NSFloatingWindowLevel;
    // Present in the shell's Space, including a native full-screen Space.
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary |
                               NSWindowCollectionBehaviorIgnoresCycle;
    view = [[WKWebView alloc] initWithFrame:panel.contentView.bounds configuration:configuration];
    view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    view.navigationDelegate = delegate;
    view.UIDelegate = delegate;
    view.pageZoom = zoom;
    [panel.contentView addSubview:view];

    install_script();
    update_frame(true);
    ready = true;
    publish(true);
    navigate(uri);
    NSTimer* timer = [NSTimer timerWithTimeInterval:0.025 repeats:YES block:^(NSTimer*) { tick(); }];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
    apply_presentation();
  }
  void shutdown() {
    if(closing) return;
    closing = true;
    loading = false;
    ready = false;
    [view stopLoading];
    [view.configuration.userContentController removeAllScriptMessageHandlers];  // break the handler retain cycle
    if(panel) [panel orderOut:nil];
    publish(true);
    // Let WebKit's network process persist cookies before the process exits.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ std::exit(EXIT_SUCCESS); });
  }
};
}  // namespace oxmb

namespace {
oxmb::Browser* browser = nullptr;
std::filesystem::path unique_path(std::filesystem::path path) {
  std::error_code ec;
  const auto original = path;
  for(int i = 1; std::filesystem::exists(path, ec) && i < 10000; ++i)
    path = original.parent_path() / (original.stem().string() + " (" + std::to_string(i) + ")" + original.extension().string());
  return path;
}
bool web_target(NSURL* url) {
  if(!url) return false;
  const auto text = utf8(url.absoluteString);
  return text == "about:blank" || web_uri(text);
}
}  // namespace

@implementation OXMBDelegate

// --- navigation
- (void)webView:(WKWebView*)webView decidePolicyForNavigationAction:(WKNavigationAction*)action
    decisionHandler:(void (^)(WKNavigationActionPolicy))handler {
  (void)webView;
  oxmb::Browser* b = self.owner;
  if(action.shouldPerformDownload) { handler(WKNavigationActionPolicyDownload); return; }
  if(action.targetFrame.isMainFrame && !web_target(action.request.URL)) {
    if(b) { b->error = "This address cannot be opened in Internet Browser."; b->publish(true); }
    handler(WKNavigationActionPolicyCancel);
    return;
  }
  handler(WKNavigationActionPolicyAllow);
}
- (void)webView:(WKWebView*)webView decidePolicyForNavigationResponse:(WKNavigationResponse*)response
    decisionHandler:(void (^)(WKNavigationResponsePolicy))handler {
  (void)webView;
  BOOL attachment = NO;
  if([response.response isKindOfClass:NSHTTPURLResponse.class]) {
    NSString* disposition = ((NSHTTPURLResponse*)response.response).allHeaderFields[@"Content-Disposition"];
    attachment = [disposition.lowercaseString hasPrefix:@"attachment"];
  }
  handler(attachment || !response.canShowMIMEType ? WKNavigationResponsePolicyDownload : WKNavigationResponsePolicyAllow);
}
- (void)webView:(WKWebView*)webView navigationAction:(WKNavigationAction*)action didBecomeDownload:(WKDownload*)download {
  (void)webView; (void)action;
  download.delegate = self;
}
- (void)webView:(WKWebView*)webView navigationResponse:(WKNavigationResponse*)response didBecomeDownload:(WKDownload*)download {
  (void)webView; (void)response;
  download.delegate = self;
}
- (void)webView:(WKWebView*)webView didStartProvisionalNavigation:(WKNavigation*)navigation {
  (void)webView; (void)navigation;
  oxmb::Browser* b = self.owner;
  if(!b) return;
  b->loading = true; b->error.clear(); b->hover.clear(); b->reset_edit();
  b->publish(true);
}
- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation {
  (void)webView; (void)navigation;
  oxmb::Browser* b = self.owner;
  if(!b) return;
  b->loading = false; b->refresh(); b->publish(true);
}
- (void)reportFailure:(NSError*)error {
  oxmb::Browser* b = self.owner;
  if(!b) return;
  b->loading = false;
  // Cancelled loads (superseded navigation) and policy-converted downloads are not failures.
  const bool cancelled = [error.domain isEqualToString:NSURLErrorDomain] && error.code == NSURLErrorCancelled;
  const bool converted = [error.domain isEqualToString:@"WebKitErrorDomain"] && error.code == 102;
  if(!cancelled && !converted)
    b->error = "The page could not load (WebKit error " + std::to_string(error.code) + "). Check the address and connection, then reload.";
  b->refresh();
  b->publish(true);
}
- (void)webView:(WKWebView*)webView didFailNavigation:(WKNavigation*)navigation withError:(NSError*)error {
  (void)webView; (void)navigation;
  [self reportFailure:error];
}
- (void)webView:(WKWebView*)webView didFailProvisionalNavigation:(WKNavigation*)navigation withError:(NSError*)error {
  (void)webView; (void)navigation;
  [self reportFailure:error];
}
- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView {
  (void)webView;
  if(self.owner) self.owner->fail("The WebKit web content process stopped", "Close Internet Browser and reopen it if this continues.");
}

// --- UI: popups, dialogs and permissions
- (WKWebView*)webView:(WKWebView*)webView createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
    forNavigationAction:(WKNavigationAction*)action windowFeatures:(WKWindowFeatures*)features {
  (void)configuration; (void)features;
  // User links stay in this surface. Script-driven popups are suppressed.
  if(action.navigationType == WKNavigationTypeLinkActivated && web_target(action.request.URL)) [webView loadRequest:action.request];
  return nil;
}
- (void)webViewDidClose:(WKWebView*)webView {
  (void)webView;
  if(self.owner) self.owner->shutdown();
}
- (void)webView:(WKWebView*)webView runJavaScriptAlertPanelWithMessage:(NSString*)message initiatedByFrame:(WKFrameInfo*)frame
    completionHandler:(void (^)(void))handler {
  (void)webView; (void)message; (void)frame;
  handler();
}
- (void)webView:(WKWebView*)webView runJavaScriptConfirmPanelWithMessage:(NSString*)message initiatedByFrame:(WKFrameInfo*)frame
    completionHandler:(void (^)(BOOL))handler {
  (void)webView; (void)message; (void)frame;
  handler(NO);
}
- (void)webView:(WKWebView*)webView runJavaScriptTextInputPanelWithPrompt:(NSString*)prompt defaultText:(NSString*)text
    initiatedByFrame:(WKFrameInfo*)frame completionHandler:(void (^)(NSString*))handler {
  (void)webView; (void)prompt; (void)text; (void)frame;
  handler(nil);
}
- (void)webView:(WKWebView*)webView requestMediaCapturePermissionForOrigin:(WKSecurityOrigin*)origin
    initiatedByFrame:(WKFrameInfo*)frame type:(WKMediaCaptureType)type decisionHandler:(void (^)(WKPermissionDecision))handler {
  (void)webView; (void)origin; (void)frame; (void)type;
  handler(WKPermissionDecisionDeny);  // no camera or microphone for web pages
}

// --- page messages (frame-specific, so replies reach the same frame)
- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)message {
  (void)controller;
  oxmb::Browser* b = self.owner;
  if(!b || ![message.body isKindOfClass:NSString.class]) return;
  const auto body = utf8((NSString*)message.body);
  if([message.name isEqualToString:@"openxmbHover"]) { b->hover = body; return; }
  b->receive_message(body, message.frameInfo);
}

// --- downloads
- (void)download:(WKDownload*)download decideDestinationUsingResponse:(NSURLResponse*)response
    suggestedFilename:(NSString*)suggested completionHandler:(void (^)(NSURL*))handler {
  (void)download; (void)response;
  oxmb::Browser* b = self.owner;
  std::filesystem::path directory = b ? b->downloads : std::filesystem::path{};
  if(directory.empty()) {
    NSArray<NSURL*>* folders = [NSFileManager.defaultManager URLsForDirectory:NSDownloadsDirectory inDomains:NSUserDomainMask];
    if(folders.count) directory = utf8(folders.firstObject.path);
  }
  std::string name = utf8(suggested.lastPathComponent);
  if(name.empty() || name == "." || name == "..") name = "download";
  const auto path = unique_path(directory / name);
  if(b) { b->status = "Download started: " + path.string(); b->publish(true); }
  handler([NSURL fileURLWithPath:ns(path.string())]);
}
- (void)downloadDidFinish:(WKDownload*)download {
  (void)download;
  if(self.owner) { self.owner->status = "Download finished."; self.owner->publish(true); }
}
- (void)download:(WKDownload*)download didFailWithError:(NSError*)error resumeData:(NSData*)resumeData {
  (void)download; (void)error; (void)resumeData;
  if(self.owner) { self.owner->status = "The download could not be completed."; self.owner->publish(true); }
}
@end

int main(int argc, char** argv) {
  @autoreleasepool {
    if(argc != 5) return 2;
    const std::string uri = argv[1];
    if(!web_uri(uri)) return 2;
    char* end = nullptr;
    const long parent = std::strtol(argv[2], &end, 10);
    if(!end || *end || parent <= 0) return 2;
    if(kill(static_cast<pid_t>(parent), 0) != 0 && errno == ESRCH) return 3;
    browser = new oxmb::Browser();
    browser->uri = uri;
    browser->parent = static_cast<pid_t>(parent);
    browser->profile = argv[3];
    browser->state_path = argv[4];
    std::error_code ec;
    std::filesystem::create_directories(browser->profile, ec);
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];  // no Dock icon or menu bar
    // SIGTERM (the shell stopping an unresponsive session) closes cleanly.
    signal(SIGTERM, SIG_IGN);
    static dispatch_source_t terminate = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(terminate, ^{ browser->shutdown(); });
    dispatch_resume(terminate);
    if(ec) browser->fail("Cannot create browser profile", "Check that the browser profile directory is writable.");
    else browser->start();
    [NSApp run];
  }
  return 0;
}
