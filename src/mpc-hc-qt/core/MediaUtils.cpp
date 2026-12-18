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

#include "MediaUtils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QStandardPaths>
#include <QUrl>
#include <QtEndian>

#include <algorithm>
#include <cmath>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

namespace
{
    QString timeString(double seconds)
    {
        const qint64 total = qint64(std::max(seconds, 0.0) + 0.5);
        return QStringLiteral("%1:%2:%3")
               .arg(total / 3600, 2, 10, QLatin1Char('0'))
               .arg((total / 60) % 60, 2, 10, QLatin1Char('0'))
               .arg(total % 60, 2, 10, QLatin1Char('0'));
    }

    struct Playlist {
        QStringList clips;
        double duration = 0.0;
    };

    // Reads the clip list of a Blu-ray movie playlist (.mpls).
    bool readPlaylist(const QString& path, Playlist& playlist)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QByteArray data = file.readAll();
        if (data.size() < 20 || !data.startsWith("MPLS")) {
            return false;
        }
        const auto u16 = [&data](qsizetype pos) { return qFromBigEndian<quint16>(data.constData() + pos); };
        const auto u32 = [&data](qsizetype pos) { return qFromBigEndian<quint32>(data.constData() + pos); };

        qsizetype pos = u32(8);
        if (pos + 10 > data.size()) {
            return false;
        }
        const int items = u16(pos + 6);
        pos += 10;
        for (int i = 0; i < items; i++) {
            if (pos + 22 > data.size()) {
                return false;
            }
            const int length = u16(pos);
            const QString clip = QString::fromLatin1(data.mid(pos + 2, 5));
            const quint32 inTime = u32(pos + 14);
            const quint32 outTime = u32(pos + 18);
            playlist.clips << clip;
            playlist.duration += double(outTime - inTime) / 45000.0;
            pos += 2 + length;
        }
        return !playlist.clips.isEmpty();
    }

    QString findSubdirectory(const QString& directory, const QString& name)
    {
        const QDir dir(directory);
        if (dir.dirName().compare(name, Qt::CaseInsensitive) == 0) {
            return dir.absolutePath();
        }
        const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& entry : entries) {
            if (entry.compare(name, Qt::CaseInsensitive) == 0) {
                return dir.absoluteFilePath(entry);
            }
        }
        return QString();
    }
}

QImage MediaUtils::frameToImage(const AVFrame* frame, QSize targetSize)
{
    if (!frame || frame->width <= 0 || frame->height <= 0) {
        return QImage();
    }
    if (targetSize.isEmpty()) {
        targetSize = QSize(frame->width, frame->height);
    }
    SwsContext* sws = sws_getContext(frame->width, frame->height, AVPixelFormat(frame->format),
                                     targetSize.width(), targetSize.height(), AV_PIX_FMT_RGBA,
                                     SWS_BICUBIC, nullptr, nullptr, nullptr);
    if (!sws) {
        return QImage();
    }
    int colorspace = SWS_CS_ITU601;
    switch (frame->colorspace) {
        case AVCOL_SPC_BT709:
            colorspace = SWS_CS_ITU709;
            break;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL:
            colorspace = SWS_CS_BT2020;
            break;
        case AVCOL_SPC_UNSPECIFIED:
            colorspace = frame->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
            break;
        default:
            break;
    }
    const int srcRange = frame->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
    sws_setColorspaceDetails(sws, sws_getCoefficients(colorspace), srcRange,
                             sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);

    QImage image(targetSize, QImage::Format_RGBA8888);
    uint8_t* dstData[4] = { image.bits(), nullptr, nullptr, nullptr };
    int dstLinesize[4] = { int(image.bytesPerLine()), 0, 0, 0 };
    sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dstData, dstLinesize);
    sws_freeContext(sws);
    return image;
}

