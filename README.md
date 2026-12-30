# iFap

[Build from source](#building)

HDR image viewer built on the [MANGO](https://github.com/t0rakka/mango) multimedia library and the [Iris](https://github.com/t0rakka/iris) Vulkan UI library. iFap decodes images on background worker threads, uploads them to the GPU, and displays them through a Vulkan HDR swapchain with scene-linear processing and colorspace-aware output (PQ HDR10, sRGB, and other surface formats supported by the display).

> **Open the archive. Browse inside. Never extract.**
>
> Point iFap at a `.7z`, `.zip`, `.rar`, `.iso`, or comic pack (`.cbz` / `.cbr` / `.cb7`) and flip through every image inside as if it were a normal folder. MANGO maps containers through a virtual filesystem — nested archives, paths inside archives, the works — with the same decode-and-upload pipeline used for loose files on disk. No temp directories, no unpack step, no waiting to start reading.

Large images are decoded progressively; navigation stays responsive while uploads continue in the background.

## Features

- **Container-native browsing** — ZIP/ZIPX, RAR, **7z** (new), ISO, HBS, and comic-book packs; open archives in place via MANGO's mapper layer, including nested containers
- Vulkan rendering with float16 processing target and HDR output transforms via MANGO
- Five resampling filters, a zoom navigator, grayscale alpha inspection and optional checkerboard compositing
- Folder indexing with prefetch in the navigation direction
- Broad image format support inherited from MANGO's decoders (see below)

See the [IrfanView feature comparison and open work](IRFANVIEW.md).

## Usage

```bash
./ifap [image-or-folder] [--info] [--validate]
```

iFap starts windowed. Images open in View. Folders and archives open in Grid.
Launch without a path to get a Grid drop target. Enter toggles the active image between
image-only display and the previous workspace, independently of fullscreen.

- **View** shows filters and file details. Mango supplies the format, pixel
  dimensions, encoding, color information and EXIF/ICC presence where available.
  The ICC badge marks an embedded profile even when no conversion is needed.
  View shows the profile name beside the badge and transform details under Color.
  **Usage graph** toggles a 30-second history of peak thread-pool worker
  usage (green), process CPU (blue) and GPU (orange). The same HUD shows
  one cell per pool worker, black when idle and brighter green as that
  worker's busy fraction rises, plus the current frame time. While the
  graph is on, the viewer redraws every frame so the frame time is the
  unrestricted rate. It stays visible in image-only mode. Sampling starts
  fresh when enabled and stops when disabled. Use `--debug` to start with
  the graph enabled.
  Tagging and trash shortcuts are disabled here and in image-only display.
- **Grid** lets you select a tile with the arrow keys or the pointer.
  The keyboard selection stays active until you move the pointer over
  a tile, click a tile or scroll the grid.
  Use the − and + buttons, Ctrl + wheel, or 1 / 2 / 3 for Small, Medium
  (default) and Large. Grid remembers the size for the session and draws
  the same cached thumbnails at each size.
  Press Space to toggle its tag. Click the tile or press V to open it in View.
- **List** previews the file selected by keyboard or by clicking a filename.
  Sort by **Name**, **Size** or **Type** (extension). Click the active button
  again to reverse the order. The selected file stays visible and tags follow
  their files. Sorting applies only to List.
  The filename and file size appear below the preview. Click it to open the image in View. Hold an arrow key or Page Up/Down to repeat.
  When scrolling would hide the selection, the nearest visible row becomes
  active. Space toggles the active tag and advances one row, stopping at the end.

Animated GIF, APNG (`.png` or `.apng`) and WebP files play automatically in
**View**, image-only display and the selected **List** preview. Playback loops
continuously, including for files with a finite repeat count. Grid and
prefetch use static previews. Changing the selection stops playback.

APNG playback requires a MANGO build with the `.apng` decoder registration,
frame delays and disposal support. A worker decodes ahead into an RGBA8 canvas. Two Vulkan textures alternate
at the file's frame delays, with a 10 ms fallback for missing or zero delays.
If a frame is late, the previous frame stays visible. The cached still image
remains available if the animation exceeds the texture limit or memory budget.

In **Grid** and **List**, folders and archives appear before images. Click a
folder or archive, or select it with the arrow keys and press Enter. Click
**↑ Up**, open `..`, or press **Backspace** to go up one level. Returning highlights the folder you
just left and restores the scroll row when possible. On the welcome screen,
press **O** to browse the working directory.

In List, selecting a folder or archive shows the image count and combined
file size under its icon. Totals follow Recursive and Hidden. Archive entries
use their uncompressed file sizes.

**Recursive** starts on and keeps your choice throughout the session, including
when you enter a folder, go up or drop another folder. Its green light means
images from descendants are included. Direct subfolders and archives remain
visible either way.

**Hidden** starts off. Turn it on to include files, folders and archives whose
names begin with a dot, including entries inside archives. With Hidden off,
recursive scans skip entire dot-prefixed folders and archives. Opening a
dot-prefixed image directly turns Hidden on. Both toggles keep their state
while browsing. Changing folders or either toggle clears tags.

All three modes honor EXIF orientation, including mirrored photos. Pixel
dimensions follow the displayed orientation. Original files stay unchanged.
In View, use **↺ Q** or **↻ W** to turn the displayed image by 90° after
EXIF orientation. **↔ X** mirrors left to right and **↕ Y** mirrors top to
bottom, relative to the displayed image. These keys also work in image-only
mode. Fit and 1:1 keep the transforms. Changing images resets them. Grid
and List keep the EXIF orientation.

View, List and Grid share decoded textures. Their soft budget is 37.5% of
the largest Vulkan device-local heap, between 512 MiB and 12 GiB. If the
heap size is unknown, the fallback is 3 GiB. This measures capacity, including
shared memory on unified systems. Run with `--info` to see the budget.

Each FP16 thumbnail page holds 1,024 tiles of 128 × 128 pixels (128 MiB).
Pages are allocated as needed, up to two pages on smaller GPUs or four
when the device-local heap is at least 16 GiB. This memory is separate
from the full-image budget. Visible tiles stay resident. Replacement favors
nearby, recent and expensive images using their original pixel counts.

Grid fills visible gaps first and can prefetch one row above and below when
there is space. Under pressure it keeps nearby full images for opening in
View. View and image-only mode can display a cached thumbnail while the
full image loads. List only previews the selected file. Sharpening and
the histogram wait for the full image.

After 500 ms of inactivity in View or List, iFap fills empty atlas slots
with nearby thumbnails once foreground decoding and prefetch finish.
It runs up to four idle jobs on systems with 12 or more logical CPUs,
two on systems with 8–11, and one otherwise. Each job disables internal
decoder multithreading. Navigation requests cancellation. Grid
uses the shared Vulkan decoder for any remaining gaps. Run with `--info`
to see completed background thumbnails marked `[idle]` in the log.

Tags follow images across modes and clear when opening a different set or
quitting. The lavender outline marks the active item. Only tagged files count
toward Ctrl+Delete. This shortcut sends tagged local files to the system
trash. It skips archive members and symbolic links. Unsuccessful items stay
tagged. Linux uses `/usr/bin/gio trash` and leaves files alone if unavailable.
On Mac keyboards both Ctrl+Delete and Ctrl+Fn+Delete work. Delete alone still goes up one folder.

| Key | Action |
|-----|--------|
| `V` / `G` / `L` | View / Grid / List |
| View or image only: `Q` / `W` | Rotate 90° counterclockwise / clockwise |
| View or image only: `X` / `Y` | Flip horizontally / vertically |
| Welcome: `O` | Browse the working directory |
| Grid or List: Backspace (Mac Delete), ↑ Up, or `..` | Go up one level |
| Click a folder or archive, or press Enter on it | Open it in the current mode |
| Tab | Return to the previous mode, marked with `→\|`. In image-only mode, restore the hidden UI. |
| `D` | Toggle the usage graph in View, including image-only mode |
| Space | List toggles and advances. Grid toggles the selected tile. |
| Ctrl + Delete | Move tagged local files to trash in Grid or List |
| Enter on an image | Toggle between the current workspace and image only |
| Grid: keypad − / + or Ctrl + wheel | Decrease / increase thumbnail size |
| Click an image tile or list preview | Open in View |
| Click an image row | Select and preview the file |
| Grid: ← / → | Cycle within the current row |
| Grid: ↑ / ↓ | Move in the same column, stopping at its ends |
| List: arrows | Previous / next entry |
| Grid or List: Home, End, Page Up/Down | First entry, last entry, previous page, next page |
| Wheel in Grid or List | Smooth scrolling in Grid, row scrolling in List |
| Drag the scrollbar | Scroll Grid, List, or the View sidebar |
| `←` | Previous image in View |
| `→` | Next image |
| Left drag in View | Pan |
| Right drag / wheel | Zoom around the press point / zoom around the pointer |
| `0` / `Z` | Fit / 1:1 (one decoded texture pixel per physical display pixel) |
| Click / drag in the navigator | Recenter / pan while zoomed in |
| `1` / `2` / `3` | Nearest / bilinear / bicubic filter |
| `4` / `5` | Catmull-Rom / Lanczos 3 |
| `A` | Show alpha as grayscale or return to color |
| `B` | Toggle checkerboard blending. The indicator lights green when enabled. Off shows raw RGB and preserves the alpha mode. |
| Click the mode beside Blend | While blending, cycle Auto, Straight and Premultiplied. Auto follows each file’s alpha information. |
| `F` / `F11` / double-click the image in View | Toggle fullscreen |
| `Esc` | Quit |

`--info` enables decode timing and other informational console output. `--validate` enables the Vulkan validation layer.

### Display output

iFap prefers HDR. On macOS and Windows it follows the window between HDR and
SDR displays when Mango can identify the active output. Use `--sdr` to keep
SDR presentation on every display. Use `--info` to log swapchain format changes.

On macOS, iFap prefers extended linear sRGB and uses the screen’s current EDR
headroom. HDR capability comes from the screen’s potential headroom, so a
temporary reduction to 1× does not disable HDR. On platforms without display
information, Mango uses the Vulkan surface formats.

The photographic tone mapper leaves values below 75% of the output limit
unchanged and smoothly compresses brighter highlights with the same gain for
all three channels. The limit is reference white on SDR and the current
headroom on supported HDR displays. With unknown HDR headroom the display
handles highlights. Ordinary SDR images at default exposure bypass the curve
in View. The histogram and clipping overlay measure values before this step.

### Exposure and image inspection

View keeps the file details in the left sidebar. Scroll over it to reveal
additional rows in short windows. Drag the divider above the histogram up or
down to resize the bottom panel. Double-click it to restore the default height.
Exposure, Sharpen and Clipping sit to the left of the histogram or above it
in narrow windows. Drag the sliders or use
the wheel over a slider for fine steps. Click a value to reset it.
Sharpen and Clipping persist across images. Exposure resets on image changes.
They leave files, thumbnails, List previews and the alpha mask unchanged.

- **Auto EV** meters the whole image once, targeting 18% gray at the median.
  The green indicator lights automatically for HDR images with a median above
  twice reference white. Click to toggle on any image. Switching off resets
  to 0 EV. Moving the slider takes manual control. The setting also applies in image-only view.
  **Exposure** applies −16 to +16 EV in linear light before display mapping.
  Each stop doubles or halves the signal.
- **Sharpen** adds local contrast after resampling. Start at 0% for the original filter.
- **Clipping** toggles diagonal stripes. Red marks any channel above the chosen
  threshold and blue marks negative channels. The threshold is relative to
  reference white. The default +3 EV represents 8× white. This is a manual
  inspection target independent of the physical display peak.
- **Histogram** samples the visible image on a grid of up to 1024 × 1024 screen
  pixels. It follows pan, zoom, filtering, sharpening, exposure and display
  highlight compression. It excludes the checkerboard, clipping stripes and UI.
  The graph uses RGB before conversion to the monitor gamut. Small details can
  be missed when sampling a large view.
  The horizontal axis stays fixed as exposure changes. SDR images use 256
  sRGB levels, splitting fractional values between neighboring bins. Values
  above reference white collect at 255 even on an HDR display.
  HDR images use 1024 bins from −12 to +8 EV. Yellow marks reference white and red marks
  the clipping threshold after highlight compression. Alpha uses linear 0–1.
  Click the scale button to cycle **Auto**, **Linear** and **Log**. A green light
  marks the active scale in Auto. Auto keeps linear heights for SDR and alpha
  and logarithmic heights for HDR as exposure changes. In Auto SDR, the graph
  scales to the tallest interior bin, bounded between one and five times the
  mean bin count. Taller spikes reach the ceiling without hiding midtones.
  Manual scales include the full peak. Positive SDR exposure smooths the
  plotted curve as code spacing expands, keeping black and white separate
  and the measured counts intact. All channels share a scale.

### Archives and containers

The indexer, full-image decoder and idle thumbnail workers share one MANGO
`filesystem::Path` per container. Each image opens relative to its innermost
container. Stored entries can be read directly from the mapping. Compressed
entries use the buffer MANGO returns, without another copy in iFap.

Grid and List open each child relative to the current MANGO `Path`.
Opening `..` restores the previous `Path` and toggling Recursive reuses the current
one. This keeps enclosing archives mapped while you navigate. Local folder
listings are read again on return so trashed images stay gone.

A nested archive keeps its parent mapping alive. If the nested archive itself
is compressed, its unpacked bytes can remain resident while browsing that
collection. Archive members can be tagged, but only loose files can be moved
to Trash.

```bash
./ifap ~/downloads/chapter.zip
./ifap ~/manga/series/vol01.rar
./ifap ~/scans/archive.7z
./ifap ~/disc/photos.iso
```

Works the same for a path *inside* an archive (MANGO resolves the mapper chain transparently):

```bash
./ifap ~/manga/series/vol01.cbz/pages/0042.png
```

Supported container types (via MANGO):

| Extension | Type |
|-----------|------|
| `.zip`, `.zipx`, `.cbz`, `.apk` | ZIP archive (CBZ = comic/manga zip) |
| `.rar`, `.cbr` | RAR archive (CBR = comic/manga rar) |
| `.7z`, `.cb7` | 7-Zip archive (CB7 = comic/manga 7z; LZMA/LZMA2, PPMd, BZIP2, …) |
| `.iso` | ISO disc image |
| `.hbs` | HBS archive |

Nested archives are supported — an archive inside an archive is just another path segment. Prev/next walks every decodable image the indexer finds, whether the files live on disk or several layers deep inside a `.7z` full of `.cbz` chapters.

7z/CB7 support is built when MANGO is compiled with LZMA enabled (default in most installs).

## Supported formats

Formats are provided by MANGO. The lists below are derived from `mango/source/mango/image/image_*.cpp` decoder registration. Availability of optional codecs (camera RAW, HEIF, AVIF, JXL, etc.) depends on how MANGO was built.

### HDR-capable and high dynamic range workflows

These are the formats most relevant to iFap's HDR display path:

| Extension | Format |
|-----------|--------|
| `.jpg`, `.jpeg`, `.jfif`, `.jpe`, `.jps`, `.mpo` | JPEG (including **Ultra HDR** / gain-map JPEG when present) |
| `.png`, `.apng` | PNG (including **16-bit** and wide-gamut/HDR PNG), APNG |
| `.avif` | AVIF |
| `.jxl` | JPEG XL |
| `.heic`, `.heif` | HEIF / HEIC |
| `.hdr` | Radiance RGBE |
| `.exr` | OpenEXR |
| `.tif`, `.tiff` | TIFF |
| `.pfm` | Portable Float Map |
| `.dng`, `.cr2`, `.cr3`, `.nef`, `.arw`, `.raf`, … | Camera RAW (via LibRaw, when enabled in MANGO) |
| `.dds` | DirectDraw Surface (including float/HDR pixel formats) |
| `.webp` | WebP |
| `.jp2`, `.j2k`, `.j2c`, `.jpc`, `.jph`, `.jhc` | JPEG 2000 |
| `.psd`, `.psb` | Adobe Photoshop (16-bit/float channels) |

### Common raster and exchange formats

`.bmp`, `.gif`, `.ico`, `.cur`, `.tga`, `.pcx`, `.pnm`, `.pbm`, `.pgm`, `.ppm`, `.pam`, `.qoi`, `.toi`, `.sgi`, `.rgb`, `.rgba`, `.bw`, `.wp2`, `.jxr`, `.wdp`, `.pict`, `.pct`, `.pic`, `.soft`, `.zpng`, `.fbmp`

### GPU texture / compressed containers

`.dds`, `.ktx`, `.ktx2`, `.pvr`, `.astc`, `.pkm`

### Amiga, Atari ST, and related

`.iff`, `.lbm`, `.ilbm`, `.anim`, `.ham`, `.ham6`, `.ham8`, `.ehb`, `.rgbn`, `.rgb8`, `.cimg`, `.pi1`–`.pi3`, `.pc1`–`.pc3`, `.neo`, `.spu`, `.spc`, `.sps`, `.ca1`–`.ca3`, `.tny`, `.tn1`–`.tn3`, `.img`, `.ximg`, `.pix`, `.mag`, `.shr`, `.3200`, `.scr`

### MSX

`.sc2`, `.sc4`, `.sc5`, `.sr5`, `.sc6`, `.sc7`, `.sc8`, `.sca`, `.scc`, `.g9b`, `.mif`, `.mig`

### Commodore 64

`.mpic`, `.afl`, `.afli`, `.ami`, `.art`, `.ocp`, `.a64`, `.blp`, `.bpi`, `.pi`, `.cdu`, `.dol`, `.dd`, `.ddl`, `.drl`, `.dlp`, `.drz`, `.dp64`, `.drp`, `.dp`, `.eci`, `.fpt`, `.fcp`, `.fd2`, `.fpr`, `.fun`, `.fp2`, `.gun`, `.ifl`, `.hcb`, `.hfc`, `.him`, `.koa`, `.kla`, `.pmg`, `.pp`, `.ppp`, `.rpm`, `.sar`, `.unp`, `.shfli`, `.shx`, `.shfxl`, `.mci`, `.mcp`, `.ufup`, `.ufli`, `.uifli`, `.vid`, `.flf`, `.vic`

### Atari 8-bit

`.gr8`, `.gr9`, `.mic`, `.hip`, `.pi9`, `.tip`, `.rip`, `.ice`

The bundled IBM Plex Sans Regular font is distributed with
[its license](data/fonts/OFL.txt). iFap loads fonts, icons and GLSL shaders from
`../data/` relative to the binary (`data/fonts/`, `data/icons/`, `data/shaders/`).
If `ifap.hbs` sits next to the executable, that Mango container is the asset
source instead. Restart iFap to recompile edited shaders.

## Building

Use a C++20 compiler, CMake 3.21 or newer, Git and Ninja. The standalone
presets download verified snapshots of Mango and Iris into the build directory
and compile them with the app. No separate checkout or installation of either
library is needed. The first configure requires internet access.

### macOS

Install Xcode Command Line Tools and Homebrew. Install the [Vulkan SDK for macOS](https://vulkan.lunarg.com/sdk/home#mac)
with the Vulkan loader and MoltenVK available to the system. Then run

```sh
brew install cmake ninja pkg-config glslang fmt zlib libdeflate zstd little-cms2 \
  jpeg-xl openjpeg webp libavif libheif libraw lz4 bzip2 freetype harfbuzz
```

### Linux (Debian or Ubuntu)

Install a Vulkan driver for your GPU. These packages enable the X11 backend
and common codecs. Mango detects additional optional codecs and window
backends at configure time.

```sh
sudo apt-get update
sudo apt-get install git cmake ninja-build pkg-config g++ libfmt-dev zlib1g-dev \
  libdeflate-dev libzstd-dev liblcms2-dev liblz4-dev libbz2-dev libvulkan-dev \
  glslang-dev glslang-tools libfreetype-dev libharfbuzz-dev libx11-dev \
  libxext-dev libxrandr-dev libjxl-dev libopenjp2-7-dev libwebp-dev \
  libavif-dev libheif-dev libraw-dev libglib2.0-bin
```

### Compile and run on macOS or Linux

```sh
git clone https://github.com/t0rakka/ifap.git
cd ifap
cmake --preset standalone
cmake --build --preset standalone
./build-standalone/ifap
```

### Windows

Use a Visual Studio 2022 Developer PowerShell with Desktop development with
C++, Git, CMake and Ninja on PATH. Install a Vulkan-capable graphics driver.
If you already have a current bootstrapped vcpkg, set `VCPKG_ROOT` to its
directory and skip the first three commands.

```powershell
git clone https://github.com/microsoft/vcpkg.git
$env:VCPKG_ROOT = (Resolve-Path .\vcpkg).Path
& "$env:VCPKG_ROOT\bootstrap-vcpkg.bat" -disableMetrics

git clone https://github.com/t0rakka/ifap.git
cd ifap
cmake --preset standalone-vcpkg
cmake --build --preset standalone-vcpkg
.\build-standalone-vcpkg\ifap.exe
```

CMake points vcpkg at the pinned Mango `vcpkg.json` before loading the
toolchain. It installs the `base`, `image` and `vulkan` features under
`build-standalone-vcpkg/vcpkg_installed`. The first build can take a while.
If vcpkg reports a missing baseline or port version, update your full vcpkg
checkout with `git pull --ff-only` in its directory and rerun its bootstrap script.

### Development with installed libraries

If Mango (with Vulkan and window support) and Iris are already installed,
use `cmake --preset default` followed by `cmake --build --preset default`.
For installed packages with the vcpkg toolchain use `vcpkg` in both commands.
These presets share `build/`. Use a clean build directory when switching toolchains.

### Updating the pins

Each app owns its [dependency pins](cmake/standalone.cmake). To update a
library, change its full Git commit and the SHA-256 of the corresponding
`https://codeload.github.com/t0rakka/<library>/tar.gz/<commit>` archive
together. Reconfigure and rebuild. The installed-package presets ignore the pins.

### Windows packaging

Run `cmake --build --preset standalone-vcpkg --target zip` to create
`build-standalone-vcpkg/ifap.zip`. This builds `mango-compress` on demand.
Installed builds require `mango-compress` on PATH.

### Linux runtime note

When distributing a binary with shared libraries next to it:

```bash
patchelf --set-rpath '$ORIGIN' ifap
```

## License

Copyright 2013–2025 Twilight 3D Finland Oy. See source file headers for license terms.
