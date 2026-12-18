// See dvcore.h. The sequence of calls made on Dolby's MFT mirrors what Windows Media Player does
// (traced on this machine): display-path attribute, P010 input type tagged with the Dolby profile,
// D3D manager, begin streaming, PQ/BT.2020 R10G10B10A2 output type, then one sample per frame with the
// RPU attached as a timestamped "forwarded decode unit".
#include "dvcore.h"
#include <appmodel.h>
#include <activation.h>
#include <dxgi1_6.h>
#include <d3d10.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>

namespace dv {

static GUID G(const char *s)
{
    GUID g; unsigned d[11] = {0};
    sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &d[0], &d[1], &d[2], &d[3], &d[4], &d[5], &d[6], &d[7], &d[8], &d[9], &d[10]);
    g.Data1 = d[0]; g.Data2 = (unsigned short)d[1]; g.Data3 = (unsigned short)d[2];
    for (int i = 0; i < 8; i++) g.Data4[i] = (unsigned char)d[3 + i];
    return g;
}
#define KG(name, str) static const GUID name = G(str)

KG(kMajorType,      "48eba18e-f8c9-4687-bf11-0a74c9f96a8f");
KG(kSubtype,        "f7e34c9a-42e8-4714-b74b-cb29d72c35e5");
KG(kFrameSize,      "1652c33d-d6b2-4012-b834-72030849a37d");
KG(kFrameRate,      "c459a2e8-3d2c-4e44-b132-fee5156c7bb0");
KG(kPar,            "c6376a1e-8d0a-4027-be45-6d9a0ad39bb6");
KG(kInterlace,      "e2724bb8-e676-4806-b4b2-a8d6efb44ccd");
KG(kPrimaries,      "dbfbe4d7-0740-4ee0-8192-850ab0e21935");
KG(kTransfer,       "5fb0fce9-be5c-4935-a811-ec838f8eed93");
KG(kYuvMatrix,      "3e23d450-2c75-4d25-a00e-b91670d12327");
KG(kNominalRange,   "c21b8ee5-b956-4071-8daf-325edf5cab11");
KG(kDefaultStride,  "644b4e48-1e02-4516-b0eb-c01ca9d49ac6");
KG(kChromaSiting,   "65df2370-c773-4c33-aa64-843e068efb0c");
KG(kGeomAperture,   "66758743-7e5f-400d-980a-aa8596c85696");
KG(kPanScanAperture,"79614dde-9187-48fb-b8c7-4d52689de649");
KG(kMinAperture,    "d7388766-18fe-48c6-a177-ee894867c8c4");
KG(kFixedSize,      "b8ebefaf-b718-4e04-b0a9-116775e3321b");
KG(kAllIndependent, "c9173739-5e56-461c-b713-46fb995cb95f");
KG(kSampleSize,     "dad3ab78-1990-408b-bce2-eba673dacc10");
KG(kRotation,       "c380465d-2271-428c-9b83-ecea3b4a85c1");
KG(kLighting,       "53a0529c-890b-4216-8bf9-599367ad6d20");
KG(kCustomPrim,     "47537213-8cfb-4722-aa34-fbc9e24d77b8");
KG(kMaxCll,         "50253128-c110-4de4-98ae-46a324fae6da");
KG(kMaxFall,        "58d4bf57-6f52-4733-a195-a9e29ecf9e27");
KG(kMaxMaster,      "d6c6b997-272f-4ca1-8d00-8042111a0ff6");
KG(kMinMaster,      "839a4460-4e7e-4b4f-ae79-cc08905c7b27");
KG(kDvProfile,      "8437d4b9-d448-4fcd-9b6b-839bf96c7798"); // "dvhe.08": what Media Player's source tags the stream with
KG(kOrig4cc,        "d7be3fe0-2bc7-492d-b843-61a1919b70c3");
KG(kUnk657c,        "657c3e17-3341-41a7-9ae6-37a9d699851f");
KG(kUnk657cVal,     "107af0e0-ef1a-4d19-aba8-67a163073d13");
KG(kDisplayPath,    "39570660-4f1c-45d8-9b0d-0ef674853f3a"); // plugin calls it CURRENT_DISPLAY_PATH_GUID
KG(kFwdUnits,       "424c754c-97c8-48d6-8777-fc41f7b60879"); // MFSampleExtension_ForwardedDecodeUnits
KG(kFwdUnitType,    "089e57c7-47d3-4a26-bf9c-4b64fafb5d1e");
KG(kD3D11Aware,     "206b4fc8-fcf9-4c51-afe3-9764369e33a0");
KG(kD3D11BindFlags, "eacf97ad-065c-4408-bee3-fdcbfd128be2");
KG(kVideo,          "73646976-0000-0010-8000-00aa00389b71");
KG(kHEVC,           "43564548-0000-0010-8000-00aa00389b71");
KG(kP010,           "30313050-0000-0010-8000-00aa00389b71");
KG(kA2B10G10R10,    "0000001f-0000-0010-8000-00aa00389b71");
KG(kCatVideoDecoder,"d6c02d4b-6833-45b4-971a-05a4b04bab91");
KG(kFriendlyName,   "314ffbae-5b41-4c95-9c19-4e7d586face3");
KG(kIIDTex2D,       "6f15aaf2-d208-4e89-9ab4-489535d34f9c");

