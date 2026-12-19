/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-HC.
 *
 * MPC-HC is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-HC is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "core/MediaUtils.h"
#include "core/PlayerCore.h"
#include "core/Subtitles.h"
#include "platform/AppleFrameProcessor.h"
#include "ui/DeviceDialog.h"
#include "ui/EdlWidget.h"
#include "ui/PoTranslator.h"
#include "ui/ShaderDialog.h"
#include "ui/SubtitleDownloadDialog.h"
#include "ui/VideoWidget.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLShader>
#include <QSignalSpy>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}

namespace
{
    bool writeFile(const QString& path, const QByteArray& data)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }

    QByteArray readFile(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    // Counts the frames the engine hands to the renderer.
    class CountingSink : public VideoSink
    {
    public:
        void presentFrame(AVFrame* frame, double, double, int) override {
            frames++;
            lastSize = QSize(frame->width, frame->height);
            av_frame_free(&frame);
        }
        void clearFrame() override {}

        int frames = 0;
        QSize lastSize;
    };
}

class PlayerTests : public QObject
{
    Q_OBJECT

private slots:
    void edlTimes();
    void edlFile();
    void deviceUrls();
    void movieHash();
    void translations();
    void subtitleRoundTrip();
    void discFolders();
    void filterChains();
    void bundledShaders();
    void playback();
    void playbackWithFilters();
    void neuralProcessing();
};

void PlayerTests::edlTimes()
{
    QCOMPARE(EdlWidget::formatTime(0.0), QStringLiteral("00:00:00,000"));
    QCOMPARE(EdlWidget::formatTime(3723.456), QStringLiteral("01:02:03,456"));
    QCOMPARE(EdlWidget::parseTime(QStringLiteral("01:02:03,456")), 3723.456);
    QCOMPARE(EdlWidget::parseTime(QStringLiteral("00:00:10.5")), 10.5);
    QCOMPARE(EdlWidget::parseTime(QStringLiteral("00:01:00")), 60.0);
    QVERIFY(EdlWidget::parseTime(QStringLiteral("soon")) < 0.0);
    QVERIFY(EdlWidget::parseTime(QString()) < 0.0);
}

void PlayerTests::edlFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString media = directory.filePath(QStringLiteral("movie.mkv"));

    EdlWidget editor;
    editor.setMediaFile(media);
    editor.setPosition(10.0);
    editor.setIn();
    editor.setPosition(20.5);
    editor.newClip(); // closes the first clip and opens the second one
    editor.setPosition(31.0);
    editor.setOut();
    QVERIFY(editor.save());
    QCOMPARE(readFile(media + QStringLiteral(".edl")),
             QByteArray("00:00:10,000\t00:00:20,500\t\t\t\n00:00:20,500\t00:00:31,000\t\t\t\n"));

    // An incomplete clip is not written; an existing list is loaded.
    EdlWidget second;
    second.setMediaFile(media);
    second.setPosition(40.0);
    second.newClip();
    QVERIFY(second.save());
    QCOMPARE(readFile(media + QStringLiteral(".edl")).count('\n'), 2);
}

void PlayerTests::deviceUrls()
{
    QByteArray format;
    QString device;
    QMap<QString, QString> options;
    QVERIFY(DeviceDialog::parseUrl(QStringLiteral("avdevice://avfoundation/FaceTime%20HD%20Camera%3Anone"
                                                  "?video_size=1280x720&framerate=30"),
                                   format, device, options));
    QCOMPARE(format, QByteArray("avfoundation"));
    QCOMPARE(device, QStringLiteral("FaceTime HD Camera:none"));
    QCOMPARE(options.value(QStringLiteral("video_size")), QStringLiteral("1280x720"));
    QCOMPARE(options.value(QStringLiteral("framerate")), QStringLiteral("30"));

    options.clear();
    QVERIFY(DeviceDialog::parseUrl(QStringLiteral("avdevice://v4l2/%2Fdev%2Fvideo0"), format, device, options));
    QCOMPARE(format, QByteArray("v4l2"));
    QCOMPARE(device, QStringLiteral("/dev/video0"));
    QVERIFY(options.isEmpty());

    QVERIFY(DeviceDialog::isDeviceUrl(QStringLiteral("avdevice://lavfi/testsrc2")));
    QVERIFY(!DeviceDialog::isDeviceUrl(QStringLiteral("https://example.org/a.mp4")));
    QVERIFY(!DeviceDialog::parseUrl(QStringLiteral("avdevice://v4l2/"), format, device, options));
    QVERIFY(!DeviceDialog::parseUrl(QStringLiteral("/home/user/a.mkv"), format, device, options));
}

