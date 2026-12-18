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

#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <functional>

extern "C" {
#include <libavutil/frame.h>
}

namespace MediaUtils
{
    // Converts a decoded frame of any pixel format to an RGBA image.
    QImage frameToImage(const AVFrame* frame, QSize targetSize = QSize());

    // Maps a DVD or Blu-ray folder to something FFmpeg can open: the main
    // title of a DVD as a "concat:" URL of its VOB files, the longest
    // playlist of a Blu-ray as an .m2ts file or a generated ffconcat script.
    // Menus and copy protected discs are not supported. Returns an empty
    // string (and sets error) if the folder is not a disc structure.
    QString resolveDisc(const QString& directory, QString* error = nullptr);

    // Renders a contact sheet with rows x columns evenly spaced frames.
    // "process" (optional) turns a full size frame into a cell of the sheet;
    // it is how the pixel shaders of the renderer get applied.
    using FrameFilter = std::function<QImage(const QImage& frame, QSize cellSize)>;
    QImage makeThumbnails(const QString& url, int columns, int rows, int width, QString* error = nullptr,
                          const FrameFilter& process = FrameFilter());
}