static const wchar_t kDolbyFamily[] = L"DolbyLaboratories.DolbyVisionAccess_rz1tebttyb220";
static const wchar_t kDolbyClass[]  = L"DolbyVisionPlugin.RendererEffect";

Pipeline::Pipeline() {}
Pipeline::~Pipeline()
{
    m_ready.clear();
    if (m_dec) { m_dec->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0); m_dec->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0); }
    if (m_dolby) { m_dolby->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0); m_dolby->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0); }
    m_dec.Reset(); m_dolby.Reset();
    m_pool.clear(); m_copyTex.Reset();
    m_fixBlend.Reset(); m_fixPs.Reset(); m_fixVs.Reset(); m_fixState.Reset();
    m_dolbyState.Reset(); m_ctx1.Reset(); m_mt.Reset();
    m_mgr.Reset(); m_ctx.Reset(); m_dev.Reset();
    // DolbyVisionPlugin.dll stays loaded: it owns worker threads and WinRT state.
}

void Pipeline::Log(int level, const char *fmt, ...)
{
    if (!m_log) return;
    char buf[1024]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    m_log(m_logOpaque, level, buf);
}

void Pipeline::Fail(const char *why, HRESULT hr)
{
    m_failed = true;
    Log(LOG_ERR, "%s (hr=0x%08lx)", why, (unsigned long)hr);
}

// ---------------------------------------------------------------------------------------------- display

