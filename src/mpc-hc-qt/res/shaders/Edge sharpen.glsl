/*
 * (C) 2003-2006 Gabest
 * (C) 2006-2013 see Authors.txt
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

#define width  (p0.x)
#define height (p0.y)

#define NbPixel         1.0
#define Edge_threshold  0.2
#define Sharpen_val0    2.0
#define Sharpen_val1    0.125

vec4 process(vec2 tex)
{
    // size of NbPixel pixels
    float dx = NbPixel / width;
    float dy = NbPixel / height;

    // Edge detection using Prewitt operator
    // Get neighbor points
    // [ 1, 2, 3 ]
    // [ 4, 0, 5 ]
    // [ 6, 7, 8 ]
    vec4 c0 = texture(s0, tex);
    vec4 c1 = texture(s0, tex + vec2(-dx, -dy));
    vec4 c2 = texture(s0, tex + vec2(0.0, -dy));
    vec4 c3 = texture(s0, tex + vec2( dx, -dy));
    vec4 c4 = texture(s0, tex + vec2(-dx, 0.0));
    vec4 c5 = texture(s0, tex + vec2( dx, 0.0));
    vec4 c6 = texture(s0, tex + vec2(-dx,  dy));
    vec4 c7 = texture(s0, tex + vec2(0.0,  dy));
    vec4 c8 = texture(s0, tex + vec2( dx,  dy));

    // Computation of the 3 derived vectors (hor, vert, diag1, diag2)
    vec4 delta1 = (c6 + c4 + c1 - c3 - c5 - c8);
    vec4 delta2 = (c4 + c1 + c2 - c5 - c8 - c7);
    vec4 delta3 = (c1 + c2 + c3 - c8 - c7 - c6);
    vec4 delta4 = (c2 + c3 + c5 - c7 - c6 - c4);

    // Computation of the Prewitt operator
    float value = length(abs(delta1) + abs(delta2) + abs(delta3) + abs(delta4)) / 6.0;

    // If we have an edge (vector length > Edge_threshold) => apply sharpen filter
    if (value > Edge_threshold) {
        return c0 * Sharpen_val0 - (c1 + c2 + c3 + c4 + c5 + c6 + c7 + c8) * Sharpen_val1;
    }
    return c0;
}
