// Standalone test of the pipeline: dvproto <annexb.h265> <pts.txt> <outdir> [frames]
#include "dvcore.h"
#include <cstdio>
#include <cstdlib>
#include <chrono>
using namespace dv;

static void logcb(void *, int lvl, const char *m) { static const char *n[] = {"ERR", "WARN", "INFO", "DBG"}; printf("[%s] %s\n", n[lvl], m); fflush(stdout); }

static void Dump(ID3D11Device *dev, ID3D11DeviceContext *ctx, const Frame &f, const char *dir, int idx)
{
    D3D11_TEXTURE2D_DESC d; f.tex->GetDesc(&d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> st; if (FAILED(dev->CreateTexture2D(&d, nullptr, &st))) return;
    ctx->CopyResource(st.Get(), f.tex.Get());
    D3D11_MAPPED_SUBRESOURCE m; if (FAILED(ctx->Map(st.Get(), 0, D3D11_MAP_READ, 0, &m))) return;
    const int S = 4; int ow = d.Width / S, oh = d.Height / S; std::vector<uint8_t> rgb(ow * oh * 3);
    double sr = 0, sg = 0, sb = 0, sa = 0; int mx = 0; uint64_t hash = 1469598103934665603ULL;
    for (unsigned y = 0; y < d.Height; y += S) {
        const uint32_t *row = (const uint32_t *)((const uint8_t *)m.pData + (size_t)y * m.RowPitch);
        for (unsigned x = 0; x < d.Width; x += S) {
            uint32_t px = row[x]; int r = px & 1023, g = (px >> 10) & 1023, b = (px >> 20) & 1023;
            sr += r; sg += g; sb += b; sa += (px >> 30); if (r > mx) mx = r; if (g > mx) mx = g; if (b > mx) mx = b;
            hash = (hash ^ px) * 1099511628211ULL;
            uint8_t *o = &rgb[((y / S) * ow + x / S) * 3]; o[0] = r >> 2; o[1] = g >> 2; o[2] = b >> 2;
        }
    }
    ctx->Unmap(st.Get(), 0);
    double n = (double)ow * oh;
    printf("frame %d pts=%lld rpu=%d mean R/G/B = %.1f / %.1f / %.1f max=%d alpha=%.2f hash=%016llX\n", idx, (long long)f.pts, (int)f.hadRpu, sr / n, sg / n, sb / n, mx, sa / n, (unsigned long long)hash);
    char path[600]; snprintf(path, sizeof(path), "%s/proto_%04d.ppm", dir, idx);
    FILE *fp = fopen(path, "wb"); if (fp) { fprintf(fp, "P6\n%d %d\n255\n", ow, oh); fwrite(rgb.data(), 1, rgb.size(), fp); fclose(fp); }
}

int main(int argc, char **argv)
{
    if (argc < 4) { printf("usage: dvproto <annexb.h265> <pts.txt> <outdir> [frames]\n"); return 2; }
    int maxFrames = argc > 4 ? atoi(argv[4]) : 100;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); MFStartup(MF_VERSION, MFSTARTUP_FULL);
    std::vector<LONGLONG> ptsList; { FILE *pf = fopen(argv[2], "r"); double t; if (pf) { while (fscanf(pf, "%lf", &t) == 1) ptsList.push_back((LONGLONG)(t * 1e7 + 0.5)); fclose(pf); } }
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx; D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx);
    if (FAILED(hr)) { printf("D3D11CreateDevice 0x%08lx\n", (unsigned long)hr); return 1; }
    int rc = 0;
    {
        Pipeline p; p.SetLog(logcb, nullptr);
        StreamHints h; h.width = 3840; h.height = 2160;
        if (!p.Init(dev.Get(), nullptr, h)) return 1;
        FILE *f = fopen(argv[1], "rb"); if (!f) { printf("cannot open input\n"); return 1; }
        std::vector<uint8_t> data(96 << 20); size_t have = fread(data.data(), 1, data.size(), f); fclose(f);
        // split on access unit delimiters (NAL type 35)
        std::vector<size_t> aud;
        for (size_t i = 0; i + 4 < have; i++) if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1 && ((data[i + 3] >> 1) & 0x3f) == 35) aud.push_back(i > 0 && data[i - 1] == 0 ? i - 1 : i);
        printf("access units in buffer: %zu, pts entries: %zu\n", aud.size(), ptsList.size());
        auto t0 = std::chrono::steady_clock::now(); int outN = 0;
        for (size_t k = 0; k + 1 < aud.size() && outN < maxFrames; k++) {
            if (getenv("DV_SKIP12") && (k == 1 || k == 2)) continue;
            LONGLONG pts = k < ptsList.size() ? ptsList[k] : (LONGLONG)k * 417083;
            if (!p.Push(&data[aud[k]], aud[k + 1] - aud[k], pts, 417083)) { rc = 1; break; }
            Frame fr; while (p.Pull(fr)) { if (getenv("DV_TRACE")) printf("  in k=%zu pts=%lld -> out pts=%lld rpu=%d\n", k, (long long)pts, (long long)fr.pts, (int)fr.hadRpu); if (outN < 6 || outN % 24 == 0) Dump(dev.Get(), ctx.Get(), fr, argv[3], outN); outN++; }
        }
        if (!rc) { p.Drain(); Frame fr; while (p.Pull(fr)) outN++; }
        ctx->Flush();
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        printf("frames out: %d, without RPU: %llu, %.1f ms/frame (incl. readbacks)\n", outN, (unsigned long long)p.FramesWithoutRpu(), outN ? ms / outN : 0.0);
    }
    return rc;
}
