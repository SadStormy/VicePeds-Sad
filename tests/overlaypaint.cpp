// Paints what menushot wrote down, with ViceHook's own overlay code, over a stand-in for the game's picture.
// overlaypaint <width> <height> <drawing.txt> <out.png> [<drawing.txt> <out.png> ...]
#include "../external/vicehook/src/overlay.cpp"

#include <cstdarg>
#include <fstream>
#include <sstream>

void vhLog(const char*, ...) {}
const std::wstring& vhDir() {
    static std::wstring d = L".";
    return d;
}
std::atomic<bool> g_perfLog{false};
double perfMs() { return static_cast<double>(GetTickCount64()); }
bool frameInFrameNow() { return false; }
void framePicture(const uint32_t*, int, int, RECT, int, int) {}
void phonePictureSet(const uint32_t*, int, int) {}
VH_API int gameAtlas(int*, int*, int*, float*) { return -1; }
VH_API BOOL gameAtlasFont(int, char*, int, float*, float*) { return FALSE; }
VH_API int gameAtlasSdf(const char*, int*, int*, int*, float*, float*) { return -1; }
VH_API BOOL gameAtlasSdfGlyph(const char*, const char*, uint32_t, VhAtlasPlace*) { return FALSE; }
namespace ttpf {
bool open(const std::wstring&, std::string*) { return false; }
bool isOpen() { return false; }
uint64_t name64(const std::string&) { return 0; }
bool has(uint64_t) { return false; }
bool size(uint64_t, int*, int*) { return false; }
bool decode(uint64_t, Picture*, int, std::string*) { return false; }
bool inflateRaw(const uint8_t*, size_t, uint8_t*, size_t, std::string*) { return false; }
}  // namespace ttpf

int wmain(int argc, wchar_t** argv) {
    if (argc < 5) return 2;
    const int w = _wtoi(argv[1]), h = _wtoi(argv[2]);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 3;
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    IWICImagingFactory* wic = nullptr;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dw))) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return 3;
    IWICBitmap* target = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &target)) ||
        FAILED(d2d->CreateWicBitmapRenderTarget(target, props, &rt))) return 3;
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    for (int a = 3; a + 1 < argc; a += 2) {
        std::vector<Item> items;
        std::ifstream in(argv[a]);
        for (std::string line; std::getline(in, line);) {
            std::istringstream s(line);
            std::string kind, rest;
            Item it{};
            s >> kind >> it.x >> it.y >> it.w >> it.h >> it.rgba >> it.align;
            s.get();
            std::getline(s, rest);
            it.kind = kind == "r" ? RECT_ : kind == "t" ? TEXT_ : IMAGE_;
            if (it.kind == TEXT_) it.str = wide(rest.c_str());
            if (it.kind == IMAGE_) it.align = createTexture(rest.c_str());
            items.push_back(it);
        }
        rt->BeginDraw();
        for (int y = 0; y < h; y += 4) {  // a bright sky over sand, as the studio shows behind a character
            const float t = static_cast<float>(y) / static_cast<float>(h);
            ID2D1SolidColorBrush* b = nullptr;
            rt->CreateSolidColorBrush(D2D1::ColorF(.42f + .45f * t, .62f + .22f * t, .86f - .16f * t), &b);
            rt->FillRectangle(D2D1::RectF(0, static_cast<float>(y), static_cast<float>(w), static_cast<float>(y + 4)), b);
            b->Release();
        }
        paint(rt, dw, wic, items, w, h);
        if (FAILED(rt->EndDraw())) return 4;
        IWICStream* stream = nullptr;
        IWICBitmapEncoder* enc = nullptr;
        IWICBitmapFrameEncode* frame = nullptr;
        if (FAILED(wic->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(argv[a + 1], GENERIC_WRITE)) ||
            FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache)) ||
            FAILED(enc->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) || FAILED(frame->WriteSource(target, nullptr)) ||
            FAILED(frame->Commit()) || FAILED(enc->Commit())) return 5;
        frame->Release(), enc->Release(), stream->Release();
    }
    return 0;
}
