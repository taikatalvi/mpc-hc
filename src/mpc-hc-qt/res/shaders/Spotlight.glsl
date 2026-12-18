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

#define clock (p0.w)
#define PI 3.14159265358979

vec4 process(vec2 tex)
{
    vec4 c0 = texture(s0, tex);
    vec3 lightsrc = vec3(sin(clock * PI / 1.5) / 2.0 + 0.5, cos(clock * PI) / 2.0 + 0.5, 1.0);
    vec3 light = normalize(lightsrc - vec3(tex.x, tex.y, 0.0));
    c0 *= pow(dot(light, vec3(0.0, 0.0, 1.0)), 50.0);
    return c0;
}
