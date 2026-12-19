# MPC-HC on macOS and Linux

The original player is built on MFC, DirectShow and Direct3D, none of which exist
outside of Windows. The macOS and Linux version therefore lives in its own source
tree, [`src/mpc-hc-qt`](/src/mpc-hc-qt), and shares the look, the menu structure, the
default keys and the artwork with the Windows player, but not its code:

| Layer            | Windows (`src/mpc-hc`)        | macOS / Linux (`src/mpc-hc-qt`)                     |
|------------------|-------------------------------|-----------------------------------------------------|
| User interface   | MFC                           | Qt 6 Widgets                                        |
| Demuxing/decoding| DirectShow, LAV Filters       | FFmpeg (libavformat, libavcodec, libavfilter)       |
| Hardware decoding| DXVA2 / D3D11                 | VideoToolbox (macOS), VA-API / VDPAU / NVDEC (Linux)|
| Video renderer   | EVR CP / Direct3D 9           | OpenGL 3.3 core (or OpenGL ES 3)                    |
| Audio renderer   | DirectSound / WASAPI (sanear) | Qt Multimedia (CoreAudio, PipeWire, PulseAudio)     |
| Subtitles        | Internal renderer (VSFilter)  | libass, bitmap subtitles via FFmpeg                 |
| Build system     | Visual Studio solution        | CMake                                               |

The Windows build is untouched; see [Compilation.md](/docs/Compilation.md) for it.


## Requirements

* A C++17 compiler (Clang, GCC)
* CMake 3.19 or newer, pkg-config
* Qt 6.4 or newer: Base (Widgets, OpenGL), Multimedia, SVG; D-Bus is optional on Linux
* FFmpeg 6.1 or newer (development files)
* libass 0.14 or newer


## macOS

