#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <cstring>
#include "Capture.h"

using Microsoft::WRL::ComPtr;

namespace cap
{
struct Screen::Impl
{
    HDC screen = nullptr, memory = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    void* bits = nullptr;
    int w = 0, h = 0;

    void release()
    {
        if (memory != nullptr) { SelectObject (memory, old); DeleteDC (memory); memory = nullptr; }
        if (bitmap != nullptr) { DeleteObject (bitmap); bitmap = nullptr; }
        if (screen != nullptr) { ReleaseDC (nullptr, screen); screen = nullptr; }
    }
};

Screen::Screen() : impl (new Impl()) {}
Screen::~Screen() { impl->release(); }
bool Screen::permitted() const { return true; }

const uint8_t* Screen::grab (int width, int height, bool fill, double ax, double ay, double aw, double ah)
{
    // real pixels even when Windows display scaling is above 100%
    SetThreadDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto& s = *impl;

    if (s.w != width || s.h != height || s.memory == nullptr)
    {
        s.release();
        s.screen = GetDC (nullptr);
        s.memory = CreateCompatibleDC (s.screen);
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        s.bitmap = CreateDIBSection (s.screen, &info, DIB_RGB_COLORS, &s.bits, nullptr, 0);
        if (s.bitmap == nullptr) { s.release(); return nullptr; }
        s.old = SelectObject (s.memory, s.bitmap);
        s.w = width;
        s.h = height;
    }

    const int fullW = GetSystemMetrics (SM_CXSCREEN), fullH = GetSystemMetrics (SM_CYSCREEN);
    const int left = (int) (ax * fullW), top = (int) (ay * fullH);
    int sw = (int) (aw * fullW), sh = (int) (ah * fullH);
    if (sw < 2 || sh < 2 || left < 0 || top < 0 || left > fullW - sw || top > fullH - sh) return nullptr;
    int sx = 0, sy = 0, cw = sw, ch = sh, dx = 0, dy = 0, dw = width, dh = height;

    if (fill)
    {
        if ((long long) sw * height > (long long) sh * width) { cw = sh * width / height; sx = (sw - cw) / 2; }
        else                                                  { ch = sw * height / width; sy = (sh - ch) / 2; }
    }
    else
    {
        if ((long long) sw * height > (long long) sh * width) { dh = width * sh / sw; dy = (height - dh) / 2; }
        else                                                  { dw = height * sw / sh; dx = (width - dw) / 2; }
    }

    if (cw < 1 || ch < 1 || dw < 1 || dh < 1) return nullptr;
    PatBlt (s.memory, 0, 0, width, height, BLACKNESS);
    SetStretchBltMode (s.memory, HALFTONE);
    SetBrushOrgEx (s.memory, 0, 0, nullptr);

    if (! StretchBlt (s.memory, dx, dy, dw, dh, s.screen, left + sx, top + sy, cw, ch, SRCCOPY))
        return nullptr;

    // BitBlt does not include the mouse pointer, so draw it into the frame
    CURSORINFO cursor = {};
    cursor.cbSize = sizeof (cursor);
    if (GetCursorInfo (&cursor) && cursor.flags == CURSOR_SHOWING)
    {
        ICONINFO icon = {};
        if (GetIconInfo (cursor.hCursor, &icon))
        {
            const double scale = (double) dw / (double) cw;
            const int x = dx + (int) ((cursor.ptScreenPos.x - (int) icon.xHotspot - left - sx) * scale);
            const int y = dy + (int) ((cursor.ptScreenPos.y - (int) icon.yHotspot - top - sy) * scale);
            const int size = (int) (GetSystemMetrics (SM_CXCURSOR) * (scale > 1.0 ? scale : 1.0));
            DrawIconEx (s.memory, x, y, cursor.hCursor, size, size, 0, nullptr, DI_NORMAL);
            if (icon.hbmMask != nullptr)  DeleteObject (icon.hbmMask);
            if (icon.hbmColor != nullptr) DeleteObject (icon.hbmColor);
        }
    }

    GdiFlush();
    return static_cast<const uint8_t*> (s.bits);
}

struct Video::Impl
{
    ComPtr<IMFSourceReader> reader;
    bool com = false, mf = false;
    UINT32 w = 0, h = 0;
    LONG stride = 0;
    double loopStart = 0.0, position = -1.0;