bool Pipeline::QueryDisplay(HMONITOR monitor, DisplayInfo &info)
{
    if (!monitor) { POINT p = {0, 0}; monitor = MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY); }
    MONITORINFOEXW mi; memset(&mi, 0, sizeof(mi)); mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) return false;
    info.gdiName = mi.szDevice;

    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return false;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np); std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS) return false;
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME sn; memset(&sn, 0, sizeof(sn));
        sn.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME; sn.header.size = sizeof(sn);
        sn.header.adapterId = paths[i].sourceInfo.adapterId; sn.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&sn.header) != ERROR_SUCCESS) continue;
        if (wcscmp(sn.viewGdiDeviceName, mi.szDevice) != 0) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME tn; memset(&tn, 0, sizeof(tn));
        tn.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME; tn.header.size = sizeof(tn);
        tn.header.adapterId = paths[i].targetInfo.adapterId; tn.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tn.header) != ERROR_SUCCESS) continue;
        info.devicePath = tn.monitorDevicePath;
        struct { DISPLAYCONFIG_DEVICE_INFO_HEADER header; UINT32 value; UINT32 colorEncoding; UINT32 bitsPerColorChannel; } ci;
        memset(&ci, 0, sizeof(ci));
        ci.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)9; // GET_ADVANCED_COLOR_INFO
        ci.header.size = sizeof(ci); ci.header.adapterId = paths[i].targetInfo.adapterId; ci.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&ci.header) == ERROR_SUCCESS) info.hdrOn = (ci.value & 2) != 0; // advancedColorEnabled
        break;
    }
    if (info.devicePath.empty()) return false;

    ComPtr<IDXGIFactory1> fac;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) {
        ComPtr<IDXGIAdapter1> ad;
        for (UINT a = 0; fac->EnumAdapters1(a, ad.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; a++) {
            ComPtr<IDXGIOutput> out;
            for (UINT o = 0; ad->EnumOutputs(o, out.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; o++) {
                DXGI_OUTPUT_DESC d; if (FAILED(out->GetDesc(&d)) || wcscmp(d.DeviceName, mi.szDevice) != 0) continue;
                ComPtr<IDXGIOutput6> o6; DXGI_OUTPUT_DESC1 d1;
                if (SUCCEEDED(out.As(&o6)) && SUCCEEDED(o6->GetDesc1(&d1))) {
                    info.maxLum = d1.MaxLuminance; info.minLum = d1.MinLuminance;
                    info.prim[0] = d1.RedPrimary[0]; info.prim[1] = d1.RedPrimary[1];
                    info.prim[2] = d1.GreenPrimary[0]; info.prim[3] = d1.GreenPrimary[1];
                    info.prim[4] = d1.BluePrimary[0]; info.prim[5] = d1.BluePrimary[1];
                    info.prim[6] = d1.WhitePoint[0]; info.prim[7] = d1.WhitePoint[1];
                    info.havePrim = true;
                    if (d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) info.hdrOn = true;
                }
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------------------------------------- Dolby engine

bool Pipeline::LoadDolby()
{
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    typedef LONG (WINAPI *GetPkgs_t)(PCWSTR, UINT32 *, PWSTR *, UINT32 *, WCHAR *);
    typedef LONG (WINAPI *OpenInfo_t)(PCWSTR, UINT32, PACKAGE_INFO_REFERENCE *);
    typedef LONG (WINAPI *GetInfo_t)(PACKAGE_INFO_REFERENCE, UINT32, UINT32 *, BYTE *, UINT32 *);
    typedef LONG (WINAPI *CloseInfo_t)(PACKAGE_INFO_REFERENCE);
    GetPkgs_t getPkgs = (GetPkgs_t)(void *)GetProcAddress(k32, "GetPackagesByPackageFamily");
    OpenInfo_t openInfo = (OpenInfo_t)(void *)GetProcAddress(k32, "OpenPackageInfoByFullName");
    GetInfo_t getInfo = (GetInfo_t)(void *)GetProcAddress(k32, "GetPackageInfo");
    CloseInfo_t closeInfo = (CloseInfo_t)(void *)GetProcAddress(k32, "ClosePackageInfo");
    if (!getPkgs || !openInfo || !getInfo || !closeInfo) { Fail("package APIs unavailable", E_NOTIMPL); return false; }

    UINT32 count = 0, bufLen = 0;
    getPkgs(kDolbyFamily, &count, nullptr, &bufLen, nullptr);
    if (count == 0) {
        Fail("Dolby Vision Extensions is not installed (Microsoft Store package DolbyLaboratories.DolbyVisionAccess)", HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
        return false;
    }
    std::vector<PWSTR> names(count); std::vector<WCHAR> buf(bufLen);
    if (getPkgs(kDolbyFamily, &count, names.data(), &bufLen, buf.data()) != ERROR_SUCCESS) { Fail("GetPackagesByPackageFamily failed", E_FAIL); return false; }

    std::wstring dllPath;
    for (UINT32 i = 0; i < count && dllPath.empty(); i++) {
        PACKAGE_INFO_REFERENCE ref = {};
        if (openInfo(names[i], 0, &ref) != ERROR_SUCCESS) continue;
        UINT32 len = 0, n = 0;
        getInfo(ref, PACKAGE_FILTER_HEAD | PACKAGE_FILTER_DIRECT, &len, nullptr, &n);
        std::vector<BYTE> ib(len);
        if (len && getInfo(ref, PACKAGE_FILTER_HEAD | PACKAGE_FILTER_DIRECT, &len, ib.data(), &n) == ERROR_SUCCESS) {
            const PACKAGE_INFO *pi = (const PACKAGE_INFO *)ib.data();
            std::vector<std::wstring> dirs;
            for (UINT32 k = 0; k < n; k++) {
                if (!pi[k].path) continue;
                std::wstring p = pi[k].path;
                dirs.push_back(p);
                std::wstring cand = p + L"\\x64\\DolbyVisionPlugin.dll";
                if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) { dllPath = cand; dirs.push_back(p + L"\\x64"); }
            }
            if (!dllPath.empty()) for (auto &d : dirs) AddDllDirectory(d.c_str());
        }
        closeInfo(ref);
    }
    if (dllPath.empty()) { Fail("DolbyVisionPlugin.dll not found in the Dolby Vision Extensions package", HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)); return false; }

    m_dolbyDll = LoadLibraryExW(dllPath.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    if (!m_dolbyDll) { Fail("could not load DolbyVisionPlugin.dll", HRESULT_FROM_WIN32(GetLastError())); return false; }
    Log(LOG_INFO, "loaded Dolby engine: %ls", dllPath.c_str());

    HMODULE combase = LoadLibraryW(L"combase.dll");
    typedef HRESULT (WINAPI *CreateStr_t)(PCNZWCH, UINT32, HSTRING *);
    typedef HRESULT (WINAPI *DeleteStr_t)(HSTRING);
    typedef HRESULT (WINAPI *GetFactory_t)(HSTRING, IActivationFactory **);
    CreateStr_t createStr = (CreateStr_t)(void *)GetProcAddress(combase, "WindowsCreateString");
    DeleteStr_t deleteStr = (DeleteStr_t)(void *)GetProcAddress(combase, "WindowsDeleteString");
    GetFactory_t getFactory = (GetFactory_t)(void *)GetProcAddress(m_dolbyDll, "DllGetActivationFactory");
    if (!createStr || !deleteStr || !getFactory) { Fail("activation entry points missing", E_NOINTERFACE); return false; }
    HSTRING cls = nullptr; createStr(kDolbyClass, (UINT32)wcslen(kDolbyClass), &cls);
    ComPtr<IActivationFactory> fac; HRESULT hr = getFactory(cls, &fac);
    deleteStr(cls);
    if (FAILED(hr)) { Fail("Dolby activation factory", hr); return false; }
    ComPtr<IInspectable> inst; hr = fac->ActivateInstance(&inst);
    if (FAILED(hr)) { Fail("Dolby ActivateInstance", hr); return false; }
    hr = inst.As(&m_dolby);
    if (FAILED(hr)) { Fail("Dolby effect is not an IMFTransform", hr); return false; }
    return true;
}

static void SetArea(IMFMediaType *t, const GUID &key, unsigned w, unsigned h)
{
    MFVideoArea a; memset(&a, 0, sizeof(a)); a.Area.cx = (LONG)w; a.Area.cy = (LONG)h;
    t->SetBlob(key, (const UINT8 *)&a, sizeof(a));
}

bool Pipeline::ConfigureDolby(unsigned w, unsigned h, unsigned visW, unsigned visH)
{
    HRESULT hr;
    ComPtr<IMFAttributes> attrs;
    hr = m_dolby->GetAttributes(&attrs);
    if (FAILED(hr)) { Fail("Dolby GetAttributes", hr); return false; }
    hr = attrs->SetString(kDisplayPath, m_display.devicePath.c_str());
    if (FAILED(hr)) { Fail("Dolby set display path", hr); return false; }
    Sleep(250); // the effect reads the monitor's Dolby data on a worker thread

    ComPtr<IMFMediaType> in; MFCreateMediaType(&in);
    in->SetGUID(kMajorType, kVideo); in->SetGUID(kSubtype, kP010);
    in->SetUINT64(kFrameSize, ((UINT64)w << 32) | h);
    in->SetUINT32(kDefaultStride, w * 2);
    in->SetGUID(kUnk657c, kUnk657cVal);
    in->SetUINT32(kChromaSiting, 6);
    SetArea(in.Get(), kGeomAperture, visW, visH); SetArea(in.Get(), kPanScanAperture, visW, visH); SetArea(in.Get(), kMinAperture, visW, visH);
    if (m_hints.haveMaster) in->SetBlob(kCustomPrim, (const UINT8 *)m_hints.masterPrim, sizeof(m_hints.masterPrim));
    if (m_hints.maxCll) in->SetUINT32(kMaxCll, m_hints.maxCll);
    if (m_hints.maxFall) in->SetUINT32(kMaxFall, m_hints.maxFall);
    if (m_hints.maxMasterLum) { in->SetUINT32(kMaxMaster, m_hints.maxMasterLum); in->SetUINT32(kMinMaster, m_hints.minMasterLum); }
    in->SetString(kDvProfile, std::wstring(m_hints.profile.begin(), m_hints.profile.end()).c_str());
    in->SetUINT32(kTransfer, 15); in->SetUINT32(kPrimaries, 9); in->SetUINT32(kNominalRange, 2);
    in->SetUINT32(kRotation, 0); in->SetUINT32(kFixedSize, 1); in->SetUINT32(kAllIndependent, 1);
    in->SetUINT64(kFrameRate, ((UINT64)m_hints.fpsNum << 32) | m_hints.fpsDen);
    in->SetUINT64(kPar, ((UINT64)1 << 32) | 1);
    in->SetUINT32(kOrig4cc, 0x43564548); in->SetUINT32(kSampleSize, w * h * 3); in->SetUINT32(kInterlace, 2);
    hr = m_dolby->SetInputType(0, in.Get(), 0);
    if (FAILED(hr)) { Fail("Dolby SetInputType", hr); return false; }
    hr = m_dolby->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)m_mgr.Get());
    if (FAILED(hr)) { Fail("Dolby SET_D3D_MANAGER", hr); return false; }
    hr = m_dolby->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    if (FAILED(hr)) { Fail("Dolby BEGIN_STREAMING", hr); return false; }

    ComPtr<IMFMediaType> out; MFCreateMediaType(&out);
    out->SetGUID(kMajorType, kVideo); out->SetGUID(kSubtype, kA2B10G10R10);
    out->SetUINT64(kFrameSize, ((UINT64)w << 32) | h);
    out->SetUINT32(kYuvMatrix, 0);
    static const float defPrim[8] = {0.675781f, 0.316406f, 0.265625f, 0.691406f, 0.148438f, 0.058594f, 0.313477f, 0.329102f};
    out->SetBlob(kCustomPrim, (const UINT8 *)(m_display.havePrim ? m_display.prim : defPrim), sizeof(defPrim));
    out->SetUINT32(kLighting, 2); out->SetUINT32(kTransfer, 15); out->SetUINT32(kPrimaries, 9);
    out->SetUINT32(kDefaultStride, w * 4); out->SetUINT32(kChromaSiting, 1);
    SetArea(out.Get(), kGeomAperture, visW, visH); SetArea(out.Get(), kPanScanAperture, visW, visH); SetArea(out.Get(), kMinAperture, visW, visH);
    out->SetUINT32(kMinMaster, 0); out->SetUINT32(kFixedSize, 1); out->SetUINT32(kNominalRange, 1); out->SetUINT32(kRotation, 0);
    out->SetUINT64(kFrameRate, ((UINT64)60 << 32) | 1); out->SetUINT64(kPar, ((UINT64)1 << 32) | 1);
    out->SetUINT32(kAllIndependent, 1);
    out->SetUINT32(kMaxMaster, m_display.maxLum > 1 ? (UINT32)m_display.maxLum : 1000);
    out->SetUINT32(kSampleSize, w * h * 4); out->SetUINT32(kInterlace, 2);
    hr = m_dolby->SetOutputType(0, out.Get(), 0);
    if (FAILED(hr)) { Fail("Dolby SetOutputType (PQ BT.2020 10-bit)", hr); return false; }

    m_cfgW = w; m_cfgH = h; m_visW = visW; m_visH = visH; m_dolbyReady = true;
    Log(LOG_INFO, "Dolby engine configured: %ux%u (visible %ux%u), %s, display %ls, peak %.0f nits, HDR %s",
        w, h, visW, visH, m_hints.profile.c_str(), m_display.devicePath.c_str(), m_display.maxLum, m_display.hdrOn ? "on" : "OFF");
    return true;
}

// ---------------------------------------------------------------------------------------------- decoder

bool Pipeline::CreateDecoder()
{
    MFT_REGISTER_TYPE_INFO in = {kVideo, kHEVC};
    IMFActivate **acts = nullptr; UINT32 n = 0;
    HRESULT hr = MFTEnumEx(kCatVideoDecoder, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, &in, nullptr, &acts, &n);
    if (FAILED(hr) || n == 0) {
        Fail("no Media Foundation HEVC decoder found (install \"HEVC Video Extensions\" from the Microsoft Store)", FAILED(hr) ? hr : HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
        return false;
    }
    for (UINT32 i = 0; i < n; i++) {
        if (!m_dec) {
            WCHAR name[256] = L"?"; acts[i]->GetString(kFriendlyName, name, 256, nullptr);
            ComPtr<IMFTransform> t; hr = acts[i]->ActivateObject(IID_PPV_ARGS(&t));
            if (SUCCEEDED(hr)) {
                ComPtr<IMFAttributes> a; UINT32 aware = 0;
                if (SUCCEEDED(t->GetAttributes(&a)) && a) a->GetUINT32(kD3D11Aware, &aware);
                Log(LOG_INFO, "HEVC decoder: %ls (D3D11 %s)", name, aware ? "aware" : "not aware");
                if (aware) m_dec = t;
            } else Log(LOG_WARN, "HEVC decoder %ls failed to activate (hr=0x%08lx)", name, (unsigned long)hr);
        }
        acts[i]->Release();
    }
    CoTaskMemFree(acts);
    if (!m_dec) { Fail("no D3D11-capable HEVC decoder", E_FAIL); return false; }

    hr = m_dec->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)m_mgr.Get());
    if (FAILED(hr)) { Fail("decoder SET_D3D_MANAGER", hr); return false; }
    ComPtr<IMFAttributes> osa;
    if (SUCCEEDED(m_dec->GetOutputStreamAttributes(0, &osa)) && osa)
        osa->SetUINT32(kD3D11BindFlags, D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE);

    ComPtr<IMFMediaType> t; MFCreateMediaType(&t);
    t->SetGUID(kMajorType, kVideo); t->SetGUID(kSubtype, kHEVC);
    if (m_hints.width && m_hints.height) t->SetUINT64(kFrameSize, ((UINT64)m_hints.width << 32) | m_hints.height);
    t->SetUINT64(kFrameRate, ((UINT64)m_hints.fpsNum << 32) | m_hints.fpsDen);
    t->SetUINT64(kPar, ((UINT64)1 << 32) | 1);
    t->SetUINT32(kInterlace, 2);
    hr = m_dec->SetInputType(0, t.Get(), 0);
    if (FAILED(hr)) { Fail("decoder SetInputType(HEVC)", hr); return false; }
    if (!SetDecoderOutputType()) return false;
    m_dec->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    m_dec->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    return true;
}

bool Pipeline::SetDecoderOutputType()
{
    // Before it has seen the stream the decoder only offers 8-bit NV12; it switches to P010 with a
    // stream-change once it has parsed the 10-bit sequence header. Take P010 when offered, otherwise the
    // first type as a placeholder. HandleDecoded() rejects anything that is not P010.
    ComPtr<IMFMediaType> pick; bool isP010 = false;
    for (DWORD i = 0; ; i++) {
        ComPtr<IMFMediaType> t; if (FAILED(m_dec->GetOutputAvailableType(0, i, &t))) break;
        GUID sub; if (FAILED(t->GetGUID(kSubtype, &sub))) continue;
        if (IsEqualGUID(sub, kP010)) { pick = t; isP010 = true; break; }
        if (!pick) pick = t;
    }
    if (!pick) { Fail("decoder offers no output type", MF_E_INVALIDMEDIATYPE); return false; }
    HRESULT hr = m_dec->SetOutputType(0, pick.Get(), 0);
    if (FAILED(hr)) { Fail("decoder SetOutputType", hr); return false; }
    UINT64 fs = 0; pick->GetUINT64(kFrameSize, &fs);
    unsigned w = (unsigned)(fs >> 32), h = (unsigned)fs, vw = w, vh = h;
    MFVideoArea a; if (SUCCEEDED(pick->GetBlob(kMinAperture, (UINT8 *)&a, sizeof(a), nullptr)) && a.Area.cx > 0 && a.Area.cy > 0) { vw = a.Area.cx; vh = a.Area.cy; }
    m_visW = vw; m_visH = vh;
    MFT_OUTPUT_STREAM_INFO si; memset(&si, 0, sizeof(si));
    m_dec->GetOutputStreamInfo(0, &si);
    m_decProvidesSamples = (si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
    Log(LOG_INFO, "decoder output: %s %ux%u (visible %ux%u), provides samples: %d", isP010 ? "P010" : "placeholder (not P010 yet)", w, h, vw, vh, (int)m_decProvidesSamples);
    return true;
}

int Pipeline::RpuProfile(const std::vector<uint8_t> &rpu)
{
    // NAL header (2 bytes), rpu_nal_prefix 0x19, then rpu_type u(6), rpu_format u(11), vdr_rpu_profile u(4).
    if (rpu.size() < 7 || rpu[2] != 0x19 || (rpu[3] >> 2) != 2) return -1;
    return (rpu[5] >> 3) & 0x0f;
}

int Pipeline::FirstVclType(const uint8_t *p, size_t len)
{
    for (size_t i = 0; i + 4 <= len; i++) {
        if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) { int t = (p[i + 3] >> 1) & 0x3f; if (t < 32) return t; i += 2; }
    }
    return -1;
}

std::vector<uint8_t> Pipeline::ExtractRpu(const uint8_t *p, size_t len)
{
    std::vector<uint8_t> out;
    size_t i = 0, nalStart = SIZE_MAX;
    auto finish = [&](size_t end) {
        if (nalStart == SIZE_MAX || end <= nalStart + 2) return;
        if (((p[nalStart] >> 1) & 0x3f) != 62) return;
        while (end > nalStart && p[end - 1] == 0) end--;      // trailing zero bytes belong to the next start code
        out.clear(); out.reserve(end - nalStart);
        int zeros = 0;
        for (size_t k = nalStart; k < end; k++) {
            uint8_t b = p[k];
            if (zeros >= 2 && b == 3) { zeros = 0; continue; }  // emulation prevention byte
            out.push_back(b); zeros = (b == 0) ? zeros + 1 : 0;
        }
    };
    while (i + 3 <= len) {
        if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) { finish(i); nalStart = i + 3; i += 3; }
        else i++;
    }
    finish(len);
    return out;
}

ComPtr<ID3D11Texture2D> Pipeline::AcquireOutTexture(unsigned w, unsigned h)
{
    for (auto &t : m_pool) {
        t->AddRef(); ULONG rc = t->Release();
        if (rc != 1) continue;
        D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
        if (d.Width == w && d.Height == h) return t;
    }
    D3D11_TEXTURE2D_DESC d; memset(&d, 0, sizeof(d));
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> t; HRESULT hr = m_dev->CreateTexture2D(&d, nullptr, &t);
    if (FAILED(hr)) { Fail("CreateTexture2D(output)", hr); return nullptr; }
    for (auto it = m_pool.begin(); it != m_pool.end();) {     // drop idle textures of an old size
        D3D11_TEXTURE2D_DESC o; (*it)->GetDesc(&o);
        if (o.Width != w || o.Height != h) it = m_pool.erase(it); else ++it;
    }
    if (m_pool.size() < 32) m_pool.push_back(t);
    return t;
}

bool Pipeline::HandleDecoded(IMFSample *sample)
{
    HRESULT hr;
    LONGLONG pts = 0, dur = 0; sample->GetSampleTime(&pts); sample->GetSampleDuration(&dur);
    ComPtr<IMFMediaBuffer> buf; hr = sample->GetBufferByIndex(0, &buf);
    if (FAILED(hr)) { Fail("decoded sample has no buffer", hr); return false; }
    ComPtr<IMFDXGIBuffer> dx; hr = buf.As(&dx);
    if (FAILED(hr)) { Fail("decoder did not output a GPU surface", hr); return false; }
    ComPtr<ID3D11Texture2D> tex; hr = dx->GetResource(kIIDTex2D, (void **)tex.GetAddressOf());
    if (FAILED(hr)) { Fail("decoded surface is not a D3D11 texture", hr); return false; }
    UINT sub = 0; dx->GetSubresourceIndex(&sub);
    D3D11_TEXTURE2D_DESC desc; tex->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_P010) { Fail("video is not 10-bit (decoded surface is not P010): not a Dolby Vision profile 5/8 stream", E_FAIL); return false; }

    if (!m_dolbyReady || desc.Width != m_cfgW || desc.Height != m_cfgH) {
        if (m_dolbyReady) { Fail("resolution change inside a stream is not supported yet", E_NOTIMPL); return false; }
        unsigned vw = m_visW ? m_visW : desc.Width, vh = m_visH ? m_visH : desc.Height;
        if (!ConfigureDolby(desc.Width, desc.Height, vw, vh)) return false;
        Log(LOG_INFO, "decoder surfaces: array %u, bind 0x%x, misc 0x%x", desc.ArraySize, desc.BindFlags, desc.MiscFlags);
    }

    ComPtr<IMFSample> in; MFCreateSample(&in);
    if (desc.ArraySize == 1 && (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE)) {
        in->AddBuffer(buf.Get());
    } else {
        if (!m_copyTex) {
            D3D11_TEXTURE2D_DESC c = desc; c.ArraySize = 1; c.MipLevels = 1; c.Usage = D3D11_USAGE_DEFAULT;
            c.BindFlags = D3D11_BIND_SHADER_RESOURCE; c.MiscFlags = 0; c.CPUAccessFlags = 0;
            hr = m_dev->CreateTexture2D(&c, nullptr, &m_copyTex);
            if (FAILED(hr)) { Fail("CreateTexture2D(P010 copy)", hr); return false; }
        }
        m_ctx->CopySubresourceRegion(m_copyTex.Get(), 0, 0, 0, 0, tex.Get(), sub, nullptr);
        ComPtr<IMFMediaBuffer> cb; hr = MFCreateDXGISurfaceBuffer(kIIDTex2D, m_copyTex.Get(), 0, FALSE, &cb);
        if (FAILED(hr)) { Fail("MFCreateDXGISurfaceBuffer(copy)", hr); return false; }
        in->AddBuffer(cb.Get());
    }
    in->SetSampleTime(pts); in->SetSampleDuration(dur);

    bool hadRpu = false;
    auto it = m_rpu.find(pts);
    if (it != m_rpu.end()) {
        const std::vector<uint8_t> &r = it->second;
        ComPtr<IMFMediaBuffer> rb; MFCreateMemoryBuffer((DWORD)r.size(), &rb);
        BYTE *dst = nullptr; rb->Lock(&dst, nullptr, nullptr); memcpy(dst, r.data(), r.size()); rb->Unlock(); rb->SetCurrentLength((DWORD)r.size());
        ComPtr<IMFSample> unit; MFCreateSample(&unit); unit->AddBuffer(rb.Get());
        unit->SetSampleTime(pts); unit->SetSampleDuration(0); // the effect matches RPUs to frames by this timestamp
        unit->SetUINT32(kFwdUnitType, 0);
        ComPtr<IMFCollection> coll; MFCreateCollection(&coll); coll->AddElement(unit.Get());
        in->SetUnknown(kFwdUnits, coll.Get());
        hadRpu = true;
        m_rpu.erase(m_rpu.begin(), ++it);
    } else {
        m_noRpu++;
        if (m_framesOut == 0 || m_noRpu > 48) {
            // No fallback to plain HDR10: refuse to show video that Dolby's engine has no metadata for.
            Fail("stream carries no Dolby Vision RPU for this frame; refusing to fall back to HDR10", MF_E_INVALID_STREAM_DATA);
            return false;
        }
        Log(LOG_WARN, "frame at %lld has no RPU; Dolby engine keeps the previous metadata", (long long)pts);
    }

    // Dolby's effect draws with the immediate context that the player's own renderer also uses from another
    // thread. Give it a private pipeline state and hold the device's critical section while it works.
    StateGuard guard(this, m_dolbyState.Get());
    hr = m_dolby->ProcessInput(0, in.Get(), 0);
    if (FAILED(hr)) { Fail("Dolby ProcessInput", hr); return false; }

    ComPtr<ID3D11Texture2D> outTex = AcquireOutTexture(desc.Width, desc.Height);
    if (!outTex) return false;
    ComPtr<IMFMediaBuffer> ob; hr = MFCreateDXGISurfaceBuffer(kIIDTex2D, outTex.Get(), 0, FALSE, &ob);
    if (FAILED(hr)) { Fail("MFCreateDXGISurfaceBuffer(out)", hr); return false; }
    ComPtr<IMFSample> os; MFCreateSample(&os); os->AddBuffer(ob.Get());
    MFT_OUTPUT_DATA_BUFFER odb; memset(&odb, 0, sizeof(odb)); odb.pSample = os.Get();
    DWORD status = 0;
    hr = m_dolby->ProcessOutput(0, 1, &odb, &status);
    if (odb.pEvents) odb.pEvents->Release();
    if (FAILED(hr)) { Fail("Dolby ProcessOutput", hr); return false; }
    if (odb.pSample != os.Get()) { if (odb.pSample) odb.pSample->Release(); Fail("Dolby effect replaced the output sample", E_UNEXPECTED); return false; }

    guard.Leave();
    MakeOpaque(outTex.Get());

    Frame f; f.tex = outTex; f.pts = pts; f.dur = dur; f.width = desc.Width; f.height = desc.Height;
    f.visWidth = m_visW ? m_visW : desc.Width; f.visHeight = m_visH ? m_visH : desc.Height; f.hadRpu = hadRpu;
    m_ready.push_back(f);
    m_framesOut++;
    return true;
}

