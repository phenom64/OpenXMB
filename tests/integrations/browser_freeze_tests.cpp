#include "../../src/integrations/browser_freeze.hpp"
#include <iostream>
#include <stdexcept>

// The on-screen keyboard opens over the embedded browser. The native surface
// paints above the Vulkan frame, so the page must be swapped for a still image
// before the surface is hidden; these tests pin that hand-over.
int main() {
  using openxmb::integrations::BrowserFreeze;
  using Step = BrowserFreeze::Step;
  using Clock = BrowserFreeze::Clock;
  const auto require = [](bool value, const char* message) { if (!value) throw std::runtime_error(message); };
  try {
    const auto start = Clock::now();
    // The surface is not hidden until the new snapshot can be drawn.
    BrowserFreeze freeze;
    require(!freeze.showing(start) && !freeze.capturing(), "starts idle");
    require(freeze.poll(0, true, start) == Step::idle, "polling while idle must do nothing");
    require(freeze.begin(4, start) == Step::wait && freeze.capturing(), "begin must wait for the capture");
    require(!freeze.showing(start), "the live surface is still the visible page while capturing");
    require(freeze.poll(4, true, start) == Step::wait, "an old snapshot must not satisfy a new capture");
    require(freeze.poll(5, false, start) == Step::wait, "a snapshot that is not yet drawable must not hide the page");
    require(freeze.poll(5, true, start) == Step::proceed && freeze.frozen(), "a drawable new snapshot lets the surface hide");
    require(freeze.showing(start) && !freeze.capturing(), "the still image is drawn once frozen");
    require(freeze.showing(start + std::chrono::hours(1)), "a frozen page stays visible for as long as the overlay is open");
    // A second overlay (keyboard opened from the side menu) reuses the frozen page.
    require(freeze.begin(5, start) == Step::proceed, "an already frozen page needs no second capture");
    // Closing: the still image outlasts the surface re-appearing.
    freeze.release(start);
    require(freeze.showing(start + BrowserFreeze::reveal_delay / 2), "image must cover the surface reappearing");
    require(!freeze.showing(start + BrowserFreeze::reveal_delay), "image must be dropped once the live page is back");
    // Re-opening during the reveal delay keeps the same still image.
    freeze.release(start);
    require(freeze.begin(5, start + BrowserFreeze::reveal_delay / 2) == Step::proceed, "reopening while revealing must not flash the live page");
    freeze.release(start + BrowserFreeze::reveal_delay / 2);
    require(!freeze.showing(start + BrowserFreeze::reveal_delay * 2), "released page returns to idle");
    // A helper that never answers must not keep the keyboard from opening.
    BrowserFreeze stalled;
    require(stalled.begin(1, start) == Step::wait, "stalled capture begins");
    require(stalled.poll(1, false, start + BrowserFreeze::capture_timeout / 2) == Step::wait, "still waiting before the deadline");
    require(stalled.poll(1, false, start + BrowserFreeze::capture_timeout) == Step::proceed, "capture timeout lets the keyboard open");
    // A failed capture (helper reports the failure) also proceeds immediately.
    BrowserFreeze failed;
    require(failed.begin(7, start) == Step::wait && failed.poll(8, true, start) == Step::proceed, "failed capture still proceeds");
    // Abandoning a capture discards a late snapshot.
    BrowserFreeze abandoned;
    require(abandoned.begin(1, start) == Step::wait, "abandoned capture begins");
    abandoned.release(start);
    require(!abandoned.capturing() && !abandoned.showing(start) && abandoned.poll(2, true, start) == Step::idle, "abandoned capture must stay idle");
    std::cout << "browser_freeze_tests: capture gating, reuse, reveal delay, timeout and abandon checks passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
