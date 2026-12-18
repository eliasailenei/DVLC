// VLC 4 video decoder module: HEVC Dolby Vision through Dolby's own Windows engine.
//
//   VLC demux + packetizer -> [this module] -> VLC Direct3D11 video output
//   inside: Microsoft HEVC decoder MFT (GPU) -> DolbyVisionPlugin.dll MFT -> R10G10B10A2 PQ BT.2020 textures
//
// The module takes only streams that really carry Dolby Vision metadata. Other HEVC streams go back to
// the normal decoders. For Dolby Vision streams there is deliberately no HDR10 fallback: if the Dolby
// engine, the RPU or an HDR display is missing the module reports an error and shows nothing.
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_codec.h>
#include <vlc_picture.h>
#include <vlc_block.h>
#include <vlc_dialog.h>

#ifndef N_
# define N_(s) (s)
#endif

#include "d3d11_fmt.h"
#include "dvcore.h"
#include "dvnal.h"

#include <new>
#include <vector>

static int Open(vlc_object_t *);
static void Close(vlc_object_t *);

vlc_module_begin()
    set_shortname("Dolby Vision")
    set_description(N_("Dolby Vision decoder (Dolby engine, no HDR10 fallback)"))
    /* Above every stock HEVC decoder (the hardware one registers 10001). The module only keeps streams that
     * really carry Dolby Vision metadata and hands every other HEVC stream back to the normal decoders. */
    set_capability("video decoder", 10100)
    add_shortcut("dolbyvision", "dovi")
    set_subcategory(SUBCAT_INPUT_VCODEC)
    set_callbacks(Open, Close)
    add_bool("dolbyvision", true, N_("Dolby Vision through the Dolby engine"),
             N_("Play HEVC Dolby Vision with the Dolby Vision engine installed in Windows. There is no HDR10 fallback for such streams."))
vlc_module_end()

namespace {

struct dv_sys
{
    dv::Pipeline pipe;
    vlc_decoder_device *dec_dev = nullptr;
    d3d11_decoder_device_t *dev_sys = nullptr;
    vlc_video_context *vctx = nullptr;
    const d3d_format_t *cfg = nullptr;
    unsigned outW = 0, outH = 0;
    std::vector<uint8_t> xps;     // VPS/SPS/PPS from the container, as Annex B
    unsigned nalLen = 0;          // length-prefix size when the container uses hvcC, else 0
    bool sendXps = true;
    vlc_tick_t lastPts = VLC_TICK_INVALID;
    std::vector<uint8_t> scratch;
    bool comInit = false, mfInit = false;
    uint64_t frames = 0;
    bool refused = false, told = false;
    int rpuProfile = -1;          // vdr_rpu_profile of the first RPU
    bool started = false;         // the Dolby pipeline is running (the stream has been identified as Dolby Vision)
};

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

void ParseExtra(dv_sys *sys, const uint8_t *p, size_t n) { dvnal::ParseHvcC(p, n, sys->xps, sys->nalLen); }

int SetupOutput(decoder_t *p_dec, const dv::Frame &f)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    if (sys->vctx) { vlc_video_context_Release(sys->vctx); sys->vctx = nullptr; }
    sys->vctx = D3D11CreateVideoContext(sys->dec_dev, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_UNKNOWN);
    sys->cfg = D3D11_RenderFormat(DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_UNKNOWN, true);
    if (!sys->vctx || !sys->cfg) { msg_Err(p_dec, "cannot create a 10-bit RGB video context"); return VLC_EGENERIC; }