bool Pipeline::DrainDecoder()
{
    for (;;) {
        MFT_OUTPUT_DATA_BUFFER odb; memset(&odb, 0, sizeof(odb));
        if (!m_decProvidesSamples) { Fail("decoder is not in GPU mode (it does not allocate its own surfaces)", E_FAIL); return false; }
        DWORD status = 0;
        HRESULT hr = m_dec->ProcessOutput(0, 1, &odb, &status);
        if (odb.pEvents) odb.pEvents->Release();
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) { if (odb.pSample) odb.pSample->Release(); if (!SetDecoderOutputType()) return false; continue; }
        if (FAILED(hr)) { if (odb.pSample) odb.pSample->Release(); Fail("decoder ProcessOutput", hr); return false; }
        if (!odb.pSample) continue;
        bool ok = HandleDecoded(odb.pSample);
        odb.pSample->Release();
        if (!ok) return false;
    }
}

Pipeline::StateGuard::StateGuard(Pipeline *p, ID3DDeviceContextState *state) : m_p(p)
{
    if (p->m_mt) p->m_mt->Enter();
    if (p->m_ctx1 && state) p->m_ctx1->SwapDeviceContextState(state, &m_prev);
    m_in = true;
}

// The Dolby engine blends its logo into the frame and leaves that area with a non-opaque alpha value.
// A player that honours the alpha channel then shows a black box where the logo is. This pass writes
// alpha = 1 over the whole frame and touches nothing else (colour writes are masked off).
bool Pipeline::InitAlphaFix()
{
    static const char vsSrc[] =
        "float4 main(uint id : SV_VertexID) : SV_Position { return float4((id == 2) ? 3.0 : -1.0, (id == 1) ? 3.0 : -1.0, 0.0, 1.0); }";
    static const char psSrc[] = "float4 main() : SV_Target { return float4(0.0, 0.0, 0.0, 1.0); }";
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(vsSrc, sizeof(vsSrc) - 1, nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vs, &err))) return false;
    if (FAILED(D3DCompile(psSrc, sizeof(psSrc) - 1, nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &ps, &err))) return false;
    if (FAILED(m_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_fixVs))) return false;
    if (FAILED(m_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_fixPs))) return false;
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALPHA;
    if (FAILED(m_dev->CreateBlendState(&bd, &m_fixBlend))) return false;
    ComPtr<ID3D11Device1> dev1; if (FAILED(m_dev.As(&dev1)) || !m_ctx1) return false;
    D3D_FEATURE_LEVEL fl = m_dev->GetFeatureLevel(), got;
    return SUCCEEDED(dev1->CreateDeviceContextState(0, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), &got, &m_fixState));
}

