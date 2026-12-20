#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>
#include <vector>

namespace TEN::Renderer::Native::WebGL2
{
    // A list of recorded commands. Commands are callables stored back to back in
    // chunks that are kept between frames, so recording doesn't allocate once the
    // chunks have grown to the size of a frame.
    class CommandList
    {
    private:
        static constexpr int CHUNK_SIZE = 1 << 20;
        static constexpr int ALIGNMENT  = 16;

        struct Header
        {
            void (*Invoke)(void*);
            void (*Destroy)(void*);
            int Size;
            bool KeepsPendingWork; // See ExecuteAndClear.
        };

        struct Chunk
        {
            std::unique_ptr<unsigned char[]> Data = nullptr;
            int Capacity = 0;
            int Used	 = 0;
        };

        std::vector<Chunk> _chunks = {};
        int _currentChunk = 0;
        int _count		  = 0;

        static constexpr int AlignUp(int value)
        {
            return (value + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
        }

        template <typename T>
        static void InvokeCommand(void* command)
        {
            (*(T*)command)();
        }

        template <typename T>
        static void DestroyCommand(void* command)
        {
            ((T*)command)->~T();
        }

        unsigned char* Allocate(int size);

    public:
        CommandList() = default;
        CommandList(const CommandList&) = delete;
        CommandList& operator=(const CommandList&) = delete;
        ~CommandList();

        template <typename Function>
        void Add(Function&& function, bool keepsPendingWork = false)
        {
            using Command = std::decay_t<Function>;

            int headerSize = AlignUp((int)sizeof(Header));
            int size = headerSize + AlignUp((int)sizeof(Command));
            auto* memory = Allocate(size);

            new (memory) Header{ &InvokeCommand<Command>, &DestroyCommand<Command>, size, keepsPendingWork };
            new (memory + headerSize) Command(std::forward<Function>(function));
            _count++;
        }

        bool IsEmpty() const { return _count == 0; }
        int GetCount() const { return _count; }

        // Runs every command in recording order, then empties the list. Before each command
        // that wasn't added as keeping pending work, and at the end, flush is called: the
        // executor holds a draw back to merge it with the next (Executor::DrawIndexed), which
        // state commands keep pending when they change nothing.
        void ExecuteAndClear(void (*flush)(void*) = nullptr, void* flushContext = nullptr);
    };

    // Commands recorded by any engine thread and executed on the browser's main
    // thread, which owns the WebGL context. Recording is serialized, which the
    // engine already guarantees as Direct3D 11's immediate context needs it too.
    // A frame is handed over when it is presented; the recording thread then
    // waits while the main thread still runs the previous one.
    class CommandQueue
    {
    private:
        std::mutex				_mutex		= {};
        std::condition_variable _consumed	= {};
        CommandList				_lists[2]	= {};
        CommandList*			_recording	= &_lists[0];
        CommandList*			_pending	= nullptr;
        CommandList*			_free		= &_lists[1];
        bool					_shutdown	= false;
        unsigned int			_frameCount = 0;

        // Where frames take their time, for the page to report (see TENWebGetFrameStat):
        // the main thread running them, and the recording thread waiting for it.
        double							 _executeMilliseconds = 0.0;
        unsigned long long				 _executedCommands	  = 0;
        std::atomic<unsigned long long> _waitMicroseconds	  = 0;

        void (*_flush)(void*) = nullptr;
        void* _flushContext	  = nullptr;

    public:
        template <typename Function>
        void Record(Function&& function)
        {
            auto lock = std::lock_guard<std::mutex>(_mutex);
            _recording->Add(std::forward<Function>(function));
        }

        // A state change or a draw, which may leave the draw the executor holds back pending
        // (see CommandList::ExecuteAndClear).
        template <typename Function>
        void RecordState(Function&& function)
        {
            auto lock = std::lock_guard<std::mutex>(_mutex);
            _recording->Add(std::forward<Function>(function), true);
        }

        // What flushes the work held back, before other commands and at the end of a frame.
        void SetFlush(void (*flush)(void*), void* context)
        {
            _flush = flush;
            _flushContext = context;
        }

        // Hands the recorded commands over as a frame. Called from the main
        // thread, it runs them right away instead, as there is nobody to wait for.
        void SubmitFrame();

        // Main thread: runs the frame handed over, if any. Returns whether it did.
        bool ExecutePendingFrame();

        // Main thread: runs everything recorded so far, frame or not.
        void ExecuteAllNow();

        // Stops any thread waiting in SubmitFrame (when the page closes the game).
        void Shutdown();

        unsigned int GetFrameCount() const { return _frameCount; }

        // Main thread: milliseconds spent running frames, commands run, and milliseconds the
        // recording thread waited for the main thread, all since the start.
        double GetExecuteMilliseconds() const { return _executeMilliseconds; }
        unsigned long long GetExecutedCommands() const { return _executedCommands; }
        double GetWaitMilliseconds() const { return _waitMicroseconds.load() / 1000.0; }
    };
}

#endif