    const video_format_t &in = p_dec->fmt_in->video;
    video_format_t &v = p_dec->fmt_out.video;
    p_dec->fmt_out.i_codec = sys->cfg->fourcc;
    v.i_chroma = sys->cfg->fourcc;
    v.i_width = f.width; v.i_height = f.height;
    v.i_x_offset = 0; v.i_y_offset = 0;
    v.i_visible_width = f.visWidth; v.i_visible_height = f.visHeight;
    v.i_sar_num = in.i_sar_num ? in.i_sar_num : 1; v.i_sar_den = in.i_sar_den ? in.i_sar_den : 1;
    if (in.i_frame_rate && in.i_frame_rate_base) { v.i_frame_rate = in.i_frame_rate; v.i_frame_rate_base = in.i_frame_rate_base; }
    v.orientation = in.orientation;
    // What Dolby's engine hands back: PQ, BT.2020, full-range RGB, already mapped to this display.
    v.primaries = COLOR_PRIMARIES_BT2020;
    v.transfer = TRANSFER_FUNC_SMPTE_ST2084;
    v.space = COLOR_SPACE_BT2020;
    v.color_range = COLOR_RANGE_FULL;
    const dv::DisplayInfo &d = sys->pipe.Display();
    memset(&v.mastering, 0, sizeof(v.mastering)); memset(&v.lighting, 0, sizeof(v.lighting)); memset(&v.dovi, 0, sizeof(v.dovi));
    if (d.havePrim && d.maxLum > 1) {
        // Describe the signal as mastered for this display so nothing downstream tone-maps it again.
        auto q = [](float x) { return (uint16_t)(x * 50000.f + 0.5f); };
        v.mastering.primaries[0] = q(d.prim[2]); v.mastering.primaries[1] = q(d.prim[3]);   // G
        v.mastering.primaries[2] = q(d.prim[4]); v.mastering.primaries[3] = q(d.prim[5]);   // B
        v.mastering.primaries[4] = q(d.prim[0]); v.mastering.primaries[5] = q(d.prim[1]);   // R
        v.mastering.white_point[0] = q(d.prim[6]); v.mastering.white_point[1] = q(d.prim[7]);
        v.mastering.max_luminance = (uint32_t)(d.maxLum * 10000.f);
        v.mastering.min_luminance = (uint32_t)(d.minLum * 10000.f);
        v.lighting.MaxCLL = (uint16_t)d.maxLum; v.lighting.MaxFALL = (uint16_t)d.maxLum;
    }
    sys->outW = f.width; sys->outH = f.height;
    msg_Info(p_dec, "Dolby Vision output: %ux%u R10G10B10A2, PQ, BT.2020, mapped by the Dolby engine for a %.0f-nit display",
             f.visWidth, f.visHeight, d.maxLum);
    return VLC_SUCCESS;
}

picture_context_t *NewPicContext(decoder_t *p_dec, const dv::Frame &f)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    struct d3d11_pic_context *pc = static_cast<struct d3d11_pic_context *>(calloc(1, sizeof(*pc)));
    if (!pc) return nullptr;
    ID3D11Texture2D *tex[DXGI_MAX_SHADER_VIEW];
    for (int i = 0; i < DXGI_MAX_SHADER_VIEW; i++) tex[i] = f.tex.Get();
    ID3D11ShaderResourceView *srv[DXGI_MAX_SHADER_VIEW] = {};
    if (D3D11_AllocateResourceView(vlc_object_logger(p_dec), sys->dev_sys->d3d_dev.d3ddevice, sys->cfg, tex, 0, srv) != VLC_SUCCESS) {
        free(pc); return nullptr;
    }
    pc->s.copy = d3d11_pic_context_copy;
    pc->s.destroy = d3d11_pic_context_destroy;
    pc->s.vctx = vlc_video_context_Hold(sys->vctx);
    pc->picsys.slice_index = 0;
    pc->picsys.sharedHandle = INVALID_HANDLE_VALUE;
    for (int i = 0; i < DXGI_MAX_SHADER_VIEW; i++) { pc->picsys.texture[i] = f.tex.Get(); pc->picsys.renderSrc[i] = srv[i]; }
    AcquireD3D11PictureSys(&pc->picsys);          // takes its own references
    for (int i = 0; i < DXGI_MAX_SHADER_VIEW; i++) if (srv[i]) srv[i]->Release();
    return &pc->s;
}