    void readFormat()
    {
        ComPtr<IMFMediaType> type;
        if (FAILED (reader->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, &type))) return;
        MFGetAttributeSize (type.Get(), MF_MT_FRAME_SIZE, &w, &h);
        UINT32 value = 0;
        stride = SUCCEEDED (type->GetUINT32 (MF_MT_DEFAULT_STRIDE, &value)) ? (LONG) value : (LONG) w * 4;
    }
};

Video::Video (const std::string& utf8Path) : impl (new Impl())
{
    auto& v = *impl;
    std::wstring path;
    if (! utf8Path.empty())
    {
        const int n = MultiByteToWideChar (CP_UTF8, 0, utf8Path.c_str(), -1, nullptr, 0);
        if (n > 1) { path.resize ((size_t) n - 1); MultiByteToWideChar (CP_UTF8, 0, utf8Path.c_str(), -1, &path[0], n); }
    }
    v.com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
    v.mf = SUCCEEDED (MFStartup (MF_VERSION));

    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFMediaType> type;
    if (FAILED (MFCreateAttributes (&attributes, 1))) return;
    attributes->SetUINT32 (MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (FAILED (MFCreateSourceReaderFromURL (path.c_str(), attributes.Get(), &v.reader))) return;
    if (FAILED (MFCreateMediaType (&type))) return;
    type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED (v.reader->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.Get())))
    {
        v.reader.Reset();
        return;
    }
    v.readFormat();
}

Video::~Video()
{
    impl->reader.Reset();
    if (impl->mf) MFShutdown();
    if (impl->com) CoUninitialize();
}

bool Video::read (double seconds, std::vector<uint8_t>& pixels, int& width, int& height)
{
    auto& v = *impl;
    if (v.reader == nullptr || v.position >= seconds - v.loopStart) return false;

    ComPtr<IMFSample> sample;
    // skip a few frames if we are behind
    for (int i = 0; i < 4 && v.position < seconds - v.loopStart; ++i)
    {
        DWORD flags = 0;
        LONGLONG time = 0;
        ComPtr<IMFSample> next;
        if (FAILED (v.reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &time, &next)))
            return false;
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
            v.readFormat();
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
        {
            PROPVARIANT start = {};
            start.vt = VT_I8;
            start.hVal.QuadPart = 0;
            v.reader->SetCurrentPosition (GUID_NULL, start);
            v.loopStart = seconds;
            v.position = -1.0;
            break;
        }
        if (next != nullptr) { sample = next; v.position = (double) time / 1.0e7; }
    }

    if (sample == nullptr || v.w == 0 || v.h == 0) return false;

    ComPtr<IMFMediaBuffer> buffer;
    BYTE* data = nullptr;
    DWORD length = 0;
    if (FAILED (sample->ConvertToContiguousBuffer (&buffer)) || FAILED (buffer->Lock (&data, nullptr, &length)))
        return false;

    const size_t row = (size_t) v.w * 4;
    const size_t step = (size_t) (v.stride < 0 ? -v.stride : v.stride);
    bool ok = step >= row && (size_t) length >= step * v.h;

    if (ok)
    {
        pixels.resize (row * v.h);
        for (UINT32 y = 0; y < v.h; ++y)
        {
            const UINT32 source = v.stride < 0 ? v.h - 1 - y : y;
            std::memcpy (pixels.data() + row * y, data + step * source, row);
        }
        width = (int) v.w;
        height = (int) v.h;
    }

    buffer->Unlock();
    return ok;
}
}
