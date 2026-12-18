/*
 * (C) 2009-2013 see Authors.txt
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

// pixel "width"
#define px (p1.x)
#define py (p1.y)

// Parameters

// for the blur filter
#define mean 0.6
#define dx (mean * px)
#define dy (mean * py)

#define CoefBlur 2.0
#define CoefOrig (1.0 + CoefBlur)

// for the sharpen filter
#define SharpenEdge  0.2
#define Sharpen_val0 2.0
#define Sharpen_val1 ((Sharpen_val0 - 1.0) / 8.0)

vec4 process(vec2 tex)
{
    // get original pixel
    vec4 orig = texture(s0, tex);

    // compute blurred image (gaussian filter)
    vec4 c1 = texture(s0, tex + vec2(-dx, -dy));
    vec4 c2 = texture(s0, tex + vec2(0.0, -dy));
    vec4 c3 = texture(s0, tex + vec2( dx, -dy));
    vec4 c4 = texture(s0, tex + vec2(-dx, 0.0));
    vec4 c5 = texture(s0, tex + vec2( dx, 0.0));
    vec4 c6 = texture(s0, tex + vec2(-dx,  dy));
    vec4 c7 = texture(s0, tex + vec2(0.0,  dy));
    vec4 c8 = texture(s0, tex + vec2( dx,  dy));

    // gaussian filter
    // [ 1, 2, 1 ]
    // [ 2, 4, 2 ]
    // [ 1, 2, 1 ]
    // to normalize the values, we need to divide by the coeff sum
    // 1 / (1+2+1+2+4+2+1+2+1) = 1 / 16 = 0.0625
    vec4 flou = (c1 + c3 + c6 + c8 + 2.0 * (c2 + c4 + c5 + c7) + 4.0 * orig) * 0.0625;

    // substract blurred image from original image
    vec4 corrected = CoefOrig * orig - CoefBlur * flou;

    // edge detection
    // Get neighbor points
    // [ c1,   c2, c3 ]
    // [ c4, orig, c5 ]
    // [ c6,   c7, c8 ]
    c1 = texture(s0, tex + vec2(-px, -py));
    c2 = texture(s0, tex + vec2(0.0, -py));
    c3 = texture(s0, tex + vec2( px, -py));
    c4 = texture(s0, tex + vec2(-px, 0.0));
    c5 = texture(s0, tex + vec2( px, 0.0));
    c6 = texture(s0, tex + vec2(-px,  py));
    c7 = texture(s0, tex + vec2(0.0,  py));
    c8 = texture(s0, tex + vec2( px,  py));

    // using Sobel filter
    // horizontal gradient
    // [ -1, 0, 1 ]
    // [ -2, 0, 2 ]
    // [ -1, 0, 1 ]
    float delta1 = ((c3 + 2.0 * c5 + c8) - (c1 + 2.0 * c4 + c6)).r;

    // vertical gradient
    // [ -1, - 2, -1 ]
    // [  0,   0,  0 ]
    // [  1,   2,  1 ]
    c1 += c3;
    c6 += c8;
    float delta2 = ((c6 + 2.0 * c7) - (c1 + 2.0 * c2)).r;

    // computation
    if (sqrt(delta1 * delta1 + delta2 * delta2) > SharpenEdge) {
        // if we have an edge, use sharpen
        return orig * Sharpen_val0 - (c1 + c2 + c4 + c5 + c6 + c7) * Sharpen_val1;
    }
    // else return corrected image
    return corrected;
}
