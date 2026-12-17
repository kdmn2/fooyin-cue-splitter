#include "core/lametag.h"
#include "core/splitplan.h"

#include <QCryptographicHash>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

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

//! Splits @p source at the given sectors the way the plugin does and returns the output paths
QStringList split(const QString& source, const QList<uint64_t>& starts, OutputMode mode, const QString& dir)
{
    const auto lame = readLameTag(source);
    QStringList outputs;
    for(qsizetype i{0}; i < starts.size(); ++i) {
        Segment segment{
            .input       = source,
            .output      = u"%1/%2.%3"_s.arg(dir).arg(i + 1).arg(extensionFor(mode)),
            .mode        = mode,
            .startSector = starts[i],
            .endSector   = i + 1 < starts.size() ? std::optional{starts[i + 1]} : std::nullopt,
            .sampleRate  = Rate,
        };
        if(!run(ffmpegArguments(segment))) {
            return {};
        }
        if(mode == OutputMode::Mp3Copy) {
            writeLameGapless(segment.output, lame && segment.startSector == 0 ? lame->delay : 0,
                             lame && !segment.endSector ? lame->padding : 0);
        }
        outputs.append(segment.output);
    }
    return outputs;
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
        QCOMPARE(outputModeFor(u"x.mp3"_s), OutputMode::Mp3Copy);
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

        QCOMPARE(sectorToSeconds(0), u"0.000000"_s);
        QCOMPARE(sectorToSeconds(75), u"1.000000"_s);
        QCOMPARE(sectorToSeconds(76), u"1.013333"_s);
        QCOMPARE(sectorToSeconds(149), u"1.986667"_s);
        QCOMPARE(sectorToSeconds((4 * 60 + 3) * 75 + 74), u"243.986667"_s);
    }

    void fileNames()
    {
        QCOMPARE(sanitiseFileName(u"AC/DC: Back in Black?"_s), u"AC_DC_ Back in Black_"_s);
        QCOMPARE(sanitiseFileName(u"  Track. "_s), u"Track"_s);
        QCOMPARE(sanitiseFileName(u""_s), u"_"_s);
        QCOMPARE(sanitiseFileName(u".."_s), u"_"_s);

        QCOMPARE(outputPath(u"/music/Album"_s, {}, u"01. Intro"_s, OutputMode::Flac),
                 u"/music/Album/01. Intro.flac"_s);
        QCOMPARE(outputPath(u"/music/Album"_s, u"split"_s, u"01. Intro"_s, OutputMode::Mp3Copy),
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
                           .flacCompression = 8,
                           .copyCover       = false};
        const QStringList args = ffmpegArguments(flac);
        QVERIFY(args.contains(u"atrim=start_sample=44100:end_sample=88200,asetpts=PTS-STARTPTS"_s));
        QVERIFY(!args.contains(u"0:v?"_s));
        QCOMPARE(args.at(args.indexOf(u"-compression_level"_s) + 1), u"8"_s);
        QCOMPARE(args.last(), u"out.flac"_s);

        Segment last = flac;
        last.endSector.reset();
        last.copyCover = true;
        QVERIFY(ffmpegArguments(last).contains(u"atrim=start_sample=44100,asetpts=PTS-STARTPTS"_s));
        QVERIFY(ffmpegArguments(last).contains(u"0:v?"_s));

        const Segment mp3{.input       = u"in.mp3"_s,
                          .output      = u"out.mp3"_s,
                          .mode        = OutputMode::Mp3Copy,
                          .startSector = 0,
                          .endSector   = 76};
        const QStringList mp3Args = ffmpegArguments(mp3);
        QVERIFY(!mp3Args.contains(u"-ss"_s));
        QCOMPARE(mp3Args.at(mp3Args.indexOf(u"-to"_s) + 1), u"1.013333"_s);
        QCOMPARE(mp3Args.at(mp3Args.indexOf(u"-c:a"_s) + 1), u"copy"_s);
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
        const QStringList parts = split(source, {0, 3 * 75 + 37, 7 * 75 + 1}, OutputMode::Flac, dir.path());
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

    void mp3SplitCopiesFrames()
    {
        if(ffmpeg().isEmpty()) {
            QSKIP("ffmpeg not found");
        }
        QTemporaryDir dir;
        const QString source = dir.filePath(u"album.mp3"_s);
        if(!run({u"-nostdin"_s, u"-v"_s, u"error"_s, u"-f"_s, u"lavfi"_s, u"-i"_s, u"sine=f=440:d=12:r=44100"_s,
                 u"-c:a"_s, u"libmp3lame"_s, u"-b:a"_s, u"192k"_s, source})) {
            QSKIP("ffmpeg has no MP3 encoder");
        }
        const auto sourceTag = readLameTag(source);
        QVERIFY(sourceTag);

        const QStringList parts = split(source, {0, 4 * 75 + 10, 8 * 75 + 51}, OutputMode::Mp3Copy, dir.path());
        QCOMPARE(parts.size(), 3);

        // Every frame lands in exactly one track
        const auto frames = [](const QString& path) {
            QByteArray out;
            QProcess process;
            process.start(QStandardPaths::findExecutable(u"ffprobe"_s),
                          {u"-v"_s, u"error"_s, u"-count_packets"_s, u"-show_entries"_s, u"stream=nb_read_packets"_s,
                           u"-of"_s, u"csv=p=0"_s, path});
            process.waitForFinished();
            return process.readAllStandardOutput().trimmed().toInt();
        };
        if(!QStandardPaths::findExecutable(u"ffprobe"_s).isEmpty()) {
            QCOMPARE(frames(parts[0]) + frames(parts[1]) + frames(parts[2]), frames(source));
        }

        // Gapless fields: the source's delay on the first track, its padding on the last, none in between
        const auto first  = readLameTag(parts[0]);
        const auto middle = readLameTag(parts[1]);
        const auto last   = readLameTag(parts[2]);
        QVERIFY(first && middle && last);
        QCOMPARE(first->delay, sourceTag->delay);
        QCOMPARE(first->padding, 0);
        QCOMPARE(middle->delay, 0);
        QCOMPARE(middle->padding, 0);
        QCOMPARE(last->delay, 0);
        QCOMPARE(last->padding, sourceTag->padding);

        // Each cut costs at most the decoder's 529-sample start-up delay, nothing more
        qsizetype joined = 0;
        for(const QString& part : parts) {
            joined += decode(part, u"s16le"_s).size() / 2;
        }
        const qsizetype original = decode(source, u"s16le"_s).size() / 2;
        QVERIFY2(joined <= original && original - joined <= 2 * 529,
                 qPrintable(u"original %1, joined %2"_s.arg(original).arg(joined)));
    }
};

QTEST_GUILESS_MAIN(CoreTest)
#include "tst_core.moc"
