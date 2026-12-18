# What DolbyVisionPlugin.dll expects from its host

Observed on Windows 11 with package `DolbyLaboratories.DolbyVisionAccess` 2.20503.802.0 by tracing
Media Player while it played a Dolby Vision MP4, then reproduced in `src/dvcore.cpp`. Other versions
may differ.

## What it is

The package registers a `windows.videoRendererEffect` with class `DolbyVisionPlugin.RendererEffect`
in `x64\DolbyVisionPlugin.dll`. The object is a normal `IMFTransform`: one input, one output,
Direct3D 11 aware. Declared profiles: `dvhe.05`, `dvhe.08`, `dvav.09`; inputs P010 and NV12.
It loads and runs in an ordinary desktop (unpackaged) process.

For an external Dolby Vision monitor its output is R10G10B10A2, PQ (ST 2084), BT.2020, full range,
already mapped for that monitor, and it is presented on a regular HDR10 swap chain.

## Loading

1. `GetPackagesByPackageFamily("DolbyLaboratories.DolbyVisionAccess_rz1tebttyb220")`, then
   `OpenPackageInfoByFullName` / `GetPackageInfo` for the install path and the VCLibs dependency path.
2. `AddDllDirectory` for those folders, `LoadLibraryEx` on `x64\DolbyVisionPlugin.dll`.
3. `DllGetActivationFactory("DolbyVisionPlugin.RendererEffect")`, `ActivateInstance`, query `IMFTransform`.

## Call order

1. `GetAttributes()->SetString({39570660-4f1c-45d8-9b0d-0ef674853f3a}, monitorDevicePath)`
   The path is the `monitorDevicePath` from `QueryDisplayConfig` / `DISPLAYCONFIG_TARGET_DEVICE_NAME`
   (`\\?\DISPLAY#...#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7}`). The engine reads the monitor's Dolby
   data on a worker thread after this.
2. `SetInputType`: P010, frame size and apertures, frame rate, transfer 15 (ST 2084), primaries 9
   (BT.2020), nominal range 2 (16-235), plus
   - `{8437d4b9-d448-4fcd-9b6b-839bf96c7798}` string: the profile, e.g. `dvhe.08`
   - `{d7be3fe0-2bc7-492d-b843-61a1919b70c3}` UINT32: fourcc `HEVC`
   - `{657c3e17-...}` GUID `107af0e0-ef1a-4d19-aba8-67a163073d13`
   - optional HDR10 static metadata (mastering primaries, luminance, MaxCLL, MaxFALL)
3. `ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER)`, then `MFT_MESSAGE_NOTIFY_BEGIN_STREAMING`.
4. `SetOutputType`: subtype D3DFMT_A2B10G10R10 (`0000001f-0000-0010-8000-00aa00389b71`), transfer 15,
   primaries 9, nominal range 1 (full), custom primaries of the display, max mastering luminance =
   display peak in nits. Before step 3 this fails with `MF_E_ATTRIBUTENOTFOUND`.
5. Per frame, `ProcessInput` with a sample that wraps a D3D11 P010 texture (non-array, shader
   resource bind) and carries attribute `MFSampleExtension_ForwardedDecodeUnits`
   `{424c754c-97c8-48d6-8777-fc41f7b60879}` = an `IMFCollection` holding one `IMFSample`:
   - buffer: the RPU NAL unit (type 62) with its 2-byte header `7c 01`, **emulation-prevention bytes
     removed**, no start code. With the escaped bytes left in, the engine logs "Invalid RPU Data".
   - attribute `{089e57c7-47d3-4a26-bf9c-4b64fafb5d1e}` UINT32 0
   - **a sample time** equal to the frame's presentation time. The engine queues RPUs by this time and
     pairs them with frames by timestamp. Without it, it logs `IMFSample->GetSampleTime() failed` and
     outputs black frames with no error code.
6. `ProcessOutput` with a caller-allocated R10G10B10A2 texture (render target + shader resource).

## Things Media Player does that turned out not to be needed

- It sets an object in attribute `{592a2a5a-e797-491a-9738-c0007be28c52}` and later gives the engine an
  app-service connection (`com.dolby.dvappservice`) used for status, logo position and a Dolby Vision
  IQ query. Without it the engine logs "App service connection empty" and still renders, logo included.

## Practical notes

- After a start or a seek, feed the decoder from a random-access picture and drop RASL leading
  pictures. Otherwise the Microsoft decoder's output timestamps drift and frames get the wrong RPU.
- The Microsoft HEVC decoder offers only NV12 until it has parsed the stream; P010 arrives with
  `MF_E_TRANSFORM_STREAM_CHANGE`.
- The logo is blended into the output for the first seconds and leaves non-opaque alpha behind.
- The engine has a detailed internal log that is normally switched off. `research/trace_log.js` turns
  it on in a running process (addresses are for the version above).
