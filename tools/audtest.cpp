// Probes which IEC 61937 Dolby TrueHD (MLP) wave formats an audio endpoint accepts in exclusive mode.
// Opens the device, calls IsFormatSupported and Initialize, never starts the stream (no sound is sent).
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <stdio.h>

DEFINE_GUID(SUB_MLP, 0x0000000a, 0x0cea, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
DEFINE_GUID(SUB_AC3, 0x00000092, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
DEFINE_GUID(SUB_EAC3, 0x0000000a, 0x0cea, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);

struct IEC { WAVEFORMATEXTENSIBLE ext; DWORD encRate, encCh, avgBytes; };

int wmain(int argc, wchar_t **argv)
{
    if (argc < 2) { printf("usage: audtest <endpoint id>\n"); return 1; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = nullptr;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&en);
    IMMDevice *dev = nullptr; HRESULT hr = en->GetDevice(argv[1], &dev);
    if (FAILED(hr)) { printf("GetDevice 0x%lx\n", hr); return 1; }
    struct { DWORD encRate, encCh; bool event; int ms; bool shortFmt; } v[] = {
        {768000, 8, true, 200, false}, {768000, 8, false, 200, false}, {192000, 8, true, 200, false}, {192000, 8, false, 200, false},
        {48000, 8, true, 200, false}, {48000, 8, false, 200, false}, {768000, 8, true, 100, false}, {192000, 8, true, 50, false},
        {192000, 8, false, 50, false}, {0, 0, true, 200, true}, {0, 0, false, 200, true}, {192000, 8, true, 0, false}, {192000, 8, false, 0, false},
    };
    for (auto &t : v) {
        IAudioClient *c = nullptr; hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void **)&c);
        if (FAILED(hr)) { printf("Activate 0x%lx\n", hr); return 1; }
        IEC f = {}; WAVEFORMATEX &w = f.ext.Format;
        w.wFormatTag = WAVE_FORMAT_EXTENSIBLE; w.nChannels = 8; w.nSamplesPerSec = 192000; w.wBitsPerSample = 16;
        w.nBlockAlign = 16; w.nAvgBytesPerSec = 192000 * 16;
        w.cbSize = t.shortFmt ? (WORD)(sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) : (WORD)(sizeof(IEC) - sizeof(WAVEFORMATEX));
        f.ext.Samples.wValidBitsPerSample = 16; f.ext.dwChannelMask = KSAUDIO_SPEAKER_7POINT1; f.ext.SubFormat = SUB_MLP;
        f.encRate = t.encRate; f.encCh = t.encCh; f.avgBytes = 0;
        HRESULT hs = c->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &w, nullptr);
        REFERENCE_TIME def = 0, min = 0; c->GetDevicePeriod(&def, &min);
        REFERENCE_TIME dur = t.ms ? (REFERENCE_TIME)t.ms * 10000 : def;
        HRESULT hi = c->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, t.event ? AUDCLNT_STREAMFLAGS_EVENTCALLBACK : 0, dur, t.event ? dur : 0, &w, nullptr);
        UINT32 frames = 0; if (SUCCEEDED(hi)) c->GetBufferSize(&frames);
        printf("encRate=%6lu encCh=%lu event=%d dur=%3dms short=%d  IsFormatSupported=0x%08lx  Initialize=0x%08lx  buffer=%u frames (period def %lld min %lld)\n",
               t.encRate, t.encCh, (int)t.event, t.ms, (int)t.shortFmt, hs, hi, frames, (long long)def, (long long)min);
        c->Release();
    }
    return 0;
}
