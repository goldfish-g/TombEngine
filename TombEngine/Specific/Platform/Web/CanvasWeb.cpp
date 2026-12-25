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
}

#endif
