#include "lametag.h"

#include <QFile>

#include <algorithm>

namespace CueSplitter {
namespace {
// Bytes searched for the first frame after any ID3v2 tag
constexpr qsizetype FrameSearch = 16384;

uint8_t byteAt(const QByteArray& data, qsizetype pos)
{
    return static_cast<uint8_t>(data.at(pos));
}

//! Size of an ID3v2 tag at the start of @p data, or 0
qsizetype id3v2Size(const QByteArray& data)
{
    if(data.size() < 10 || !data.startsWith("ID3")) {
        return 0;
    }
    qsizetype size = 0;
    for(int i{6}; i < 10; ++i) {
        size = (size << 7) | (byteAt(data, i) & 0x7f);
    }
    const bool footer = (byteAt(data, 5) & 0x10) != 0;
    return 10 + size + (footer ? 10 : 0);
}

//! Offset of the side information's end (where Xing/Info lives) relative to the frame start
int xingOffset(uint8_t header1, uint8_t header3)
{
    const bool mpeg1 = (header1 & 0x18) == 0x18;
    const bool mono  = (header3 & 0xc0) == 0xc0;
    if(mpeg1) {
        return mono ? 4 + 17 : 4 + 32;
    }
    return mono ? 4 + 9 : 4 + 17;
}

uint32_t readBe32(const QByteArray& data, qsizetype pos)
{
    return (static_cast<uint32_t>(byteAt(data, pos)) << 24) | (static_cast<uint32_t>(byteAt(data, pos + 1)) << 16)
         | (static_cast<uint32_t>(byteAt(data, pos + 2)) << 8) | byteAt(data, pos + 3);
}
} // namespace

std::optional<LameTag> findLameTag(const QByteArray& head)
{
    qsizetype pos = id3v2Size(head);
    // Find the first frame sync
    while(pos + 4 <= head.size() && !(byteAt(head, pos) == 0xff && (byteAt(head, pos + 1) & 0xe0) == 0xe0)) {
        ++pos;
    }
    if(pos + 4 > head.size()) {
        return {};
    }

    const qsizetype xing = pos + xingOffset(byteAt(head, pos + 1), byteAt(head, pos + 3));
    if(xing + 8 > head.size()) {
        return {};
    }
    const QByteArray id = head.mid(xing, 4);
    if(id != "Xing" && id != "Info") {
        return {};
    }

    const uint32_t flags = readBe32(head, xing + 4);
    qsizetype lame       = xing + 8;
    lame += (flags & 1) ? 4 : 0;   // frames
    lame += (flags & 2) ? 4 : 0;   // bytes
    lame += (flags & 4) ? 100 : 0; // TOC
    lame += (flags & 8) ? 4 : 0;   // quality
    // The LAME extension is 36 bytes; its delay/padding are 12 bits each at offset 21
    if(lame + 36 > head.size() || head.at(lame) == '\0') {
        return {};
    }

    const uint8_t b0 = byteAt(head, lame + 21);
    const uint8_t b1 = byteAt(head, lame + 22);
    const uint8_t b2 = byteAt(head, lame + 23);
    return LameTag{
        .offset      = lame,
        .frameOffset = pos,
        .delay       = (b0 << 4) | (b1 >> 4),
        .padding     = ((b1 & 0x0f) << 8) | b2,
    };
}

quint16 lameCrc(const char* data, qsizetype size)
{
    quint16 crc = 0;
    for(qsizetype i{0}; i < size; ++i) {
        crc ^= static_cast<uint8_t>(data[i]);
        for(int bit{0}; bit < 8; ++bit) {
            crc = (crc & 1) ? static_cast<quint16>((crc >> 1) ^ 0xa001) : static_cast<quint16>(crc >> 1);
        }
    }
    return crc;
}

bool setLameGapless(QByteArray& head, int delay, int padding)
{
    const auto tag = findLameTag(head);
    if(!tag) {
        return false;
    }
    delay   = std::clamp(delay, 0, 0xfff);
    padding = std::clamp(padding, 0, 0xfff);

    head[tag->offset + 21] = static_cast<char>(delay >> 4);
    head[tag->offset + 22] = static_cast<char>(((delay & 0x0f) << 4) | (padding >> 8));
    head[tag->offset + 23] = static_cast<char>(padding & 0xff);

    // The tag CRC covers the frame up to the CRC itself, the last two bytes of the extension
    const qsizetype crcPos = tag->offset + 34;
    const quint16 crc      = lameCrc(head.constData() + tag->frameOffset, crcPos - tag->frameOffset);
    head[crcPos]           = static_cast<char>(crc >> 8);
    head[crcPos + 1]       = static_cast<char>(crc & 0xff);
    return true;
}

namespace {
QByteArray readHead(QFile& file)
{
    QByteArray head = file.read(10);
    const qsizetype id3 = id3v2Size(head);
    head += file.read(id3 + FrameSearch - head.size());
    return head;
}
} // namespace

std::optional<LameTag> readLameTag(const QString& path)
{
    QFile file{path};
    if(!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return findLameTag(readHead(file));
}

bool writeLameGapless(const QString& path, int delay, int padding)
{
    QFile file{path};
    if(!file.open(QIODevice::ReadWrite)) {
        return false;
    }
    QByteArray head = readHead(file);
    if(!setLameGapless(head, delay, padding)) {
        return false;
    }
    return file.seek(0) && file.write(head) == head.size();
}
} // namespace CueSplitter