QString MediaUtils::resolveDisc(const QString& directory, QString* error)
{
    // DVD-Video: the title set with the most data is the main feature.
    const QString videoTs = findSubdirectory(directory, QStringLiteral("VIDEO_TS"));
    if (!videoTs.isEmpty()) {
        QMap<QString, QStringList> titleSets;
        QMap<QString, qint64> sizes;
        const QFileInfoList vobs = QDir(videoTs).entryInfoList({ QStringLiteral("VTS_*_*.VOB") }, QDir::Files, QDir::Name);
        for (const QFileInfo& vob : vobs) {
            const QStringList parts = vob.completeBaseName().split(QLatin1Char('_'));
            if (parts.size() != 3 || parts[2] == QLatin1String("0")) {
                continue; // VTS_xx_0.VOB holds the menus
            }
            titleSets[parts[1]] << vob.absoluteFilePath();
            sizes[parts[1]] += vob.size();
        }
        QString best;
        for (auto it = sizes.constBegin(); it != sizes.constEnd(); ++it) {
            if (best.isEmpty() || it.value() > sizes.value(best)) {
                best = it.key();
            }
        }
        if (!best.isEmpty()) {
            return QStringLiteral("concat:") + titleSets.value(best).join(QLatin1Char('|'));
        }
        if (error) {
            *error = QObject::tr("No title sets were found in the VIDEO_TS folder.");
        }
        return QString();
    }

    // Blu-ray: the longest playlist is the main feature.
    const QString bdmv = findSubdirectory(directory, QStringLiteral("BDMV"));
    if (!bdmv.isEmpty()) {
        const QDir streamDir(QDir(bdmv).filePath(QStringLiteral("STREAM")));
        Playlist best;
        const QFileInfoList playlists = QDir(QDir(bdmv).filePath(QStringLiteral("PLAYLIST")))
                                        .entryInfoList({ QStringLiteral("*.mpls") }, QDir::Files, QDir::Name);
        for (const QFileInfo& entry : playlists) {
            Playlist playlist;
            if (!readPlaylist(entry.absoluteFilePath(), playlist)) {
                continue;
            }
            // Playlists that repeat clips are loops or decoys.
            QStringList unique = playlist.clips;
            unique.removeDuplicates();
            if (unique.size() != playlist.clips.size()) {
                continue;
            }
            if (playlist.duration > best.duration) {
                best = playlist;
            }
        }

        QStringList files;
        for (const QString& clip : std::as_const(best.clips)) {
            const QString path = streamDir.filePath(clip + QStringLiteral(".m2ts"));
            if (QFileInfo::exists(path)) {
                files << path;
            }
        }
        if (files.isEmpty()) {
            // No usable playlist: fall back to the largest stream file.
            qint64 largest = 0;
            const QFileInfoList streams = streamDir.entryInfoList({ QStringLiteral("*.m2ts") }, QDir::Files);
            for (const QFileInfo& stream : streams) {
                if (stream.size() > largest) {
                    largest = stream.size();
                    files = QStringList(stream.absoluteFilePath());
                }
            }
        }
        if (files.isEmpty()) {
            if (error) {
                *error = QObject::tr("No streams were found in the BDMV folder.");
            }
            return QString();
        }
        if (files.size() == 1) {
            return files.first();
        }

        // Several clips: let FFmpeg's concat demuxer join them seamlessly.
        QString tempDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        QFile script(QDir(tempDir).filePath(QStringLiteral("mpc-hc-bluray.ffconcat")));
        if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return files.first();
        }
        script.write("ffconcat version 1.0\n");
        for (const QString& file : std::as_const(files)) {
            QString escaped = file;
            escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
            script.write("file '" + escaped.toUtf8() + "'\n");
        }
        return script.fileName();
    }

    if (error) {
        *error = QObject::tr("The folder contains neither a VIDEO_TS nor a BDMV directory.");
    }
    return QString();
}

