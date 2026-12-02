#pragma once
#include <windows.h>

#include <cstdint>
#include <vector>

namespace micpick::gui {

// Renders the MicPick microphone glyph on a coloured disc (anti-aliased, 32-bit ARGB).
// Returns premultiplied-free BGRA pixels, top-down, size*size.
std::vector<uint32_t> RenderMicIconPixels(int size, COLORREF disc);

// Creates an HICON of the given pixel size. Caller owns it (DestroyIcon).
HICON CreateMicIcon(int size, COLORREF disc);

}  // namespace micpick::gui
