#include "framework.h"
#include "Specific/Platform/Web/CanvasWeb.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <emscripten.h>

namespace TEN::Platform
{
	TEN::Math::Vector2i GetCanvasSize()
	{
		int size[2] = {};
		EM_ASM({ Module['tenWebGetCanvasSize']($0); }, size);
		return TEN::Math::Vector2i(size[0], size[1]);
	}

	float GetCssPixelScale()
	{
		return (float)EM_ASM_DOUBLE({ return Math.min(1, 1 / ((window.devicePixelRatio || 1) * (Module['tenWebRenderScale'] || 1))); });
	}
}

#endif