bool Pipeline::MakeOpaque(ID3D11Texture2D *tex)
{
    if (!m_fixState) return false;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(m_dev->CreateRenderTargetView(tex, nullptr, &rtv))) return false;
    D3D11_TEXTURE2D_DESC d; tex->GetDesc(&d);
    StateGuard g(this, m_fixState.Get());
    D3D11_VIEWPORT vp = {0, 0, (float)d.Width, (float)d.Height, 0, 1};
    ID3D11RenderTargetView *r = rtv.Get();
    m_ctx->OMSetRenderTargets(1, &r, nullptr);
    m_ctx->RSSetViewports(1, &vp);
    m_ctx->IASetInputLayout(nullptr);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->VSSetShader(m_fixVs.Get(), nullptr, 0);
    m_ctx->PSSetShader(m_fixPs.Get(), nullptr, 0);
    m_ctx->OMSetBlendState(m_fixBlend.Get(), nullptr, 0xffffffff);
    m_ctx->Draw(3, 0);
    m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    return true;
}
void Pipeline::StateGuard::Leave()
{
    if (!m_in) return; m_in = false;
    if (m_prev) { ComPtr<ID3DDeviceContextState> mine; m_p->m_ctx1->SwapDeviceContextState(m_prev.Get(), &mine); m_prev.Reset(); }
    if (m_p->m_mt) m_p->m_mt->Leave();
}

