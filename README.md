# Omacam in Blood

A port of [omacam](https://github.com/omamobile/omacam), the phone camera of
Omamobile, from Rust, GTK 4 and libadwaita to
[Blood](https://github.com/anomalyco/blood).

<img width="640" alt="Omacam in Blood rear camera viewfinder running live on an iPad 3" src="screenshots/omacam-ipad3.jpg" />

It uses no toolkit. It speaks the Wayland protocol and D-Bus itself, draws its
controls in software, and hands the camera's picture to the compositor, which
scales it. It links only libc. A bridge of 30 KB in C++ connects it to libcamera,
which has no other interface. GStreamer is loaded with the first recording,
libjpeg-turbo with the first photo, HarfBuzz and FreeType when a text needs
them.

It does everything that omacam 0.3.3 does: zoom from the ultrawide to the
telephoto with one control, photos in full resolution, Night and HDR from
bursts of raw frames, video with stabilization, the Pro panel, tap to focus,
low light, location tags, Omarchy themes, all settings, and all options of the
command line. [What you get](https://github.com/omamobile/omacam#what-you-get)
lists them. It reads and writes the same `~/.config/omacam` and the same
folders, so either can take over from the other.

It also reads cameras that libcamera can't see: those that are nothing but a V4L2
device with finished pictures, as on the iPad 2 and 3
([more](#cameras-without-libcamera)).

## Compared with the original

|                                       | Original | This port |
|---------------------------------------|---------:|----------:|
| Program                               |  4.19 MB |   1.27 MB |
| Libraries it loads                    |   110 MB |     25 MB |
| Memory with the viewfinder open (PSS) |   153 MB |     56 MB |
| of which picture and window buffers   |    54 MB |     45 MB |
| Memory while recording                |   218 MB |    112 MB |
| Memory while merging a Night photo    |  1908 MB |    837 MB |
| Start to window                       |   102 ms |     17 ms |
| Night photo, 12 raw frames of 12 MP   |    3.4 s |     0.6 s |
| Saving a photo of 12 MP               |   236 ms |     30 ms |
| CPU per recorded 1080p frame          |    24 ms |     14 ms |
| CPU with the viewfinder open          |   98 % \* |      15 % |

Both ran on the same x86-64 virtual machine with four cores, a headless
compositor, and four cameras that libcamera made up with the sizes and rates of
the Pixel 7 Pro's. The viewfinder ran at 30 frames a second in both. CPU
percentages are of one core. The program includes the bridge. The CPU for a
frame includes the H.264 encoder, x264 in both.

\* There was no GPU, so GTK drew in software. On a phone the GPU does that, and
this number says nothing about it. Without the drawing, the original's camera
thread took 4.5 %, the port's 13 %: the port turns the picture upright there,
which the original leaves to the GPU. The port itself never uses the GPU, only
the compositor does. Neither program has been measured on a phone, so which one
is easier on its battery with the viewfinder open is not known.

Photos taken with omacam's virtual cameras (`--fake`), from the main camera at 1x
and 3x and from the front camera, upright and sideways, and a Night photo, are
the same as the original's to the pixel. Merges of 12 MP bursts differ from the
original's by at most 1 of 255 in fewer than 0.2 % of the values.

## Install

On Omamobile, Omarchy, or any Arch Linux:

    curl -LO https://github.com/alistairreay/omacam-blood/releases/latest/download/omacam-blood-aarch64.pkg.tar.zst
    sudo pacman -U omacam-blood-aarch64.pkg.tar.zst

That is for phones. On a PC take `omacam-blood-x86_64.pkg.tar.zst`, and on
32-bit ARM, ARMv7 with NEON, `omacam-blood-armv7h.pkg.tar.zst`. Or compile it
yourself, on x86-64 and aarch64:

    git clone https://github.com/alistairreay/omacam-blood
    cd omacam-blood/pkgbuild
    makepkg -si

This fetches the Blood compiler (140 MB) for the build only and runs the tests.
The compiler keeps a cache in `~/.cache/blood`, which you can delete. It needs
a processor from about 2013 or a Raspberry Pi 5; the package runs on older
ones too.

The package `omacam-blood` takes the place of the original's package, `omacam`:
pacman asks before it removes that one. Your settings and photos stay. To remove
it again, `sudo pacman -R omacam-blood`.

libcamera changes its interface with every 0.x version, and the package works
only with the one it was built with, 0.7 for now. The bridge compiles with 0.8,
too: when Arch Linux moves on, build the package again.

`.github/workflows/package.yml` builds the packages for all three architectures
on GitHub, and adds them with their checksums to the
[release](https://github.com/alistairreay/omacam-blood/releases) when a version
is tagged.

### Cameras without libcamera

libcamera finds cameras by their media controller, `/dev/media*`. A driver that
only has `/dev/video*`, such as `apple-h4isp` of the iPad 2 and 3, doesn't exist
for it, nor for the original omacam. This port asks such devices itself. They
need YUYV pictures and streaming; the user must be allowed to open them, which
the group `video` is for. Where they are the only cameras, libcamera isn't even
loaded. `omacam --list` shows them by their path.

Photos have the largest size there is, the viewfinder the largest quick one of the
same shape: 2592x1936 and 1280x960 on an iPad 3. Videos aren't blown up past the
viewfinder's size, so they are 720p there. Such a camera has no exposure, white
balance or focus by hand. What it has is an exposure bias: the EV slider uses it,
and so does HDR, to take its darker frames. A lens table can name these cameras
like any others.

In the dark some drivers expose for longer than their frame rate allows. In the
viewfinder and in videos such a camera is asked to keep its rate
(`exposure_dynamic_framerate`), so the picture gets darker instead; photos keep
the longer exposure. The control goes back to what it was afterwards.

`--display dmabuf` shows the camera's own memory, so that nothing is converted or
copied. It needs a compositor that takes linear YUYV from the camera's driver;
without one the program goes back to copies by itself. While a video is recorded
or the histogram shows, it copies too. With a camera that uses the full range of
brightness the viewfinder has somewhat more contrast that way than the photo.

### 32-bit ARM

The package for ARMv7 is built on an x86-64 machine, with the
[ARMv7 port of Blood](https://github.com/alistairreay/blood/releases/tag/v0.0.26-linux-armv7-neon):

    pkgbuild/armv7

`pkgbuild/armv7` lists what that needs. It fetches the compiler (140 MB) and
libcamera's headers the first time. It leaves
`dist/omacam-blood-armv7h.pkg.tar.zst`, for `sudo pacman -U` on the device. The
program is 2.4 MB: it is built for speed (`--opt 2`) and for the Cortex-A9 with
NEON, because these processors are slow. A Night photo of 12 MP needs more than
800 MB of memory for a moment, HDR somewhat less; one of 5 MP, as from an iPad 3,
about 260 MB.

## What it was tested on

Not on a phone yet.

On an iPad 3 (32-bit ARM, 1 GB of memory, a screen of 2048x1536) it ran with that
iPad's own cameras, read through V4L2. Both viewfinders were upright, and both
cameras took photos, of 2592x1936 and of 640x480. Compared with the camera app
that came with its system, [Orchard Linux's](https://github.com/OrchardLinux/camera)
in Qt 6 (not the original of this port), with the rear camera:

|                                     | Orchard's, 1280x720 | This port, 1280x960 |
|-------------------------------------|--------------------:|--------------------:|
| Start to first picture, first time  |               3.5 s |               0.6 s |
| Start to first picture, again       |               2.2 s |               0.5 s |
| Memory (PSS)                        |            69.9 MiB |            19.5 MiB |
| Time the GPU was busy               |                48 % |                 2 % |

Both showed about 9 frames a second from the rear camera, in dim light: the
iPad's driver then exposes for longer than a thirtieth of a second. At that rate
this port took a third of one processor core, and Orchard's app a sixth. Since
then the viewfinder and videos ask the driver to keep its full rate, the colours
of the picture take about half the arithmetic to convert, and `--display dmabuf`
does without converting at all. None of these three have been measured on the
iPad yet.

Night, HDR and videos have only been tried with a stand-in that answers as the
iPad's driver does, and videos not on 32-bit ARM. Reading cameras was also
tried on a 32-bit ARM kernel with its virtual camera.

On x86-64 the whole program ran, with a real compositor and
with libcamera's virtual cameras: photos, Night, videos, all lenses, touch and
keys. The gyroscope, the accelerometer and GeoClue were stand-ins. On aarch64
and ARMv7 it ran under emulation and took photos and Night photos, the same as
on x86-64 to the pixel. Videos were not tried there. The tests also pass on an
aarch64 machine, where the package is built.

Not tried for lack of the hardware: real sensors and their autofocus,
`--display dmabuf`, the encoder of the phone's video chip (V4L2), and sound from
a real microphone. With libcamera 0.8 it was started, but took no photo.

## Build by hand

Needs Blood 0.0.26, Clang, LLD, a C++ compiler and libcamera.

    BLOOD_CPU=generic blood build -o out/omacam --opt s --lto full --strip-blame
    bridge/build "$PWD/out/libomacam-camera.so"
    OMACAM_BRIDGE=$PWD/out/libomacam-camera.so out/omacam

Without a camera, `out/omacam --fake` makes some up, and needs no bridge.

Without `BLOOD_CPU=generic` the result needs a fairly recent processor: on
x86-64 one from about 2013 (x86-64-v3), on aarch64 a Raspberry Pi 5 or newer.
`--opt z` saves 150 KB more, and merges take a quarter longer.

Installed, the program looks for the bridge in `../lib/omacam` from where it is
itself, and in `/usr/lib/omacam`.

## Tests

    blood test

No display or camera needed. They include the original's tests, and compare
merged bursts with what the original makes of the same frames
(`tests/merge`).

To drive the program without touching it, `--script` takes the same steps as the
original's, such as `--script "wait 2; zoom 5; shutter; wait 3; quit"`.
`src/script.blood` lists them.

## Differences

- Cameras that are only a V4L2 device work, too.
- Where the desktop turns the screen, as on a tablet, the viewfinder and the
  controls take that into account. The original turns its controls once more.
- Wayland only, with a compositor that has `wp_viewporter`, as Hyprland, Sway,
  GNOME and KDE have. It draws no title bar.
- No support for screen readers, which the original gets from GTK.
- A long message wraps to two lines, where the original cuts it off. With the
  phone on its side it stays on the screen.
- JPEG files are written in strips, one per core, and have restart markers for
  it: some hundred bytes more for a photo of 12 MP.
- A Night or HDR photo that is still being merged when the window closes is
  saved first; the original loses it.
- Merges use all cores, at low priority; the original leaves one free.
- Rows near the lower edge of a merged photo get as many frames as the rest,
  also where the original leaves some out because of the picture's height.
- After a mistake in an option, `--help` is recommended without a guess at what
  was meant.

## Layout

    src/controller, capture, switcher  what the camera does next
    src/zoom, focus, exposure, lens,   zoom, metering and the lens table
        metering, lowlight, framing
    src/camera, bridge, video, fake    the camera thread; libcamera; V4L2; virtual cameras
    bridge                             libcamera's C++ behind functions for C
    src/merge*                         Night, HDR, and the zoom from quad pixels
    src/darkroom, photo, jpeg, exif    from frame to file
    src/record, convert, stabilize,    video and sound with GStreamer
        mp4
    src/phone, bus, orientation        gyroscope, accelerometer, GeoClue; D-Bus
    src/app, touch, prefs, pro         the interface's state, touch and settings
    src/look, canvas, raster, icons    what it looks like; drawing
    src/lettering, ligatures, shaping  text; HarfBuzz and FreeType, when needed
    src/wayland, wire, keyboard        the window, its pictures and its keys
    src/main, cli, run, remote         start, options, main loop, `--remote`
    src/theme, watch                   the Omarchy theme, followed live
    data                               desktop file, icon, lens tables
    pkgbuild                           the Arch packages

## License

GPL-3.0-or-later, like the original, whose design, texts, algorithms, lens
tables and tests it uses. `NOTICE` names what comes from elsewhere.
