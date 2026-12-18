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

#define val0 (2.0)
#define val1 (-0.125)
#define effect_width (1.6)

vec4 process(vec2 tex)
{
    float dx = effect_width / width;
    float dy = effect_width / height;

    vec4 c1 = texture(s0, tex + vec2(-dx, -dy)) * val1;
    vec4 c2 = texture(s0, tex + vec2(0.0, -dy)) * val1;
    vec4 c3 = texture(s0, tex + vec2(-dx, 0.0)) * val1;
    vec4 c4 = texture(s0, tex + vec2( dx, 0.0)) * val1;
    vec4 c5 = texture(s0, tex + vec2(0.0,  dy)) * val1;
    vec4 c6 = texture(s0, tex + vec2( dx,  dy)) * val1;
    vec4 c7 = texture(s0, tex + vec2(-dx,  dy)) * val1;
    vec4 c8 = texture(s0, tex + vec2( dx, -dy)) * val1;
    vec4 c9 = texture(s0, tex) * val0;

    return c1 + c2 + c3 + c4 + c5 + c6 + c7 + c8 + c9;
}
