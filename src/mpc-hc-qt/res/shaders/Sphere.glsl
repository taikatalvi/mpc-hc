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
    // - this is a very simple raytracer, one sphere only
    // - no reflection or refraction, yet

    vec3 pl = vec3(3.0, -3.0, -4.0); // light pos
    vec4 cl = vec4(0.4);             // light color

    vec3 pc = vec3(0.0, 0.0, -1.0);  // cam pos
    vec3 ps = vec3(0.0, 0.0, 0.5);   // sphere pos
    float r = 0.65;                  // sphere radius

    vec3 pd = normalize(vec3(tex.x - 0.5, tex.y - 0.5, 0.0) - pc);

    float A = 1.0;
    float B = 2.0 * dot(pd, pc - ps);
    float C = dot(pc - ps, pc - ps) - r * r;
    float D = B * B - 4.0 * A * C;

    vec4 c0 = vec4(0.0);

    if (D >= 0.0) {
        // the smaller root is the near intersection
        float t = (-B - sqrt(D)) / (2.0 * A);

        // intersection data
        vec3 p = pc + pd * t;
        vec3 n = normalize(p  - ps);
        vec3 l = normalize(pl - p);

        // mapping the image onto the sphere
        tex = (acos(-n) / PI).xy;

        // rotate it
        tex.x = fract(tex.x + fract(clock / 10.0));

        // diffuse + specular
        c0 = texture(s0, tex) * dot(n, l) + cl * pow(max(dot(l, reflect(pd, n)), 0.0), 50.0);
    }

    return c0;
}
