#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <atomic>
#include <cstdint>
#include <memory>
#include <streambuf>
#include <string>
#include <vector>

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
    //
    // A level can take hundreds of megabytes, and is only read from its start to its end.
    // So a page may also give parts of a file: Module.tenWebGetFileSize(path) says how large
    // it is (-1 when it has to be fetched whole), Module.tenWebReadFile(path, from, output)
    // fills a piece of the engine's memory with the bytes from there on, and promises whether
    // it could. Then the file never comes into memory as a whole. The same goes for long pieces
    // of music (see BassWeb.cpp).

    // Waits until the page has put the file into the file system. False if the page
    // couldn't. Must not be called on the browser's main thread, which does the work.
    bool RequestFile(const std::string& path);

    // The engine has what it needs of the file: the page may take its bytes back.
    void ReleaseFile(const std::string& path);

    // What a stream reads a file through that the page gives in parts, as they are read.
    // Null if the page has it another way. Not for the browser's main thread either.
    std::unique_ptr<std::streambuf> OpenFileInParts(const std::string& path);

    enum class FilePartState : int32_t
    {
        Waiting,
        Read,
        Failed
    };

    // Bytes of a file the page gives in parts, filled on the browser's main thread.
    struct FilePart
    {
        long long                  From  = 0;
        std::vector<unsigned char> Data  = {};
        std::atomic<FilePartState> State = FilePartState::Waiting;
    };

    // How large a file is that the page gives in parts, -1 if it has it another way. Waits
    // for the page, so not for the browser's main thread.
    long long GetFileSizeInParts(const std::string& path);

    // Asks for a part without waiting, on any thread.
    std::shared_ptr<FilePart> RequestFilePart(const std::string& path, long long from, long long count);

    // False if the page couldn't read it. Not for the browser's main thread.
    bool WaitForFilePart(FilePart& part);
}

#endif
