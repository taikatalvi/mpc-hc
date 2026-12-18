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

#define height (p0.y)

vec4 process(vec2 tex)
{
    vec4 c0 = texture(s0, tex);
    vec2 h = vec2(0.0, 1.0 / height);
    vec4 c1 = texture(s0, tex - h);
    vec4 c2 = texture(s0, tex + h);
    c0 = (c0 * 2.0 + c1 + c2) / 4.0;
    return c0;
}
