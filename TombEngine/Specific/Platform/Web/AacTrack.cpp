#include "framework.h"
#include "Specific/Platform/Web/AacTrack.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN

namespace TEN::Platform
{
    constexpr auto AAC_LC           = 2;
    constexpr auto ADTS_HEADER_SIZE = 7;
    constexpr auto ADTS_MAX_SIZE    = 0x1FFF; // Of a packet with its header.
    constexpr auto MAX_START_FRAMES = 8192;
    constexpr int  AAC_RATES[]      = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };

    // Packets that hold silence, for one and for two channels.
    constexpr unsigned char SILENT_MONO[]   = { 0x00, 0xC8, 0x00, 0x80, 0x23, 0x80 };
    constexpr unsigned char SILENT_STEREO[] = { 0x21, 0x00, 0x49, 0x90, 0x02, 0x19, 0x00, 0x23, 0x80 };

    // A part of the file, read in big-endian order. Reading past its end gives zeros and marks it.
    class Bytes
    {
    public:
        const unsigned char* Data = nullptr;
        size_t               At   = 0;
        size_t               End  = 0;
        bool                 IsBad = false;

        uint32_t Get(int count)
        {
            if (End - At < (size_t)count)
            {
                IsBad = true;
                At = End;
                return 0;
            }

            uint32_t value = 0;
            for (int i = 0; i < count; i++)
                value = (value << 8) | Data[At++];

            return value;
        }

        uint64_t Get64()
        {
            auto high = (uint64_t)Get(4);
            return (high << 32) | Get(4);
        }

        void Skip(size_t count)
        {
            if (End - At < count)
            {
                IsBad = true;
                count = End - At;
            }

            At += count;
        }

        size_t GetLeft() const { return End - At; }
    };

    static constexpr uint32_t Tag(const char (&name)[5])
    {
        return ((uint32_t)(unsigned char)name[0] << 24) | ((uint32_t)(unsigned char)name[1] << 16) | ((uint32_t)(unsigned char)name[2] << 8) | (unsigned char)name[3];
    }

    // Takes the next box of an MP4 file off its parent. The start is where its header begins.
    static bool GetBox(Bytes& parent, uint32_t& type, Bytes& box, size_t& start)
    {
        if (parent.GetLeft() < 8)
            return false;

        start = parent.At;
        uint64_t size = parent.Get(4);
        type = parent.Get(4);
        if (size == 1)
            size = parent.Get64();
        else if (size == 0)
            size = parent.End - start;

        size_t headerSize = parent.At - start;
        if (parent.IsBad || size < headerSize || size > parent.End - start)
            return false;

        box = Bytes{ parent.Data, parent.At, start + (size_t)size };
        parent.At = box.End;
        return true;
    }

    static bool FindBox(Bytes parent, uint32_t wanted, Bytes& box)
    {
        uint32_t type = 0;
        size_t start = 0;
        while (GetBox(parent, type, box, start))
        {
            if (type == wanted)
                return true;
        }

        return false;
    }

    static uint32_t GetDescriptor(Bytes& bytes, uint32_t& size)
    {
        uint32_t tag = bytes.Get(1);
        uint32_t part = 0;
        size = 0;
        int count = 0;
        do
        {
            part = bytes.Get(1);
            size = (size << 7) | (part & 0x7F);
        } while ((part & 0x80) && ++count < 4);

        return tag;
    }

    // The AudioSpecificConfig of the track's description: object type, rate and channels.
    static bool GetConfig(Bytes description, int& objectType, int& rateIndex, int& channels)
    {
        description.Skip(8); // Version, entry count.
        uint32_t type = 0;
        size_t start = 0;
        auto entry = Bytes{};
        if (!GetBox(description, type, entry, start) || type != Tag("mp4a"))
            return false;

        entry.Skip(8);
        if (entry.Get(2) != 0) // Another version has a longer header.
            return false;

        entry.Skip(18);
        auto esds = Bytes{};
        if (!FindBox(entry, Tag("esds"), esds))
            return false;

        esds.Skip(4);
        uint32_t size = 0;
        if (GetDescriptor(esds, size) != 3)
            return false;

        esds.Skip(2);
        uint32_t flags = esds.Get(1);
        if (flags & 0x80)
            esds.Skip(2);
        if (flags & 0x40)
            esds.Skip(esds.Get(1));
        if (flags & 0x20)
            esds.Skip(2);

        if (GetDescriptor(esds, size) != 4 || esds.Get(1) != 0x40)
            return false;

        esds.Skip(12);
        if (GetDescriptor(esds, size) != 5 || size < 2 || size > esds.GetLeft())
            return false;

        esds.End = esds.At + size;
        uint32_t config = esds.Get(2);
        objectType = config >> 11;
        rateIndex = (config >> 7) & 0xF;
        channels = (config >> 3) & 0xF;
        if (config & 7) // Short frames or an extension.
            return false;

        // High-efficiency AAC may announce itself after the plain part, or say that it is none.
        if (esds.GetLeft() >= 3)
        {
            uint32_t extension = esds.Get(3);
            if ((extension >> 13) == 0x2B7 && (extension & 0x80) != 0)
                return false;
        }

        return !esds.IsBad;
    }

    // The packets of a track that is described in one place.
    static bool GetPackets(const Bytes& table, std::vector<AacTrack::Packet>& packets, uint64_t& ticks)
    {
        auto sizes = Bytes{}, runs = Bytes{}, chunks = Bytes{}, times = Bytes{};
        if (!FindBox(table, Tag("stsz"), sizes) || !FindBox(table, Tag("stsc"), runs) || !FindBox(table, Tag("stts"), times))
            return false;

        int offsetSize = FindBox(table, Tag("stco"), chunks) ? 4 : 8;
        if (offsetSize == 8 && !FindBox(table, Tag("co64"), chunks))
            return false;

        times.Skip(4);
        for (uint32_t left = times.Get(4); left > 0 && !times.IsBad; left--)
        {
            uint64_t count = times.Get(4);
            ticks += count * times.Get(4);
        }

        sizes.Skip(4);
        uint32_t sameSize = sizes.Get(4);
        uint32_t packetCount = sizes.Get(4);
        if (packetCount > sizes.End || (sameSize == 0 && sizes.GetLeft() / 4 < packetCount))
            return false;

        runs.Skip(4);
        uint32_t runsLeft = runs.Get(4);
        uint32_t nextRunChunk = (runsLeft > 0) ? runs.Get(4) : 0;
        if (nextRunChunk != 1)
            return packetCount == 0;

        chunks.Skip(4);
        uint32_t chunkCount = chunks.Get(4);
        uint32_t perChunk = 0;
        packets.reserve(packetCount);
        for (uint32_t chunk = 1; chunk <= chunkCount && packets.size() < packetCount && !chunks.IsBad; chunk++)
        {
            if (runsLeft > 0 && chunk == nextRunChunk)
            {
                perChunk = runs.Get(4);
                runs.Skip(4);
                nextRunChunk = (--runsLeft > 0) ? runs.Get(4) : 0;
            }

            uint64_t offset = (offsetSize == 4) ? chunks.Get(4) : chunks.Get64();
            for (uint32_t i = 0; i < perChunk && packets.size() < packetCount; i++)
            {
                uint32_t size = (sameSize != 0) ? sameSize : sizes.Get(4);
                if (offset > UINT32_MAX)
                    return false;

                packets.push_back({ (uint32_t)offset, size });
                offset += size;
            }
        }

        return packets.size() == packetCount && !(sizes.IsBad || runs.IsBad || chunks.IsBad || times.IsBad);
    }

    // The packets of one fragment.
    static bool GetFragmentPackets(Bytes fragment, size_t fragmentStart, uint32_t trackId, uint32_t trackTicks, std::vector<AacTrack::Packet>& packets, uint64_t& ticks)
    {
        uint32_t type = 0;
        size_t start = 0;
        auto traf = Bytes{};
        while (GetBox(fragment, type, traf, start))
        {
            auto header = Bytes{};
            if (type != Tag("traf") || !FindBox(traf, Tag("tfhd"), header))
                continue;

            uint32_t flags = header.Get(4);
            if (header.Get(4) != trackId)
                continue;

            uint64_t base = (flags & 0x01) ? header.Get64() : fragmentStart;
            if (flags & 0x02)
                header.Skip(4);

            uint32_t sameTicks = (flags & 0x08) ? header.Get(4) : trackTicks;
            uint32_t sameSize = (flags & 0x10) ? header.Get(4) : 0;
            if (header.IsBad)
                return false;

            uint64_t offset = base;
            auto run = Bytes{};
            while (GetBox(traf, type, run, start))
            {
                if (type != Tag("trun"))
                    continue;

                uint32_t runFlags = run.Get(4);
                uint32_t count = run.Get(4);
                if (runFlags & 0x001)
                    offset = base + (int64_t)(int32_t)run.Get(4);
                if (runFlags & 0x004)
                    run.Skip(4);

                for (uint32_t i = 0; i < count && !run.IsBad; i++)
                {
                    ticks += (runFlags & 0x100) ? run.Get(4) : sameTicks;
                    uint32_t size = (runFlags & 0x200) ? run.Get(4) : sameSize;
                    if (runFlags & 0x400)
                        run.Skip(4);
                    if (runFlags & 0x800)
                        run.Skip(4);

                    // A size of zero for all would let the count run on without reading anything.
                    if (size == 0 || offset > UINT32_MAX)
                        return false;

                    packets.push_back({ (uint32_t)offset, size });
                    offset += size;
                }

                if (run.IsBad)
                    return false;
            }
        }

        return true;
    }

    bool AacTrack::SetFormat(int objectType, int rateIndex, int channels)
    {
        if (objectType != AAC_LC || rateIndex >= (int)std::size(AAC_RATES) || channels < 1 || channels > 2)
            return false;

        _rateIndex = rateIndex;
        Rate = AAC_RATES[rateIndex];
        Channels = channels;
        return true;
    }

    bool AacTrack::ReadMp4(const unsigned char* data, size_t size)
    {
        auto file = Bytes{ data, 0, size };
        auto movie = Bytes{}, movieHeader = Bytes{};
        if (!FindBox(file, Tag("moov"), movie) || !FindBox(movie, Tag("mvhd"), movieHeader))
            return false;

        movieHeader.Skip((movieHeader.Get(1) == 1) ? 19 : 11);
        uint32_t movieScale = movieHeader.Get(4);

        // Apple's encoders say in a note of their own what not to play.
        constexpr char APPLE_NOTE[] = "iTunSMPB";
        if (std::search(data + movie.At, data + movie.End, APPLE_NOTE, APPLE_NOTE + sizeof(APPLE_NOTE) - 1) != data + movie.End)
            return false;

        // The first track with sound.
        uint32_t type = 0;
        size_t start = 0;
        auto tracks = movie;
        auto track = Bytes{}, media = Bytes{}, mediaHeader = Bytes{}, table = Bytes{};
        bool isFound = false;
        while (!isFound && GetBox(tracks, type, track, start))
        {
            auto handler = Bytes{};
            if (type != Tag("trak") || !FindBox(track, Tag("mdia"), media) || !FindBox(media, Tag("hdlr"), handler))
                continue;

            handler.Skip(8);
            isFound = handler.Get(4) == Tag("soun");
        }

        auto information = Bytes{}, description = Bytes{}, trackHeader = Bytes{};
        if (!isFound || !FindBox(media, Tag("mdhd"), mediaHeader) || !FindBox(media, Tag("minf"), information) ||
            !FindBox(information, Tag("stbl"), table) || !FindBox(table, Tag("stsd"), description) || !FindBox(track, Tag("tkhd"), trackHeader))
        {
            return false;
        }

        int objectType = 0, rateIndex = 0, channels = 0;
        if (!GetConfig(description, objectType, rateIndex, channels) || !SetFormat(objectType, rateIndex, channels))
            return false;

        mediaHeader.Skip((mediaHeader.Get(1) == 1) ? 19 : 11);
        if (mediaHeader.Get(4) != (uint32_t)Rate)
            return false;

        trackHeader.Skip((trackHeader.Get(1) == 1) ? 19 : 11);
        uint32_t trackId = trackHeader.Get(4);

        uint64_t ticks = 0;
        if (!GetPackets(table, Packets, ticks))
            return false;

        auto extension = Bytes{}, defaults = Bytes{};
        if (FindBox(movie, Tag("mvex"), extension))
        {
            uint32_t trackTicks = 0;
            while (GetBox(extension, type, defaults, start))
            {
                defaults.Skip(4);
                if (type != Tag("trex") || defaults.Get(4) != trackId)
                    continue;

                defaults.Skip(4);
                trackTicks = defaults.Get(4);
            }

            auto fragment = Bytes{};
            while (GetBox(file, type, fragment, start))
            {
                if (type == Tag("moof") && !GetFragmentPackets(fragment, start, trackId, trackTicks, Packets, ticks))
                    return false;
            }
        }

        // Every packet follows the one before without a gap; only the last may be cut short.
        long long frames = (long long)Packets.size() * PACKET_FRAMES;
        if ((long long)ticks > frames || (long long)ticks <= frames - PACKET_FRAMES)
            return false;

        FrameCount = (long long)ticks;

        // What of it to play.
        auto edit = Bytes{}, editList = Bytes{};
        if (FindBox(track, Tag("edts"), edit) && FindBox(edit, Tag("elst"), editList))
        {
            bool isLong = editList.Get(1) == 1;
            editList.Skip(3);
            uint32_t count = editList.Get(4);
            uint64_t duration = isLong ? editList.Get64() : editList.Get(4);
            long long from = isLong ? (long long)editList.Get64() : (long long)(int32_t)editList.Get(4);
            if (editList.IsBad || movieScale == 0 || count != 1 || from < 0 || from > MAX_START_FRAMES || from >= FrameCount || duration > UINT32_MAX)
                return false;

            StartFrame = from;
            FrameCount -= from;

            // The movie's scale is often coarse: a little less than all is all.
            long long wanted = (long long)(duration * Rate / movieScale);
            if (duration > 0 && wanted < FrameCount - PACKET_FRAMES)
                FrameCount = wanted;
        }

        return true;
    }

    bool AacTrack::ReadAdts(const unsigned char* data, size_t size)
    {
        size_t at = 0;
        if (size > 10 && memcmp(data, "ID3", 3) == 0)
            at = 10 + (((size_t)(data[6] & 0x7F) << 21) | ((data[7] & 0x7F) << 14) | ((data[8] & 0x7F) << 7) | (data[9] & 0x7F));

        while (at + ADTS_HEADER_SIZE <= size)
        {
            const auto* header = data + at;
            if (header[0] != 0xFF || (header[1] & 0xF6) != 0xF0)
                break; // Notes may follow the music.

            size_t headerSize = (header[1] & 1) ? ADTS_HEADER_SIZE : ADTS_HEADER_SIZE + 2;
            size_t packetSize = ((size_t)(header[3] & 3) << 11) | (header[4] << 3) | (header[5] >> 5);
            int objectType = (header[2] >> 6) + 1;
            int rateIndex = (header[2] >> 2) & 0xF;
            int channels = ((header[2] & 1) << 2) | (header[3] >> 6);
            if (packetSize <= headerSize || packetSize > size - at || (header[6] & 3) != 0)
                break;

            if (Packets.empty() ? !SetFormat(objectType, rateIndex, channels) : (objectType != AAC_LC || rateIndex != _rateIndex || channels != Channels))
                return false;

            Packets.push_back({ (uint32_t)(at + headerSize), (uint32_t)(packetSize - headerSize) });
            at += packetSize;
        }

        FrameCount = (long long)Packets.size() * PACKET_FRAMES;
        return true;
    }

    bool AacTrack::Read(const unsigned char* data, size_t size)
    {
        *this = {};
        if (size < 16 || size > UINT32_MAX)
            return false;

        bool isMp4 = memcmp(data + 4, "ftyp", 4) == 0;
        if (!(isMp4 ? ReadMp4(data, size) : ReadAdts(data, size)) || Packets.empty())
            return false;

        for (const auto& packet : Packets)
        {
            if (packet.Size == 0 || packet.Size > ADTS_MAX_SIZE - ADTS_HEADER_SIZE || packet.Offset > size || packet.Size > size - packet.Offset)
                return false;
        }

        return true;
    }

    void AacTrack::AppendHeader(std::vector<unsigned char>& output, size_t packetSize) const
    {
        size_t size = packetSize + ADTS_HEADER_SIZE;
        const unsigned char header[ADTS_HEADER_SIZE] =
        {
            0xFF,
            0xF1,
            (unsigned char)(((AAC_LC - 1) << 6) | (_rateIndex << 2) | (Channels >> 2)),
            (unsigned char)(((Channels & 3) << 6) | (size >> 11)),
            (unsigned char)(size >> 3),
            (unsigned char)((size << 5) | 0x1F),
            0xFC
        };
        output.insert(output.end(), std::begin(header), std::end(header));
    }

    std::vector<unsigned char> AacTrack::Write(const unsigned char* data, int from, int to, int silentPackets) const
    {
        size_t size = 0;
        for (int i = from; i < to; i++)
            size += Packets[i].Size + ADTS_HEADER_SIZE;

        auto output = std::vector<unsigned char>{};
        output.reserve(size + silentPackets * (ADTS_HEADER_SIZE + sizeof(SILENT_STEREO)));
        for (int i = 0; i < silentPackets; i++)
        {
            const auto* silence = (Channels == 1) ? SILENT_MONO : SILENT_STEREO;
            size_t silenceSize = (Channels == 1) ? sizeof(SILENT_MONO) : sizeof(SILENT_STEREO);
            AppendHeader(output, silenceSize);
            output.insert(output.end(), silence, silence + silenceSize);
        }

        for (int i = from; i < to; i++)
        {
            AppendHeader(output, Packets[i].Size);
            output.insert(output.end(), data + Packets[i].Offset, data + Packets[i].Offset + Packets[i].Size);
        }

        return output;
    }
}

#endif