void PlayerTests::movieHash()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    // All zero: the hash is just the file size.
    const QString zeros = directory.filePath(QStringLiteral("zeros.bin"));
    QVERIFY(writeFile(zeros, QByteArray(200000, '\0')));
    QCOMPARE(SubtitleDownloadDialog::movieHash(zeros), QStringLiteral("0000000000030d40"));

    // One little endian word in the first and in the last block.
    QByteArray data(200000, '\0');
    data[0] = 0x01;
    data[1] = 0x02;
    data[data.size() - 8] = 0x10;
    const QString words = directory.filePath(QStringLiteral("words.bin"));
    QVERIFY(writeFile(words, data));
    QCOMPARE(SubtitleDownloadDialog::movieHash(words), QStringLiteral("0000000000030f51"));

    // Too small for the two 64 KiB blocks.
    const QString tiny = directory.filePath(QStringLiteral("tiny.bin"));
    QVERIFY(writeFile(tiny, QByteArray(1000, 'x')));
    QVERIFY(SubtitleDownloadDialog::movieHash(tiny).isEmpty());
    QVERIFY(SubtitleDownloadDialog::movieHash(directory.filePath(QStringLiteral("missing"))).isEmpty());
}

void PlayerTests::translations()
{
    const QStringList languages = PoTranslator::availableLanguages();
    QVERIFY(languages.contains(QStringLiteral("ru")));
    QVERIFY(languages.contains(QStringLiteral("de")));

    PoTranslator translator;
    QVERIFY(!translator.load(QStringLiteral("en")));
    QVERIFY(translator.load(QStringLiteral("ru")));
    // From the catalogs of the Windows version, from the catalog of this
    // version, and the lookup that ignores mnemonics and punctuation.
    QCOMPARE(translator.translate("MainWindow", "Shader presets"), QStringLiteral("Предустановки шейдеров"));
    QCOMPARE(translator.translate("EdlWidget", "New Clip"), QStringLiteral("Новый клип"));
    QVERIFY(!translator.translate("MainWindow", "&File").isEmpty());
    QVERIFY(translator.translate("MainWindow", "No such string in any catalog").isEmpty());

    // Every language of the Windows version also has a catalog for the
    // strings of this version.
    for (const QString& language : languages) {
        PoTranslator other;
        QVERIFY2(other.load(language), qPrintable(language));
        QVERIFY2(!other.translate("EdlWidget", "The edit list could not be saved.").isEmpty(), qPrintable(language));
    }
}

void PlayerTests::subtitleRoundTrip()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString source = directory.filePath(QStringLiteral("in.srt"));
    QVERIFY(writeFile(source, "1\n00:00:01,000 --> 00:00:02,000\nFirst line\n\n"
                              "2\n00:00:05,000 --> 00:00:07,500\n<i>Second</i> line\n\n"
                              "3\n00:00:10,000 --> 00:00:11,000\nThird line\n"));

    Subtitles subtitles;
    QString title;
    const int track = subtitles.loadExternal(source, "UTF-8", &title);
    QVERIFY(track >= 0);
    QVERIFY(subtitles.isTextTrack(track));
    QVector<Subtitles::EventInfo> events = subtitles.events(track);
    QCOMPARE(events.size(), 3);
    QCOMPARE(events[1].start, qint64(5000));
    QCOMPARE(events[1].duration, qint64(2500));
    QCOMPARE(events[1].text, QStringLiteral("Second line"));

    // Moving the second line by one second drags the third one along.
    const quint64 revision = subtitles.revision();
    QVERIFY(subtitles.setEventTiming(track, events[1].id, 6000, 2500, true));
    QVERIFY(subtitles.revision() != revision);
    events = subtitles.events(track);
    QCOMPARE(events[0].start, qint64(1000));
    QCOMPARE(events[1].start, qint64(6000));
    QCOMPARE(events[2].start, qint64(11000));

    const QString saved = directory.filePath(QStringLiteral("out.srt"));
    QVERIFY(subtitles.save(track, saved));
    const QByteArray text = readFile(saved);
    QVERIFY(text.contains("00:00:06,000 --> 00:00:08,500"));
    QVERIFY(text.contains("00:00:11,000 --> 00:00:12,000"));
    QVERIFY(text.contains("Third line"));

    QVERIFY(subtitles.save(track, directory.filePath(QStringLiteral("out.ass"))));
    QVERIFY(readFile(directory.filePath(QStringLiteral("out.ass"))).contains("[Events]"));

    // Windows-1251 text is recognized although the fallback is Latin.
    const QString cyrillic = directory.filePath(QStringLiteral("cp1251.srt"));
    QVERIFY(writeFile(cyrillic, QByteArray("1\n00:00:01,000 --> 00:00:02,000\n") + QByteArray::fromHex("cff0e8e2e5f22c20ece8f021") + "\n"));
    const int second = subtitles.loadExternal(cyrillic, "ISO-8859-1");
    QVERIFY(second >= 0);
    QCOMPARE(subtitles.events(second).value(0).text, QStringLiteral("Привет, мир!"));
}

