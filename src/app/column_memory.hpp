#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace app {

// A PS3 remembers the focused row of every XMB column: leaving a column and
// returning, or coming back from a launched game, lands on the row that was
// last focused there. The menus themselves keep their selection while the
// shell lives; this remembers it across a full menu rebuild.
struct ColumnFocus {
    std::string name;
    std::size_t index{};
};

// Picks the row to focus after the column's rows were rebuilt. The row with the
// remembered name wins (closest to the old position when several share it, e.g.
// duplicate titles); otherwise the old position is kept, clamped to the new
// row count. Returns 0 for an empty column.
[[nodiscard]] inline std::size_t restore_column_focus(
    const ColumnFocus& remembered, std::span<const std::string_view> names) noexcept {
    if(names.empty()) return 0;
    const auto clamped=std::min(remembered.index,names.size()-1);
    if(remembered.name.empty()) return clamped;
    std::size_t best=names.size();
    for(std::size_t i=0;i<names.size();++i) {
        if(names[i]!=remembered.name) continue;
        const auto distance=i>remembered.index?i-remembered.index:remembered.index-i;
        const auto best_distance=best==names.size()?names.size():(best>remembered.index?best-remembered.index:remembered.index-best);
        if(best==names.size()||distance<best_distance) best=i;
    }
    return best==names.size()?clamped:best;
}

}  // namespace app
