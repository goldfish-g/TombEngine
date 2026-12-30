#pragma once

#ifdef SDL_PLATFORM_EMSCRIPTEN

#include <cstdint>
#include <vector>

namespace TEN::Platform
{
    // The packets of AAC music, so it can be decoded a piece at a time (see BassWeb.cpp).
    //
    // Reads the first sound track of an MP4 file, also one in fragments, and raw AAC with
    // ADTS headers. Only plain AAC-LC with one or two channels is taken: for anything else
    // Read() returns false, and the browser decodes the file whole.
    class AacTrack
    {
    public:
        static constexpr int PACKET_FRAMES = 1024;

        struct Packet
        {
            uint32_t Offset = 0;
            uint32_t Size   = 0;
        };

        std::vector<Packet> Packets    = {};
        int                 Rate       = 0;
        int                 Channels   = 0;
        long long           StartFrame = 0; // Frames at the start the file says not to play,
        long long           FrameCount = 0; // and how many it plays after them.

        bool Read(const unsigned char* data, size_t size);

        // Writes packets [from, to) with an ADTS header each, after so many silent ones.
        std::vector<unsigned char> Write(const unsigned char* data, int from, int to, int silentPackets) const;

    private:
        int _rateIndex = 0;

        bool ReadMp4(const unsigned char* data, size_t size);
        bool ReadAdts(const unsigned char* data, size_t size);
        bool SetFormat(int objectType, int rateIndex, int channels);
        void AppendHeader(std::vector<unsigned char>& output, size_t packetSize) const;
    };
}

#endif
