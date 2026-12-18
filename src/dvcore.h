// Dolby Vision pipeline core: Microsoft HEVC decoder MFT -> Dolby's own renderer-effect MFT
// (DolbyVisionPlugin.dll from the "Dolby Vision Extensions" Store package), all on one D3D11 device.
// Output is what Windows Media Player presents for Dolby Vision: R10G10B10A2, PQ, BT.2020, full range,
// already display-mapped by Dolby's engine for the chosen monitor. There is no HDR10 fallback path:
// if the Dolby engine or the RPU is missing, the pipeline reports an error instead of passing video through.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wrl/client.h>
#include <cstdarg>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace dv {

using Microsoft::WRL::ComPtr;

enum { LOG_ERR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DBG = 3 };
typedef void (*LogFn)(void *opaque, int level, const char *msg);

struct Frame {
    ComPtr<ID3D11Texture2D> tex; // R10G10B10A2_UNORM, single slice
    LONGLONG pts = 0;            // 100 ns units
    LONGLONG dur = 0;
    unsigned width = 0, height = 0;   // texture size
    unsigned visWidth = 0, visHeight = 0;
    bool hadRpu = false;
};

struct DisplayInfo {
    std::wstring devicePath;   // \\?\DISPLAY#...#{e6f07b5f-...}
    std::wstring gdiName;      // \\.\DISPLAY1
    bool hdrOn = false;
    float maxLum = 0, minLum = 0;
    float prim[8] = {0};       // Rx Ry Gx Gy Bx By Wx Wy
    bool havePrim = false;
};

struct StreamHints {
    unsigned width = 0, height = 0;   // coded size if known
    unsigned fpsNum = 24000, fpsDen = 1001;
    // HDR10 base-layer static metadata, if the container had it (0 = unknown)
    float masterPrim[8] = {0};
    bool haveMaster = false;
    unsigned maxMasterLum = 0, minMasterLum = 0, maxCll = 0, maxFall = 0;
    std::string profile = "dvhe.08";
};

class Pipeline {
public:
    Pipeline();
    ~Pipeline();
    void SetLog(LogFn fn, void *opaque) { m_log = fn; m_logOpaque = opaque; }

    // dev must have D3D11_CREATE_DEVICE_VIDEO_SUPPORT. monitor may be NULL (primary).
    bool Init(ID3D11Device *dev, HMONITOR monitor, const StreamHints &hints);
    // One access unit, Annex B. pts/dur in 100 ns.
    bool Push(const uint8_t *au, size_t len, LONGLONG pts, LONGLONG dur);
    bool Pull(Frame &out);          // false when no frame is ready
    bool Drain();                   // end of stream: flush decoder, frames become available via Pull
    void Flush();                   // seek
    bool Failed() const { return m_failed; }
    const DisplayInfo &Display() const { return m_display; }
    uint64_t FramesOut() const { return m_framesOut; }
    uint64_t FramesWithoutRpu() const { return m_noRpu; }

    static bool QueryDisplay(HMONITOR monitor, DisplayInfo &info);
    static std::vector<uint8_t> ExtractRpu(const uint8_t *au, size_t len); // NAL 62 incl. 2-byte header, emulation bytes removed
    // vdr_rpu_profile from an RPU returned by ExtractRpu: 0 = single-layer IPT (Dolby Vision profile 5),
    // 1 = profiles 7/8. Returns -1 when the buffer is not an RPU.
    static int RpuProfile(const std::vector<uint8_t> &rpu);
    static int FirstVclType(const uint8_t *au, size_t len);                // HEVC nal_unit_type of the first slice, -1 if none
    uint64_t Dropped() const { return m_dropped; }

private:
    void Log(int level, const char *fmt, ...);
    bool LoadDolby();
    bool CreateDecoder();
    bool SetDecoderOutputType();
    bool ConfigureDolby(unsigned w, unsigned h, unsigned visW, unsigned visH);
    bool DrainDecoder();
    bool HandleDecoded(IMFSample *sample);
    ComPtr<ID3D11Texture2D> AcquireOutTexture(unsigned w, unsigned h);
    void Fail(const char *why, HRESULT hr);

    struct StateGuard {
        StateGuard(Pipeline *p, ID3DDeviceContextState *state);
        ~StateGuard() { Leave(); }
        void Leave();
        Pipeline *m_p; bool m_in = false; ComPtr<ID3DDeviceContextState> m_prev;
    };
    ComPtr<ID3D10Multithread> m_mt;
    ComPtr<ID3D11DeviceContext1> m_ctx1;
    ComPtr<ID3DDeviceContextState> m_dolbyState, m_fixState;
    ComPtr<ID3D11VertexShader> m_fixVs;
    ComPtr<ID3D11PixelShader> m_fixPs;
    ComPtr<ID3D11BlendState> m_fixBlend;
    bool InitAlphaFix();
    bool MakeOpaque(ID3D11Texture2D *tex);
    bool m_needIrap = true, m_dropRasl = false;
    uint64_t m_dropped = 0;

    LogFn m_log = nullptr;
    void *m_logOpaque = nullptr;
    bool m_failed = false;

    ComPtr<ID3D11Device> m_dev;
    ComPtr<ID3D11DeviceContext> m_ctx;
    ComPtr<IMFDXGIDeviceManager> m_mgr;
    UINT m_mgrToken = 0;

    HMODULE m_dolbyDll = nullptr;
    ComPtr<IMFTransform> m_dolby;
    ComPtr<IMFTransform> m_dec;
    bool m_decProvidesSamples = false;
    bool m_dolbyReady = false;
    unsigned m_cfgW = 0, m_cfgH = 0;
    unsigned m_visW = 0, m_visH = 0;

    StreamHints m_hints;
    DisplayInfo m_display;

    std::map<LONGLONG, std::vector<uint8_t>> m_rpu; // by pts
    std::deque<Frame> m_ready;
    std::vector<ComPtr<ID3D11Texture2D>> m_pool;
    ComPtr<ID3D11Texture2D> m_copyTex;
    uint64_t m_framesOut = 0, m_noRpu = 0, m_pushed = 0;
};

} // namespace dv
