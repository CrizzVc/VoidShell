#pragma once

#include <windows.h>
#include <cstdint>
#include <vector>

namespace voidshell {

struct CellCoord {
    int col = 0;
    int row = 0;

    bool operator==(const CellCoord& other) const noexcept {
        return col == other.col && row == other.row;
    }
};

struct GridMetrics {
    int cellWidth = 96;
    int cellHeight = 96;
    int originX = 0;
    int originY = 0;
    RECT workAreaClient{}; // Primary monitor work area in SysListView32 client coordinates
    int minCol = 0;
    int maxCol = 0;
    int minRow = 0;
    int maxRow = 0;
};

struct IconInfo {
    int index = -1;
    POINT position{};
    CellCoord cell{};
};

struct CollisionReport {
    int totalIcons = 0;
    int collidingIcons = 0;
    int movedIcons = 0;
    bool autoArrangeEnabled = false;
    bool readSucceeded = false;
};

class IconGridManager {
public:
    IconGridManager() = default;

    void Attach(HWND listView, DWORD explorerPid) noexcept;
    bool RefreshMetrics();
    void SetFixedSpacing(bool fixed) noexcept;
    bool fixedSpacing() const noexcept { return fixedSpacing_; }
    const GridMetrics& nativeMetrics() const noexcept { return native_; }

    bool IsAutoArrangeEnabled() const noexcept;
    bool IsSnapToGridEnabled() const noexcept;

    std::vector<IconInfo> ReadIcons() const;
    bool MoveIcon(int index, POINT newPosition) const noexcept;

    // Coordinate conversion helpers (in SysListView32 client coordinates).
    CellCoord PointToCell(POINT pt) const noexcept;
    POINT CellToPoint(CellCoord cell) const noexcept;
    RECT CellSpanToRect(CellCoord topLeft, int cols, int rows) const noexcept;
    CellCoord ClampCellSpan(CellCoord desired, int cols, int rows) const noexcept;

    // Relocates any desktop icons colliding with the protected grid spans to the nearest free adjacent cell.
    CollisionReport ResolveCollisions(const std::vector<RECT>& protectedRects);

    // Finds a free top-left cell for a widget of size (cols x rows), avoiding other widget rects and icons when possible.
    CellCoord FindFreeCellSpan(CellCoord preferred, int cols, int rows, const std::vector<RECT>& existingWidgetRects, bool avoidIcons = true) const;

    const GridMetrics& metrics() const noexcept { return metrics_; }
    HWND listView() const noexcept { return listView_; }
    DWORD explorerPid() const noexcept { return explorerPid_; }

private:
    static int FloorDiv(int value, int divisor) noexcept;
    static int PosMod(int value, int divisor) noexcept;
    void InferGridOrigin(const std::vector<IconInfo>& icons) noexcept;
    void RecomputeCellBounds() noexcept;

    HWND listView_ = nullptr;
    DWORD explorerPid_ = 0;
    GridMetrics metrics_{};
    GridMetrics native_{};
    bool fixedSpacing_ = false;
};

} // namespace voidshell