Install the dependencies with [Homebrew](https://brew.sh/):

    brew install cmake ninja pkg-config qtbase qtmultimedia qtsvg ffmpeg libass

Build:

    cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build out

The result is the application bundle `out/src/mpc-hc-qt/MPC-HC.app`. It uses the
libraries installed by Homebrew; to produce a bundle that can be copied to another
Mac, run Qt's `macdeployqt` on it.


## Linux

Debian / Ubuntu (24.04 or newer):

    sudo apt install build-essential cmake ninja-build pkg-config \
        qt6-base-dev qt6-multimedia-dev libqt6svg6-dev libqt6opengl6-dev \
        libavformat-dev libavcodec-dev libavutil-dev libavfilter-dev libavdevice-dev \
        libswscale-dev \
        libass-dev libgl1-mesa-dev

Fedora (FFmpeg comes from RPM Fusion):

    sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config \
        qt6-qtbase-devel qt6-qtmultimedia-devel qt6-qtsvg-devel \
        ffmpeg-devel libass-devel mesa-libGL-devel

Arch Linux:

    sudo pacman -S base-devel cmake ninja qt6-base qt6-multimedia qt6-svg ffmpeg libass

Build and install:

    cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build out
    sudo cmake --install out

This installs the `mpc-hc` binary, a desktop entry and the application icon.


## Tests

The unit tests are built together with the player (Qt Test is part of `qt6-base-dev`
and of the Homebrew `qt` formula; `-DMPC_BUILD_TESTS=OFF` leaves them out):

    ctest --test-dir out --output-on-failure

They cover the edit list, device addresses, the subtitle storage, disc folders,
filter chains, the translations, compiling every bundled shader and playing a
generated test pattern through the engine. On a machine without a display run them
under `xvfb-run -a`. `tools/check_translations.py` checks the catalogs in
`src/mpc-hc-qt/translations`. `.github/workflows/unix.yml` runs all of this on
GitHub for both systems and keeps the packages as artifacts.

## Packages

macOS - a self-contained `MPC-HC.app` and a `.dmg` (Qt, FFmpeg and libass are copied
into the bundle, which is then signed ad hoc; set `CODESIGN_IDENTITY` to sign with a
Developer ID). The result is not notarized:

    src/mpc-hc-qt/packaging/make-macos-app.sh out

Linux - a `.deb` whose dependencies are taken from the libraries it was linked with,
so build it on the oldest distribution it should run on (`-G RPM` or `-G TGZ` work
the same way):

    cmake -S . -B out -G Ninja -DCMAKE_INSTALL_PREFIX=/usr
    cmake --build out
    cd out && cpack -G DEB

## Command line

    mpc-hc [options] [files...]

      --fullscreen        Start in full-screen mode.
      --start <ms>        Start playing at <ms> milliseconds.
      --volume <percent>  Set the volume (0-100).
      --close             Close the player after playback.
      --mute              Start with the audio muted.

Files, directories, playlists (`.m3u`, `.m3u8`, `.mpcpl`) and URLs are accepted.


## Source layout

    src/mpc-hc-qt/
        core/        Playback engine, independent of the user interface
            PlayerCore     demuxer and decoder threads, seeking, A/V synchronization
            AudioOutput    audio device, drives the master clock
            Subtitles      libass / bitmap subtitle tracks and rendering
            Clock, Queues  shared media clock, packet and frame queues
        ui/          Main window, video widget, seek bar, playlist, options
        platform/    OS specific helpers (display sleep inhibition)
        packaging/   Info.plist, icon, desktop entry


## Pixel shaders

`Play > Shaders > Select Shaders...` edits the lists of active pre-resize shaders
(run at the resolution of the video) and post-resize shaders (run at the resolution
of the picture on screen) and stores them as presets. `Ctrl+P` and `Ctrl+Alt+P`
switch the two lists on and off.

The shaders of the Windows version are included as GLSL ports
(`src/mpc-hc-qt/res/shaders`). Own shaders are `*.glsl` files in the shader folder
(`~/Library/Application Support/MPC-HC/MPC-HC/Shaders` on macOS,
`~/.local/share/MPC-HC/MPC-HC/Shaders` on Linux; the dialog has a button that opens
it). A file with the name of a built-in shader replaces it. HLSL files of the
Windows version have to be ported; the interface mirrors the original one:

```glsl
// Provided by the player:
//   uniform sampler2D s0;  the picture
//   uniform vec4 p0;       width, height, frame counter, clock in seconds
//   uniform vec4 p1;       1 / width, 1 / height
// tex is (0, 0) in the top left corner of the picture.
vec4 process(vec2 tex)
{
    vec4 c0 = texture(s0, tex);
    return vec4(vec3(dot(c0.rgb, vec3(0.299, 0.587, 0.114))), 1.0);
}
```

The code is compiled as GLSL 3.30 (GLSL ES 3.00 on OpenGL ES), so write float
literals with a decimal point. Compiler errors are shown in the dialog.

## Enhancement

`Play > Enhancement` (`Ctrl+Shift+E`) switches a set of picture improvements on and
off; they are applied on top of the selected resizer, shaders and filters:

* Upscaling (FSR): edge adaptive upscaling, the EASU pass of AMD FidelityFX Super
  Resolution 1.0 ported to GLSL. It is used while the picture is enlarged and is
  also available on its own as the `FSR 1.0 (EASU)` resizer.
* Sharpening: the RCAS pass of FSR 1.0, run after scaling. It and the related CAS
  filter are also in the shader list as `Sharpen (FSR RCAS)` and `Sharpen (CAS)`.
* Noise reduction: the FFmpeg `hqdn3d` filter at three strengths.
* Smooth motion: raises the frame rate to that of the screen (60 at most). Frame
  blending (`framerate`) is cheap; motion compensation (`minterpolate`) estimates
  motion on the CPU and is only used for pictures up to 720x576 - larger ones are
  blended instead.

Noise reduction and smooth motion are FFmpeg filters, so frames decoded in hardware
are downloaded for them.

On macOS 26 or newer with Apple silicon the mode uses the neural frame processors
of VideoToolbox where a video qualifies (`Play > Enhancement > Neural Processing
(macOS)`, on by default):

* Upscaling: pictures up to 1280 pixels wide and high are enlarged by 1.5 or 2
  before they reach the renderer (540p and 720p become 1080p).
* Smooth motion, "Motion Compensation": the frame rate of video up to 1080p with
  at most 30 frames per second is doubled with generated in-between frames. Cuts
  between shots are detected and left alone.

These processors only take 8 bit 4:2:0 video. For everything else (10 bit and HDR
video, larger pictures, other systems) the FSR scaler and the FFmpeg filters above
are used. The statistics panel shows "Neural upscaling" / "Neural frame
interpolation" while they are active. The models are loaded when the first frame
is processed, which costs a few dropped frames at the start.

## FFmpeg filters

`Options > Video > Filters` and `Options > Audio > Filters` take a libavfilter
chain, for example `hqdn3d,unsharp=5:5:0.8` or `equalizer=f=100:t=q:w=1:g=4`. The
chain is checked when it is entered; a chain that cannot be built for the playing
file is skipped and reported in the OSD. Video filters run on the decoded frames
after the deinterlacer (frames decoded in hardware are downloaded first, as for
software rendering); audio filters run before normalization and boost and must
not change the duration of the sound.

## Differences from the Windows version

Implemented:

* Playback of everything FFmpeg can read, hardware decoding, deinterlacing (bwdif),
  HDR to SDR tone mapping, bilinear / bicubic scaling, output range, brightness /
  contrast / hue / saturation
* Audio and subtitle track selection, playback rate with pitch correction, audio
  delay, normalization, volume boost, optional 5.1 / 7.1 output
* External and embedded subtitles (text and bitmap), ASS styling and embedded
  fonts, code page detection, configurable default style, saving as SRT / ASS,
  Subresync panel
* Chapters, playlist, favorites, recent files, remembering the file position
* Frame stepping, zoom / video frame / aspect ratio / pan&scan modes, rotation,
  full screen, OSD, information and statistics panels
* Snapshots, thumbnail sheets, saving a copy of the file
* DVD and Blu-ray folders: the main title is played (no menus, see below)
* Web interface compatible with the Windows version (`/status.html`,
  `/variables.html`, `/command.html?wm_command=...`, `/snapshot.jpg`), off by default
* Configurable keys, "after playback" actions
* Pixel shaders with pre-resize and post-resize lists and presets, and user
  defined FFmpeg filter chains for video and audio (see below); snapshots and
  thumbnail sheets are saved with the shaders applied
* Enhancement mode: FSR upscaling, adaptive sharpening, noise reduction and
  smooth motion (see above)
* Capture devices (`File > Open Device...`): cameras and capture cards through
  libavdevice - AVFoundation on macOS, Video4Linux or PulseAudio on Linux
* Custom channel mapping for the downmix to stereo
* Edit List Editor (`View > Edit List Editor`), writing the same `<file>.edl`
  format as the Windows version
* Subtitle search on OpenSubtitles.com (`File > Subtitles > Download Subtitles...`);
  it needs an API key of your own, entered in `Options > Subtitles`
* The translations of the Windows version (the `.po` catalogs in
  `src/mpc-hc/mpcresources/PO` are embedded and read at run time; strings that
  only exist in this version are translated in `src/mpc-hc-qt/translations`;
  apart from Russian these translations are machine-made and unreviewed)

Limitations:

* Discs: the main title is located by reading the folder structure (largest DVD
  title set, longest Blu-ray playlist). There are no disc menus and copy protected
  discs cannot be played.
* Subresync reads all lines of embedded text subtitles in the background when the
  panel is shown; this is only done for local files.
* Capture devices: on Linux a video and an audio device cannot be opened together.
  On macOS the system asks for camera / microphone access on first use.
* Multichannel output depends on the layout reported by the audio device; bitstream
  passthrough (AC-3 / DTS to a receiver) is not possible with Qt Multimedia.
* The "after playback" system actions call `pmset` / `osascript` on macOS and
  `systemctl` / `loginctl` / `xset` on Linux.

Not available, because they depend on DirectShow or other Windows-only components:
external DirectShow filters and the filter graph (FFmpeg filter chains take their
place), HLSL shader files, TV tuners (DVB), color management with ICC profiles, 10-bit
output. Disc menus and bitstream audio passthrough are not implemented.
