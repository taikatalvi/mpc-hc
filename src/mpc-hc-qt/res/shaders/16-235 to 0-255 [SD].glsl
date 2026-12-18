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

#define height (p0.y)

#define const_1 ( 16.0 / 255.0)
#define const_2 (255.0 / 219.0)

vec4 process(vec2 tex)
{
    // original pixel
    vec4 c0 = texture(s0, tex);
    if (height >= 720.0) {
        return c0;
    }
    return (c0 - const_1) * const_2;
}
