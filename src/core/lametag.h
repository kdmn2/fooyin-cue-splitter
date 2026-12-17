#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace CueSplitter {
/*!
 * The gapless fields of an MP3's LAME/Info tag: how many samples a decoder drops at the start (encoder delay)
 * and at the end (padding). Decoders also drop their own 529-sample delay.
 */
struct LameTag
{
    //! Offset of the tag's encoder string ("LAME", "Lavc"…) from the start of the data
    qsizetype offset{0};
    //! Offset of the MPEG frame that holds the tag
    qsizetype frameOffset{0};
    int delay{0};
    int padding{0};
};

//! Finds the LAME tag in the first bytes of an MP3 file
[[nodiscard]] std::optional<LameTag> findLameTag(const QByteArray& head);
//! CRC-16 (polynomial 0x8005, reflected) as used by the LAME tag
[[nodiscard]] quint16 lameCrc(const char* data, qsizetype size);
//! Sets the delay and padding of @p head's LAME tag and updates its CRC; false if there is no tag
bool setLameGapless(QByteArray& head, int delay, int padding);

[[nodiscard]] std::optional<LameTag> readLameTag(const QString& path);
//! Rewrites the gapless fields of the file's LAME tag in place
bool writeLameGapless(const QString& path, int delay, int padding);
} // namespace CueSplitter
