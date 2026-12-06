#include "../../src/app/input_timing.hpp"
#include "../../src/app/guide_timing.hpp"
#include <iostream>
#include <stdexcept>
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main() try {
    app::ButtonTiming input;
    check(input.press(1,false,0),"initial Back press accepted");
    check(!input.press(1,false,0.2),"held Back cannot pop another menu");
    check(!input.repeat(2,0.18),"face buttons never repeat");
    input.release(1);check(!input.press(1,false,0.22),"Back bounce gap respected");
    input.release(1);check(input.press(1,false,0.30),"deliberate later Back accepted");
    input.release(1);check(input.press(0,false,0.31),"independent Confirm press accepted");
    check(input.press(12,true,1),"direction press accepted");
    check(!input.repeat(1.29,0.18),"direction initial delay respected");
    check(input.repeat(1.31,0.18)==12,"direction repeats after initial delay");
    check(!input.repeat(1.40,0.18),"direction repeat cadence respected");
    input.release(12);check(!input.repeat(3,0.18),"release stops direction repeat");
    input.clear();check(input.press(0,false,4),"disconnect clears held state");
    check(input.press(21,false,4),"virtual left trigger uses the normal button timing path");
    check(!input.press(21,false,5),"held virtual trigger cannot generate repeated presses");
    input.release(21);check(input.press(21,false,6),"released virtual trigger can be pressed again");
    check(!input.trigger(0,16000),"trigger stays released below its press threshold");
    check(input.trigger(0,20000)==true,"trigger crosses the press threshold once");
    check(!input.trigger(0,17000)&&!input.trigger(0,12000),"trigger hold and threshold jitter do not repeat");
    check(input.trigger(0,8000)==false,"trigger releases below the separate release threshold");
    check(input.trigger(1,32767)==true,"right trigger tracks independently");
    input.clear();check(input.trigger(1,32767)==true,"disconnect or blur resets trigger state");
    check(!input.trigger(2,32767),"invalid trigger index is ignored");
    app::GuideTiming guide;
    using Source=app::GuideTiming::Source;
    check(guide.edge(Source::native,true,100),"native Guide begins one hold");
    input.clear(); // Ordinary focus-loss cleanup must not reset Guide ownership.
    check(!guide.edge(Source::sdl,true,500000),"delayed SDL duplicate cannot toggle a held native Guide");
    check(!guide.edge(Source::native,false,200),"one source releasing cannot release another held source");
    check(!guide.edge(Source::sdl,false,600000),"Guide release never toggles");
    check(guide.edge(Source::native,true,300),"next native press accepted immediately after release");
    check(!guide.edge(Source::native,false,250),"stale native edge cannot release a newer hold");
    check(!guide.edge(Source::native,true,301),"duplicate native down cannot toggle");
    check(!guide.edge(Source::native,false,302),"queued native release accepted");
    check(guide.edge(Source::native,true,303),"distinct queued press retains its edge without a drain-time debounce");
    guide.reset();
    check(guide.edge(Source::sdl,true,1),"new session resets both source states and clock origins");
    check(!guide.edge(Source::sdl,false,20),"completed SDL tap releases");
    check(!guide.edge(Source::native,true,1),"queued native duplicate of completed SDL tap cannot toggle twice");
    check(!guide.edge(Source::native,false,21),"native handover release never toggles");
    check(!guide.edge(Source::sdl,true,30),"SDL no longer competes after native delivery is proven");
    check(guide.edge(Source::native,true,30),"new native gesture after handover toggles once");
    check(!guide.edge(Source::native,false,31),"rapid native gesture releases");
    check(guide.edge(Source::native,true,32),"rapid native gesture after release is retained");
    // Background (XInput/RawHID) must still deliver presses in background even after
    // native (GameInput ExclusiveForeground) previously claimed authority in foreground,
    // while deduplicating simultaneous presses within 250 ms.
    check(!guide.edge(Source::native,false,40),"native release never toggles");
    check(!guide.edge(Source::background,true,50000),"background duplicate within 250 ms of native press is suppressed");
    check(!guide.edge(Source::background,false,60000),"background release never toggles");
    check(guide.edge(Source::background,true,400000),"distinct background Guide press accepted after native authority");
    check(!guide.edge(Source::native,true,410000),"native duplicate within 250 ms of background press is suppressed");
    check(!guide.edge(Source::background,false,420000),"background release clears background hold");
    check(!guide.edge(Source::native,false,425000),"native release clears native hold");
    check(guide.edge(Source::background,true,700000),"subsequent background press accepted cleanly");
    std::cout<<"input_timing_tests: release boundaries, bounce gap and direction cadence passed\n";
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
