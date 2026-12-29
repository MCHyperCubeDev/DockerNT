// Decodes a video as Chrome does: Direct3D's video decoder writes into the layers of a texture, each frame that is to be seen is
// looked at, and one goes through the video processor.
#include <initguid.h>
#include <d3d11_1.h>
#include <dxva.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "decode_sample.h"

#define CK(x) do { HRESULT h_ = (x); if (FAILED(h_)) return printf("%s: %08lx\n", #x, h_), 1; } while (0)

static int letter(char c) { return c >= 'a' ? c - 'a' + 26 : c >= 'A' ? c - 'A' : c == '+' ? 62 : c == '/' ? 63 : c - '0' + 52; }
static unsigned char g_stream[sizeof kVp9Stream + sizeof kH264Stream + sizeof kAv1Stream];

static const GUID kAv1 = {0xb8be4ccb, 0xcf53, 0x46ba, {0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a}};  // DXVA_ModeAV1_VLD_Profile0

struct Video {
    const char* name;
    GUID profile;
    UINT raw, height;  // how a frame is told of, and how high it is with what is not to be seen
    const Step* steps;
    int count;
    const char* stream;
};

static HRESULT give(ID3D11VideoContext* c, ID3D11VideoDecoder* d, D3D11_VIDEO_DECODER_BUFFER_TYPE type, const void* data, UINT size) {
    UINT room = 0;
    void* p = 0;
    HRESULT h = c->GetDecoderBuffer(d, type, &room, &p);
    if (FAILED(h)) return h;
    if (room < size) return E_OUTOFMEMORY;
    memcpy(p, data, size);
    return c->ReleaseDecoderBuffer(d, type);
}

