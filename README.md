# Frame Extractor

**Adaptive video frame extraction for Structure from Motion, Gaussian Splatting,
photogrammetry, and related 3D reconstruction workflows.**

> **This is a maintained fork of
> [morishuz/adaptive-frame-extractor](https://github.com/morishuz/adaptive-frame-extractor).**
> The original has had no commits since 30 October 2026, and its open issues and
> pull requests have not had a response. This fork carries those fixes and
> features, and I intend to keep it maintained for now. The fixes and features
> are also offered back to the original as pull requests; if the original
> becomes active again, it remains the project's home.
>
> What the fork adds: 8-bit and 16-bit TIFF output, 16-bit PNG output,
> hardware decoding on Windows and Linux, GPU downscaling of analysis frames,
> sidebar scaling, updated dependencies, input hardening, and a fix for a
> memory overrun at some video widths
> ([morishuz/adaptive-frame-extractor#10](https://github.com/morishuz/adaptive-frame-extractor/issues/10)).
> Builds are on this fork's [Releases page](https://github.com/anphonic/adaptive-frame-extractor/releases).

Frame Extractor turns video into image sequences for reconstruction pipelines
such as COLMAP and Gaussian Splatting.

Unlike conventional fixed-interval extraction, it can select keyframes
dynamically based on camera motion. This reduces redundant images when the
camera is stationary or moving slowly, while extracting frames more frequently
during fast movement or rotation.

The result is a smaller, more useful image set with better overlap between
neighboring views.

![Frame Extractor desktop application showing adaptive extraction and selected keyframes](images/screenshot.png)

## Why adaptive extraction?

A typical video-to-SfM workflow extracts every *N*th frame:

```text
Video → every 10th frame → images → SfM / Gaussian Splatting
```

The problem is that camera motion is rarely constant.

When the camera stops or moves slowly, fixed sampling creates many nearly
identical images. When it moves or rotates quickly, the same interval may leave
too much change between frames, making feature matching and pose recovery
harder.

Frame Extractor adapts the spacing automatically:

```text
Slow motion:   ●             ●             ●
Fast motion:   ●   ●   ●   ●   ●   ●   ●   ●
```

## Features

- **Motion-adaptive keyframe extraction** with Low, Medium, and High presets
- **Fixed-interval extraction** when exact sampling is preferred
- **Multiple timeline regions** to extract only useful sections of a video
- **Manual frame extraction** from the preview
- **JPEG, lossless PNG, or lossless TIFF** output at source resolution
- Optional **16-bit PNG and TIFF**, keeping the precision of 10-bit and higher video
- Optional **DJI drone metadata**: per-frame GPS position, altitude, time, and camera settings copied from the video's telemetry or its SRT file into each image's EXIF data
- Frame-accurate navigation and live preview
- Optional separate output folders for each selected region
- CSV manifest, extraction settings, and summary saved alongside the images
- Desktop GUI and command-line interface
- All processing runs locally

Frame Extractor is written in **C++20** and is designed to be fast and easy to
use without requiring Python or command-line setup.

## Download

**This fork:** pre-release builds for Windows x64, Linux x64 (DEB and tar.gz) and
macOS Apple Silicon are on the [Releases page](https://github.com/anphonic/adaptive-frame-extractor/releases).
The macOS build is ad-hoc signed, not notarized, and Windows builds are unsigned.

**The original project's builds** do not include this fork's changes:

**macOS — Apple Silicon, macOS 14 or newer:**

```sh
brew install --cask morishuz/tap/frame-extractor
```

Or download the [signed and notarized DMG (v0.2.0-rc.4)](https://github.com/morishuz/adaptive-frame-extractor/releases/download/v0.2.0-rc.4/Frame-Extractor-0.2.0-macOS-arm64.dmg)
and drag **Frame Extractor.app** into **Applications**.

**Windows and Linux — v0.2.0-rc.3:**

- **Windows x64** — [ZIP](https://github.com/morishuz/adaptive-frame-extractor/releases/download/v0.2.0-rc.3/frame-extractor-0.2.0-win64.zip)
- **Linux x64** — [DEB](https://github.com/morishuz/adaptive-frame-extractor/releases/download/v0.2.0-rc.3/frame-extractor_0.2.0_amd64.deb) · [tar.gz](https://github.com/morishuz/adaptive-frame-extractor/releases/download/v0.2.0-rc.3/frame-extractor-0.2.0-Linux-x86_64.tar.gz)

[Installation instructions](docs/installation.md) · [All releases](https://github.com/morishuz/adaptive-frame-extractor/releases)

## Using Frame Extractor

1. Drag a video into the application.
2. Choose an output directory.
3. Select an adaptive preset or fixed interval.
4. Optionally mark one or more regions on the timeline.
5. Choose JPEG, PNG, or TIFF, and optionally 16-bit for PNG or TIFF. Tick
   **Embed drone GPS metadata** to copy DJI telemetry into the images (see
   [Drone metadata](#drone-metadata)).
6. Click **Start extraction**.

For adaptive extraction, **Low**, **Medium**, and **High** control how densely
keyframes are selected.

You can also navigate frame-by-frame and use **Extract** to save individual
frames manually.

Manual captures are saved under `manual_frames/<video-name>-<source-id>/`.
Filenames use the original presentation timestamp (`frame_pts_<timestamp>`) to
distinguish variable-frame-rate frames; videos without timestamps use frame
numbers. 16-bit captures add `_16bit` to the name. Repeating a capture reuses
its existing file. Older captures with
frame-number filenames remain in place and may be saved again under the new name.

## Output

Each run creates a timestamped directory containing the extracted images and
metadata:

```text
20260827_120000/
  config.yaml
  keyframes.csv
  summary.txt
  keyframes/
    keyframe_0000_000000.jpg
    keyframe_0001_000037.jpg
    ...
```

## Drone metadata

DJI drones record timed telemetry for every video frame, in a `djmd` metadata
track inside the video and/or in an `.SRT` subtitle file saved next to it
(turn on **Video Subtitles** in the DJI app to get one). With **Embed drone
GPS metadata** (GUI) or `--embed-metadata` (CLI), each saved image gets the
telemetry sample closest to its frame, under the same names a DJI photo
uses, so GIS and photogrammetry tools can read it like a photo from the
drone. Only values the telemetry actually holds are written:

| Written as | Value | From |
| --- | --- | --- |
| GPS Latitude, Longitude, Altitude, Status, Map Datum | Position and height above or below sea level | Track or SRT |
| Date/Time Original, Create Date, Modify Date, Sub Sec Time Original | Capture time | Track (GPS time, UTC, also written as GPS date and time) or SRT (the drone's local clock, without a time zone) |
| Make, Camera Model Name, Serial Number | Camera | Track (the SRT has the make only) |
| Exposure Time, Shutter Speed Value, F Number, Aperture Value, ISO, Exposure Compensation, Focal Length In 35mm Format | Camera settings | SRT |
| XMP `drone-dji` Absolute Altitude, Relative Altitude, White Balance CCT | Heights above sea level and above the take-off point, colour temperature | Altitudes from track or SRT, the rest from SRT |

The **Source** setting (GUI), `--metadata-source` (CLI), or
`output.drone_metadata_source` (config file) chooses where telemetry comes
from:

| Source | Reads |
| --- | --- |
| `auto` (default) | Both the video's metadata track and the SRT file with the same name in the same folder (`DJI_0001.MP4` → `DJI_0001.SRT`), combined: each track sample gets the values it lacks from the nearest SRT cue. Either one alone is used when the other is missing. |
| `video` | Only the video's metadata track |
| `srt` | Only the SRT file |

To use an SRT file with a different name or location, click **Choose SRT...**
(GUI) or pass `--metadata-srt FILE` (CLI).

It works with JPEG, PNG (`eXIf` and `iTXt` chunks), and TIFF output, at 8 or
16 bits, and for manual **Extract** captures (which then add `_gps` to the
file name). Videos without telemetry are processed normally, with a warning,
and no metadata is written. The track layouts follow those documented by
[ExifTool](https://exiftool.org/); models that ExifTool does not yet
describe are not recognised.

## Command-line interface

A CLI is included for scripted workflows:

```sh
./build/release/frame-extractor input.mp4 --output-dir output
```

Add `--embed-metadata` (or `output.embed_drone_metadata: true` in a config
file) to embed drone metadata, or `--metadata-srt DJI_0001.SRT` to take it
from a specific SRT file; see [Drone metadata](#drone-metadata).

Run the following for all available options:

```sh
./build/release/frame-extractor --help
```

## Building from source

Frame Extractor uses C++20, CMake, FFmpeg, OpenCV, SDL3, Dear ImGui, yaml-cpp,
and Catch2.

See the [development guide](docs/development.md) for complete build instructions
for macOS, Windows, and Ubuntu Linux. Maintainer packaging and release details
are in the [release guide](docs/releasing.md).

## Current limitations

- Blur/sharpness-aware automatic selection is not yet implemented.
- macOS packages currently target Apple Silicon.
- Windows and Linux have received less hands-on testing than macOS.

## License

Frame Extractor is released under the [MIT License](LICENSE). Distributed
packages also contain third-party software covered by the
[third-party notices](THIRD_PARTY_NOTICES.md).

Bug reports and contributions are welcome. See
[CONTRIBUTING.md](CONTRIBUTING.md). Please report suspected security
vulnerabilities privately as described in [SECURITY.md](SECURITY.md).
