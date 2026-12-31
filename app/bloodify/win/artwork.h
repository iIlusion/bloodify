#pragma once

#include <windows.h>
#include <objbase.h>
#include <immintrin.h>
#include <stdint.h>
#include <string.h>

// A 32-bit BMP for the system media controls. Its rows run from top to bottom.
__attribute__((target("avx2")))
static void pixels_bgra(uint8_t *b, const uint8_t *rgba, size_t n) {
    // Swap red and blue in eight pixels at a time and make alpha opaque.
    const __m256i rgba_to_bgr = _mm256_broadcastsi128_si256(_mm_setr_epi8(
        2, 1, 0, -1, 6, 5, 4, -1, 10, 9, 8, -1, 14, 13, 12, -1));
    const __m256i alpha = _mm256_set1_epi32((int)0xff000000u);
    size_t k = 0;
    for (; k + 32 <= n; k += 32) {
        __m256i x = _mm256_loadu_si256((const __m256i *)(rgba + k));
        x = _mm256_or_si256(_mm256_shuffle_epi8(x, rgba_to_bgr), alpha);
        _mm256_storeu_si256((__m256i *)(b + k), x);
    }
    for (; k < n; k += 4) {
        b[k] = rgba[k + 2];
        b[k + 1] = rgba[k + 1];
        b[k + 2] = rgba[k];
        b[k + 3] = 255;
    }
}

static void artwork_header(uint8_t *b, uint32_t side, DWORD bytes) {
    BITMAPFILEHEADER file = { .bfType = 0x4D42, .bfSize = bytes, .bfOffBits = 54 };
    BITMAPINFOHEADER info = { .biSize = 40, .biWidth = (LONG)side, .biHeight = -(LONG)side, .biPlanes = 1, .biBitCount = 32 };
    memcpy(b, &file, 14);
    memcpy(b + 14, &info, 40);
}

static IStream *artwork(const uint8_t *rgba, size_t n, uint32_t side) {
    // Include the header and all four bytes per pixel in a DWORD.
    if (!rgba || !side || side > 32767 || n != (size_t)side * side * 4) return NULL;
    DWORD bytes = (DWORD)n + 54;
    IStream *art = NULL;
    // Build directly in the block the stream will own. GlobalAlloc can
    // round up, so give the stream the exact length of the bitmap.
    HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!block) return NULL;
    uint8_t *b = GlobalLock(block);
    if (!b) { GlobalFree(block); return NULL; }
    artwork_header(b, side, bytes);
    pixels_bgra(b + 54, rgba, n);
    GlobalUnlock(block);
    if (FAILED(CreateStreamOnHGlobal(block, TRUE, &art))) {
        GlobalFree(block);
        return NULL;
    }
    if (FAILED(art->lpVtbl->SetSize(art, ((ULARGE_INTEGER){ .QuadPart = bytes })))) {
        art->lpVtbl->Release(art);
        return NULL;
    }
    return art;
}
