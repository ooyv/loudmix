// Loudmix - decode soundboard files (mp3/wav/m4a/wma/flac/ogg*) with Windows Media Foundation,
// and encode clips to AAC (.m4a) with it
#include "common.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

// Media Foundation is loaded on demand so Loudmix still starts on Windows "N" editions without it.
typedef HRESULT(WINAPI* PFN_MFStartup)(ULONG, DWORD);
typedef HRESULT(WINAPI* PFN_MFCreateMediaType)(IMFMediaType**);
typedef HRESULT(WINAPI* PFN_MFCreateSourceReaderFromURL)(LPCWSTR, IMFAttributes*, IMFSourceReader**);
typedef HRESULT(WINAPI* PFN_MFCreateSinkWriterFromURL)(LPCWSTR, IMFByteStream*, IMFAttributes*, IMFSinkWriter**);
typedef HRESULT(WINAPI* PFN_MFCreateMemoryBuffer)(DWORD, IMFMediaBuffer**);
typedef HRESULT(WINAPI* PFN_MFCreateSample)(IMFSample**);
static PFN_MFCreateMediaType pMFCreateMediaType;
static PFN_MFCreateSourceReaderFromURL pMFCreateSourceReaderFromURL;
static PFN_MFCreateSinkWriterFromURL pMFCreateSinkWriterFromURL;
static PFN_MFCreateMemoryBuffer pMFCreateMemoryBuffer;
static PFN_MFCreateSample pMFCreateSample;

static bool LoadMf() {
    HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!plat || !rw) { Log("Media Foundation not available (Windows N edition?)"); return false; }
    auto start = (PFN_MFStartup)(void*)GetProcAddress(plat, "MFStartup");
    pMFCreateMediaType = (PFN_MFCreateMediaType)(void*)GetProcAddress(plat, "MFCreateMediaType");
    pMFCreateSourceReaderFromURL = (PFN_MFCreateSourceReaderFromURL)(void*)GetProcAddress(rw, "MFCreateSourceReaderFromURL");
    pMFCreateSinkWriterFromURL = (PFN_MFCreateSinkWriterFromURL)(void*)GetProcAddress(rw, "MFCreateSinkWriterFromURL");
    pMFCreateMemoryBuffer = (PFN_MFCreateMemoryBuffer)(void*)GetProcAddress(plat, "MFCreateMemoryBuffer");
    pMFCreateSample = (PFN_MFCreateSample)(void*)GetProcAddress(plat, "MFCreateSample");
    return start && pMFCreateMediaType && pMFCreateSourceReaderFromURL && SUCCEEDED(start(MF_VERSION, MFSTARTUP_LITE));
}

static bool MfReady() { static bool started = LoadMf(); return started; }

bool DecodeAudioFile(const std::wstring& path, std::vector<float>& out, int maxSeconds) {
    const bool started = MfReady();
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

// ------------------------------------------------------------------ encoding (clips)
static bool WriteWav(const std::wstring& path, const float* st, size_t frames) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    uint32_t data = (uint32_t)(frames * 4), sz = 36 + data, sr = kRate, br = kRate * 4, c16 = 16;
    uint16_t pcm = 1, ch = 2, al = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&sz, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&c16, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&al, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    std::vector<int16_t> b(8192);
    for (size_t i = 0; i < frames * 2; i += b.size()) {
        size_t m = std::min(b.size(), frames * 2 - i);
        for (size_t k = 0; k < m; k++) b[k] = (int16_t)lrintf(Clamp(st[i + k], -1.0f, 1.0f) * 32767.0f);
        fwrite(b.data(), 2, m, f);
    }
    bool ok = ferror(f) == 0;
    fclose(f);
    return ok;
}

static bool WriteM4a(const std::wstring& path, const float* st, size_t frames) {
    if (!MfReady() || !pMFCreateSinkWriterFromURL || !pMFCreateMemoryBuffer || !pMFCreateSample) return false;
    IMFSinkWriter* w = nullptr;
    if (FAILED(pMFCreateSinkWriterFromURL(path.c_str(), nullptr, nullptr, &w))) return false;
    bool ok = false;
    DWORD idx = 0;
    IMFMediaType *out = nullptr, *in = nullptr;
    pMFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
    out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
    out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    out->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);  // 192 kbit/s
    pMFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
    in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * 4);
    if (SUCCEEDED(w->AddStream(out, &idx)) && SUCCEEDED(w->SetInputMediaType(idx, in, nullptr)) && SUCCEEDED(w->BeginWriting())) {
        ok = true;
        const size_t chunk = 4800;  // 100 ms
        for (size_t f0 = 0; f0 < frames && ok; f0 += chunk) {
            size_t m = std::min(chunk, frames - f0);
            IMFMediaBuffer* b = nullptr;
            IMFSample* s = nullptr;
            ok = SUCCEEDED(pMFCreateMemoryBuffer((DWORD)(m * 4), &b));
            if (ok) {
                BYTE* p = nullptr;
                ok = SUCCEEDED(b->Lock(&p, nullptr, nullptr));
                if (ok) {
                    int16_t* q = (int16_t*)p;
                    for (size_t k = 0; k < m * 2; k++) q[k] = (int16_t)lrintf(Clamp(st[f0 * 2 + k], -1.0f, 1.0f) * 32767.0f);
                    b->Unlock();
                    b->SetCurrentLength((DWORD)(m * 4));
                }
            }
            if (ok) ok = SUCCEEDED(pMFCreateSample(&s));
            if (ok) {
                s->AddBuffer(b);
                s->SetSampleTime((LONGLONG)((double)f0 * 1e7 / kRate));
                s->SetSampleDuration((LONGLONG)((double)m * 1e7 / kRate));
                ok = SUCCEEDED(w->WriteSample(idx, s));
            }
            if (s) s->Release();
            if (b) b->Release();
        }
        if (ok) ok = SUCCEEDED(w->Finalize());
    }
    if (in) in->Release();
    if (out) out->Release();
    w->Release();
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

bool EncodeAudioFile(const std::wstring& base, const float* stereo, size_t frames, std::wstring& written) {
    if (!frames) return false;
    if (WriteM4a(base + L".m4a", stereo, frames)) { written = base + L".m4a"; return true; }
    Log("clip: AAC encoder not available, writing WAV");
    if (WriteWav(base + L".wav", stereo, frames)) { written = base + L".wav"; return true; }
    return false;
}
