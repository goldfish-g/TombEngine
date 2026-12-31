#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include "Math/Math.h"

namespace TEN::Platform
{
	// The size at which the page shows the canvas, in pixels of the screen, or zero while it
	// doesn't show. The engine draws at that size, so each pixel it draws is one of the screen's.
	// SDL's window sizes can't tell: they come from CSS pixels, of which a phone has two to
	// three times fewer each way, rounded to whole ones. Browser main thread only.
	TEN::Math::Vector2i GetCanvasSize();

	// Whether the page is touched first of all: on a phone or a tablet, not on a computer that has a
	// touchscreen beside its mouse. Asks once, on the browser's main thread.
	bool IsHandheld();

	// The share of that size's width and height which one pixel for each CSS pixel makes, at most 1.
	// Browser main thread only.
	float GetCssPixelScale();
}

#endif
