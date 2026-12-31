// Conversion, exact stream length and the WinRT adapter used by the media panel.
// clang -std=c23 -Oz -DWIN32_LEAN_AND_MEAN -DCOBJMACROS tests/artwork.c -lole32 -lshcore
#include "../artwork.h"
#include <assert.h>
#include <stdlib.h>

static const GUID id_stream = { 0x905a0fe1, 0xbc53, 0x11df, { 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda } };
STDAPI CreateRandomAccessStreamOverStream(IStream *stream, int options, REFIID riid, void **ppv);

static void check(uint32_t side) {
    size_t n = (size_t)side * side * 4;
    uint8_t *in = malloc(n), *out = malloc(n + 60);
    assert(in && out);
    for (size_t i = 0; i < n; ++i) in[i] = (i * 113u + i / 127) & 255;
    assert(!artwork(NULL, 0, 0));
    assert(!artwork(in, (size_t)32768 * 32768 * 4, 32768));
    assert(!artwork(in, n - 1, side));
    IStream *art = artwork(in, n, side);
    assert(art);
    ULONG got = 0;
    // A read past the end must not expose any bytes added by GlobalAlloc.
    assert(SUCCEEDED(art->lpVtbl->Read(art, out, (ULONG)n + 60, &got)) && got == n + 54);
    BITMAPFILEHEADER f;
    BITMAPINFOHEADER i;
    memcpy(&f, out, 14);
    memcpy(&i, out + 14, 40);
    assert(f.bfType == 0x4d42 && f.bfOffBits == 54 && f.bfSize == n + 54);
    assert(i.biWidth == (LONG)side && i.biHeight == -(LONG)side && i.biBitCount == 32);
    for (size_t k = 0; k < n; k += 4) {
        assert(out[k + 54] == in[k + 2] && out[k + 55] == in[k + 1]);
        assert(out[k + 56] == in[k] && out[k + 57] == 255);
    }
    assert(SUCCEEDED(art->lpVtbl->Seek(art, ((LARGE_INTEGER){.QuadPart=0}), STREAM_SEEK_SET, NULL)));
    IUnknown *other = NULL;
    HRESULT hr = CreateRandomAccessStreamOverStream(art, 0, &id_stream, (void **)&other);
    assert(SUCCEEDED(hr) && other);
    art->lpVtbl->Release(art);
    other->lpVtbl->Release(other);
    free(out);
    free(in);
}

int main(void) {
    assert(SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)));
    const uint32_t sides[] = { 1, 2, 3, 4, 8, 13, 48, 96, 208, 415, 416, 417 };
    for (size_t i = 0; i < sizeof sides / sizeof *sides; i++) check(sides[i]);
    CoUninitialize();
    return 0;
}
