#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

namespace TEN::Platform
{
    // Memory the browser refused the engine.
    //
    // On Windows a program that needs more memory than there is gets it from the page file.
    // A browser refuses instead, which a phone's does long before the 4 GB the engine may use,
    // and whatever asked for it fails in its own way: a picture that can't be decoded, an
    // exception, a crash. So the engine notes each refusal, to name the cause to the player.

    // Whether memory was refused since the last level began to load. The page can ask too,
    // with TENWebWasMemoryRefused(), once the engine stopped.
    bool WasMemoryRefused();
    void ForgetRefusedMemory();
}

#endif
