#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <cstdint>
#include <optional>
#include <vector>

namespace CueSplitter {
/*!
 * Sample-exact, gapless MP3 cutting without re-encoding.
 *
 * MP3 frames can only be cut whole, and a frame may keep part of its data in earlier frames (the bit reservoir).
 * Decoders also need a little history to rebuild a frame's output exactly. So each track starts a few frames
 * before its first sample:
 *
 *   [Info frame] [donor] [primer] [primer] [frame holding the first sample] … [frame holding the last sample]
 *
 * The donor is a silent frame made for the track that carries the reservoir bytes the next frames point back
 * to. The primer frames rebuild the decoder's state. The Info frame's LAME tag then tells the decoder exactly
 * how many samples to drop at the start (delay) and end (padding). Decoders that honour it (ffmpeg, mpg123,
 * foobar2000, fooyin…) give back exactly the album's samples. Others play some extra audio at the boundaries.
 */
struct Mp3Frame
{
    qsizetype offset{0};
    int size{0};
    //! How many bytes of the reservoir (earlier frames' main data) this frame's data starts with
    int mainDataBegin{0};
    //! Bytes of main data this frame holds: its size without header, CRC and side information
    int mainDataSize{0};
};

struct Mp3Stream
{
    std::vector<Mp3Frame> frames;
    int sampleRate{0};
    int samplesPerFrame{0};
    int channels{0};
    //! Header of the first audio frame
    uint32_t header{0};
    //! Gapless fields of the source's LAME tag, if it has one
    std::optional<int> delay;
    std::optional<int> padding;
    //! The source LAME tag's 36 bytes, if any; parts of it are copied to the tracks
    QByteArray lameTag;

    //! Samples a gapless decoder gives for the whole file
    [[nodiscard]] uint64_t decodedSamples() const;
};

//! Reads the frame layout of an MP3 file held in @p data. Empty on failure, with @p error set.
[[nodiscard]] std::optional<Mp3Stream> scanMp3(QByteArrayView data, QString* error = nullptr);

//! What to write for one track
struct Mp3Cut
{
    //! Frames [firstFrame, endFrame) of the source, after the donor frame
    size_t firstFrame{0};
    size_t endFrame{0};
    //! Reservoir bytes for the donor frame; empty for no donor
    QByteArray reservoir;
    int delay{0};
    int padding{0};
};

/*!
 * Plans the track holding decoded samples [@p start, @p end) of the stream, in the gapless timeline the source
 * plays in. No @p end means to the end of the file.
 */
[[nodiscard]] Mp3Cut planMp3Cut(QByteArrayView data, const Mp3Stream& stream, uint64_t start,
                                std::optional<uint64_t> end);

//! Builds the whole output file for @p cut (Info frame, donor, frames); tags are added afterwards
[[nodiscard]] QByteArray buildMp3Cut(QByteArrayView data, const Mp3Stream& stream, const Mp3Cut& cut);

//! Cuts samples [@p start, @p end) of @p input to @p output. Returns an error message, or empty on success.
[[nodiscard]] QString cutMp3File(const QString& input, const QString& output, uint64_t start,
                                 std::optional<uint64_t> end);
} // namespace CueSplitter