// ---------------------------------------------------------------------------------------------- public

bool Pipeline::Init(ID3D11Device *dev, HMONITOR monitor, const StreamHints &hints)
{
    m_hints = hints; m_dev = dev; dev->GetImmediateContext(&m_ctx);
    if (!(dev->GetCreationFlags() & D3D11_CREATE_DEVICE_VIDEO_SUPPORT)) { Fail("D3D11 device was created without video support", E_FAIL); return false; }
    if (SUCCEEDED(m_dev.As(&m_mt))) m_mt->SetMultithreadProtected(TRUE);
    ComPtr<ID3D11Device1> dev1;
    if (SUCCEEDED(m_dev.As(&dev1)) && SUCCEEDED(m_ctx.As(&m_ctx1))) {
        D3D_FEATURE_LEVEL fl = dev->GetFeatureLevel(), got;
        if (FAILED(dev1->CreateDeviceContextState(0, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), &got, &m_dolbyState)))
            m_dolbyState.Reset();
    }
    Log(LOG_INFO, "render-state isolation for the Dolby engine: %s", m_dolbyState ? "on" : "unavailable");
    if (!InitAlphaFix()) { Log(LOG_WARN, "could not set up the opaque-alpha pass; the Dolby Vision logo may show as a black box"); m_fixState.Reset(); }
    HRESULT hr = MFCreateDXGIDeviceManager(&m_mgrToken, &m_mgr);
    if (SUCCEEDED(hr)) hr = m_mgr->ResetDevice(dev, m_mgrToken);
    if (FAILED(hr)) { Fail("DXGI device manager", hr); return false; }
    if (!QueryDisplay(monitor, m_display)) { Fail("could not identify the display", E_FAIL); return false; }
    if (!LoadDolby()) return false;
    if (!CreateDecoder()) return false;
    return true;
}

