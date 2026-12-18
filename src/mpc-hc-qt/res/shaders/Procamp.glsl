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

#define PI 3.14159265358979

#define ymin ( 16.0 / 255.0)
#define ymax (235.0 / 255.0)

// Brightness: -1.0 to 1.0, default 0.0
// Contrast: 0.0 to 10.0, default 1.0
// Hue: -180.0 to +180.0, default 0.0
// Saturation: 0.0 to 10.0, default 1.0
#define Brightness 0.0
#define Contrast   1.0
#define Hue        0.0
#define Saturation 1.0

// tv -> pc scale
// #define Brightness (-ymin)
// #define Contrast   (1.0 / (ymax - ymin))

// The matrices are written row by row and applied as "vector * matrix".
const mat4 r2y = mat4(
     0.299,  0.587,  0.114, 0.000,
    -0.147, -0.289,  0.437, 0.000,
     0.615, -0.515, -0.100, 0.000,
     0.000,  0.000,  0.000, 0.000);

const mat4 y2r = mat4(
    1.000,  0.000,  1.140, 0.000,
    1.000, -0.394, -0.581, 0.000,
    1.000,  2.028,  0.000, 0.000,
    0.000,  0.000,  0.000, 0.000);

vec4 process(vec2 tex)
{
    float angle = Hue * PI / 180.0;
    mat2 hueMatrix = mat2(
         cos(angle), sin(angle),
        -sin(angle), cos(angle));

    vec4 c0 = texture(s0, tex);
    c0 = c0 * r2y;
    c0.r = Contrast * (c0.r - ymin) + ymin + Brightness;
    c0.gb = (c0.gb * hueMatrix) * Saturation;
    c0 = c0 * y2r;
    return c0;
}
