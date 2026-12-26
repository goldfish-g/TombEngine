#include "framework.h"
#include "Renderer/Native/WebGL2/WebGL2CommandQueue.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

namespace TEN::Renderer::Native::WebGL2
{
    CommandList::~CommandList()
    {
        // Destroy what was recorded but never run, so captured data is freed.
        for (auto& chunk : _chunks)
        {
            int offset = 0;
            while (offset < chunk.Used)
            {
                auto* header = (Header*)(chunk.Data.get() + offset);
                header->Destroy(chunk.Data.get() + offset + AlignUp((int)sizeof(Header)));
                offset += header->Size;
            }
        }
    }

    unsigned char* CommandList::Allocate(int size)
    {
        while (_currentChunk < (int)_chunks.size())
        {
            auto& chunk = _chunks[_currentChunk];
            if (chunk.Capacity - chunk.Used >= size)
            {
                auto* memory = chunk.Data.get() + chunk.Used;
                chunk.Used += size;
                return memory;
            }

            _currentChunk++;
        }

        auto chunk = Chunk{};
        chunk.Capacity = std::max(CHUNK_SIZE, size);
        chunk.Data = std::make_unique<unsigned char[]>(chunk.Capacity);
        chunk.Used = size;
        _chunks.push_back(std::move(chunk));
        _currentChunk = (int)_chunks.size() - 1;

        return _chunks.back().Data.get();
    }

    int CommandList::AddUniforms(RecordedUniforms& last, const unsigned char* data, int unread, int size)
    {
        if (last.List == _serial && last.Unread <= unread && last.Size >= size &&
            memcmp(_uniforms.data() + last.Offset + unread, data + unread, size - unread) == 0)
        {
            return NO_VALUE;
        }

        // As far back as the end of what is there allows.
        int offset = (std::max(0, _uniformsUsed - unread) + UNIFORM_ALIGNMENT - 1) & ~(UNIFORM_ALIGNMENT - 1);
        int end = offset + size;
        if ((int)_uniforms.size() < end)
            _uniforms.resize(std::max(end, (int)_uniforms.size() * 2));

        memcpy(_uniforms.data() + offset + unread, data + unread, size - unread);
        _uniformsUsed = end;

        last = RecordedUniforms{ _serial, offset, unread, size };
        return offset;
    }

    void CommandList::ExecuteAndClear(const CommandListHooks& hooks)
    {
        int headerSize = AlignUp((int)sizeof(Header));

        if (hooks.Begin != nullptr)
            hooks.Begin(hooks.Context, _uniforms.data(), _uniformsUsed);

        for (auto& chunk : _chunks)
        {
            int offset = 0;
            while (offset < chunk.Used)
            {
                auto* header = (Header*)(chunk.Data.get() + offset);
                auto* command = chunk.Data.get() + offset + headerSize;

                if (!header->KeepsPendingWork && hooks.Flush != nullptr)
                    hooks.Flush(hooks.Context);

                header->Invoke(command);
                header->Destroy(command);
                offset += header->Size;
            }

            chunk.Used = 0;
        }

        if (hooks.Flush != nullptr)
            hooks.Flush(hooks.Context);

        if (hooks.End != nullptr)
            hooks.End(hooks.Context);

        _currentChunk = 0;
        _count = 0;
        _uniformsUsed = 0;
    }

    CommandQueue::CommandQueue()
    {
        for (auto& list : _lists)
            list.SetSerial(++_lastSerial);
    }

    void CommandQueue::Execute(CommandList& list)
    {
        list.ExecuteAndClear(_hooks);
        list.SetSerial(++_lastSerial);
    }

    void CommandQueue::SubmitFrame()
    {
        if (emscripten_is_main_browser_thread())
        {
            ExecuteAllNow();
            _frameCount++;
            return;
        }

        auto lock = std::unique_lock<std::mutex>(_mutex);
        double waitStart = emscripten_get_now();
        _consumed.wait(lock, [this]() { return (_pending == nullptr && _free != nullptr) || _shutdown; });
        _waitMicroseconds += (unsigned long long)((emscripten_get_now() - waitStart) * 1000.0);

        if (_shutdown)
            return;

        _pending = _recording;
        _pendingSince = emscripten_get_now();
        _recording = _free;
        _free = nullptr;
    }

    bool CommandQueue::ExecutePendingFrame()
    {
        CommandList* list = nullptr;
        {
            auto lock = std::lock_guard<std::mutex>(_mutex);
            if (_pending == nullptr)
                return false;

            list = _pending;
            _pending = nullptr;
            _frameReadyTime = _pendingSince;
        }

        // Run outside the lock, so the engine records the next frame meanwhile.
        double executeStart = emscripten_get_now();
        _executedCommands += list->GetCount();
        Execute(*list);
        _executeMilliseconds += emscripten_get_now() - executeStart;
        _frameCount++;

        {
            auto lock = std::lock_guard<std::mutex>(_mutex);
            _free = list;
        }

        _consumed.notify_all();
        return true;
    }

    void CommandQueue::ExecuteAllNow()
    {
        ExecutePendingFrame();

        auto lock = std::lock_guard<std::mutex>(_mutex);
        Execute(*_recording);
    }

    void CommandQueue::Shutdown()
    {
        {
            auto lock = std::lock_guard<std::mutex>(_mutex);
            _shutdown = true;
        }

        _consumed.notify_all();
    }
}

#endif
