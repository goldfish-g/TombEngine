#include "framework.h"
#include "Specific/Platform/Web/WebMemory.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <atomic>
#include <emscripten/em_macros.h>

static std::atomic<bool> MemoryRefused = false;

// malloc() asks for more memory with this function of Emscripten's, on any thread. The link
// puts this one in its place (--wrap in Tools/WebGL/CMakeLists.txt).
extern "C" int __real_emscripten_resize_heap(size_t size);
extern "C" int __wrap_emscripten_resize_heap(size_t size)
{
    int isGrown = __real_emscripten_resize_heap(size);
    if (!isGrown)
        MemoryRefused = true;

    return isGrown;
}

extern "C" EMSCRIPTEN_KEEPALIVE int TENWebWasMemoryRefused()
{
    return MemoryRefused ? 1 : 0;
}

namespace TEN::Platform
{
    bool WasMemoryRefused()
    {
        return MemoryRefused;
    }

    void ForgetRefusedMemory()
    {
        MemoryRefused = false;
    }
}

#endif
