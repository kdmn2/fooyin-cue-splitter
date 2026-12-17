#include "mp3cutter.h"

#include "lametag.h"

#include <QFile>

#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace CueSplitter {
namespace {
//! Decoders' own start-up delay, which the LAME tag's delay and padding fields are relative to
constexpr int DecoderDelay = 529;
constexpr int MaxGaplessField = 0xfff;
//! Whole frames decoded before the frame holding a track's first sample, to settle the decoder's state
constexpr size_t PrimerFrames = 2;
//! Xing tag with frames, bytes, TOC and quality, then the 36-byte LAME extension
constexpr int XingSize = 8 + 4 + 4 + 100 + 4;
constexpr int LameSize = 36;

constexpr std::array<int, 16> BitratesV1{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
constexpr std::array<int, 16> BitratesV2{0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};

struct Header
{
    uint32_t raw{0};
    bool mpeg1{false};
    int version{0}; // 3 = MPEG-1, 2 = MPEG-2, 0 = MPEG-2.5
    int sampleRate{0};
    int bitrateIndex{0};
    bool crc{false};
    bool mono{false};
    int size{0};
    int sideInfo{0};

    [[nodiscard]] int samplesPerFrame() const
    {
        return mpeg1 ? 1152 : 576;
    }
    //! Offset of the side information's end, where Xing/Info and VBRI tags live
    [[nodiscard]] int dataOffset() const
    {
        return 4 + (crc ? 2 : 0) + sideInfo;
    }
    [[nodiscard]] bool sameStream(const Header& other) const
    {
        return version == other.version && sampleRate == other.sampleRate && mono == other.mono;
    }
};

int frameSize(bool mpeg1, int bitrateIndex, int sampleRate, bool padding)
{
    const int kbps = (mpeg1 ? BitratesV1 : BitratesV2).at(static_cast<size_t>(bitrateIndex));
    return ((mpeg1 ? 144 : 72) * kbps * 1000 / sampleRate) + (padding ? 1 : 0);
}

std::optional<Header> parseHeader(uint32_t raw)
{
    if((raw >> 21) != 0x7ff) {
        return {};
    }
    const int version  = static_cast<int>((raw >> 19) & 3);
    const int layer    = static_cast<int>((raw >> 17) & 3);
    const int bitrate  = static_cast<int>((raw >> 12) & 15);
    const int rate     = static_cast<int>((raw >> 10) & 3);
    const int emphasis = static_cast<int>(raw & 3);
    // Layer III only; free-format bitrates aren't supported
    if(version == 1 || layer != 1 || bitrate == 0 || bitrate == 15 || rate == 3 || emphasis == 2) {
        return {};
    }

    static constexpr std::array<std::array<int, 3>, 4> Rates{{
        {11025, 12000, 8000},
        {0, 0, 0},
        {22050, 24000, 16000},
        {44100, 48000, 32000},
    }};

    Header header;
    header.raw          = raw;
    header.version      = version;
    header.mpeg1        = version == 3;
    header.sampleRate   = Rates.at(static_cast<size_t>(version)).at(static_cast<size_t>(rate));
    header.bitrateIndex = bitrate;
    header.crc          = ((raw >> 16) & 1) == 0;
    header.mono         = ((raw >> 6) & 3) == 3;
    header.size         = frameSize(header.mpeg1, bitrate, header.sampleRate, ((raw >> 9) & 1) != 0);
    header.sideInfo     = header.mpeg1 ? (header.mono ? 17 : 32) : (header.mono ? 9 : 17);
    return header;
}

uint32_t readBe32(QByteArrayView data, qsizetype pos)
{
    return (static_cast<uint32_t>(static_cast<uint8_t>(data[pos])) << 24)
         | (static_cast<uint32_t>(static_cast<uint8_t>(data[pos + 1])) << 16)
         | (static_cast<uint32_t>(static_cast<uint8_t>(data[pos + 2])) << 8)
         | static_cast<uint32_t>(static_cast<uint8_t>(data[pos + 3]));
}

void writeBe32(QByteArray& data, qsizetype pos, uint32_t value)
{
    data[pos]     = static_cast<char>(value >> 24);
    data[pos + 1] = static_cast<char>(value >> 16);
    data[pos + 2] = static_cast<char>(value >> 8);
    data[pos + 3] = static_cast<char>(value);
}

std::optional<Header> headerAt(QByteArrayView data, qsizetype pos)
{
    if(pos < 0 || pos + 4 > data.size()) {
        return {};
    }
    auto header = parseHeader(readBe32(data, pos));
    if(header && pos + header->dataOffset() > data.size()) {
        return {};
    }
    return header;
}

qsizetype id3v2Size(QByteArrayView data)
{
    if(data.size() < 10 || data.first(3) != "ID3"_ba) {
        return 0;
    }
    qsizetype size = 0;
    for(int i{6}; i < 10; ++i) {
        size = (size << 7) | (static_cast<uint8_t>(data[i]) & 0x7f);
    }
    const bool footer = (static_cast<uint8_t>(data[5]) & 0x10) != 0;
    return 10 + size + (footer ? 10 : 0);
}

int mainDataBegin(QByteArrayView data, qsizetype pos, const Header& header)
{
    const qsizetype side = pos + 4 + (header.crc ? 2 : 0);
    const auto first     = static_cast<uint8_t>(data[side]);
    if(header.mpeg1) {
        return (first << 1) | (static_cast<uint8_t>(data[side + 1]) >> 7);
    }
    return first;
}

//! A frame that is real: complete, and followed by another frame of the same stream or by the end of the data
bool confirmed(QByteArrayView data, qsizetype pos, const Header& header)
{
    const qsizetype next = pos + header.size;
    if(next > data.size()) {
        return false;
    }
    if(next + 4 > data.size()) {
        return true;
    }
    const auto following = headerAt(data, next);
    if(following) {
        return following->sameStream(header);
    }
    // Trailing tags (ID3v1, APE, Lyrics3) after the last frame
    const QByteArrayView rest = data.sliced(next);
    return rest.startsWith("TAG") || rest.startsWith("APETAGEX") || rest.startsWith("LYRICS");
}

QByteArray emptyFrame(const Header& like, int minMainData)
{
    // Smallest bitrate that holds the data; no CRC, no padding slot
    int index = 14;
    for(int i{1}; i <= 14; ++i) {
        if(frameSize(like.mpeg1, i, like.sampleRate, false) - 4 - like.sideInfo >= minMainData) {
            index = i;
            break;
        }
    }
    uint32_t raw = like.raw;
    raw          = (raw & ~(0xfu << 12)) | (static_cast<uint32_t>(index) << 12);
    raw &= ~(1u << 9);
    raw |= 1u << 16;

    QByteArray frame(frameSize(like.mpeg1, index, like.sampleRate, false), '\0');
    writeBe32(frame, 0, raw);
    return frame;
}
} // namespace

uint64_t Mp3Stream::decodedSamples() const
{
    const auto total = static_cast<int64_t>(frames.size()) * samplesPerFrame;
    if(!delay) {
        return static_cast<uint64_t>(total);
    }
    const int64_t trimmed = total - (*delay + DecoderDelay) - std::max(0, padding.value_or(0) - DecoderDelay);
    return static_cast<uint64_t>(std::max<int64_t>(0, trimmed));
}

std::optional<Mp3Stream> scanMp3(QByteArrayView data, QString* error)
{
    const auto fail = [error](const QString& message) -> std::optional<Mp3Stream> {
        if(error) {
            *error = message;
        }
        return {};
    };

    Mp3Stream stream;
    std::optional<Header> first;
    qsizetype pos = id3v2Size(data);

    while(pos + 4 <= data.size()) {
        const auto header = headerAt(data, pos);
        if(!header || (first && !header->sameStream(*first)) || !confirmed(data, pos, *header)) {
            ++pos;
            continue;
        }

        if(!first) {
            first                  = header;
            stream.sampleRate      = header->sampleRate;
            stream.samplesPerFrame = header->samplesPerFrame();
            stream.channels        = header->mono ? 1 : 2;

            // A Xing/Info or VBRI frame describes the stream and holds no audio
            const qsizetype tag = pos + header->dataOffset();
            const QByteArrayView id
                = tag + 4 <= data.size() ? data.sliced(tag, 4) : QByteArrayView{};
            const bool vbri = pos + 36 + 4 <= data.size() && data.sliced(pos + 36, 4) == "VBRI"_ba;
            if(id == "Xing"_ba || id == "Info"_ba || vbri) {
                if(const auto lame = findLameTag(data.sliced(pos, header->size).toByteArray())) {
                    stream.delay   = lame->delay;
                    stream.padding = lame->padding;
                    stream.lameTag = data.sliced(pos + lame->offset, LameSize).toByteArray();
                }
                pos += header->size;
                continue;
            }
        }

        if(stream.frames.empty()) {
            stream.header = header->raw;
        }
        stream.frames.push_back({
            .offset        = pos,
            .size          = header->size,
            .mainDataBegin = mainDataBegin(data, pos, *header),
            .mainDataSize  = header->size - header->dataOffset(),
        });
        pos += header->size;
    }

    if(stream.frames.empty()) {
        return fail(u"No MPEG layer III audio frames found"_s);
    }
    return stream;
}

Mp3Cut planMp3Cut(QByteArrayView data, const Mp3Stream& stream, uint64_t start, std::optional<uint64_t> end)
{
    const auto spf    = static_cast<uint64_t>(stream.samplesPerFrame);
    const size_t n    = stream.frames.size();
    const uint64_t total = n * spf;
    // Position in the decoder's raw output, before it drops delay and padding
    const uint64_t lead = stream.delay ? static_cast<uint64_t>(*stream.delay + DecoderDelay) : 0;
    const uint64_t tail = stream.delay ? static_cast<uint64_t>(std::max(0, stream.padding.value_or(0) - DecoderDelay))
                                       : 0;

    const uint64_t rawEnd   = std::min(total - std::min(total, tail), end ? *end + lead : total);
    const uint64_t rawStart = std::min(start + lead, rawEnd > 0 ? rawEnd - 1 : 0);

    Mp3Cut cut;
    const size_t target = std::min<size_t>(rawStart / spf, n - 1);
    const size_t clean  = target > PrimerFrames ? target - PrimerFrames : 0;
    cut.firstFrame      = clean;

    if(clean > 0) {
        // The reservoir bytes before `clean` that the frames up to `target` still point back into
        int needed = 0;
        int ahead  = 0;
        for(size_t j{clean}; j <= target; ++j) {
            needed = std::max(needed, stream.frames[j].mainDataBegin - ahead);
            ahead += stream.frames[j].mainDataSize;
        }
        if(needed > 0) {
            QByteArray reservoir;
            for(size_t k{clean}; k > 0 && reservoir.size() < needed; --k) {
                const Mp3Frame& frame = stream.frames[k - 1];
                const qsizetype main  = frame.offset + frame.size - frame.mainDataSize;
                reservoir.prepend(data.sliced(main, frame.mainDataSize).toByteArray());
            }
            cut.reservoir = reservoir.right(needed);
        }
    }

    // The donor stands in for the frame before `clean` in the timeline
    const uint64_t outputStart = (cut.firstFrame - (cut.reservoir.isEmpty() ? 0 : 1)) * spf;
    cut.endFrame               = std::clamp<size_t>((rawEnd + spf - 1) / spf, target + 1, n);

    cut.delay   = static_cast<int>(std::clamp<int64_t>(
        static_cast<int64_t>(rawStart - outputStart) - DecoderDelay, 0, MaxGaplessField));
    cut.padding = static_cast<int>(std::clamp<int64_t>(
        static_cast<int64_t>(cut.endFrame * spf) - static_cast<int64_t>(rawEnd) + DecoderDelay, 0, MaxGaplessField));
    return cut;
}

QByteArray buildMp3Cut(QByteArrayView data, const Mp3Stream& stream, const Mp3Cut& cut)
{
    // Frames we make copy the header of the first frame we keep: same version, rate and channel mode
    const auto like = parseHeader(readBe32(data, stream.frames[cut.firstFrame].offset));
    if(!like) {
        return {};
    }

    // Audio: donor, then the source frames as they are
    QByteArray audio;
    std::vector<qsizetype> frameStarts;
    bool constant = true;
    if(!cut.reservoir.isEmpty()) {
        QByteArray donor = emptyFrame(*like, static_cast<int>(cut.reservoir.size()));
        const qsizetype room = donor.size() - 4 - like->sideInfo;
        const QByteArray bytes = cut.reservoir.right(room);
        donor.replace(donor.size() - bytes.size(), bytes.size(), bytes);
        frameStarts.push_back(audio.size());
        audio += donor;
        constant = false;
    }
    const uint32_t firstBitrate = (readBe32(data, stream.frames[cut.firstFrame].offset) >> 12) & 15;
    for(size_t i{cut.firstFrame}; i < cut.endFrame; ++i) {
        const Mp3Frame& frame = stream.frames[i];
        frameStarts.push_back(audio.size());
        audio.append(data.sliced(frame.offset, frame.size));
        constant = constant && ((readBe32(data, frame.offset) >> 12) & 15) == firstBitrate;
    }

    // Info frame: Xing tag (frame count, size, seek table) and LAME tag (gapless fields)
    QByteArray info  = emptyFrame(*like, XingSize + LameSize);
    const int xing   = 4 + like->sideInfo;
    const int lame   = xing + XingSize;
    const auto total = static_cast<uint32_t>(info.size() + audio.size());
    const auto count = static_cast<uint32_t>(frameStarts.size());

    info.replace(xing, 4, constant ? "Info" : "Xing");
    writeBe32(info, xing + 4, 0x0f);
    writeBe32(info, xing + 8, count);
    writeBe32(info, xing + 12, total);
    for(int i{0}; i < 100; ++i) {
        const size_t frame    = std::min<size_t>(count - 1, static_cast<size_t>(i) * count / 100);
        const auto position   = static_cast<uint64_t>(info.size() + frameStarts[frame]);
        info[xing + 16 + i]   = static_cast<char>(std::min<uint64_t>(255, position * 256 / total));
    }
    writeBe32(info, xing + 116, 0);

    const QByteArray& source = stream.lameTag;
    const QByteArray encoder = source.size() == LameSize && (source.startsWith("LAME") || source.startsWith("Lav"))
                                 ? source.first(9)
                                 : "LAME3.100"_ba;
    info.replace(lame, 9, encoder);
    if(source.size() == LameSize) {
        // Keep the encoder's settings: VBR method, lowpass, flags, bitrate, misc and preset.
        // The ReplayGain fields describe the whole album, so they are left out.
        for(const int i : {9, 10, 19, 20, 24, 26, 27}) {
            info[lame + i] = source[i];
        }
    }
    writeBe32(info, lame + 28, total);
    const quint16 musicCrc = lameCrc(audio.constData(), audio.size());
    info[lame + 32]        = static_cast<char>(musicCrc >> 8);
    info[lame + 33]        = static_cast<char>(musicCrc & 0xff);
    setLameGapless(info, cut.delay, cut.padding);

    return info + audio;
}

QString cutMp3File(const QString& input, const QString& output, uint64_t start, std::optional<uint64_t> end)
{
    QFile file{input};
    if(!file.open(QIODevice::ReadOnly)) {
        return u"Could not open %1: %2"_s.arg(input, file.errorString());
    }
    const uchar* mapped = file.map(0, file.size());
    if(!mapped) {
        return u"Could not read %1: %2"_s.arg(input, file.errorString());
    }
    const QByteArrayView data{reinterpret_cast<const char*>(mapped), static_cast<qsizetype>(file.size())};

    QString error;
    const auto stream = scanMp3(data, &error);
    if(!stream) {
        return error;
    }
    if(end && *end <= start) {
        return u"The track is empty"_s;
    }

    const QByteArray bytes = buildMp3Cut(data, *stream, planMp3Cut(data, *stream, start, end));
    QFile out{output};
    if(!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return u"Could not write %1: %2"_s.arg(output, out.errorString());
    }
    if(out.write(bytes) != bytes.size()) {
        return u"Could not write %1: %2"_s.arg(output, out.errorString());
    }
    return {};
}
} // namespace CueSplitter
