// VLC 3.0 video decoder module: HEVC Dolby Vision through Dolby's own Windows engine.
//
// VLC 3.0 has no 10-bit RGB GPU picture format, so this module cannot hand its textures to the video
// output the way the VLC 4 module does. It runs the HEVC decoder and the Dolby engine on a Direct3D 11
// device of its own, reads each finished frame back and gives VLC a 10-bit RGB picture
// (R10G10B10A2, PQ, BT.2020, full range). VLC's Direct3D11 output shows that on its HDR swap chain
// without converting it.
//
// The module takes only streams that really carry Dolby Vision metadata. Other HEVC streams go back to
// the normal decoders. For Dolby Vision streams there is deliberately no HDR10 fallback.
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

// VLC 3's public headers expect a few things that its own build gets from config.h.
#include <winsock2.h>
#include <windows.h>
extern "C" int poll(struct pollfd *, unsigned, int);

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_codec.h>
#include <vlc_picture.h>
#include <vlc_block.h>
#include <vlc_dialog.h>

#ifndef N_
# define N_(s) (s)
#endif

#include "dvcore.h"
#include "dvnal.h"

#include <new>
#include <vector>

static int Open(vlc_object_t *);
static void Close(vlc_object_t *);

vlc_module_begin()
    set_shortname("Dolby Vision")
    set_description(N_("Dolby Vision decoder (Dolby engine, no HDR10 fallback)"))
    set_category(CAT_INPUT)
    set_subcategory(SUBCAT_INPUT_VCODEC)
    /* Above every stock HEVC decoder (the hardware one registers 10001). */
    set_capability("video decoder", 10100)
    add_shortcut("dolbyvision", "dovi")
    set_callbacks(Open, Close)
    add_bool("dolbyvision", true, N_("Dolby Vision through the Dolby engine"),
             N_("Play HEVC Dolby Vision with the Dolby Vision engine installed in Windows. There is no HDR10 fallback for such streams."), false)
vlc_module_end()

namespace {

using dv::ComPtr;

#define SKIP_VAR "dolbyvision-not-dv"

struct dv_sys
{
    dv::Pipeline pipe;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> staging;
    unsigned outW = 0, outH = 0;
    std::vector<uint8_t> xps;
    unsigned nalLen = 0;
    bool sendXps = true;
    mtime_t lastPts = VLC_TS_INVALID;
    std::vector<uint8_t> scratch;
    bool comInit = false, mfInit = false;
    int rpuProfile = -1;          // vdr_rpu_profile of the first RPU
    bool started = false, told = false;
    uint64_t frames = 0;
};

inline dv_sys *Sys(decoder_t *p_dec) { return reinterpret_cast<dv_sys *>(p_dec->p_sys); }

void LogCb(void *opaque, int level, const char *m)
{
    decoder_t *dec = static_cast<decoder_t *>(opaque);
    switch (level) {
        case dv::LOG_ERR:  msg_Err(dec, "%s", m); break;
        case dv::LOG_WARN: msg_Warn(dec, "%s", m); break;
        case dv::LOG_INFO: msg_Info(dec, "%s", m); break;
        default:           msg_Dbg(dec, "%s", m); break;
    }
}

bool Fail(decoder_t *p_dec, const char *why)
{
    msg_Err(p_dec, "%s. Not falling back to HDR10: the video will not be shown.", why);
    return false;
}

int DecodeRefused(decoder_t *p_dec, block_t *blk)
{
    dv_sys *sys = Sys(p_dec);
    if (blk) block_Release(blk);
    if (!sys->told) {
        sys->told = true;
        vlc_dialog_display_error(p_dec, "Dolby Vision", "%s",
            "Dolby Vision playback could not start, and HDR10 fallback is switched off on purpose. See the VLC log (dolbyvision) for the reason.");
    }
    return VLCDEC_ECRITICAL;
}

// Called once the stream is known to be Dolby Vision.
bool Start(decoder_t *p_dec)
{
    dv_sys *sys = Sys(p_dec);
    static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   levels, 2, D3D11_SDK_VERSION, &sys->dev, &got, &sys->ctx);
    if (FAILED(hr)) return Fail(p_dec, "Could not create a Direct3D 11 device for the Dolby Vision engine");

