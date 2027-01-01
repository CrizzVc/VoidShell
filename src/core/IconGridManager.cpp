#include "core/IconGridManager.hpp"

#include <commctrl.h>
#include <algorithm>
#include <cstdint>
#include <queue>
#include <unordered_map>
#include <unordered_set>

#include "core/HandleGuard.hpp"

namespace voidshell {

namespace {

std::int64_t PackCellKey(int col, int row) noexcept {
    const auto hi = static_cast<std::int64_t>(col) << 32;
    const auto lo = static_cast<std::uint32_t>(row);
    return hi | static_cast<std::int64_t>(lo);
}

bool IconIntersectsProtectedRect(const IconInfo& icon, const GridMetrics& metrics, const RECT& protectedRect) noexcept {
    // Check if the icon's snapped cell matches any cell inside the protected rect.
    const POINT iconCenter{
        icon.position.x + metrics.cellWidth / 2,
        icon.position.y + metrics.cellHeight / 2
    };
    if (::PtInRect(&protectedRect, iconCenter)) {
        return true;
    }

    // Also detect unaligned overlap when Snap-to-Grid is off, using a small inset to avoid adjacent-cell jitter.
    constexpr int kInset = 6;
    RECT iconRect{
        icon.position.x + kInset,
        icon.position.y + kInset,
        icon.position.x + metrics.cellWidth - kInset,
        icon.position.y + metrics.cellHeight - kInset
    };
    if (iconRect.left >= iconRect.right || iconRect.top >= iconRect.bottom) {
        return ::PtInRect(&protectedRect, icon.position) != FALSE;
    }

    RECT intersection{};
    return ::IntersectRect(&intersection, &iconRect, &protectedRect) != FALSE;
}

} // namespace

int IconGridManager::FloorDiv(int value, int divisor) noexcept {
    if (divisor <= 0) {
        return 0;
    }
    int q = value / divisor;
    int r = value % divisor;
    if (r != 0 && (r < 0)) {
        --q;
    }
    return q;
}

int IconGridManager::PosMod(int value, int divisor) noexcept {
    if (divisor <= 0) {
        return 0;
    }
    int r = value % divisor;
    if (r < 0) {
        r += divisor;
    }
    return r;
}

void IconGridManager::Attach(HWND listView, DWORD explorerPid) noexcept {
    listView_ = listView;
    explorerPid_ = explorerPid;
}

bool IconGridManager::RefreshMetrics() {
    if (listView_ == nullptr || !::IsWindow(listView_)) {
        return false;
    }

    // LVM_GETITEMSPACING with wParam = FALSE queries normal/large icon view spacing (desktop icons).
    LRESULT spacing = ::SendMessageW(listView_, LVM_GETITEMSPACING, FALSE, 0);
    int cx = LOWORD(spacing);
    int cy = HIWORD(spacing);

    if (cx <= 0 || cx > 512) {
        cx = ::GetSystemMetrics(SM_CXICONSPACING);
    }
    if (cy <= 0 || cy > 512) {
        cy = ::GetSystemMetrics(SM_CYICONSPACING);
    }
    if (cx <= 0) {
        cx = 96;
    }
    if (cy <= 0) {
        cy = 96;
    }

    metrics_.cellWidth = cx;
    metrics_.cellHeight = cy;

    RECT workScreen{};
    if (!::SystemParametersInfoW(SPI_GETWORKAREA, 0, &workScreen, 0)) {
        ::GetClientRect(listView_, &workScreen);
    } else {
        ::MapWindowPoints(nullptr, listView_, reinterpret_cast<LPPOINT>(&workScreen), 2);
    }
    metrics_.workAreaClient = workScreen;

    const auto icons = ReadIcons();
    InferGridOrigin(icons);
    RecomputeCellBounds();
    native_ = metrics_;
    SetFixedSpacing(fixedSpacing_);

    return true;
}

void IconGridManager::SetFixedSpacing(bool fixed) noexcept {
    fixedSpacing_ = fixed;
    metrics_ = native_;
    if (fixed) {
        metrics_.cellWidth = 76;
        metrics_.cellHeight = 98;
        RecomputeCellBounds();
    }
}

void IconGridManager::InferGridOrigin(const std::vector<IconInfo>& icons) noexcept {
    if (icons.empty()) {
        metrics_.originX = 0;
        metrics_.originY = 0;
        return;
    }

    std::unordered_map<int, int> xModCounts;
    std::unordered_map<int, int> yModCounts;
    for (const auto& icon : icons) {
        xModCounts[PosMod(icon.position.x, metrics_.cellWidth)]++;
        yModCounts[PosMod(icon.position.y, metrics_.cellHeight)]++;
    }

    auto pickMode = [](const std::unordered_map<int, int>& counts) -> int {
        int bestVal = 0;
        int bestCount = -1;
        for (const auto& [val, count] : counts) {
            if (count > bestCount || (count == bestCount && val < bestVal)) {
                bestVal = val;
                bestCount = count;
            }
        }
        return bestVal;
    };

    metrics_.originX = pickMode(xModCounts);
    metrics_.originY = pickMode(yModCounts);
}

void IconGridManager::RecomputeCellBounds() noexcept {
    const int availW = std::max(metrics_.cellWidth, static_cast<int>(metrics_.workAreaClient.right - metrics_.workAreaClient.left));
    const int availH = std::max(metrics_.cellHeight, static_cast<int>(metrics_.workAreaClient.bottom - metrics_.workAreaClient.top));

    metrics_.minCol = FloorDiv(metrics_.workAreaClient.left - metrics_.originX + metrics_.cellWidth - 1, metrics_.cellWidth);
    metrics_.minRow = FloorDiv(metrics_.workAreaClient.top - metrics_.originY + metrics_.cellHeight - 1, metrics_.cellHeight);

    const int colsFit = std::max(1, (availW - metrics_.originX) / metrics_.cellWidth);
    const int rowsFit = std::max(1, (availH - metrics_.originY) / metrics_.cellHeight);

    metrics_.maxCol = std::max(metrics_.minCol, metrics_.minCol + colsFit - 1);
    metrics_.maxRow = std::max(metrics_.minRow, metrics_.minRow + rowsFit - 1);

    // Ensure the last cell stays inside the work area right/bottom edges.
    while (metrics_.maxCol > metrics_.minCol &&
           metrics_.originX + (metrics_.maxCol + 1) * metrics_.cellWidth > metrics_.workAreaClient.right) {
        --metrics_.maxCol;
    }
    while (metrics_.maxRow > metrics_.minRow &&
           metrics_.originY + (metrics_.maxRow + 1) * metrics_.cellHeight > metrics_.workAreaClient.bottom) {
        --metrics_.maxRow;
    }
}

bool IconGridManager::IsAutoArrangeEnabled() const noexcept {
    if (listView_ == nullptr || !::IsWindow(listView_)) {
        return false;
    }
    const auto style = static_cast<LONG_PTR>(::GetWindowLongPtrW(listView_, GWL_STYLE));
    return (style & LVS_AUTOARRANGE) != 0;
}

bool IconGridManager::IsSnapToGridEnabled() const noexcept {
    if (listView_ == nullptr || !::IsWindow(listView_)) {
        return false;
    }
    const auto exStyle = static_cast<DWORD>(::SendMessageW(listView_, LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0));
    return (exStyle & LVS_EX_SNAPTOGRID) != 0;
}

std::vector<IconInfo> IconGridManager::ReadIcons() const {
    std::vector<IconInfo> result;
    if (listView_ == nullptr || !::IsWindow(listView_) || explorerPid_ == 0) {
        return result;
    }

    const int count = static_cast<int>(::SendMessageW(listView_, LVM_GETITEMCOUNT, 0, 0));
    if (count <= 0) {
        return result;
    }

    // SysListView32 lives inside 64-bit explorer.exe; allocate a POINT buffer in its address space.
    UniqueHandle process(::OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ, FALSE, explorerPid_));
    if (!process) {
        return result;
    }

