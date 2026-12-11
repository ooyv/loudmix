// Loudmix - decode soundboard files (mp3/wav/m4a/wma/flac/ogg*) with Windows Media Foundation
#include "common.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

// Media Foundation is loaded on demand so Loudmix still starts on Windows "N" editions without it.
typedef HRESULT(WINAPI* PFN_MFStartup)(ULONG, DWORD);
typedef HRESULT(WINAPI* PFN_MFCreateMediaType)(IMFMediaType**);
typedef HRESULT(WINAPI* PFN_MFCreateSourceReaderFromURL)(LPCWSTR, IMFAttributes*, IMFSourceReader**);
static PFN_MFCreateMediaType pMFCreateMediaType;
static PFN_MFCreateSourceReaderFromURL pMFCreateSourceReaderFromURL;

static bool LoadMf() {
    HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!plat || !rw) { Log("Media Foundation not available (Windows N edition?)"); return false; }
    auto start = (PFN_MFStartup)(void*)GetProcAddress(plat, "MFStartup");
    pMFCreateMediaType = (PFN_MFCreateMediaType)(void*)GetProcAddress(plat, "MFCreateMediaType");
    pMFCreateSourceReaderFromURL = (PFN_MFCreateSourceReaderFromURL)(void*)GetProcAddress(rw, "MFCreateSourceReaderFromURL");
    return start && pMFCreateMediaType && pMFCreateSourceReaderFromURL && SUCCEEDED(start(MF_VERSION, MFSTARTUP_LITE));
}

bool DecodeAudioFile(const std::wstring& path, std::vector<float>& out, int maxSeconds) {
    static bool started = LoadMf();
    if (!started) return false;
    IMFSourceReader* rd = nullptr;
    if (FAILED(pMFCreateSourceReaderFromURL(path.c_str(), nullptr, &rd))) return false;
    const DWORD kAudio = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    rd->SetStreamSelection(kAudio, TRUE);

    // Ask for 48 kHz float stereo; fall back to float at the file's own rate.
    IMFMediaType* t = nullptr;
    pMFCreateMediaType(&t);
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
    t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 8);
    t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * 8);
    HRESULT hr = rd->SetCurrentMediaType(kAudio, nullptr, t);
    t->Release();
    if (FAILED(hr)) {
        pMFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        hr = rd->SetCurrentMediaType(kAudio, nullptr, t);
        t->Release();
        if (FAILED(hr)) { rd->Release(); return false; }
    }
    UINT32 ch = 2, sr = kRate;
    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(rd->GetCurrentMediaType(kAudio, &cur))) {
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr);
        cur->Release();
    }
    if (!ch || !sr) { rd->Release(); return false; }

    std::vector<float> raw;
    const size_t limit = (size_t)maxSeconds * sr * ch;
    for (;;) {
        DWORD flags = 0;
        IMFSample* s = nullptr;
        if (FAILED(rd->ReadSample(kAudio, 0, nullptr, &flags, nullptr, &s))) break;
        if (s) {
            IMFMediaBuffer* b = nullptr;
            if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
                BYTE* p = nullptr;
                DWORD len = 0;
                if (SUCCEEDED(b->Lock(&p, nullptr, &len))) {
                    raw.insert(raw.end(), (float*)p, (float*)p + len / sizeof(float));
                    b->Unlock();
                }
                b->Release();
            }
            s->Release();
        }
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) || raw.size() >= limit) break;
    }
    rd->Release();
    if (raw.size() > limit) raw.resize(limit);
    size_t frames = raw.size() / ch;
    if (!frames) return false;

    // to stereo
    std::vector<float> st(frames * 2);
    for (size_t i = 0; i < frames; i++) {
        float l = raw[i * ch], r = ch > 1 ? raw[i * ch + 1] : l;
        st[2 * i] = l;
        st[2 * i + 1] = r;
    }
    // to 48 kHz (linear) if Media Foundation did not resample for us
    if (sr != (UINT32)kRate) {
        size_t outFrames = (size_t)((double)frames * kRate / sr);
        out.resize(outFrames * 2);
        double step = (double)sr / kRate;
        for (size_t i = 0; i < outFrames; i++) {
            double pos = i * step;
            size_t k = (size_t)pos;
            float f = (float)(pos - k);
            size_t k2 = std::min(k + 1, frames - 1);
            for (int c = 0; c < 2; c++) out[2 * i + c] = st[2 * k + c] + (st[2 * k2 + c] - st[2 * k + c]) * f;
        }
    } else {
        out.swap(st);
    }
    return true;
}
