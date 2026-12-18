<img src="installer/logo.png" width="96" align="right" alt="DVLC logo">

# DVLC: Dolby Vision in VLC on Windows

A VLC decoder plugin that plays HEVC Dolby Vision (profiles 5 and 8) from **MKV or MP4** through the
same Dolby Vision engine that Windows Media Player uses, so the picture is real Dolby Vision (dynamic
metadata applied, mapped for your display by Dolby's code) and not an HDR10 fallback. VLC keeps doing
everything else, which means lossless audio such as **TrueHD / Atmos can be bitstreamed** to a receiver,
something an MP4 remux for Media Player cannot give you.

Once installed there is nothing to switch on: open a file in VLC as usual. Dolby Vision files go through
the Dolby engine, everything else plays as before.

Works with **VLC 3.0.x** (stable, 64-bit) and with one **VLC 4 nightly** (see Requirements).

Status: tested on one PC with two titles. Treat it as a working proof of concept.

## Install

Run `DVLC-Setup-<version>.exe` (build it as described below, or take it from a release). It finds VLC,
asks for administrator rights because VLC lives in Program Files, copies one DLL into `plugins\codec`
and refreshes VLC's plugin cache. One installer covers both VLC 3.0.x and the VLC 4 nightly: it looks at
the VLC in the folder you choose and installs the matching build. Uninstall from Windows' "Installed
apps".

By hand: copy `out/vlc3/libdolbyvision_plugin.dll` (or `out/vlc4/...`) into `<VLC>\plugins\codec\` and
run `vlc-cache-gen.exe <VLC>\plugins` in an elevated prompt.

For TrueHD / DTS-HD bitstream, set it once in VLC: Tools > Preferences > Audio > "HDMI/SPDIF audio
passthrough": Enabled, and choose the receiver as the output device.

To switch the plugin off without uninstalling: Preferences > Show settings: All > Input / Codecs >
Video codecs > Dolby Vision, or start VLC with `--no-dolbyvision`.

## Why this exists

On Windows, Media Player shows Dolby Vision only for MP4 files. For MKV it plays the HDR10 base layer,
because its MKV source never tells the pipeline that the stream is Dolby Vision. Remuxing MKV to MP4
works for the picture but MP4 cannot carry TrueHD. VLC plays MKV and TrueHD but has no Dolby Vision
display path on Windows (VLC 4's libplacebo path applies the reshaping only and outputs HDR10).

## How it works

    VLC demuxer + HEVC packetizer
      -> dolbyvision decoder (this plugin)
           Microsoft HEVC decoder (Media Foundation transform, GPU, P010 textures)
           -> DolbyVisionPlugin.dll (Dolby's Media Foundation transform from "Dolby Vision Extensions")
           -> R10G10B10A2 texture: PQ, BT.2020, full range, already mapped for the connected display
      -> VLC Direct3D11 video output on an HDR10 swap chain, no tone mapping, no conversion

The plugin has the highest priority among VLC's HEVC decoders, so it sees every HEVC stream first. It
looks at the first picture: if it carries a Dolby Vision RPU the plugin keeps the stream, otherwise it
hands the stream back and VLC carries on with its normal decoder. The profile (5 or 8) is read from the
RPU itself, so it does not matter whether the container flags it.

In VLC 4 the frames stay on the GPU. VLC 3.0 has no 10-bit RGB GPU picture format, so there the plugin
runs the decoder and the engine on its own D3D11 device and copies each finished frame to VLC as a
packed 10-bit RGB picture (`RGBA10`), which VLC 3 shows unconverted on its HDR10 swap chain.

Dolby's engine is loaded from the Store package that is already installed on the PC. It does the
composing and display management, and it draws the Dolby Vision logo into the picture itself for the
first seconds, exactly as in Media Player. The plugin extracts the RPU (NAL type 62) from each access
unit and hands it to the engine with the matching frame.

There is deliberately **no HDR10 fallback**. If the engine cannot start, HDR is off, or the stream has
no RPU, the plugin reports an error and shows no picture.

There is deliberately **no HDR10 fallback** for Dolby Vision streams. If the engine cannot start or HDR
is off, the plugin reports an error and shows no picture.

## Requirements

- Windows 11 with HDR switched on for the display, and a display Windows lists as Dolby Vision capable.
- From the Microsoft Store: **Dolby Vision Extensions** and **HEVC Video Extensions**.
- A Direct3D 11 GPU with HEVC 10-bit hardware decoding.
- 64-bit **VLC 3.0.x** (built and tested with 3.0.24; the 3.0 plugin interface is stable across 3.0.x), or
- the **VLC 4.0 nightly** at commit `04f65f5853eb8ea8cd6985d37db5e83f1b969123`. VLC 4 plugins only load
  in the exact build they were made for, so for any other nightly rebuild against its source.

Nothing from Dolby or Microsoft is shipped here. No licence or signature check is bypassed; the engine
is used unmodified through its public Media Foundation interface. This project is not affiliated with
Dolby, Microsoft or VideoLAN.

## Will it work on my PC?

Nothing in the plugin is tied to one machine: the display, the Dolby package and the GPU are found at
run time. But it has only been run on one PC (Windows 11, NVIDIA RTX, one Dolby Vision monitor, Dolby
package 2.20503.802.0). What decides whether it works for you is the Requirements list, above all
whether Windows treats your display as Dolby Vision capable; that is the same condition under which
Media Player shows Dolby Vision for MP4. Untested: AMD and Intel GPUs, laptops with two GPUs, HDR
displays without Dolby Vision, other versions of the Dolby package, resolutions other than 3840x2160.

## Build

Tools: [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (ucrt, x86_64), Git Bash, the VLC source
for each VLC you target (any `3.0.x` tag for VLC 3; the exact commit of your nightly for VLC 4) and that
VLC's folder (for `libvlccore.dll`).

    export LLVM_MINGW=/c/tools/llvm-mingw
    export VLC3_SRC=/c/src/vlc-3.0 VLC3_DIR="/c/Program Files/VideoLAN/VLC"
    export VLC4_SRC=/c/src/vlc     VLC4_DIR=/c/apps/vlc-4.0.0-dev
    sh build.sh                    # out/vlc3, out/vlc4, out/dvproto.exe  ("install" also copies them)
    sh patches/build_wasapi.sh     # out/vlc4/libwasapi_plugin.dll (VLC 4 only, see below)

Set only the VLC3 pair or only the VLC4 pair to build one of them. The installer needs both, plus
[Inno Setup](https://jrsoftware.org/isinfo.php) 6 or 7:

    ISCC.exe installer\dvlc.iss     ->  installer\out\DVLC-Setup-<version>.exe

`out/dvproto.exe` is a standalone test of the pipeline without VLC:

    ffmpeg -i movie.mkv -map 0:v:0 -c copy -bsf:v hevc_mp4toannexb -t 20 clip.h265
    ffprobe -v error -select_streams v:0 -show_entries packet=pts_time -of csv=p=0 movie.mkv > pts.txt
    out/dvproto.exe clip.h265 pts.txt outdir 60        (DV_SKIP12=1 if the clip starts with RASL frames)

## Checking that it is active

The Dolby Vision logo appears in the top right of the picture for the first seconds, drawn by Dolby's
engine. In VLC's log (Tools > Messages, verbosity 2) look for `dolbyvision:` lines such as

    dolbyvision: Dolby Vision stream detected: Dolby engine only, no HDR10 fallback
    dolbyvision: first Dolby Vision frame delivered (RPU applied: yes)
    direct3d11 debug: using colorspace RGB Rec.2020 gamma:2084 range:FULL

and for a file without Dolby Vision

    dolbyvision: no Dolby Vision metadata in this HEVC stream, handing it back to the normal decoders

## TrueHD / DTS-HD bitstream in VLC 4

VLC 3.0 bitstreams TrueHD as it is. In the VLC 4 nightly used here, WASAPI exclusive mode did not work:
the stream is opened event-driven but written like a shared stream, so every write fails with
`AUDCLNT_E_BUFFER_SIZE_ERROR`, and an NVIDIA HDMI output rejected the 200 ms event-driven buffer with
`E_INVALIDARG`. `patches/wasapi-exclusive-timer.patch` opens exclusive streams timer-driven (as VLC 3
does) and wakes the writer every 20 ms. The installer offers it as an unticked option for VLC 4 and
keeps the original as `libwasapi_plugin.dll.orig`. `tools/audtest.cpp` probes which TrueHD formats and
buffer modes an endpoint accepts.

## Known limits

- Tested with one profile 8.1 UHD Blu-ray remux (MKV, TrueHD) and one profile 5 web file (MP4, and the
  same stream in MKV), both 3840x2160, on one PC. Profile 7 (dual layer) is untested.
- VLC 3.0: each frame is read back from the GPU (about 33 MB per 4K frame). It kept up at 24 fps on the
  test PC; a slow GPU or 60 fps material may drop frames. VLC 4 has no such copy.
- The display is picked automatically (the HDR one); there is no option to choose.
- Interactive seeking and pausing were only lightly tested.
- VLC 4 with E-AC-3 passthrough and the WASAPI patch: VLC did not exit by itself at the end of playback.
- A Dolby Vision file on a PC that cannot run the engine shows an error, not HDR10 (by design). Switch
  the plugin off to get VLC's normal HDR10 playback.

## How the engine is driven

`docs/host-contract.md` describes what `DolbyVisionPlugin.dll` expects from its host, worked out by
tracing Media Player's calls (scripts in `research/`, they need [Frida](https://frida.re)). The short
version of what was not obvious:

- the transform needs the monitor's device path in attribute `{39570660-4f1c-45d8-9b0d-0ef674853f3a}`;
- the input type must carry the Dolby profile string (`dvhe.08`, `dvhe.05`);
- each frame carries its RPU as a "forwarded decode unit" sample, **without emulation-prevention
  bytes and with a sample time**. Without the timestamp the output is silently black;
- the logo area comes back with non-opaque alpha, which a player that honours alpha shows as a black
  box, so the plugin writes alpha = 1 after each frame;
- the engine renders on the shared D3D11 immediate context, so the plugin gives it a private device
  context state and (VLC 4) holds the player's device lock while it works.

## Layout

    src/dvcore.h, dvcore.cpp     the pipeline (no VLC dependency)
    src/dvnal.h                  HEVC NAL / hvcC helpers shared by the two modules
    src/dolbyvision_vlc3.cpp     decoder module for VLC 3.0
    src/dolbyvision_vlc4.cpp     decoder module for VLC 4
    src/dvproto.cpp              standalone test program
    installer/                   Inno Setup script, logo generator (make_logo.ps1)
    patches/                     WASAPI exclusive-mode fix for the VLC 4 nightly
    tools/audtest.cpp            audio endpoint probe
    research/                    Frida scripts used to trace Media Player and the engine's log
    docs/host-contract.md        the engine's host contract in detail

The logo is a plain traffic cone drawn by `installer/make_logo.ps1`; it is not VideoLAN's cone artwork.

See `LICENSE.md`.