void PlayerTests::discFolders()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QDir root(directory.path());

    QString error;
    QVERIFY(MediaUtils::resolveDisc(directory.path(), &error).isEmpty());
    QVERIFY(!error.isEmpty());

    // The main title is the largest title set; menu VOBs (_0) are skipped.
    QVERIFY(root.mkpath(QStringLiteral("dvd/VIDEO_TS")));
    const QString videoTs = root.filePath(QStringLiteral("dvd/VIDEO_TS/"));
    QVERIFY(writeFile(videoTs + QStringLiteral("VTS_01_0.VOB"), QByteArray(5000, 'm')));
    QVERIFY(writeFile(videoTs + QStringLiteral("VTS_01_1.VOB"), QByteArray(1000, 'a')));
    QVERIFY(writeFile(videoTs + QStringLiteral("VTS_02_0.VOB"), QByteArray(100, 'm')));
    QVERIFY(writeFile(videoTs + QStringLiteral("VTS_02_1.VOB"), QByteArray(3000, 'b')));
    QVERIFY(writeFile(videoTs + QStringLiteral("VTS_02_2.VOB"), QByteArray(3000, 'c')));
    const QString dvd = MediaUtils::resolveDisc(root.filePath(QStringLiteral("dvd")), &error);
    QVERIFY2(dvd.startsWith(QStringLiteral("concat:")), qPrintable(dvd));
    QVERIFY(dvd.contains(QStringLiteral("VTS_02_1.VOB")));
    QVERIFY(dvd.contains(QStringLiteral("VTS_02_2.VOB")));
    QVERIFY(!dvd.contains(QStringLiteral("VTS_01")));
    QVERIFY(!dvd.contains(QStringLiteral("VTS_02_0")));
}

void PlayerTests::filterChains()
{
    QVERIFY(PlayerCore::checkFilters(QString(), true).isEmpty());
    QVERIFY(PlayerCore::checkFilters(QStringLiteral("hflip,unsharp=5:5:0.8"), true).isEmpty());
    QVERIFY(PlayerCore::checkFilters(QStringLiteral("volume=0.5,aecho=0.8:0.9:500:0.3"), false).isEmpty());
    QVERIFY(PlayerCore::checkFilters(QStringLiteral("pan=stereo|FL<FL+FC|FR=0*FL"), false).isEmpty());

    QVERIFY(!PlayerCore::checkFilters(QStringLiteral("nosuchfilter"), true).isEmpty());
    QVERIFY(!PlayerCore::checkFilters(QStringLiteral("unsharp=bogus=1"), true).isEmpty());
    // A video filter is not valid in the audio chain and the other way round.
    QVERIFY(!PlayerCore::checkFilters(QStringLiteral("hflip"), false).isEmpty());
    QVERIFY(!PlayerCore::checkFilters(QStringLiteral("volume=2"), true).isEmpty());
}