    const video_format_t &in = p_dec->fmt_in.video;
    dv::StreamHints h;
    h.width = in.i_width; h.height = in.i_height;
    if (in.i_frame_rate && in.i_frame_rate_base) { h.fpsNum = in.i_frame_rate; h.fpsDen = in.i_frame_rate_base; }
    if (in.mastering.max_luminance) {
        auto f = [](uint16_t x) { return x / 50000.f; };
        h.masterPrim[0] = f(in.mastering.primaries[4]); h.masterPrim[1] = f(in.mastering.primaries[5]);   // R
        h.masterPrim[2] = f(in.mastering.primaries[0]); h.masterPrim[3] = f(in.mastering.primaries[1]);   // G
        h.masterPrim[4] = f(in.mastering.primaries[2]); h.masterPrim[5] = f(in.mastering.primaries[3]);   // B
        h.masterPrim[6] = f(in.mastering.white_point[0]); h.masterPrim[7] = f(in.mastering.white_point[1]);
        h.haveMaster = true;
        h.maxMasterLum = in.mastering.max_luminance / 10000; h.minMasterLum = in.mastering.min_luminance;
    }
    h.maxCll = in.lighting.MaxCLL; h.maxFall = in.lighting.MaxFALL;
    // The container may not say which Dolby Vision profile this is, so read it from the metadata itself:
    // vdr_rpu_profile 0 is the single-layer IPT stream of profile 5, 1 is profile 8 (or 7).
    if (sys->rpuProfile == 0) h.profile = "dvhe.05";
    msg_Dbg(p_dec, "Dolby Vision profile: %s (vdr_rpu_profile %d)", h.profile.c_str(), sys->rpuProfile);

    sys->pipe.SetLog(LogCb, p_dec);
    if (!sys->pipe.Init(sys->dev.Get(), nullptr, h)) return Fail(p_dec, "The Dolby Vision engine could not be started");
    if (!sys->pipe.Display().hdrOn)
        return Fail(p_dec, "HDR is switched off for this display in Windows (Settings > Display), so Dolby Vision cannot be shown");
    sys->started = true;
    msg_Info(p_dec, "Dolby Vision stream detected: Dolby engine only, no HDR10 fallback (hvcC length size %u, %zu bytes of parameter sets)",
             sys->nalLen, sys->xps.size());
    return true;
}

bool SetupOutput(decoder_t *p_dec, const dv::Frame &f)
{
    dv_sys *sys = Sys(p_dec);
    D3D11_TEXTURE2D_DESC d; f.tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    sys->staging.Reset();
    if (FAILED(sys->dev->CreateTexture2D(&d, nullptr, &sys->staging))) { msg_Err(p_dec, "cannot create the read-back texture"); return false; }

    const video_format_t &in = p_dec->fmt_in.video;
    video_format_t &v = p_dec->fmt_out.video;
    p_dec->fmt_out.i_codec = VLC_CODEC_RGBA10;
    v.i_chroma = VLC_CODEC_RGBA10;
    v.i_width = f.visWidth; v.i_height = f.visHeight;
    v.i_x_offset = 0; v.i_y_offset = 0;
    v.i_visible_width = f.visWidth; v.i_visible_height = f.visHeight;
    v.i_sar_num = in.i_sar_num ? in.i_sar_num : 1; v.i_sar_den = in.i_sar_den ? in.i_sar_den : 1;
    if (in.i_frame_rate && in.i_frame_rate_base) { v.i_frame_rate = in.i_frame_rate; v.i_frame_rate_base = in.i_frame_rate_base; }
    v.orientation = in.orientation;
    // What Dolby's engine hands back: PQ, BT.2020, full-range RGB, already mapped to this display.
    v.primaries = COLOR_PRIMARIES_BT2020;
    v.transfer = TRANSFER_FUNC_SMPTE_ST2084;
    v.space = COLOR_SPACE_BT2020;
    v.b_color_range_full = true;
    const dv::DisplayInfo &disp = sys->pipe.Display();
    memset(&v.mastering, 0, sizeof(v.mastering)); memset(&v.lighting, 0, sizeof(v.lighting));
    if (disp.havePrim && disp.maxLum > 1) {
        // Describe the signal as mastered for this display so nothing downstream tone-maps it again.
        auto q = [](float x) { return (uint16_t)(x * 50000.f + 0.5f); };
        v.mastering.primaries[0] = q(disp.prim[2]); v.mastering.primaries[1] = q(disp.prim[3]);   // G
        v.mastering.primaries[2] = q(disp.prim[4]); v.mastering.primaries[3] = q(disp.prim[5]);   // B
        v.mastering.primaries[4] = q(disp.prim[0]); v.mastering.primaries[5] = q(disp.prim[1]);   // R
        v.mastering.white_point[0] = q(disp.prim[6]); v.mastering.white_point[1] = q(disp.prim[7]);
        v.mastering.max_luminance = (uint32_t)(disp.maxLum * 10000.f);
        v.mastering.min_luminance = (uint32_t)(disp.minLum * 10000.f);
        v.lighting.MaxCLL = (uint16_t)disp.maxLum; v.lighting.MaxFALL = (uint16_t)disp.maxLum;
    }
    sys->outW = f.width; sys->outH = f.height;
    msg_Info(p_dec, "Dolby Vision output: %ux%u R10G10B10A2, PQ, BT.2020, mapped by the Dolby engine for a %.0f-nit display",
             f.visWidth, f.visHeight, disp.maxLum);
    return true;
}