int Output(decoder_t *p_dec)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    dv::Frame f;
    while (sys->pipe.Pull(f)) {
        if (!sys->vctx || f.width != sys->outW || f.height != sys->outH)
            if (SetupOutput(p_dec, f) != VLC_SUCCESS) return VLCDEC_ECRITICAL;
        if (decoder_UpdateVideoOutput(p_dec, sys->vctx)) { msg_Err(p_dec, "video output refused the Dolby Vision format"); return VLCDEC_ECRITICAL; }
        picture_context_t *ctx = NewPicContext(p_dec, f);
        if (!ctx) return VLCDEC_ECRITICAL;
        picture_t *pic = decoder_NewPicture(p_dec);
        if (!pic) { ctx->destroy(ctx); continue; }
        pic->context = ctx;
        pic->date = VLC_TICK_FROM_MSFTIME(f.pts);
        pic->b_progressive = true;
        decoder_QueueVideo(p_dec, pic);
        if (sys->frames++ == 0) msg_Info(p_dec, "first Dolby Vision frame delivered (RPU applied: %s)", f.hadRpu ? "yes" : "no");
    }
    return VLCDEC_SUCCESS;
}

#define SKIP_VAR "dolbyvision-not-dv"

bool Fail(decoder_t *p_dec, dv_sys *sys, const char *why)
{
    msg_Err(p_dec, "%s. Not falling back to HDR10: the video will not be shown.", why);
    sys->refused = true;
    return false;
}

// Called once the stream is known to be Dolby Vision: brings up the decoder and the Dolby engine.
bool Start(decoder_t *p_dec)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    sys->dec_dev = decoder_GetDecoderDevice(p_dec);
    if (!sys->dec_dev || sys->dec_dev->type != VLC_DECODER_DEVICE_D3D11VA) {
        return Fail(p_dec, sys, "Dolby Vision needs the Direct3D11 video output and hardware decoding device");
    }
    sys->dev_sys = GetD3D11OpaqueDevice(sys->dec_dev);
    if (!sys->dev_sys) return Fail(p_dec, sys, "no Direct3D11 device");

    const video_format_t &in = p_dec->fmt_in->video;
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
    if (!sys->pipe.Init(sys->dev_sys->d3d_dev.d3ddevice, nullptr, h)) {
        return Fail(p_dec, sys, "The Dolby Vision engine could not be started");
    }
    if (!sys->pipe.Display().hdrOn) {
        return Fail(p_dec, sys, "HDR is switched off for this display in Windows (Settings > Display), so Dolby Vision cannot be shown");
    }

    sys->started = true;
    msg_Info(p_dec, "Dolby Vision stream detected: Dolby engine only, no HDR10 fallback (hvcC length size %u, %zu bytes of parameter sets)",
             sys->nalLen, sys->xps.size());
    return true;
}

// Once this module has identified a Dolby Vision stream it never hands the stream to another decoder, because that
// decoder would show the HDR10 base layer. A failure here means an error message and no picture.
static int DecodeRefused(decoder_t *p_dec, vlc_frame_t *blk)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    if (blk) block_Release(blk);
    if (!sys->told) {
        sys->told = true;
        vlc_dialog_display_error(p_dec, "Dolby Vision", "%s",
            "Dolby Vision playback could not start, and HDR10 fallback is switched off on purpose. See the VLC log (dolbyvision) for the reason.");
    }
    return VLCDEC_ECRITICAL;
}

