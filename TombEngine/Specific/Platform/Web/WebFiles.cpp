#include "framework.h"
#include "Specific/Platform/Web/WebFiles.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <algorithm>
#include <cstring>
#include <vector>

#include <emscripten/em_asm.h>
#include <emscripten/em_macros.h>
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

    // Reads from the page: small reads out of a small buffer, large ones straight to where
    // they go, some megabytes at a time.
    class PageFileBuffer final : public std::streambuf
    {
    public:
        PageFileBuffer(const std::string& path, long long size) :
            _path(path), _size(size), _buffer(BUFFER_SIZE)
        {
        }

    protected:
        int_type underflow() override
        {
            if (gptr() == egptr())
            {
                long long count = std::min((long long)BUFFER_SIZE, _size - _end);
                if (count <= 0 || !Read(_buffer.data(), _end, count))
                    return traits_type::eof();

                _end += count;
                setg(_buffer.data(), _buffer.data(), _buffer.data() + count);
            }

            return traits_type::to_int_type(*gptr());
        }

        std::streamsize xsgetn(char* output, std::streamsize count) override
        {
            std::streamsize done = std::min(count, (std::streamsize)(egptr() - gptr()));
            if (done > 0)
            {
                memcpy(output, gptr(), done);
                gbump((int)done);
            }

            long long left = std::min((long long)(count - done), _size - _end);
            if (left >= BUFFER_SIZE)
            {
                if (!Read(output + done, _end, left))
                    return done;

                _end += left;
                done += left;
                setg(nullptr, nullptr, nullptr);
            }
            else if (left > 0)
            {
                if (underflow() == traits_type::eof())
                    return done;

                memcpy(output + done, gptr(), left);
                gbump((int)left);
                done += left;
            }

            return done;
        }

        pos_type seekoff(off_type offset, std::ios_base::seekdir direction, std::ios_base::openmode mode) override
        {
            long long at = _end - (egptr() - gptr());
            long long base = (direction == std::ios_base::beg) ? 0 : (direction == std::ios_base::cur) ? at : _size;
            return seekpos(base + offset, mode);
        }

        pos_type seekpos(pos_type position, std::ios_base::openmode mode) override
        {
            long long wanted = position;
            if (wanted < 0 || wanted > _size)
                return pos_type(off_type(-1));

            // Where the engine only asks for the place or the size, the buffer stays.
            long long start = _end - (egptr() - eback());
            if (wanted >= start && wanted <= _end)
            {
                setg(eback(), eback() + (wanted - start), egptr());
            }
            else
            {
                setg(nullptr, nullptr, nullptr);
                _end = wanted;
            }

            return position;
        }

    private:
        static constexpr int BUFFER_SIZE = 64 << 10;
        static constexpr int PART_SIZE   = 8 << 20;
        static constexpr int PART_COUNT  = 2; // Asked for at a time.

        const std::string _path;
        const long long   _size;
        long long         _end = 0; // Where in the file the buffer ends.
        std::vector<char> _buffer;

        bool Read(char* output, long long from, long long count) const
        {
            // 0 while a part is on its way, 1 when it is there, 2 when it couldn't be had.
            alignas(4) volatile int32_t states[PART_COUNT];
            long long asked = 0;
            int first = 0;
            int waiting = 0;
            bool isRead = true;
            while (waiting > 0 || (isRead && asked < count))
            {
                if (isRead && asked < count && waiting < PART_COUNT)
                {
                    auto* state = &states[(first + waiting) % PART_COUNT];
                    long long size = std::min(count - asked, (long long)PART_SIZE);
                    *state = 0;
                    Ask(output + asked, from + asked, size, state);
                    asked += size;
                    waiting++;
                    continue;
                }

                // Even after a failure: the page still writes to the parts asked for.
                while (states[first] == 0)
                    emscripten_futex_wait((volatile void*)&states[first], 0, INFINITY);

                isRead &= (states[first] == 1);
                first = (first + 1) % PART_COUNT;
                waiting--;
            }

            return isRead;
        }

        void Ask(char* output, long long from, long long count, volatile int32_t* state) const
        {
            MAIN_THREAD_ASYNC_EM_ASM(
            {
                var output = HEAPU8.subarray($1, $1 + $3);
                var address = $4 >> 2;
                var done = function(ok)
                {
                    Atomics.store(HEAP32, address, ok ? 1 : 2);
                    Atomics.notify(HEAP32, address);
                };
                var path = UTF8ToString($0);
                var from = $2;
                Promise.resolve().then(function() { return Module['tenWebReadFile'](path, from, output); })
                    .then(done).catch(function(error) { err('Reading ' + path + ' failed: ' + error); done(false); });
            }, _path.c_str(), output, (double)from, (double)count, state);
        }
    };

    long long GetFileSizeInParts(const std::string& path)
    {
        if (emscripten_is_main_runtime_thread())
            return -1;

        // The page may have to look at the file first.
        alignas(8) volatile double size = -1.0;
        alignas(4) volatile int32_t state = 0;
        MAIN_THREAD_ASYNC_EM_ASM(
        {
            var sizeAddress = $1 >> 3;
            var address = $2 >> 2;
            var path = UTF8ToString($0);
            var done = function(size)
            {
                HEAPF64[sizeAddress] = size;
                Atomics.store(HEAP32, address, 1);
                Atomics.notify(HEAP32, address);
            };
            Promise.resolve().then(function() { return (Module['tenWebReadFile'] && Module['tenWebGetFileSize']) ? Module['tenWebGetFileSize'](path) : -1; })
                .then(done).catch(function(error) { err('No parts of ' + path + ': ' + error); done(-1); });
        }, path.c_str(), &size, &state);

        while (state == 0)
            emscripten_futex_wait((volatile void*)&state, 0, INFINITY);

        return (size >= 0.0) ? (long long)size : -1;
    }

    std::unique_ptr<std::streambuf> OpenFileInParts(const std::string& path)
    {
        long long size = GetFileSizeInParts(path);
        return (size >= 0) ? std::make_unique<PageFileBuffer>(path, size) : nullptr;
    }

    // What the browser's main thread is asked for. It holds the part while its reader may be gone.
    struct FilePartRequest
    {
        std::shared_ptr<FilePart> Part = nullptr;
        std::string               Path = {};
    };

    std::shared_ptr<FilePart> RequestFilePart(const std::string& path, long long from, long long count)
    {
        auto part = std::make_shared<FilePart>();
        part->From = from;
        part->Data.resize((size_t)count);

        auto* request = new FilePartRequest{ part, path };
        MAIN_THREAD_ASYNC_EM_ASM(
        {
            var request = $0;
            var path = UTF8ToString($1);
            var output = HEAPU8.subarray($2, $2 + $4);
            var from = $3;
            Promise.resolve().then(function() { return Module['tenWebReadFile'](path, from, output); })
                .catch(function(error) { err('Reading ' + path + ' failed: ' + error); })
                .then(function(isRead) { _TENWebFilePartRead(request, isRead ? 1 : 0); });
        }, request, request->Path.c_str(), part->Data.data(), (double)from, (double)count);

        return part;
    }

    bool WaitForFilePart(FilePart& part)
    {
        static_assert(sizeof(part.State) == sizeof(int32_t));
        while (part.State == FilePartState::Waiting)
            emscripten_futex_wait((volatile void*)&part.State, (uint32_t)FilePartState::Waiting, INFINITY);

        return part.State == FilePartState::Read;
    }
}

// Called by RequestFilePart()'s script on the browser's main thread.
extern "C" EMSCRIPTEN_KEEPALIVE void TENWebFilePartRead(TEN::Platform::FilePartRequest* request, int isRead)
{
    auto part = request->Part;
    delete request;

    part->State = isRead ? TEN::Platform::FilePartState::Read : TEN::Platform::FilePartState::Failed;
    emscripten_futex_wake((volatile void*)&part->State, INT_MAX);
}

#endif
