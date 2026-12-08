#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <string>

namespace TEN::Platform
{
    // Files a page gives on demand.
    //
    // On Windows the engine reads a level from the disk when it loads it, and music when
    // it plays it. In the browser the engine's files live in memory, where a game's
    // levels and music can take gigabytes. So a page may give those files empty, and the
    // engine asks for each when it is about to read it (Module.tenWebFetchFile(path),
    // which puts the file's bytes into the file system), and lets it go once read
    // (Module.tenWebReleaseFile(path)). Pages that give every file up front don't define
    // those, and nothing is asked.

    // Waits until the page has put the file into the file system. False if the page
    // couldn't. Must not be called on the browser's main thread, which does the work.
    bool RequestFile(const std::string& path);

    // The engine has what it needs of the file: the page may take its bytes back.
    void ReleaseFile(const std::string& path);
}

#endif
