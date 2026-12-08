#include "framework.h"
#include "Specific/Platform/Web/WebFiles.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <emscripten/em_asm.h>
#include <emscripten/threading.h>

namespace TEN::Platform
{
    bool RequestFile(const std::string& path)
    {
        if (!MAIN_THREAD_EM_ASM_INT({ return Module['tenWebFetchFile'] ? 1 : 0; }))
            return true;

        if (emscripten_is_main_runtime_thread())
        {
            TENLog("A file can't be fetched on the browser's main thread: " + path, LogLevel::Warning);
            return false;
        }

        // The page fetches the file on the main thread and sets the state when done:
        // 1 when the file is there, 2 when it couldn't be. This thread waits meanwhile.
        alignas(4) volatile int32_t state = 0;
        MAIN_THREAD_ASYNC_EM_ASM(
        {
            var address = $1 >> 2;
            var done = function(ok)
            {
                Atomics.store(HEAP32, address, ok ? 1 : 2);
                Atomics.notify(HEAP32, address);
            };
            Promise.resolve().then(function() { return Module['tenWebFetchFile'](UTF8ToString($0)); })
                .then(function(ok) { done(ok !== false); }, function(error) { err('Fetching ' + UTF8ToString($0) + ' failed: ' + error); done(false); });
        }, path.c_str(), &state);

        while (state == 0)
            emscripten_futex_wait((volatile void*)&state, 0, INFINITY);

        return (state == 1);
    }

    void ReleaseFile(const std::string& path)
    {
        // Synchronous, so the path is read before it goes.
        MAIN_THREAD_EM_ASM(
        {
            if (Module['tenWebReleaseFile'])
                Module['tenWebReleaseFile'](UTF8ToString($0));
        }, path.c_str());
    }
}

#endif
