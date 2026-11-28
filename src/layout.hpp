#pragma once

namespace pocket {
// Fixed UI coordinates; SDL scales this canvas to the drawable window size.
inline constexpr int logicalScreenWidth = 960;
inline constexpr int logicalScreenHeight = 720;
inline constexpr int boardSize = logicalScreenHeight;
inline constexpr int boardSquaresPerSide = 8;
inline constexpr int boardSquareSize = boardSize / boardSquaresPerSide;
inline constexpr int sidebarWidth = logicalScreenWidth - boardSize;
inline constexpr int sidebarTextInset = 18;
inline constexpr int sidebarTextLeft = boardSize + sidebarTextInset;
} // namespace pocket
