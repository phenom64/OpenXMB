#include "../../src/app/column_memory.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main() try {
    using namespace std::string_view_literals;
    const std::array<std::string_view,5> games{"Astro"sv,"Borderlands"sv,"Celeste"sv,"Doom"sv,"Elden"sv};
    check(app::restore_column_focus({"Doom",3},games)==3,"unchanged column keeps its focused row");
    const std::array<std::string_view,6> inserted{"Aaa"sv,"Astro"sv,"Borderlands"sv,"Celeste"sv,"Doom"sv,"Elden"sv};
    check(app::restore_column_focus({"Doom",3},inserted)==4,"focus follows the row when entries are added before it");
    const std::array<std::string_view,3> shrunk{"Astro"sv,"Borderlands"sv,"Celeste"sv};
    check(app::restore_column_focus({"Doom",3},shrunk)==2,"removed row falls back to the clamped old position");
    const std::array<std::string_view,4> translated{"A"sv,"B"sv,"C"sv,"D"sv};
    check(app::restore_column_focus({"Doom",2},translated)==2,"renamed rows (language change) keep their position");
    const std::array<std::string_view,5> duplicates{"Save"sv,"Load"sv,"Save"sv,"Load"sv,"Save"sv};
    check(app::restore_column_focus({"Save",2},duplicates)==2,"duplicate names resolve to the nearest match");
    check(app::restore_column_focus({"Save",3},duplicates)==2||app::restore_column_focus({"Save",3},duplicates)==4,"duplicate names stay near the old row");
    check(app::restore_column_focus({"Doom",3},std::span<const std::string_view>{})==0,"empty column restores to the first slot");
    check(app::restore_column_focus({"",9},games)==4,"unnamed memory clamps to the last row");
    std::cout<<"column memory ok\n";
    return 0;
} catch(const std::exception& error) {std::cerr<<error.what()<<"\n";return 1;}
