/*
 * (C) 2026 see Authors.txt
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

// Contrast adaptive sharpening after AMD FidelityFX CAS (Copyright (c) 2019
// Advanced Micro Devices, Inc., MIT license), rewritten for GLSL. Sharpens
// low contrast detail more than edges that are already sharp, so it rarely
// produces halos. Works both before and after resizing.

// Sharpness: 0.0 (mild) to 1.0 (strong)
#ifndef SHARPNESS
#define SHARPNESS 0.5
#endif

vec4 process(vec2 tex)
{
    // a b c
    // d e f
    // g h i
    vec3 a = texture(s0, tex + vec2(-p1.x, -p1.y)).rgb;
    vec3 b = texture(s0, tex + vec2(0.0, -p1.y)).rgb;
    vec3 c = texture(s0, tex + vec2(p1.x, -p1.y)).rgb;
    vec3 d = texture(s0, tex + vec2(-p1.x, 0.0)).rgb;
    vec4 center = texture(s0, tex);
    vec3 e = center.rgb;
    vec3 f = texture(s0, tex + vec2(p1.x, 0.0)).rgb;
    vec3 g = texture(s0, tex + vec2(-p1.x, p1.y)).rgb;
    vec3 h = texture(s0, tex + vec2(0.0, p1.y)).rgb;
    vec3 i = texture(s0, tex + vec2(p1.x, p1.y)).rgb;

    // Soft minimum and maximum: the cross counts twice, the corners once.
    vec3 low = min(min(min(d, e), min(f, b)), h);
    vec3 high = max(max(max(d, e), max(f, b)), h);
    low += min(low, min(min(a, c), min(g, i)));
    high += max(high, max(max(a, c), max(g, i)));

    // The less headroom a pixel has, the less it is sharpened.
    vec3 amplitude = sqrt(clamp(min(low, 2.0 - high) / max(high, vec3(1e-5)), 0.0, 1.0));
    float peak = -1.0 / mix(8.0, 5.0, clamp(SHARPNESS, 0.0, 1.0));
    vec3 w = amplitude * peak;

    vec3 color = ((b + d + f + h) * w + e) / (1.0 + 4.0 * w);
    return vec4(clamp(color, 0.0, 1.0), center.a);
}
