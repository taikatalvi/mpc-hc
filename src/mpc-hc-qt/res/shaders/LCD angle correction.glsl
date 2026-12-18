/*
 * (C) 2011 Jan-Willem Krans (janwillem32 <at> hotmail.com)
 * (C) 2013 see Authors.txt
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

// Brightness, contrast and gamma controls for RGB, linearly scaled from top to bottom.
// This shader can be run as a post-resize pixel shader.
// It is meant to work with linear RGB input and output. Regular R'G'B' with
// a video gamma encoding will have to be converted to work properly.

// Fractions, either decimal or not, are allowed
// RedBrightness, GreenBrightness and BlueBrightness, interval [-10, 10], default 0
#define RedBrightnessTop 0.0
#define GreenBrightnessTop 0.0
#define BlueBrightnessTop 0.0
#define RedBrightnessBottom 0.0
#define GreenBrightnessBottom 0.0
#define BlueBrightnessBottom 0.0

// RedContrast, GreenContrast and BlueContrast, interval [0, 10], default 1
#define RedContrastTop 1.0
#define GreenContrastTop 1.0
#define BlueContrastTop 1.0
#define RedContrastBottom 1.0
#define GreenContrastBottom 1.0
#define BlueContrastBottom 1.0

// RedGamma, GreenGamma and BlueGamma, interval (0, 10], default 1
#define RedGammaTop 0.8
#define GreenGammaTop 0.8
#define BlueGammaTop 0.8
#define RedGammaBottom 1.0
#define GreenGammaBottom 1.0
#define BlueGammaBottom 1.0

vec4 process(vec2 tex)
{
    vec3 s1 = texture(s0, tex).rgb; // original pixel
    float texyi = 1.0 - tex.y;
    // process contrast and brightness on the original pixel
    s1 = s1 * (texyi * vec3(RedContrastTop, GreenContrastTop, BlueContrastTop) + tex.y * vec3(RedContrastBottom, GreenContrastBottom, BlueContrastBottom))
         + texyi * vec3(RedBrightnessTop, GreenBrightnessTop, BlueBrightnessTop) + tex.y * vec3(RedBrightnessBottom, GreenBrightnessBottom, BlueBrightnessBottom);
    // preserve the sign bits of RGB values
    vec3 sb = sign(s1);
    // process gamma correction and output
    return (sb * pow(abs(s1), texyi * vec3(RedGammaTop, GreenGammaTop, BlueGammaTop) + tex.y * vec3(RedGammaBottom, GreenGammaBottom, BlueGammaBottom))).rgbb;
}
