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

vec4 process(vec2 tex)
{
    vec4 c0 = vec4(0.0);

    vec2 ar = vec2(16.0, 9.0);
    float h = (1.0 - width / height * ar.y / ar.x) / 2.0;

    if (tex.y >= h && tex.y <= 1.0 - h) {
        c0 = texture(s0, tex);
    }
    return c0;
}