void PlayerTests::bundledShaders()
{
    const QStringList names = Shaders::available();
    QVERIFY2(names.size() >= 24, qPrintable(QString::number(names.size())));
    QVERIFY(names.contains(QStringLiteral("Sharpen complex 2")));
    for (const QString& name : names) {
        QVERIFY2(Shaders::load(name).contains(QStringLiteral("vec4 process(vec2 tex)")), qPrintable(name));
    }
    QVERIFY(Shaders::load(QStringLiteral("../resources")).isEmpty());

    // Compile them where an OpenGL context is available.
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QOpenGLContext context;
    context.setFormat(format);
    QOffscreenSurface surface;
    surface.setFormat(format);
    surface.create();
    if (!context.create() || !context.makeCurrent(&surface)) {
        QSKIP("No OpenGL context: the shaders are not compiled");
    }
    if (!context.isOpenGLES() && context.format().version() < qMakePair(3, 3)) {
        QSKIP("OpenGL 3.3 is not available: the shaders are not compiled");
    }
    for (const QString& name : names) {
        QOpenGLShader shader(QOpenGLShader::Fragment);
        QVERIFY2(shader.compileSourceCode(VideoWidget::shaderSource(Shaders::load(name), context.isOpenGLES())),
                 qPrintable(name + QStringLiteral(": ") + shader.log()));
    }
    // The renderer's own shaders, including the FSR upscaler.
    for (const QByteArray& source : VideoWidget::builtinFragmentShaders(context.isOpenGLES())) {
        QOpenGLShader shader(QOpenGLShader::Fragment);
        QVERIFY2(shader.compileSourceCode(source), qPrintable(shader.log()));
    }
    // The sharpening strength of the enhancement is set with a define.
    {
        QOpenGLShader shader(QOpenGLShader::Fragment);
        const QString code = QStringLiteral("#define SHARPNESS 1.0\n") + Shaders::load(QStringLiteral("Sharpen (FSR RCAS)"));
        QVERIFY2(shader.compileSourceCode(VideoWidget::shaderSource(code, context.isOpenGLES())), qPrintable(shader.log()));
    }
    QOpenGLShader broken(QOpenGLShader::Fragment);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(".*")));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(".*")));
    QVERIFY(!broken.compileSourceCode(VideoWidget::shaderSource(QStringLiteral("vec4 process(vec2 tex) { return nothing; }"),
                                                               context.isOpenGLES())));
    context.doneCurrent();
}

// Plays two seconds of a generated test pattern through the whole engine.
void PlayerTests::playback()
{
    CountingSink sink;
    PlayerCore core;
    core.setVideoSink(&sink);
    QSignalSpy opened(&core, &PlayerCore::mediaOpened);
    QSignalSpy failed(&core, &PlayerCore::openFailed);
    QSignalSpy finished(&core, &PlayerCore::endOfFile);

    PlayerCore::OpenOptions options;
    options.inputFormat = "lavfi";
    core.open(QStringLiteral("testsrc2=size=320x240:rate=25:duration=2"), options);
    QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 1 || failed.count() == 1, 10000);
    QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
    QVERIFY(core.hasVideo());
    QVERIFY(!core.hasAudio());
    QCOMPARE(core.videoSize(), QSize(320, 240));

    core.play();
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 15000);
    // The clip has 50 frames, but the engine plays in real time and skips
    // frames that are late, which a busy or slow machine makes happen.
    QVERIFY2(sink.frames >= 5 && sink.frames <= 50, qPrintable(QString::number(sink.frames)));
    QCOMPARE(sink.lastSize, QSize(320, 240));
    core.close();
    QVERIFY(!core.isOpen());

    // A missing input device is reported, not crashed on.
    options.inputFormat = "nosuchdevice";
    core.open(QStringLiteral("anything"), options);
    QTRY_VERIFY_WITH_TIMEOUT(failed.count() == 1, 10000);
}

void PlayerTests::playbackWithFilters()
{
    CountingSink sink;
    PlayerCore core;
    core.setVideoSink(&sink);
    QSignalSpy opened(&core, &PlayerCore::mediaOpened);
    QSignalSpy failed(&core, &PlayerCore::openFailed);
    QSignalSpy finished(&core, &PlayerCore::endOfFile);
    QSignalSpy filterErrors(&core, &PlayerCore::filterError);

    // A filter that changes the size of the picture ...
    core.setVideoFilters(QStringLiteral("crop=160:120:0:0"));
    PlayerCore::OpenOptions options;
    options.inputFormat = "lavfi";
    core.open(QStringLiteral("testsrc2=size=320x240:rate=25:duration=1"), options);
    QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 1 || failed.count() == 1, 10000);
    QVERIFY(failed.isEmpty());
    core.play();
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 15000);
    QVERIFY2(sink.frames >= 3, qPrintable(QString::number(sink.frames)));
    QCOMPARE(sink.lastSize, QSize(160, 120));
    QVERIFY(filterErrors.isEmpty());
    core.close();

    // ... and a broken one, which is reported and skipped.
    sink.frames = 0;
    finished.clear();
    core.setVideoFilters(QStringLiteral("nosuchfilter"));
    core.open(QStringLiteral("testsrc2=size=320x240:rate=25:duration=1"), options);
    QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 2 || failed.count() == 1, 10000);
    QVERIFY(failed.isEmpty());
    core.play();
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 15000);
    QCOMPARE(filterErrors.count(), 1);
    QCOMPARE(sink.lastSize, QSize(320, 240));
    core.close();
}