bool Pipeline::Push(const uint8_t *au, size_t len, LONGLONG pts, LONGLONG dur)
{
    if (m_failed) return false;
    // After start or a seek the decoder must begin on a random-access picture, and the leading pictures
    // that follow a CRA (RASL, types 8/9) cannot be decoded. Feeding them makes the decoder's output
    // timestamps drift from the input ones, which would pair frames with the wrong RPU. Drop them here.
    int vcl = FirstVclType(au, len);
    if (vcl >= 0) {
        bool irap = vcl >= 16 && vcl <= 23;
        if (m_needIrap) {
            if (!irap) { m_dropped++; return true; }
            m_needIrap = false; m_dropRasl = true;
        } else if (m_dropRasl) {
            if (vcl == 8 || vcl == 9) { m_dropped++; return true; }
            if (!irap) m_dropRasl = false;
        }
    }
    std::vector<uint8_t> rpu = ExtractRpu(au, len);
    if (!rpu.empty()) {
        m_rpu[pts] = std::move(rpu);
        while (m_rpu.size() > 256) m_rpu.erase(m_rpu.begin());
    }
    ComPtr<IMFMediaBuffer> b; HRESULT hr = MFCreateMemoryBuffer((DWORD)len, &b);
    if (FAILED(hr)) { Fail("MFCreateMemoryBuffer", hr); return false; }
    BYTE *dst = nullptr; b->Lock(&dst, nullptr, nullptr); memcpy(dst, au, len); b->Unlock(); b->SetCurrentLength((DWORD)len);
    ComPtr<IMFSample> s; MFCreateSample(&s); s->AddBuffer(b.Get()); s->SetSampleTime(pts); if (dur > 0) s->SetSampleDuration(dur);
    for (int tries = 0; tries < 8; tries++) {
        hr = m_dec->ProcessInput(0, s.Get(), 0);
        if (hr != MF_E_NOTACCEPTING) break;
        if (!DrainDecoder()) return false;
    }
    if (FAILED(hr)) { Fail("decoder ProcessInput", hr); return false; }
    m_pushed++;
    return DrainDecoder();
}

bool Pipeline::Pull(Frame &out)
{
    if (m_ready.empty()) return false;
    out = m_ready.front(); m_ready.pop_front();
    return true;
}

bool Pipeline::Drain()
{
    if (m_failed || !m_dec) return false;
    m_dec->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    m_dec->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    bool ok = DrainDecoder();
    m_dec->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    m_dec->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    return ok;
}

void Pipeline::Flush()
{
    if (m_dec) m_dec->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    if (m_dolby && m_dolbyReady) m_dolby->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    m_rpu.clear(); m_ready.clear();
    m_needIrap = true; m_dropRasl = false;
}

} // namespace dv
