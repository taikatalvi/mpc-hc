/*
 * (C) 2008-2013 see Authors.txt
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

// GLSL port of the Direct3D shader with the same name.

// YV12 chroma upsampling fixer by Kurt Bernhard 'Leak' Pruenner
// Use it if the half-resolution chroma gets upsampled by doubling the
// values instead of interpolating between them
// (i.e. if you're getting blocky red edges on dark backgrounds...)

#define width  (p0.x)
#define height (p0.y)

vec4 getPixel(vec2 tex, float dx, float dy)
{
    tex.x += dx;
    tex.y += dy;
    return texture(s0, tex);
}

// The matrices are written row by row and applied as "vector * matrix".
vec4 rgb2yuv(vec4 rgb)
{
    mat4 coeffs = mat4(
         0.299,  0.587,  0.114, 0.000,
        -0.147, -0.289,  0.436, 0.000,
         0.615, -0.515, -0.100, 0.000,
         0.000,  0.000,  0.000, 0.000);
    return rgb * coeffs;
}

vec4 yuv2rgb(vec4 yuv)
{
    mat4 coeffs = mat4(
        1.000,  0.000,  1.140, 0.000,
        1.000, -0.395, -0.581, 0.000,
        1.000,  2.032,  0.000, 0.000,
        0.000,  0.000,  0.000, 0.000);
    return yuv * coeffs;
}

vec4 process(vec2 tex)
{
    float dx = 1.0 / width;
    float dy = 1.0 / height;

    vec4 yuv00 = rgb2yuv(getPixel(tex, -dx, -dy));
    vec4 yuv01 = rgb2yuv(getPixel(tex, -dx, 0.0));
    vec4 yuv02 = rgb2yuv(getPixel(tex, -dx,  dy));
    vec4 yuv10 = rgb2yuv(getPixel(tex, 0.0, -dy));
    vec4 yuv11 = rgb2yuv(getPixel(tex, 0.0, 0.0));
    vec4 yuv12 = rgb2yuv(getPixel(tex, 0.0,  dy));
    vec4 yuv20 = rgb2yuv(getPixel(tex,  dx, -dy));
    vec4 yuv21 = rgb2yuv(getPixel(tex,  dx, 0.0));
    vec4 yuv22 = rgb2yuv(getPixel(tex,  dx,  dy));

    vec4 yuv =
        (yuv00 * 1.0 + yuv01 * 2.0 + yuv02 * 1.0 +
         yuv10 * 2.0 + yuv11 * 4.0 + yuv12 * 2.0 +
         yuv20 * 1.0 + yuv21 * 2.0 + yuv22 * 1.0) / 16.0;

    yuv.r = yuv11.r;

    return yuv2rgb(yuv);
}
