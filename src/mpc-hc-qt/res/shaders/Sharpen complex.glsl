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

#define dx (p1.x)
#define dy (p1.y)

vec4 process(vec2 tex)
{
    // Get neighbor points
    // [ 1,    2, 3 ]
    // [ 4, orig, 5 ]
    // [ 6,    7, 8 ]
    vec4 orig = texture(s0, tex);
    vec4 c1 = texture(s0, tex + vec2(-dx, -dy));
    vec4 c2 = texture(s0, tex + vec2(0.0, -dy));
    vec4 c3 = texture(s0, tex + vec2( dx, -dy));
    vec4 c4 = texture(s0, tex + vec2(-dx, 0.0));
    vec4 c5 = texture(s0, tex + vec2( dx, 0.0));
    vec4 c6 = texture(s0, tex + vec2(-dx,  dy));
    vec4 c7 = texture(s0, tex + vec2(0.0,  dy));
    vec4 c8 = texture(s0, tex + vec2( dx,  dy));

    // Computation of the blurred image (gaussian filter)
    // to normalize the values, we need to divide by the coeff sum
    // 1/(1+2+1+2+4+2+1+2+1) = 1/16 = 0.0625
    vec4 blurred = (c1 + c3 + c6 + c8 + 2.0 * (c2 + c4 + c5 + c7) + 4.0 * orig) * 0.0625;

    // substract blurred image from original image
    vec4 corrected = 2.0 * orig - blurred;

    // edge detection using Sobel filter
    // horizontal gradient
    // [ -1, 0, 1 ]
    // [ -2, 0, 2 ]
    // [ -1, 0, 1 ]
    float delta1 = ((c3 + 2.0 * c5 + c8) - (c1 + 2.0 * c4 + c6)).r;

    // vertical gradient
    // [ -1, -2, -1 ]
    // [  0,  0,  0 ]
    // [  1,  2,  1 ]
    float delta2 = ((c6 + 2.0 * c7 + c8) - (c1 + 2.0 * c2 + c3)).r;

    // computation
    float value = sqrt(delta1 * delta1 + delta2 * delta2);

    if (value > 0.3) {
        // if we have an edge, use sharpen
        return orig * 2.0 - (c1 + c2 + c3 + c4 + c5 + c6 + c7 + c8) * 0.125;
    }
    // else return corrected image
    return corrected;
}
