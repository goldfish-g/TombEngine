#pragma once

#include <cstdint>
#include <cstring>
#include <functional>

namespace TEN::Platform
{
#ifdef SDL_PLATFORM_EMSCRIPTEN
    // The hash of a number as std::hash gives it on Windows (FNV-1a), for what the player sees.
    //
    // std::hash differs between C++ libraries. Windows' scatters numbers, and the engine takes
    // the last bits as if they were random: for when a point of a room is at which height of its
    // swing, or how a muzzle flash is turned. The browser build's library returns the number
    // itself, whose last bits are 0 for most places in a level. So whole walls pulsed as one.
    template <typename T>
    struct NumberHash
    {
        uint64_t operator()(T value) const
        {
            // -0.0 counts as 0.0.
            if (value == T(0))
                value = T(0);

            unsigned char bytes[sizeof(T)];
            std::memcpy(bytes, &value, sizeof(T));

            uint64_t hash = 14695981039346656037ULL;
            for (unsigned char byte : bytes)
            {
                hash ^= byte;
                hash *= 1099511628211ULL;
            }

            return hash;
        }
    };
#else
    template <typename T>
    using NumberHash = std::hash<T>;
#endif
}