// Super resolution and frame interpolation of macOS (skipped elsewhere).
void PlayerTests::neuralProcessing()
{
    QVERIFY(!AppleFrameProcessor::acceptsFormat(AV_PIX_FMT_YUV420P10, AVCOL_RANGE_MPEG));
    QVERIFY(!AppleFrameProcessor::canInterpolate(3840, 2160));
    QCOMPARE(AppleFrameProcessor::upscaleFactor(1920, 1080), 0.0);
    if (!AppleFrameProcessor::isAvailable()) {
        QSKIP("The frame processors of macOS are not available on this system");
    }
    QVERIFY(AppleFrameProcessor::acceptsFormat(AV_PIX_FMT_NV12, AVCOL_RANGE_UNSPECIFIED));

    // Two planar frames with a bright square that moves to the right.
    const auto makeFrame = [](int offset, int64_t pts) {
        AVFrame* frame = av_frame_alloc();
        frame->format = AV_PIX_FMT_YUV420P;
        frame->width = 640;
        frame->height = 360;
        av_frame_get_buffer(frame, 0);
        for (int y = 0; y < 360; y++) {
            memset(frame->data[0] + y * frame->linesize[0], 40, 640);
            if (y >= 120 && y < 240) {
                memset(frame->data[0] + y * frame->linesize[0] + 200 + offset, 220, 120);
            }
        }
        for (int y = 0; y < 180; y++) {
            memset(frame->data[1] + y * frame->linesize[1], 128, 320);
            memset(frame->data[2] + y * frame->linesize[2], 128, 320);
        }
        frame->pts = pts;
        frame->colorspace = AVCOL_SPC_BT709;
        return frame;
    };
    AVFrame* first = makeFrame(0, 0);
    AVFrame* second = makeFrame(40, 40000);

    AppleFrameProcessor processor;
    double factor = 0.0;
    AVFrame* enlarged = processor.upscale(first, &factor);
    if (!enlarged) {
        av_frame_free(&first);
        av_frame_free(&second);
        QSKIP("Super resolution could not be started (no GPU access?)");
    }
    QCOMPARE(factor, AppleFrameProcessor::upscaleFactor(640, 360));
    QCOMPARE(enlarged->width, int(640 * factor));
    QCOMPARE(enlarged->height, int(360 * factor));
    QCOMPARE(enlarged->format, int(AV_PIX_FMT_NV12));
    QCOMPARE(enlarged->colorspace, AVCOL_SPC_BT709);
    // Inside the square and far away from it the brightness is kept.
    QVERIFY(enlarged->data[0][int(180 * factor) * enlarged->linesize[0] + int(260 * factor)] > 180);
    QVERIFY(enlarged->data[0][int(40 * factor) * enlarged->linesize[0] + int(40 * factor)] < 80);
    av_frame_free(&enlarged);

    AVFrame* middle = processor.interpolate(first, second);
    QVERIFY(middle);
    QCOMPARE(middle->width, 640);
    QCOMPARE(middle->height, 360);
    // The square is half way: x = 220..340. Its old left edge is dark again
    // and its new right edge is not bright yet.
    const uint8_t* row = middle->data[0] + 180 * middle->linesize[0];
    QVERIFY2(row[280] > 180, qPrintable(QString::number(row[280])));
    QVERIFY2(row[205] < 110, qPrintable(QString::number(row[205])));
    QVERIFY2(row[352] < 110, qPrintable(QString::number(row[352])));
    av_frame_free(&middle);
    av_frame_free(&first);
    av_frame_free(&second);
}

QTEST_MAIN(PlayerTests)
#include "tst_player.moc"