    RemoteBuffer remotePoint(process.get(), sizeof(POINT));
    if (!remotePoint) {
        return result;
    }

    result.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        LRESULT ok = ::SendMessageW(
            listView_,
            LVM_GETITEMPOSITION,
            static_cast<WPARAM>(i),
            reinterpret_cast<LPARAM>(remotePoint.get())
        );
        if (!ok) {
            continue;
        }

        POINT pt{};
        SIZE_T bytesRead = 0;
        if (!::ReadProcessMemory(process.get(), remotePoint.get(), &pt, sizeof(POINT), &bytesRead) ||
            bytesRead != sizeof(POINT)) {
            continue;
        }

        IconInfo info{};
        info.index = i;
        info.position = pt;
        info.cell = PointToCell(pt);
        result.push_back(info);
    }

    return result;
}

bool IconGridManager::MoveIcon(int index, POINT newPosition) const noexcept {
    if (listView_ == nullptr || !::IsWindow(listView_) || index < 0) {
        return false;
    }

    const LPARAM packed = MAKELPARAM(
        static_cast<WORD>(static_cast<SHORT>(newPosition.x)),
        static_cast<WORD>(static_cast<SHORT>(newPosition.y))
    );
    return ::SendMessageW(listView_, LVM_SETITEMPOSITION, static_cast<WPARAM>(index), packed) != FALSE;
}

