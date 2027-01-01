#include "framework.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <cerrno>
#include <cmath>
#include <emscripten/em_js.h>
#include <emscripten/threading.h>

// Lets the browser end the game's threads when their page goes, as it does when the player
// leaves with the browser's way back: then nobody tells the threads to stop.
//
// Safari before 27.3 cannot end a thread that sleeps without a time limit
// (https://bugs.webkit.org/show_bug.cgi?id=289686). The thread stays for good, and with it all of
// the game's memory and the compiled engine, even once the page is loaded anew. So none sleeps
// for long at once here. Whatever waits, in the engine, the C++ library or SDL, does it with
// emscripten_futex_wait(). The link puts the one below in its place (--wrap in
// Tools/WebGL/CMakeLists.txt).

constexpr auto NAP_MS = 1000.0;

extern "C" int __real_emscripten_futex_wait(volatile void* address, uint32_t value, double maxWaitMs);

// Safari looks whether it should end the thread only in some places: never in WebAssembly, and
// only by chance in JavaScript it has compiled to machine code, but always in Atomics.wait(),
// which does not wait here.
EM_JS(void, TENWebLetBrowserEndThread, (void), {
    globalThis.neverWaits ||= new Int32Array(new SharedArrayBuffer(4));
    Atomics.wait(globalThis.neverWaits, 0, 1, 0);
});

extern "C" int __wrap_emscripten_futex_wait(volatile void* address, uint32_t value, double maxWaitMs)
{
    // The page's own thread is not allowed to sleep, and ends with its page.
    if (emscripten_is_main_browser_thread())
        return __real_emscripten_futex_wait(address, value, maxWaitMs);

    bool isEndless = (maxWaitMs == INFINITY);
    while (true)
    {
        int result = __real_emscripten_futex_wait(address, value, isEndless ? NAP_MS : maxWaitMs);
        if (result != -ETIMEDOUT)
            return result;

        TENWebLetBrowserEndThread();
        if (!isEndless)
            return result;
    }
}

#endif