static int decode(const Video& video) {
    const char* kStream = video.stream;
    const UINT kHigh = video.height;
    const bool avc = video.raw == 2, av1 = !!IsEqualGUID(video.profile, kAv1);
    printf("%s\n", video.name);
    unsigned bits = 0;
    for (int i = 0; kStream[i] && kStream[i] != '='; ++i) {
        bits = bits << 6 | (unsigned)letter(kStream[i]);
        if (i & 3) g_stream[i / 4 * 3 + (i & 3) - 1] = (unsigned char)(bits >> (6 - 2 * (i & 3)));
    }
    ID3D11Device* d;
    ID3D11DeviceContext* c;
    CK(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, 0, 0, D3D11_SDK_VERSION, &d, 0, &c));
    ID3D11VideoDevice1* v;
    ID3D11VideoContext1* vc;
    CK(d->QueryInterface(__uuidof(ID3D11VideoDevice1), (void**)&v));
    CK(c->QueryInterface(__uuidof(ID3D11VideoContext1), (void**)&vc));
    bool there = false;
    for (UINT i = 0; i < v->GetVideoDecoderProfileCount(); ++i) {
        GUID g;
        CK(v->GetVideoDecoderProfile(i, &g));
        there |= !!IsEqualGUID(g, video.profile);
    }
    if (!there) return printf("no %s here\n", video.name), 2;
    UINT configs = 0;
    D3D11_VIDEO_DECODER_DESC large = {video.profile, 1920, 1088, DXGI_FORMAT_NV12}, dd = {video.profile, W, kHigh, DXGI_FORMAT_NV12};
    CK(v->GetVideoDecoderConfigCount(&large, &configs));
    D3D11_VIDEO_DECODER_CONFIG dc;
    CK(v->GetVideoDecoderConfig(&dd, 0, &dc));
    printf("%u ways to decode 1920x1088, raw %u\n", configs, dc.ConfigBitstreamRaw);
    if (dc.ConfigBitstreamRaw != video.raw) return 1;
    ID3D11VideoDecoder* decoder;
    CK(v->CreateVideoDecoder(&dd, &dc, &decoder));
    D3D11_TEXTURE2D_DESC t = {W, kHigh, 1, LAYERS, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_SHARED};
    ID3D11Texture2D *pictures, *staging, *shown, *read;
    CK(d->CreateTexture2D(&t, 0, &pictures));
    t.ArraySize = 1, t.Usage = D3D11_USAGE_STAGING, t.BindFlags = 0, t.CPUAccessFlags = D3D11_CPU_ACCESS_READ, t.MiscFlags = 0;
    CK(d->CreateTexture2D(&t, 0, &staging));
    ID3D11VideoDecoderOutputView* to[LAYERS];
    for (UINT i = 0; i < LAYERS; ++i) {
        D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC o = {video.profile, D3D11_VDOV_DIMENSION_TEXTURE2D};
        o.Texture2D.ArraySlice = i;
        CK(v->CreateVideoDecoderOutputView(pictures, &o, &to[i]));
    }

    int good = 0, all = 0, last = 0;
    const unsigned char *at = g_stream, *matrices = at;
    if (avc) at += sizeof(DXVA_Qmatrix_H264);
    for (int step = 0; step < video.count; ++step) {
        const Step& s = video.steps[step];
        if (s.bytes) {
            CK(vc->DecoderBeginFrame(decoder, to[s.layer], 0, 0));
            D3D11_VIDEO_DECODER_BUFFER_DESC b[4] = {};
            UINT given = 0;
            auto add = [&](D3D11_VIDEO_DECODER_BUFFER_TYPE type, const void* data, UINT size) {
                b[given].BufferType = type, b[given++].DataSize = size;
                return give(vc, decoder, type, data, size);
            };
            DXVA_Slice_VPx_Short slices[8] = {{0, (UINT)s.bytes, 0}};  // the same as DXVA_Slice_H264_Short
            UINT count = 1;
            if (avc) {
                DXVA_PicParams_H264 p = {};
                const UINT known = offsetof(DXVA_PicParams_H264, Reserved8BitsB);
                memcpy(&p, at, known);
                p.CurrPic.Index7Bits = (UCHAR)s.layer;
                at += known, count = 0;
                CK(add(D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, &p, sizeof p));
                CK(add(D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX, matrices, sizeof(DXVA_Qmatrix_H264)));
                for (UINT i = 0; i + 3 < (UINT)s.bytes; ++i) {
                    if (at[i] || at[i + 1] || at[i + 2] != 1) continue;
                    if (count) slices[count - 1].SliceBytesInBuffer = i - slices[count - 1].BSNALunitDataLocation;
                    slices[count++] = {i, s.bytes - i, 0};
                }
            } else if (av1) {
                const UINT known = 912;  // DXVA_PicParams_AV1
                CK(add(D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, at, known));
                at += known;
            } else {
                DXVA_PicParams_VP9 p = {};
                p.CurrPic.Index7Bits = (UCHAR)s.layer, p.width = W, p.height = H, p.StatusReportFeedbackNumber = 1;
                CK(add(D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, &p, sizeof p));
            }
            const UINT tile[4] = {0, (UINT)s.bytes, 0, 0xFF};  // DXVA_Tile_AV1
            CK(av1 ? add(D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, tile, sizeof tile) : add(D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, slices, count * sizeof *slices));
            CK(add(D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, at, s.bytes));
            CK(vc->SubmitDecoderBuffers(decoder, given, b));
            CK(vc->DecoderEndFrame(decoder));
            at += s.bytes;
            continue;
        }
        c->CopySubresourceRegion(staging, 0, 0, 0, 0, pictures, last = s.layer, 0);
        D3D11_MAPPED_SUBRESOURCE m;
        CK(c->Map(staging, 0, D3D11_MAP_READ, 0, &m));
        unsigned sum = 0x811C9DC5;
        for (UINT y = 0; y < kHigh * 3 / 2; ++y)
            for (UINT x = 0; x < W && (y < H || (y >= kHigh && y < kHigh + H / 2)); ++x) sum = (sum ^ ((unsigned char*)m.pData)[y * m.RowPitch + x]) * 0x01000193;
        c->Unmap(staging, 0);
        if (sum != s.sum) printf("  picture %d is another: %08x, not %08x\n", all, sum, s.sum);
        good += sum == s.sum, ++all;
    }
    printf("decoded: %d of %d pictures are right\n", good, all);

    // The last one, to RGB and half as large.
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC k = {D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, {60, 1}, W, H, {60, 1}, W / 2, H / 2, D3D11_VIDEO_USAGE_PLAYBACK_NORMAL};
    ID3D11VideoProcessorEnumerator* e;
    ID3D11VideoProcessor* p;
    CK(v->CreateVideoProcessorEnumerator(&k, &e));
    UINT in = 0, out = 0;
    CK(e->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &in));
    CK(e->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &out));
    CK(v->CreateVideoProcessor(e, 0, &p));
    t.Width = W / 2, t.Height = H / 2, t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    CK(d->CreateTexture2D(&t, 0, &read));
    t.Usage = D3D11_USAGE_DEFAULT, t.CPUAccessFlags = 0, t.BindFlags = D3D11_BIND_RENDER_TARGET;
    CK(d->CreateTexture2D(&t, 0, &shown));
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC id = {0, D3D11_VPIV_DIMENSION_TEXTURE2D};
    id.Texture2D.ArraySlice = (UINT)last;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od = {D3D11_VPOV_DIMENSION_TEXTURE2D};
    D3D11_VIDEO_PROCESSOR_STREAM stream = {TRUE};
    ID3D11VideoProcessorOutputView* ov;
    CK(v->CreateVideoProcessorInputView(pictures, e, &id, &stream.pInputSurface));
    CK(v->CreateVideoProcessorOutputView(shown, e, &od, &ov));
    vc->VideoProcessorSetStreamAutoProcessingMode(p, 0, FALSE);
    vc->VideoProcessorSetStreamColorSpace1(p, 0, DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601);
    vc->VideoProcessorSetOutputColorSpace1(p, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    RECT whole = {0, 0, W / 2, H / 2}, from = {0, 0, W, H};
    vc->VideoProcessorSetOutputTargetRect(p, TRUE, &whole);
    vc->VideoProcessorSetStreamDestRect(p, 0, TRUE, &whole);
    vc->VideoProcessorSetStreamSourceRect(p, 0, TRUE, &from);
    CK(vc->VideoProcessorBlt(p, ov, 0, 1, &stream));
    // What it should be, by the picture itself: BT.601 with the range of video.
    D3D11_MAPPED_SUBRESOURCE m, n;
    c->CopyResource(read, shown);
    CK(c->Map(read, 0, D3D11_MAP_READ, 0, &m));
    CK(c->Map(staging, 0, D3D11_MAP_READ, 0, &n));
    int worst = 0;
    for (int y = 1; y < H / 2 - 1; ++y)
        for (int x = 1; x < W / 2 - 1; ++x) {
            const unsigned char *g = (unsigned char*)m.pData + y * m.RowPitch + x * 4, *q = (unsigned char*)n.pData + 2 * y * n.RowPitch + 2 * x, *w = (unsigned char*)n.pData + (kHigh + y) * n.RowPitch + 2 * x;
            double l = ((q[0] + q[1] + q[n.RowPitch] + q[n.RowPitch + 1]) / 4. - 16) * 255 / 219, cb = (w[0] - 128) * 255 / 224., cr = (w[1] - 128) * 255 / 224.;
            double want[3] = {l + 1.772 * cb, l - .344136 * cb - .714136 * cr, l + 1.402 * cr};
            for (int i = 0; i < 3; ++i) {
                double f = want[i] < 0 ? 0 : want[i] > 255 ? 255 : want[i];
                int off = (int)(f > g[i] ? f - g[i] : g[i] - f);
                if (off > worst) worst = off;
            }
        }
    printf("converted: formats %u and %u, at most %d off\n", in, out, worst);
    decoder->Release();
    CK(d->GetDeviceRemovedReason());
    return !(good == all && configs && worst <= 2);
}

int main() {
    setvbuf(stdout, 0, _IONBF, 0);
    const Video videos[] = {{"VP9", D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0, 1, H, kVp9Steps, ARRAYSIZE(kVp9Steps), kVp9Stream},
                            {"H.264", D3D11_DECODER_PROFILE_H264_VLD_NOFGT, 2, (H + 15) & ~15, kH264Steps, ARRAYSIZE(kH264Steps), kH264Stream},
                            {"AV1", kAv1, 1, H, kAv1Steps, ARRAYSIZE(kAv1Steps), kAv1Stream}};
    int wrong = 0;
    for (auto& v : videos) {
        const int failed = decode(v);
        printf("%s by the browser: %s\n", v.name, failed ? "WRONG" : "right");
        wrong |= failed;
    }
    return wrong;
}