CellCoord IconGridManager::PointToCell(POINT pt) const noexcept {
    // Round to nearest cell center so slight pixel offsets still map to the intended cell.
    const int col = FloorDiv(pt.x - metrics_.originX + metrics_.cellWidth / 2, metrics_.cellWidth);
    const int row = FloorDiv(pt.y - metrics_.originY + metrics_.cellHeight / 2, metrics_.cellHeight);
    return { col, row };
}

POINT IconGridManager::CellToPoint(CellCoord cell) const noexcept {
    return {
        metrics_.originX + cell.col * metrics_.cellWidth,
        metrics_.originY + cell.row * metrics_.cellHeight
    };
}

RECT IconGridManager::CellSpanToRect(CellCoord topLeft, int cols, int rows) const noexcept {
    const POINT tl = CellToPoint(topLeft);
    return {
        tl.x,
        tl.y,
        tl.x + cols * metrics_.cellWidth,
        tl.y + rows * metrics_.cellHeight
    };
}

CellCoord IconGridManager::ClampCellSpan(CellCoord desired, int cols, int rows) const noexcept {
    const int maxTopLeftCol = std::max(metrics_.minCol, metrics_.maxCol - cols + 1);
    const int maxTopLeftRow = std::max(metrics_.minRow, metrics_.maxRow - rows + 1);

    return {
        std::clamp(desired.col, metrics_.minCol, maxTopLeftCol),
        std::clamp(desired.row, metrics_.minRow, maxTopLeftRow)
    };
}

CollisionReport IconGridManager::ResolveCollisions(const std::vector<RECT>& protectedRects) {
    // Explorer still snaps its icons to the native grid. Protected rectangles are in pixels.
    if (fixedSpacing_) {
        auto explorer = *this;
        explorer.SetFixedSpacing(false);
        return explorer.ResolveCollisions(protectedRects);
    }
    CollisionReport report{};
    if (listView_ == nullptr || !::IsWindow(listView_) || explorerPid_ == 0 || protectedRects.empty()) {
        return report;
    }

    report.autoArrangeEnabled = IsAutoArrangeEnabled();

    const int expectedCount = static_cast<int>(::SendMessageW(listView_, LVM_GETITEMCOUNT, 0, 0));
    if (expectedCount <= 0) {
        report.readSucceeded = true;
        return report;
    }

    const auto icons = ReadIcons();
    report.totalIcons = static_cast<int>(icons.size());
    report.readSucceeded = !icons.empty();
    if (icons.empty()) {
        return report;
    }

    std::unordered_set<std::int64_t> reservedCells;
    std::unordered_set<std::int64_t> occupiedCells;

    for (const auto& rect : protectedRects) {
        const int c0 = FloorDiv(rect.left - metrics_.originX, metrics_.cellWidth);
        const int r0 = FloorDiv(rect.top - metrics_.originY, metrics_.cellHeight);
        const int c1 = FloorDiv(rect.right - 1 - metrics_.originX, metrics_.cellWidth);
        const int r1 = FloorDiv(rect.bottom - 1 - metrics_.originY, metrics_.cellHeight);

        for (int c = c0; c <= c1; ++c) {
            for (int r = r0; r <= r1; ++r) {
                reservedCells.insert(PackCellKey(c, r));
            }
        }
    }

    std::vector<IconInfo> colliding;
    for (const auto& icon : icons) {
        bool hits = false;
        for (const auto& rect : protectedRects) {
            if (IconIntersectsProtectedRect(icon, metrics_, rect)) {
                hits = true;
                break;
            }
        }
        if (hits) {
            colliding.push_back(icon);
        } else {
            occupiedCells.insert(PackCellKey(icon.cell.col, icon.cell.row));
        }
    }

    report.collidingIcons = static_cast<int>(colliding.size());
    if (colliding.empty() || report.autoArrangeEnabled) {
        return report;
    }

    auto findNearestFreeCell = [&](CellCoord start) -> std::pair<bool, CellCoord> {
        static constexpr int kDirs[8][2] = {
            { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 },
            { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 }
        };

        std::queue<CellCoord> q;
        std::unordered_set<std::int64_t> visited;

        const CellCoord clampedStart{
            std::clamp(start.col, metrics_.minCol, metrics_.maxCol),
            std::clamp(start.row, metrics_.minRow, metrics_.maxRow)
        };
        q.push(clampedStart);
        visited.insert(PackCellKey(clampedStart.col, clampedStart.row));

        while (!q.empty()) {
            const CellCoord cur = q.front();
            q.pop();

            const auto key = PackCellKey(cur.col, cur.row);
            if (reservedCells.find(key) == reservedCells.end() &&
                occupiedCells.find(key) == occupiedCells.end()) {
                return { true, cur };
            }

            for (const auto& dir : kDirs) {
                const CellCoord next{ cur.col + dir[0], cur.row + dir[1] };
                if (next.col < metrics_.minCol || next.col > metrics_.maxCol ||
                    next.row < metrics_.minRow || next.row > metrics_.maxRow) {
                    continue;
                }
                const auto nextKey = PackCellKey(next.col, next.row);
                if (visited.insert(nextKey).second) {
                    q.push(next);
                }
            }
        }

        return { false, start };
    };

    for (const auto& icon : colliding) {
        const auto [found, targetCell] = findNearestFreeCell(icon.cell);
        if (!found) {
            continue;
        }
        const POINT newPt = CellToPoint(targetCell);
        if (MoveIcon(icon.index, newPt)) {
            occupiedCells.insert(PackCellKey(targetCell.col, targetCell.row));
            ++report.movedIcons;
        }
    }

    return report;
}