QImage MediaUtils::makeThumbnails(const QString& url, int columns, int rows, int width, QString* error,
                                   const FrameFilter& process)
{
    const auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return QImage();
    };

    AVFormatContext* fmt = nullptr;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "safe", "0", 0);
    const int opened = avformat_open_input(&fmt, url.toUtf8().constData(), nullptr, &options);
    av_dict_free(&options);
    if (opened < 0) {
        return fail(QObject::tr("The file could not be opened."));
    }

    QImage sheet;
    AVCodecContext* ctx = nullptr;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();

    do {
        if (avformat_find_stream_info(fmt, nullptr) < 0) {
            break;
        }
        const int index = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (index < 0 || fmt->duration <= 0) {
            break;
        }
        AVStream* stream = fmt->streams[index];
        const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!codec) {
            break;
        }
        ctx = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(ctx, stream->codecpar);
        ctx->pkt_timebase = stream->time_base;
        ctx->thread_count = 0;
        if (avcodec_open2(ctx, codec, nullptr) < 0) {
            break;
        }

        const AVRational sar = av_guess_sample_aspect_ratio(fmt, stream, nullptr);
        double aspect = double(ctx->width) / std::max(ctx->height, 1);
        if (sar.num > 0 && sar.den > 0) {
            aspect *= av_q2d(sar);
        }
        const int margin = 8;
        const int headerHeight = 76;
        const int cellWidth = (width - margin * (columns + 1)) / columns;
        const int cellHeight = std::max(int(std::lround(cellWidth / aspect)), 1);
        sheet = QImage(width, headerHeight + rows * (cellHeight + margin) + margin, QImage::Format_RGB32);
        sheet.fill(QColor(240, 240, 240));

        QPainter painter(&sheet);
        painter.setRenderHint(QPainter::Antialiasing);
        const double duration = double(fmt->duration) / AV_TIME_BASE;
        const double start = fmt->start_time != AV_NOPTS_VALUE ? double(fmt->start_time) / AV_TIME_BASE : 0.0;
        const QUrl parsed(url);
        const QFileInfo info(parsed.isLocalFile() ? parsed.toLocalFile() : url);
        QFont font = painter.font();
        font.setPixelSize(13);
        painter.setFont(font);
        painter.setPen(Qt::black);
        QStringList lines;
        lines << QObject::tr("File Name: %1").arg(info.fileName());
        if (info.exists()) {
            lines << QObject::tr("File Size: %1").arg(QLocale().formattedDataSize(info.size()));
        }
        lines << QObject::tr("Resolution: %1x%2").arg(ctx->width).arg(ctx->height);
        lines << QObject::tr("Duration: %1").arg(timeString(duration));
        painter.drawText(QRect(margin, 6, width - 2 * margin, headerHeight - 8), Qt::AlignLeft | Qt::AlignTop,
                         lines.join(QLatin1Char('\n')));

        const int count = columns * rows;
        for (int i = 0; i < count; i++) {
            const double target = start + duration * (i + 0.5) / count;
            av_seek_frame(fmt, -1, int64_t(target * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(ctx);

            bool got = false;
            int decoded = 0;
            while (!got && av_read_frame(fmt, pkt) >= 0) {
                if (pkt->stream_index == index && avcodec_send_packet(ctx, pkt) >= 0) {
                    while (avcodec_receive_frame(ctx, frame) >= 0) {
                        const double pts = frame->best_effort_timestamp != AV_NOPTS_VALUE
                                           ? frame->best_effort_timestamp * av_q2d(stream->time_base) : target;
                        // Decode up to the requested position, but do not
                        // crawl through very long GOPs.
                        if (pts + 0.001 >= target || ++decoded > 250) {
                            got = true;
                            break;
                        }
                        av_frame_unref(frame);
                    }
                }
                av_packet_unref(pkt);
            }
            if (!got) {
                continue;
            }
            const QImage image = process ? process(frameToImage(frame), QSize(cellWidth, cellHeight))
                                 : frameToImage(frame, QSize(cellWidth, cellHeight));
            av_frame_unref(frame);

            const int x = margin + (i % columns) * (cellWidth + margin);
            const int y = headerHeight + (i / columns) * (cellHeight + margin);
            painter.drawImage(x, y, image);
            const QString stamp = timeString(target - start);
            QPainterPath path;
            QFont stampFont = font;
            stampFont.setBold(true);
            path.addText(x + 6, y + cellHeight - 8, stampFont, stamp);
            painter.strokePath(path, QPen(Qt::black, 3));
            painter.fillPath(path, Qt::white);
        }
    } while (false);

    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);

    if (sheet.isNull()) {
        return fail(QObject::tr("The file has no video stream to take thumbnails from."));
    }
    return sheet;
}
