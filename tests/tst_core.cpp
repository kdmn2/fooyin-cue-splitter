#include "core/lametag.h"
#include "core/mp3cutter.h"
#include "core/splitplan.h"

#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <cstring>

using namespace CueSplitter;
using namespace Qt::StringLiterals;

namespace {
constexpr int Rate = 44100;

QString ffmpeg()
{
    return QStandardPaths::findExecutable(u"ffmpeg"_s);
}

bool run(const QStringList& args, QByteArray* output = nullptr)
{
    QProcess process;
    process.start(ffmpeg(), args);
    if(!process.waitForFinished(120000) || process.exitCode() != 0) {
        qWarning() << process.readAllStandardError();
        return false;
    }
    if(output) {
        *output = process.readAllStandardOutput();
    }
    return true;
}

//! Decoded interleaved PCM of @p path
QByteArray decode(const QString& path, const QString& format)
{
    QByteArray pcm;
    run({u"-nostdin"_s, u"-v"_s, u"error"_s, u"-i"_s, path, u"-f"_s, format, u"-"_s}, &pcm);
    return pcm;
}

//! Splits a FLAC @p source at the given sectors the way the plugin does and returns the output paths
QStringList splitFlac(const QString& source, const QList<uint64_t>& starts, const QString& dir)
{
    QStringList outputs;
    for(qsizetype i{0}; i < starts.size(); ++i) {
        const Segment segment{
            .input       = source,
            .output      = u"%1/%2.flac"_s.arg(dir).arg(i + 1),
            .mode        = OutputMode::Flac,
            .startSector = starts[i],
            .endSector   = i + 1 < starts.size() ? std::optional{starts[i + 1]} : std::nullopt,
            .sampleRate  = Rate,
        };
        if(!run(ffmpegArguments(segment))) {
            return {};
        }
        outputs.append(segment.output);
    }
    return outputs;
}

//! Splits an MP3 @p source at the given sample positions and returns the output paths
QStringList splitMp3(const QString& source, const QList<uint64_t>& starts, const QString& dir)
{
    QStringList outputs;
    for(qsizetype i{0}; i < starts.size(); ++i) {
        const QString output = u"%1/%2.mp3"_s.arg(dir).arg(i + 1);
        const QString error
            = cutMp3File(source, output, starts[i], i + 1 < starts.size() ? std::optional{starts[i + 1]} : std::nullopt);
        if(!error.isEmpty()) {
            qWarning() << error;
            return {};
        }
        outputs.append(output);
    }
    return outputs;
}

//! Interleaved 16-bit samples decoded by mpg123, or empty if it isn't installed
QList<qint16> decodeMpg123(const QString& path)
{
    const QString mpg123 = QStandardPaths::findExecutable(u"mpg123"_s);
    if(mpg123.isEmpty()) {
        return {};
    }
    QProcess process;
    process.start(mpg123, {u"-q"_s, u"-s"_s, path});
    process.waitForFinished(120000);
    const QByteArray pcm = process.readAllStandardOutput();
    QList<qint16> samples(pcm.size() / 2);
    std::memcpy(samples.data(), pcm.constData(), samples.size() * 2);
    return samples;
}
} // namespace

class CoreTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void modes()
    {
        QCOMPARE(outputModeFor(u"/a/b/Album.FLAC"_s), OutputMode::Flac);
        QCOMPARE(outputModeFor(u"x.ape"_s), OutputMode::Flac);
        QCOMPARE(outputModeFor(u"x.wv"_s), OutputMode::Flac);
        QCOMPARE(outputModeFor(u"x.wav"_s), OutputMode::Flac);
        QCOMPARE(outputModeFor(u"x.mp3"_s), OutputMode::Mp3);
        QCOMPARE(outputModeFor(u"x.ogg"_s), OutputMode::Unsupported);
        QCOMPARE(outputModeFor(u"x.m4a"_s), OutputMode::Unsupported);
    }

    void sectors()
    {
        QCOMPARE(sectorToSample(0, 44100), 0u);
        QCOMPARE(sectorToSample(1, 44100), 588u);
        QCOMPARE(sectorToSample(75, 48000), 48000u);
        QCOMPARE(sectorToSample(1, 48000), 640u);
        QCOMPARE(sectorToSample(1, 96000), 1280u);
        // 32000 / 75 = 426.67: rounded
        QCOMPARE(sectorToSample(1, 32000), 427u);
        QCOMPARE(sectorToSample(2, 32000), 853u);
        // A 2-hour position doesn't overflow
        QCOMPARE(sectorToSample(540000, 192000), 1382400000u);

    }

    void fileNames()
    {
        QCOMPARE(sanitiseFileName(u"AC/DC: Back in Black?"_s), u"AC_DC_ Back in Black_"_s);
        QCOMPARE(sanitiseFileName(u"  Track. "_s), u"Track"_s);
        QCOMPARE(sanitiseFileName(u""_s), u"_"_s);
        QCOMPARE(sanitiseFileName(u".."_s), u"_"_s);

        QCOMPARE(outputPath(u"/music/Album"_s, {}, u"01. Intro"_s, OutputMode::Flac),
                 u"/music/Album/01. Intro.flac"_s);
        QCOMPARE(outputPath(u"/music/Album"_s, u"split"_s, u"01. Intro"_s, OutputMode::Mp3),
                 u"/music/Album/split/01. Intro.mp3"_s);
        QCOMPARE(outputPath(u"/music/Album"_s, u"/out"_s, u"Artist/01. A: B"_s, OutputMode::Flac),
                 u"/out/Artist/01. A_ B.flac"_s);
        QCOMPARE(outputPath(u"/music/Album"_s, u"../Tracks"_s, u"x"_s, OutputMode::Flac), u"/music/Tracks/x.flac"_s);
    }

    void arguments()
    {
        const Segment flac{.input           = u"in.flac"_s,
                           .output          = u"out.flac"_s,
                           .mode            = OutputMode::Flac,
                           .startSector     = 75,
                           .endSector       = 150,
                           .sampleRate      = 44100,
                           .flacCompression = 8};
        const QStringList args = ffmpegArguments(flac);
        QVERIFY(args.contains(u"atrim=start_sample=44100:end_sample=88200,asetpts=PTS-STARTPTS"_s));
        QCOMPARE(args.at(args.indexOf(u"-compression_level"_s) + 1), u"8"_s);
        QCOMPARE(args.last(), u"out.flac"_s);

        Segment last = flac;
        last.endSector.reset();
        QVERIFY(ffmpegArguments(last).contains(u"atrim=start_sample=44100,asetpts=PTS-STARTPTS"_s));
    }

    void lameTag()
    {
        // MPEG-1 Layer III stereo frame: 4-byte header, 32 bytes side info, then the Info tag
        QByteArray frame(417, '\0');
        frame[0] = char(0xff);
        frame[1] = char(0xfb);
        frame[2] = char(0x90);
        frame[3] = char(0x00);
        frame.replace(36, 8, QByteArray::fromHex("496e666f0000000f")); // "Info", flags: frames|bytes|toc|quality
        frame.replace(156, 4, "LAME");
        QByteArray file = "ID3"_ba + QByteArray::fromHex("0400000000000a") + QByteArray(10, '\0') + frame;

        QVERIFY(setLameGapless(file, 576, 1008));
        const auto tag = findLameTag(file);
        QVERIFY(tag);
        QCOMPARE(tag->frameOffset, 20);
        QCOMPARE(tag->offset, 20 + 156);
        QCOMPARE(tag->delay, 576);
        QCOMPARE(tag->padding, 1008);
        const auto crc = static_cast<quint16>((uint8_t(file[tag->offset + 34]) << 8) | uint8_t(file[tag->offset + 35]));
        QCOMPARE(crc, lameCrc(file.constData() + 20, 156 + 34));

        // CRC-16/ARC check value
        QCOMPARE(lameCrc("123456789", 9), quint16{0xbb3d});
        QVERIFY(!findLameTag(QByteArray(500, '\0')));
    }

    void flacSplitIsLossless()
    {
        if(ffmpeg().isEmpty()) {
            QSKIP("ffmpeg not found");
        }
        QTemporaryDir dir;
        const QString source = dir.filePath(u"album.flac"_s);
        // 24-bit noise, so any lost or repeated sample changes the hash
        QVERIFY(run({u"-nostdin"_s, u"-v"_s, u"error"_s, u"-f"_s, u"lavfi"_s, u"-i"_s,
                     u"anoisesrc=d=12:r=44100:a=0.5,aformat=channel_layouts=stereo"_s, u"-c:a"_s, u"flac"_s,
                     u"-sample_fmt"_s, u"s32"_s, u"-bits_per_raw_sample"_s, u"24"_s, source}));

        // Cue positions 00:00:00, 00:03:37, 00:07:01 (not on FLAC frame boundaries)
        const QStringList parts = splitFlac(source, {0, 3 * 75 + 37, 7 * 75 + 1}, dir.path());
        QCOMPARE(parts.size(), 3);

        QByteArray joined;
        for(const QString& part : parts) {
            joined += decode(part, u"s32le"_s);
        }
        const QByteArray original = decode(source, u"s32le"_s);
        QCOMPARE(decode(parts[0], u"s32le"_s).size(), static_cast<qsizetype>(sectorToSample(3 * 75 + 37, Rate)) * 8);
        QCOMPARE(joined.size(), original.size());
        QVERIFY(joined == original);

        QByteArray probe;
        QProcess process;
        process.start(QStandardPaths::findExecutable(u"ffprobe"_s),
                      {u"-v"_s, u"error"_s, u"-show_entries"_s, u"stream=bits_per_raw_sample"_s, u"-of"_s,
                       u"csv=p=0"_s, parts[1]});
        if(process.waitForFinished() && process.exitCode() == 0) {
            QCOMPARE(process.readAllStandardOutput().trimmed(), "24"_ba);
        }
    }

    void mp3Split_data()
    {
        QTest::addColumn<QStringList>("encode");
        QTest::addColumn<int>("rate");
        QTest::addColumn<bool>("gaplessSource");

        const QString noise = u"anoisesrc=d=20:c=pink:a=0.4:r="_s;
        // MPEG-1 VBR stereo
        QTest::newRow("vbr") << QStringList{u"-f"_s, u"lavfi"_s, u"-i"_s, noise + u"44100"_s, u"-ac"_s, u"2"_s,
                                            u"-c:a"_s, u"libmp3lame"_s, u"-q:a"_s, u"2"_s}
                             << 44100 << true;
        // Low bitrate: frames lean heavily on the bit reservoir
        QTest::newRow("cbr32k") << QStringList{u"-f"_s, u"lavfi"_s, u"-i"_s, noise + u"32000"_s, u"-ac"_s, u"2"_s,
                                               u"-c:a"_s, u"libmp3lame"_s, u"-b:a"_s, u"48k"_s}
                                << 32000 << true;
        // MPEG-1 VBR mono
        QTest::newRow("mono") << QStringList{u"-f"_s, u"lavfi"_s, u"-i"_s, noise + u"44100"_s, u"-c:a"_s,
                                             u"libmp3lame"_s, u"-q:a"_s, u"7"_s}
                              << 44100 << true;
        // MPEG-2, 576 samples per frame
        QTest::newRow("mpeg2") << QStringList{u"-f"_s, u"lavfi"_s, u"-i"_s, noise + u"22050"_s, u"-c:a"_s,
                                              u"libmp3lame"_s, u"-b:a"_s, u"32k"_s}
                               << 22050 << true;
        // MPEG-2.5
        QTest::newRow("mpeg2.5") << QStringList{u"-f"_s, u"lavfi"_s, u"-i"_s, noise + u"11025"_s, u"-c:a"_s,
                                                u"libmp3lame"_s, u"-b:a"_s, u"16k"_s}
                                 << 11025 << true;
        // No Xing/LAME frame at all
        QTest::newRow("no-lame-tag") << QStringList{u"-f"_s, u"lavfi"_s, u"-i"_s, noise + u"44100"_s, u"-c:a"_s,
                                                    u"libmp3lame"_s, u"-b:a"_s, u"192k"_s, u"-write_xing"_s, u"0"_s}
                                     << 44100 << false;
    }

    void mp3Split()
    {
        if(ffmpeg().isEmpty()) {
            QSKIP("ffmpeg not found");
        }
        QFETCH(QStringList, encode);
        QFETCH(int, rate);
        QFETCH(bool, gaplessSource);

        QTemporaryDir dir;
        const QString source = dir.filePath(u"album.mp3"_s);
        if(!run(QStringList{u"-nostdin"_s, u"-v"_s, u"error"_s} + encode + QStringList{source})) {
            QSKIP("ffmpeg has no MP3 encoder");
        }

        // Cut points off every frame boundary, one of them a CD-sector position
        const QList<uint64_t> starts{0,
                                     sectorToSample(2 * 75 + 33, rate),
                                     static_cast<uint64_t>(rate) * 5 + 577,
                                     static_cast<uint64_t>(rate) * 9 + 1,
                                     static_cast<uint64_t>(rate) * 14 + 1151};
        const QStringList parts = splitMp3(source, starts, dir.path());
        QCOMPARE(parts.size(), starts.size());

        // Played one after another the tracks give exactly the album's samples. Without a LAME tag in the source
        // the album plays with the decoder's start-up delay of 529 samples, which the first track drops.
        const auto skip = static_cast<qsizetype>(gaplessSource ? 0 : 529) * 4;
        QByteArray joined;
        for(const QString& part : parts) {
            const QByteArray pcm = decode(part, u"f32le"_s);
            QVERIFY2(!pcm.isEmpty(), qPrintable(part));
            joined += pcm;
        }
        const QByteArray original = decode(source, u"f32le"_s).mid(skip);
        QCOMPARE(joined.size(), original.size());
        QVERIFY(joined == original);

        // Each track's own length is exact too
        const int channels = encode.contains(u"2"_s) && encode.contains(u"-ac"_s) ? 2 : 1;
        const QByteArray second = decode(parts[1], u"f32le"_s);
        QCOMPARE(second.size(), static_cast<qsizetype>(starts[2] - starts[1]) * 4 * channels);

        // The tracks carry a valid LAME tag
        QFile file{parts[2]};
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray head = file.read(4096);
        const auto tag        = findLameTag(head);
        QVERIFY(tag);
        const auto crc = static_cast<quint16>((uint8_t(head[tag->offset + 34]) << 8) | uint8_t(head[tag->offset + 35]));
        QCOMPARE(crc, lameCrc(head.constData() + tag->frameOffset, tag->offset + 34 - tag->frameOffset));

        // mpg123, the other decoder fooyin uses for MP3, agrees within one LSB: its own MPEG-2 decoding starts
        // two frames early after a seek, which is what limits it, not the cut
        if(!gaplessSource || QStandardPaths::findExecutable(u"mpg123"_s).isEmpty()) {
            return;
        }
        const QList<qint16> album = decodeMpg123(source);
        QList<qint16> tracks;
        for(const QString& part : parts) {
            tracks += decodeMpg123(part);
        }
        QCOMPARE(tracks.size(), album.size());
        int worst = 0;
        for(qsizetype i{0}; i < album.size(); ++i) {
            worst = std::max(worst, std::abs(album[i] - tracks[i]));
        }
        QVERIFY2(worst <= 1, qPrintable(u"largest difference %1"_s.arg(worst)));
    }
};

QTEST_GUILESS_MAIN(CoreTest)
#include "tst_core.moc"
