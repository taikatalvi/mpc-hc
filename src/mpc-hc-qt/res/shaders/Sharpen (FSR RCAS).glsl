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

// Robust contrast adaptive sharpening: the RCAS pass of AMD FidelityFX Super
// Resolution 1.0 (Copyright (c) 2021 Advanced Micro Devices, Inc., MIT
// license), rewritten for GLSL. Meant to run after the picture was scaled
// (post-resize), ideally together with the FSR resizer.

// Sharpness: 0.0 (off) to 1.0 (maximum)
#ifndef SHARPNESS
#define SHARPNESS 0.8
#endif

// Limits the negative lobe so that the filter cannot ring.
#define RCAS_LIMIT (0.25 - 1.0 / 16.0)

vec4 process(vec2 tex)
{
    //   b
    // d e f
    //   h
    vec3 b = texture(s0, tex + vec2(0.0, -p1.y)).rgb;
    vec3 d = texture(s0, tex + vec2(-p1.x, 0.0)).rgb;
    vec4 center = texture(s0, tex);
    vec3 e = center.rgb;
    vec3 f = texture(s0, tex + vec2(p1.x, 0.0)).rgb;
    vec3 h = texture(s0, tex + vec2(0.0, p1.y)).rgb;

    vec3 low = min(min(b, d), min(f, h));
    vec3 high = max(max(b, d), max(f, h));

    // Strongest sharpening that keeps every channel inside [0, 1].
    vec3 hitMin = min(low, e) / max(4.0 * high, vec3(1e-5));
    vec3 hitMax = (1.0 - max(high, e)) / min(4.0 * low - 4.0, vec3(-1e-5));
    vec3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-RCAS_LIMIT, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * SHARPNESS;

    vec3 color = (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
    return vec4(color, center.a);
}
