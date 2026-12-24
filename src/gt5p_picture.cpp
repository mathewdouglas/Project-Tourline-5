/* The picture key (F12, or controller buttons): the game's picture as a PNG in Pictures\Tourline 5, at the
 * resolution the game is drawn at and without the port's own overlays. GT5P_PICTURE_DIR: another folder.
 *
 * The renderer copies the finished picture (rsx_d3d12_request_picture) and hands it over on a thread of its
 * own some frames later, so writing the file never holds up the game. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <wincodec.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <string>
#include <vector>
#pragma comment(lib, "windowscodecs.lib")

extern "C" {
int rsx_d3d12_request_picture(void (*done)(const void* rgba, unsigned w, unsigned h, unsigned pitch, unsigned shown_w));
void gt5p_key_toast(const char* msg);
}

namespace {

std::wstring folder()
{
    wchar_t e[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"GT5P_PICTURE_DIR", e, MAX_PATH);
    if (n && n < MAX_PATH) { SHCreateDirectoryExW(nullptr, e, nullptr); return e; }
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, KF_FLAG_CREATE, nullptr, &p)) && p) dir = std::wstring(p) + L"\\Tourline 5";
    CoTaskMemFree(p);
    if (!dir.empty()) CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

/* A name that is not taken: two pictures in one second get a number. */
std::wstring file_name(const std::wstring& dir)
{
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t b[64];
    swprintf(b, 64, L"\\GT5 %04d-%02d-%02d %02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    for (int i = 1; i < 100; i++) {
        const std::wstring f = dir + b + (i > 1 ? L" (" + std::to_wstring(i) + L")" : L"") + L".png";
        if (GetFileAttributesW(f.c_str()) == INVALID_FILE_ATTRIBUTES) return f;
    }
    return {};
}

template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T* operator->() const { return p; }
};

/* One row, BGR, sw wide: ultrawide pictures are drawn squeezed and widened here (four columns, Catmull-Rom). */
void make_row(const uint8_t* q, unsigned w, uint8_t* out, unsigned sw)
{
    for (unsigned x = 0; x < sw; x++) {
        if (sw == w) { out[x * 3] = q[x * 4 + 2]; out[x * 3 + 1] = q[x * 4 + 1]; out[x * 3 + 2] = q[x * 4]; continue; }
        const float p = (x + 0.5f) * w / sw - 0.5f, fl = floorf(p), t = p - fl;
        const float k[4] = { t * (-0.5f + t * (1.0f - 0.5f * t)), 1.0f + t * t * (1.5f * t - 2.5f),
                             t * (0.5f + t * (2.0f - 1.5f * t)), t * t * (0.5f * t - 0.5f) };
        for (int c = 0; c < 3; c++) {
            float v = 0.5f;
            for (int i = 0; i < 4; i++) {
                int at = (int)fl - 1 + i;
                at = at < 0 ? 0 : at >= (int)w ? (int)w - 1 : at;
                v += k[i] * q[at * 4 + 2 - c];
            }
            out[x * 3 + c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}

HRESULT write_png(const wchar_t* path, const uint8_t* rgba, unsigned w, unsigned h, unsigned pitch, unsigned sw)
{
    Com<IWICImagingFactory> f; Com<IWICStream> s; Com<IWICBitmapEncoder> e; Com<IWICBitmapFrameEncode> fr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f.p));
    if (SUCCEEDED(hr)) hr = f->CreateStream(&s.p);
    if (SUCCEEDED(hr)) hr = s->InitializeFromFilename(path, GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e.p);
    if (SUCCEEDED(hr)) hr = e->Initialize(s.p, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = e->CreateNewFrame(&fr.p, nullptr);
    if (SUCCEEDED(hr)) hr = fr->Initialize(nullptr);
    if (SUCCEEDED(hr)) hr = fr->SetSize(sw, h);
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;     /* the game's alpha means nothing in a picture */
    if (SUCCEEDED(hr)) hr = fr->SetPixelFormat(&pf);
    if (SUCCEEDED(hr) && !IsEqualGUID(pf, GUID_WICPixelFormat24bppBGR)) hr = E_FAIL;
    std::vector<uint8_t> row((size_t)sw * 3);
    for (unsigned y = 0; y < h && SUCCEEDED(hr); y++) {
        make_row(rgba + (size_t)y * pitch, w, row.data(), sw);
        hr = fr->WritePixels(1, (UINT)row.size(), (UINT)row.size(), row.data());
    }
    if (SUCCEEDED(hr)) hr = fr->Commit();
    if (SUCCEEDED(hr)) hr = e->Commit();
    return hr;
}

void done(const void* rgba, unsigned w, unsigned h, unsigned pitch, unsigned shown_w)
{
    HRESULT hr = E_FAIL;
    std::wstring f;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const std::wstring dir = folder();
    if (rgba && !dir.empty()) {
        f = file_name(dir);
        if (!f.empty()) hr = write_png(f.c_str(), (const uint8_t*)rgba, w, h, pitch, shown_w);
        if (FAILED(hr) && !f.empty()) DeleteFileW(f.c_str());        /* our own half-written file */
    }
    if (SUCCEEDED(co)) CoUninitialize();
    fprintf(stderr, "[picture] %ux%u, shown %u wide: %s 0x%08lX\n", w, h, shown_w, SUCCEEDED(hr) ? "saved" : "not saved", (unsigned long)hr);
    char msg[96];
    if (SUCCEEDED(hr)) snprintf(msg, sizeof msg, "Picture saved (%ux%u)", shown_w, h);
    else snprintf(msg, sizeof msg, "The picture could not be saved");
    gt5p_key_toast(msg);
}

}  // namespace

extern "C" void gt5p_picture_take(void) { rsx_d3d12_request_picture(done); }