int Output(decoder_t *p_dec)
{
    dv_sys *sys = Sys(p_dec);
    dv::Frame f;
    while (sys->pipe.Pull(f)) {
        if (!sys->staging || f.width != sys->outW || f.height != sys->outH)
            if (!SetupOutput(p_dec, f)) return VLCDEC_ECRITICAL;
        if (decoder_UpdateVideoFormat(p_dec)) { msg_Err(p_dec, "video output refused the Dolby Vision format"); return VLCDEC_ECRITICAL; }
        picture_t *pic = decoder_NewPicture(p_dec);
        if (!pic) continue;

        sys->ctx->CopyResource(sys->staging.Get(), f.tex.Get());
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(sys->ctx->Map(sys->staging.Get(), 0, D3D11_MAP_READ, 0, &m))) { picture_Release(pic); return VLCDEC_ECRITICAL; }
        const plane_t &pl = pic->p[0];
        size_t rowBytes = (size_t)f.visWidth * 4;
        if (rowBytes > (size_t)pl.i_pitch) rowBytes = pl.i_pitch;
        unsigned rows = f.visHeight < (unsigned)pl.i_lines ? f.visHeight : (unsigned)pl.i_lines;
        for (unsigned y = 0; y < rows; y++)
            memcpy(pl.p_pixels + (size_t)y * pl.i_pitch, (const uint8_t *)m.pData + (size_t)y * m.RowPitch, rowBytes);
        sys->ctx->Unmap(sys->staging.Get(), 0);

        pic->date = f.pts / 10;                      // 100 ns units to microseconds
        pic->b_progressive = true;
        decoder_QueueVideo(p_dec, pic);
        if (sys->frames++ == 0) msg_Info(p_dec, "first Dolby Vision frame delivered (RPU applied: %s)", f.hadRpu ? "yes" : "no");
    }
    return VLCDEC_SUCCESS;
}