CellCoord IconGridManager::FindFreeCellSpan(
    CellCoord preferred,
    int cols,
    int rows,
    const std::vector<RECT>& existingWidgetRects,
    bool avoidDesktopIcons
) const {
    const CellCoord start = ClampCellSpan(preferred, cols, rows);
    const int maxTopLeftCol = std::max(metrics_.minCol, metrics_.maxCol - cols + 1);
    const int maxTopLeftRow = std::max(metrics_.minRow, metrics_.maxRow - rows + 1);

    auto rectOverlapsAny = [](const RECT& candidate, const std::vector<RECT>& rects) {
        for (const auto& r : rects) {
            RECT hit{};
            if (::IntersectRect(&hit, &candidate, &r)) {
                return true;
            }
        }
        return false;
    };

    std::unordered_set<std::int64_t> iconCells;
    if (avoidDesktopIcons) {
        auto explorer = *this;
        explorer.SetFixedSpacing(false);
        for (const auto& icon : explorer.ReadIcons()) {
            const RECT r = explorer.CellSpanToRect(icon.cell,1,1);
            const int c1 = FloorDiv(r.right-1-metrics_.originX,metrics_.cellWidth);
            const int r1 = FloorDiv(r.bottom-1-metrics_.originY,metrics_.cellHeight);
            for (int c=FloorDiv(r.left-metrics_.originX,metrics_.cellWidth); c<=c1; ++c)
                for (int row=FloorDiv(r.top-metrics_.originY,metrics_.cellHeight); row<=r1; ++row)
                    iconCells.insert(PackCellKey(c,row));
        }
    }

    auto spanHasIcon = [&](CellCoord tl) {
        for (int c = tl.col; c < tl.col + cols; ++c) {
            for (int r = tl.row; r < tl.row + rows; ++r) {
                if (iconCells.find(PackCellKey(c, r)) != iconCells.end()) {
                    return true;
                }
            }
        }
        return false;
    };

    auto search = [&](bool avoidIcons) -> std::pair<bool, CellCoord> {
        static constexpr int kDirs[4][2] = { { -1, 0 }, { 0, 1 }, { 1, 0 }, { 0, -1 } };
        std::queue<CellCoord> q;
        std::unordered_set<std::int64_t> visited;
        q.push(start);
        visited.insert(PackCellKey(start.col, start.row));

        while (!q.empty()) {
            const CellCoord cur = q.front();
            q.pop();

            const RECT cand = CellSpanToRect(cur, cols, rows);
            if (!rectOverlapsAny(cand, existingWidgetRects) && (!avoidIcons || !spanHasIcon(cur))) {
                return { true, cur };
            }

            for (const auto& d : kDirs) {
                const CellCoord next{ cur.col + d[0], cur.row + d[1] };
                if (next.col < metrics_.minCol || next.col > maxTopLeftCol ||
                    next.row < metrics_.minRow || next.row > maxTopLeftRow) {
                    continue;
                }
                if (visited.insert(PackCellKey(next.col, next.row)).second) {
                    q.push(next);
                }
            }
        }
        return { false, start };
    };

    if (const auto [foundFree, cellFree] = search(avoidDesktopIcons); foundFree) {
        return cellFree;
    }
    if (const auto [foundNoWidget, cellNoWidget] = search(false); foundNoWidget) {
        return cellNoWidget;
    }
    return start;
}

} // namespace voidshell