int Decode(decoder_t *p_dec, vlc_frame_t *blk)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    if (!blk) {
        if (!sys->started) return VLCDEC_SUCCESS;
        d3d11_device_lock(&sys->dev_sys->d3d_dev); sys->pipe.Drain(); d3d11_device_unlock(&sys->dev_sys->d3d_dev); return Output(p_dec);
    }
    if (blk->i_flags & BLOCK_FLAG_CORRUPTED) { block_Release(blk); return VLCDEC_SUCCESS; }
    if (sys->started && sys->pipe.Failed()) { p_dec->pf_decode = DecodeRefused; return DecodeRefused(p_dec, blk); }

    std::vector<uint8_t> &buf = sys->scratch; buf.clear();
    if (sys->sendXps && !sys->xps.empty()) buf.insert(buf.end(), sys->xps.begin(), sys->xps.end());
    sys->sendXps = false;
    const uint8_t *p = blk->p_buffer; size_t n = blk->i_buffer;
    if (dvnal::IsLengthPrefixed(p, n, sys->nalLen)) {
        size_t pos = 0;
        while (pos + sys->nalLen <= n) {
            size_t len = 0; for (unsigned i = 0; i < sys->nalLen; i++) len = (len << 8) | p[pos + i];
            pos += sys->nalLen; dvnal::AppendNal(buf, p + pos, len); pos += len;
        }
    } else buf.insert(buf.end(), p, p + n);

    if (!sys->started) {
        // Decide on the first access unit that holds a picture: Dolby Vision has an RPU NAL (type 62) in every one.
        if (dv::Pipeline::FirstVclType(buf.data(), buf.size()) < 0) { sys->sendXps = true; block_Release(blk); return VLCDEC_SUCCESS; }
        std::vector<uint8_t> rpu = dv::Pipeline::ExtractRpu(buf.data(), buf.size());
        sys->rpuProfile = dv::Pipeline::RpuProfile(rpu);
        if (rpu.empty()) {
            msg_Info(p_dec, "no Dolby Vision metadata in this HEVC stream, handing it back to the normal decoders");
            var_Create(p_dec, SKIP_VAR, VLC_VAR_BOOL);
            var_SetBool(p_dec, SKIP_VAR, true);
            return VLCDEC_RELOAD;                 // the frame stays untouched and goes to the next decoder
        }
        if (!Start(p_dec)) { p_dec->pf_decode = DecodeRefused; return DecodeRefused(p_dec, blk); }
    }

    vlc_tick_t pts = blk->i_pts != VLC_TICK_INVALID ? blk->i_pts : blk->i_dts;
    vlc_tick_t len = blk->i_length > 0 ? blk->i_length : 0;
    if (pts == VLC_TICK_INVALID) pts = sys->lastPts != VLC_TICK_INVALID ? sys->lastPts + (len ? len : 1) : VLC_TICK_0;
    sys->lastPts = pts;
    block_Release(blk);

    d3d11_device_lock(&sys->dev_sys->d3d_dev);
    bool ok = sys->pipe.Push(buf.data(), buf.size(), MSFTIME_FROM_VLC_TICK(pts), MSFTIME_FROM_VLC_TICK(len));
    d3d11_device_unlock(&sys->dev_sys->d3d_dev);
    if (!ok) {
        msg_Err(p_dec, "Dolby Vision pipeline stopped. Not falling back to HDR10.");
        p_dec->pf_decode = DecodeRefused;
        return DecodeRefused(p_dec, nullptr);
    }
    return Output(p_dec);
}

void Flush(decoder_t *p_dec)
{
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    if (sys->started) sys->pipe.Flush();
    sys->sendXps = true; sys->lastPts = VLC_TICK_INVALID;
}

void Destroy(dv_sys *sys)
{
    vlc_video_context *vctx = sys->vctx; vlc_decoder_device *dev = sys->dec_dev;
    bool com = sys->comInit, mf = sys->mfInit;
    delete sys;                                   // releases the MFTs before the device goes away
    if (vctx) vlc_video_context_Release(vctx);
    if (dev) vlc_decoder_device_Release(dev);
    if (mf) MFShutdown();
    if (com) CoUninitialize();
}

} // namespace

static int Open(vlc_object_t *obj)
{
    decoder_t *p_dec = reinterpret_cast<decoder_t *>(obj);
    if (p_dec->fmt_in->i_cat != VIDEO_ES || p_dec->fmt_in->i_codec != VLC_CODEC_HEVC)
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

    ParseExtra(sys, static_cast<const uint8_t *>(p_dec->fmt_in->p_extra), p_dec->fmt_in->i_extra);

    p_dec->p_sys = sys;
    p_dec->pf_decode = Decode;
    p_dec->pf_flush = Flush;
    msg_Dbg(p_dec, "Dolby Vision decoder attached, waiting for the first picture to see whether the stream carries Dolby Vision metadata");
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *obj)
{
    decoder_t *p_dec = reinterpret_cast<decoder_t *>(obj);
    dv_sys *sys = static_cast<dv_sys *>(p_dec->p_sys);
    if (sys->started) msg_Info(p_dec, "Dolby Vision decoder closing: %llu frames shown, %llu without their own RPU, %llu undecodable leading frames dropped",
             (unsigned long long)sys->frames, (unsigned long long)sys->pipe.FramesWithoutRpu(), (unsigned long long)sys->pipe.Dropped());
    Destroy(sys);
}