int Decode(decoder_t *p_dec, block_t *blk)
{
    dv_sys *sys = Sys(p_dec);
    if (!blk) {
        if (!sys->started) return VLCDEC_SUCCESS;
        sys->pipe.Drain();
        return Output(p_dec);
    }
    if (blk->i_flags & BLOCK_FLAG_CORRUPTED) { block_Release(blk); return VLCDEC_SUCCESS; }
    if (sys->started && sys->pipe.Failed()) { p_dec->pf_decode = DecodeRefused; return DecodeRefused(p_dec, blk); }

    std::vector<uint8_t> &buf = sys->scratch; buf.clear();
    if (sys->sendXps && !sys->xps.empty()) buf.insert(buf.end(), sys->xps.begin(), sys->xps.end());
    sys->sendXps = false;
    dvnal::AppendAnnexB(buf, blk->p_buffer, blk->i_buffer, sys->nalLen);

    if (!sys->started) {
        // Decide on the first access unit that holds a picture: Dolby Vision has an RPU NAL (type 62) in every one.
        if (dv::Pipeline::FirstVclType(buf.data(), buf.size()) < 0) { sys->sendXps = true; block_Release(blk); return VLCDEC_SUCCESS; }
        std::vector<uint8_t> rpu = dv::Pipeline::ExtractRpu(buf.data(), buf.size());
        sys->rpuProfile = dv::Pipeline::RpuProfile(rpu);
        if (rpu.empty()) {
            msg_Info(p_dec, "no Dolby Vision metadata in this HEVC stream, handing it back to the normal decoders");
            var_Create(p_dec, SKIP_VAR, VLC_VAR_BOOL);
            var_SetBool(p_dec, SKIP_VAR, true);
            return VLCDEC_RELOAD;                 // the block stays untouched and goes to the next decoder
        }
        if (!Start(p_dec)) { p_dec->pf_decode = DecodeRefused; return DecodeRefused(p_dec, blk); }
    }

    mtime_t pts = blk->i_pts > VLC_TS_INVALID ? blk->i_pts : blk->i_dts;
    mtime_t len = blk->i_length > 0 ? blk->i_length : 0;
    if (pts <= VLC_TS_INVALID) pts = sys->lastPts > VLC_TS_INVALID ? sys->lastPts + (len ? len : 1) : VLC_TS_0;
    sys->lastPts = pts;
    block_Release(blk);

    if (!sys->pipe.Push(buf.data(), buf.size(), pts * 10, len * 10)) {
        msg_Err(p_dec, "Dolby Vision pipeline stopped. Not falling back to HDR10.");
        p_dec->pf_decode = DecodeRefused;
        return DecodeRefused(p_dec, nullptr);
    }
    return Output(p_dec);
}

void Flush(decoder_t *p_dec)
{
    dv_sys *sys = Sys(p_dec);
    if (sys->started) sys->pipe.Flush();
    sys->sendXps = true; sys->lastPts = VLC_TS_INVALID;
}

} // namespace

static int Open(vlc_object_t *obj)
{
    decoder_t *p_dec = reinterpret_cast<decoder_t *>(obj);
    if (p_dec->fmt_in.i_cat != VIDEO_ES || p_dec->fmt_in.i_codec != VLC_CODEC_HEVC)
        return VLC_EGENERIC;
    if (!p_dec->obj.force && !var_InheritBool(p_dec, "dolbyvision"))
        return VLC_EGENERIC;
    /* Set by Decode() when this stream turned out to have no Dolby Vision metadata. */
    if (var_Type(p_dec, SKIP_VAR) != 0 && var_GetBool(p_dec, SKIP_VAR))
        return VLC_EGENERIC;

    dv_sys *sys = new (std::nothrow) dv_sys();
    if (!sys) return VLC_ENOMEM;
    sys->comInit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE));
    sys->mfInit = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET));
    dvnal::ParseHvcC(static_cast<const uint8_t *>(p_dec->fmt_in.p_extra), p_dec->fmt_in.i_extra, sys->xps, sys->nalLen);

    p_dec->p_sys = reinterpret_cast<decoder_sys_t *>(sys);
    p_dec->pf_decode = Decode;
    p_dec->pf_flush = Flush;
    msg_Dbg(p_dec, "Dolby Vision decoder attached, waiting for the first picture to see whether the stream carries Dolby Vision metadata");
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *obj)
{
    decoder_t *p_dec = reinterpret_cast<decoder_t *>(obj);
    dv_sys *sys = reinterpret_cast<dv_sys *>(p_dec->p_sys);
    if (sys->started)
        msg_Info(p_dec, "Dolby Vision decoder closing: %llu frames shown, %llu without their own RPU, %llu undecodable leading frames dropped",
                 (unsigned long long)sys->frames, (unsigned long long)sys->pipe.FramesWithoutRpu(), (unsigned long long)sys->pipe.Dropped());
    bool com = sys->comInit, mf = sys->mfInit;
    delete sys;
    if (mf) MFShutdown();
    if (com) CoUninitialize();
}
