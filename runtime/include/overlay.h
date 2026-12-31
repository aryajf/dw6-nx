// Frame rate line and the + and - menu (overlay.cpp).
#pragma once
#include "gpu.h"
void overlay_pad(PadInput* p);              // sees the pad before the game does and keeps it to itself while the menu is open
void overlay_message(const std::string& text);   // shows a few lines for some seconds
void overlay_draw(Gpu* g, D3dRes* back, float fps, float frame_ms, float cpu_ms, bool fresh, D3dRes* (*make)(u32 w, u32 h));
