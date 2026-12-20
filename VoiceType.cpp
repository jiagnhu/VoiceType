#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <psapi.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

#include "c-api.h"
#include "WakeWordEngine.h"

using namespace Gdiplus;

// ============================================================================
// Constants & Window Messages
// ============================================================================
static const UINT WM_TRAYICON          = WM_APP + 1;
static const UINT WM_APP_PTT_DOWN      = WM_APP + 2;
static const UINT WM_APP_PTT_UP        = WM_APP + 3;
static const UINT WM_APP_PTT_CANCEL    = WM_APP + 4;
static const UINT WM_APP_ASR_DONE      = WM_APP + 5;
static const UINT WM_APP_MAX_DUR       = WM_APP + 6;
static const UINT WM_APP_WAKE_HIT      = WM_APP + 7;
static const UINT WM_APP_WAKE_VAD_DONE = WM_APP + 8;
static const UINT WM_APP_ENROLL_CLIP   = WM_APP + 9;

static const UINT_PTR TIMER_ANIM         = 1;
static const UINT_PTR TIMER_HIDE         = 2;
static const UINT_PTR TIMER_METER        = 3;
static const UINT_PTR TIMER_IDLE_UNLOAD  = 4;
static const UINT_PTR TIMER_CLIP_RESTORE = 5;
static const UINT_PTR TIMER_TRIM_WS      = 6;
static const UINT_PTR TIMER_ENROLL_ARM   = 7;

static const UINT ID_TRAY_ICON = 1001;

// Tray menu command IDs
static const UINT CMD_COPY_LAST     = 2001;
static const UINT CMD_HK_RALT       = 2010;
static const UINT CMD_HK_RCTRL      = 2011;
static const UINT CMD_HK_F8         = 2012;
static const UINT CMD_HK_F9         = 2013;
static const UINT CMD_HK_CAPS       = 2014;
static const UINT CMD_REL_15        = 2020;
static const UINT CMD_REL_0         = 2021;
static const UINT CMD_REL_60        = 2022;
static const UINT CMD_RESTORE_CLP   = 2030;
static const UINT CMD_AUTOSTART     = 2031;
static const UINT CMD_WAKE_TOGGLE   = 2060;
static const UINT CMD_WAKE_ENROLL   = 2061;
static const UINT CMD_WAKE_SENS_LOW = 2062;
static const UINT CMD_WAKE_SENS_MID = 2063;
static const UINT CMD_WAKE_SENS_HI  = 2064;
static const UINT CMD_MIC_REALTEK   = 2065;
static const UINT CMD_WAKE_CHIME    = 2066;
static const UINT CMD_STOP_15       = 2067;
static const UINT CMD_STOP_22       = 2068;
static const UINT CMD_STOP_30       = 2069;
static const UINT CMD_OPEN_DIR      = 2040;
static const UINT CMD_EXIT          = 2050;

static const uint32_t MAGIC_READY = 0x52445933u; // RDY3
static const uint32_t MAGIC_ERROR = 0x45525233u; // ERR3

static const int GLOW_PAD = 16;
static const int PILL_W   = 292;
static const int PILL_H   = 48;
static const int CANVAS_W = PILL_W + GLOW_PAD * 2;
static const int CANVAS_H = PILL_H + GLOW_PAD * 2;

static const float PI_F = 3.14159265358979323846f;
static const CLSID CLSID_PNG = { 0x557CF406, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E } };

// ============================================================================
// Utility Helpers
// ============================================================================
static std::wstring GetExePath() {
    wchar_t buf[MAX_PATH * 2] = {0};
    GetModuleFileNameW(NULL, buf, MAX_PATH * 2);
    return std::wstring(buf);
}

static std::wstring GetBaseDir() {
    std::wstring path = GetExePath();
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

static std::string WideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return std::string();
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), NULL, 0, NULL, NULL);
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), &out[0], len, NULL, NULL);
    return out;
}

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], len);
    return out;
}

static std::string TrimUtf8(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (unsigned char)s[a] <= ' ') a++;
    size_t b = s.size();
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}

static bool FileExistsW(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool ContainsCaseInsensitive(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    std::wstring h = hay, n = needle;
    for (size_t i = 0; i < h.size(); ++i) h[i] = (wchar_t)towlower(h[i]);
    for (size_t i = 0; i < n.size(); ++i) n[i] = (wchar_t)towlower(n[i]);
    return h.find(n) != std::wstring::npos;
}

static void LogMessage(const std::string& msg) {
    std::wstring logPath = GetBaseDir() + L"\\VoiceType.log";
    HANDLE h = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    char hdr[64];
    int n = std::snprintf(hdr, sizeof(hdr), "[%04d-%02d-%02d %02d:%02d:%02d] ",
                          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::string line(hdr, n);
    line += msg;
    line += "\r\n";
    DWORD written = 0;
    WriteFile(h, line.data(), (DWORD)line.size(), &written, NULL);
    CloseHandle(h);
}

static void TrimWorkingSet() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static bool PipeReadExact(HANDLE hPipe, void* buf, DWORD count) {
    uint8_t* p = (uint8_t*)buf;
    DWORD done = 0;
    while (done < count) {
        DWORD n = 0;
        if (!ReadFile(hPipe, p + done, count - done, &n, NULL) || n == 0) return false;
        done += n;
    }
    return true;
}

static bool PipeWriteAll(HANDLE hPipe, const void* buf, DWORD count) {
    const uint8_t* p = (const uint8_t*)buf;
    DWORD done = 0;
    while (done < count) {
        DWORD n = 0;
        if (!WriteFile(hPipe, p + done, count - done, &n, NULL) || n == 0) return false;
        done += n;
    }
    return true;
}

static bool ReadPcm16MonoWav(const std::wstring& path, std::vector<float>& samples, int& sampleRate) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD fileSize = GetFileSize(h, NULL);
    if (fileSize < 44 || fileSize == INVALID_FILE_SIZE) { CloseHandle(h); return false; }
    std::vector<uint8_t> bytes(fileSize);
    DWORD rd = 0;
    BOOL ok = ReadFile(h, bytes.data(), fileSize, &rd, NULL);
    CloseHandle(h);
    if (!ok || rd < 44) return false;

    int16_t channels = *(const int16_t*)(bytes.data() + 22);
    sampleRate = *(const int32_t*)(bytes.data() + 24);
    int16_t bits = *(const int16_t*)(bytes.data() + 34);
    if (bits != 16 || channels <= 0) return false;

    size_t pos = 12;
    size_t dataOff = 0, dataSize = 0;
    bool found = false;
    while (pos + 8 <= bytes.size()) {
        uint32_t csize = *(const uint32_t*)(bytes.data() + pos + 4);
        if (std::memcmp(bytes.data() + pos, "data", 4) == 0) {
            dataOff = pos + 8;
            dataSize = std::min((size_t)csize, bytes.size() - dataOff);
            found = true;
            break;
        }
        pos += 8 + csize + (csize & 1u);
    }
    if (!found) return false;

    size_t frameSize = (size_t)channels * 2;
    size_t frameCount = dataSize / frameSize;
    samples.resize(frameCount);
    for (size_t i = 0; i < frameCount; ++i) {
        int sum = 0;
        for (int c = 0; c < channels; ++c) {
            int16_t s = *(const int16_t*)(bytes.data() + dataOff + i * frameSize + c * 2);
            sum += s;
        }
        samples[i] = (sum / (float)channels) / 32768.0f;
    }
    return true;
}

// ============================================================================
// Gentle Synthesized Sci-Fi Chime (via waveOut, zero external WAV files)
// ============================================================================
static void PlayChimeAsync(int kind) {
    // kind: 0 = wake triggered (rising two-tone), 1 = enroll step ok (single chime), 2 = enroll done (triple chime)
    HANDLE ht = CreateThread(NULL, 65536, [](LPVOID lp) -> DWORD {
        int k = (int)(intptr_t)lp;
        const int sr = 16000;
        std::vector<int16_t> pcm;
        auto addTone = [&](float freq, int ms, float amp) {
            int n = sr * ms / 1000;
            size_t base = pcm.size();
            pcm.resize(base + (size_t)n);
            for (int i = 0; i < n; ++i) {
                float u = (float)i / (float)n;
                float env = std::sin(u * PI_F); // smooth click-free Hann-like envelope
                float s = (std::sin(2.0f * PI_F * freq * i / sr) * 0.8f +
                           std::sin(4.0f * PI_F * freq * i / sr) * 0.2f) * env * amp;
                pcm[base + i] = (int16_t)(s * 28000.0f);
            }
        };

        if (k == 0) {
            addTone(587.33f, 65, 0.28f); // D5
            addTone(880.00f, 95, 0.30f); // A5
        } else if (k == 1) {
            addTone(740.00f, 80, 0.26f); // F#5
        } else {
            addTone(587.33f, 60, 0.25f);
            addTone(783.99f, 60, 0.27f);
            addTone(1046.50f, 110, 0.30f);
        }

        WAVEFORMATEX fmt;
        std::memset(&fmt, 0, sizeof(fmt));
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 1;
        fmt.nSamplesPerSec = sr;
        fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = 2;
        fmt.nAvgBytesPerSec = sr * 2;

        HWAVEOUT hOut = NULL;
        if (waveOutOpen(&hOut, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
            WAVEHDR hdr;
            std::memset(&hdr, 0, sizeof(hdr));
            hdr.lpData = (LPSTR)pcm.data();
            hdr.dwBufferLength = (DWORD)(pcm.size() * sizeof(int16_t));
            waveOutPrepareHeader(hOut, &hdr, sizeof(hdr));
            waveOutWrite(hOut, &hdr, sizeof(hdr));
            int waitMs = (int)(pcm.size() * 1000 / sr) + 60;
            Sleep(waitMs);
            waveOutUnprepareHeader(hOut, &hdr, sizeof(hdr));
            waveOutClose(hOut);
        }
        return 0;
    }, (LPVOID)(intptr_t)kind, 0, NULL);
    if (ht) CloseHandle(ht);
}

// ============================================================================
// Mic Device Selector (Prefer Built-in Realtek Mic to Protect Bluetooth Quality)
// ============================================================================
static UINT SelectCaptureDevice(bool preferBuiltinRealtek, std::wstring* outName = NULL) {
    UINT num = waveInGetNumDevs();
    if (preferBuiltinRealtek && num > 0) {
        // Pass 1: Look for Realtek
        for (UINT i = 0; i < num; ++i) {
            WAVEINCAPSW caps;
            if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                std::wstring name(caps.szPname);
                if (ContainsCaseInsensitive(name, L"Realtek")) {
                    if (outName) *outName = name;
                    return i;
                }
            }
        }
        // Pass 2: Look for built-in Microphone Array / 麦克风阵列
        for (UINT i = 0; i < num; ++i) {
            WAVEINCAPSW caps;
            if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                std::wstring name(caps.szPname);
                if (ContainsCaseInsensitive(name, L"麦克风阵列") || ContainsCaseInsensitive(name, L"Microphone Array")) {
                    if (outName) *outName = name;
                    return i;
                }
            }
        }
    }
    if (outName) *outName = L"系统默认麦克风";
    return WAVE_MAPPER;
}

// ============================================================================
// Native Worker Mode (dynamically loads sherpa-onnx-c-api.dll ONLY in --worker)
// ============================================================================
typedef const SherpaOnnxOfflineRecognizer* (*FnCreateRec)(const SherpaOnnxOfflineRecognizerConfig*);
typedef void (*FnDestroyRec)(const SherpaOnnxOfflineRecognizer*);
typedef const SherpaOnnxOfflineStream* (*FnCreateStream)(const SherpaOnnxOfflineRecognizer*);
typedef void (*FnDestroyStream)(const SherpaOnnxOfflineStream*);
typedef void (*FnAcceptWave)(const SherpaOnnxOfflineStream*, int32_t, const float*, int32_t);
typedef void (*FnDecode)(const SherpaOnnxOfflineRecognizer*, const SherpaOnnxOfflineStream*);
typedef const SherpaOnnxOfflineRecognizerResult* (*FnGetResult)(const SherpaOnnxOfflineStream*);
typedef void (*FnDestroyResult)(const SherpaOnnxOfflineRecognizerResult*);

static int RunWorkerProcess(const std::wstring& pipeShortName) {
    std::wstring fullPipe = L"\\\\.\\pipe\\" + pipeShortName;
    HANDLE hPipe = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 60; ++i) {
        hPipe = CreateFileW(fullPipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (hPipe != INVALID_HANDLE_VALUE) break;
        if (GetLastError() == ERROR_PIPE_BUSY) WaitNamedPipeW(fullPipe.c_str(), 1000);
        else Sleep(30);
    }
    if (hPipe == INVALID_HANDLE_VALUE) {
        LogMessage("Worker failed to connect pipe");
        return 1;
    }

    auto sendError = [&](const std::string& err) {
        uint32_t m = MAGIC_ERROR;
        int32_t len = (int32_t)err.size();
        PipeWriteAll(hPipe, &m, sizeof(m));
        PipeWriteAll(hPipe, &len, sizeof(len));
        if (len > 0) PipeWriteAll(hPipe, err.data(), (DWORD)len);
        FlushFileBuffers(hPipe);
    };

    std::wstring baseDir = GetBaseDir();
    std::wstring dllPath = baseDir + L"\\sherpa-onnx-c-api.dll";
    HMODULE hDll = LoadLibraryW(dllPath.c_str());
    if (!hDll) {
        sendError("无法加载 sherpa-onnx-c-api.dll");
        CloseHandle(hPipe);
        return 1;
    }

    FnCreateRec fnCreateRec = (FnCreateRec)GetProcAddress(hDll, "SherpaOnnxCreateOfflineRecognizer");
    FnDestroyRec fnDestroyRec = (FnDestroyRec)GetProcAddress(hDll, "SherpaOnnxDestroyOfflineRecognizer");
    FnCreateStream fnCreateStream = (FnCreateStream)GetProcAddress(hDll, "SherpaOnnxCreateOfflineStream");
    FnDestroyStream fnDestroyStream = (FnDestroyStream)GetProcAddress(hDll, "SherpaOnnxDestroyOfflineStream");
    FnAcceptWave fnAcceptWave = (FnAcceptWave)GetProcAddress(hDll, "SherpaOnnxAcceptWaveformOffline");
    FnDecode fnDecode = (FnDecode)GetProcAddress(hDll, "SherpaOnnxDecodeOfflineStream");
    FnGetResult fnGetResult = (FnGetResult)GetProcAddress(hDll, "SherpaOnnxGetOfflineStreamResult");
    FnDestroyResult fnDestroyResult = (FnDestroyResult)GetProcAddress(hDll, "SherpaOnnxDestroyOfflineRecognizerResult");

    if (!fnCreateRec || !fnDestroyRec || !fnCreateStream || !fnDestroyStream ||
        !fnAcceptWave || !fnDecode || !fnGetResult || !fnDestroyResult) {
        sendError("sherpa-onnx-c-api.dll 导出符号不完整");
        FreeLibrary(hDll);
        CloseHandle(hPipe);
        return 1;
    }

    std::string modelUtf8 = WideToUtf8(baseDir + L"\\model\\model.int8.onnx");
    std::string tokensUtf8 = WideToUtf8(baseDir + L"\\model\\tokens.txt");

    SYSTEM_INFO si;
    GetSystemInfo(&si);
    int phys = std::max(1, (int)(si.dwNumberOfProcessors / 2));
    int numThreads = std::max(2, std::min(4, phys));

    SherpaOnnxOfflineRecognizerConfig cfg;
    std::memset(&cfg, 0, sizeof(cfg));
    cfg.feat_config.sample_rate = 16000;
    cfg.feat_config.feature_dim = 80;
    cfg.model_config.sense_voice.model = modelUtf8.c_str();
    cfg.model_config.sense_voice.language = "auto";
    cfg.model_config.sense_voice.use_itn = 1;
    cfg.model_config.tokens = tokensUtf8.c_str();
    cfg.model_config.num_threads = numThreads;
    cfg.model_config.debug = 0;
    cfg.model_config.provider = "cpu";
    cfg.decoding_method = "greedy_search";

    const SherpaOnnxOfflineRecognizer* rec = fnCreateRec(&cfg);
    if (!rec) {
        sendError("离线语音模型初始化失败");
        FreeLibrary(hDll);
        CloseHandle(hPipe);
        return 1;
    }

    uint32_t readyMagic = MAGIC_READY;
    if (!PipeWriteAll(hPipe, &readyMagic, sizeof(readyMagic))) {
        fnDestroyRec(rec);
        FreeLibrary(hDll);
        CloseHandle(hPipe);
        return 0;
    }
    FlushFileBuffers(hPipe);

    std::vector<float> samples;
    while (true) {
        int32_t sr = 0;
        if (!PipeReadExact(hPipe, &sr, sizeof(sr))) break;
        if (sr <= 0) break;

        int32_t count = 0;
        if (!PipeReadExact(hPipe, &count, sizeof(count))) break;
        if (count <= 0 || count > 16000 * 120) {
            int32_t zero = 0;
            PipeWriteAll(hPipe, &zero, sizeof(zero));
            FlushFileBuffers(hPipe);
            continue;
        }

        samples.resize((size_t)count);
        if (!PipeReadExact(hPipe, samples.data(), (DWORD)(count * sizeof(float)))) break;

        auto decodeSegment = [&](const float* ptr, int segLen) -> std::string {
            std::string segText;
            if (segLen < sr / 10) return segText;
            const SherpaOnnxOfflineStream* st = fnCreateStream(rec);
            if (st) {
                fnAcceptWave(st, sr, ptr, segLen);
                fnDecode(rec, st);
                const SherpaOnnxOfflineRecognizerResult* res = fnGetResult(st);
                if (res) {
                    if (res->text) segText = TrimUtf8(res->text);
                    fnDestroyResult(res);
                }
                fnDestroyStream(st);
            }
            return segText;
        };

        auto isAsciiAlnum = [](unsigned char c) {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        };

        std::string text;
        if (count <= sr * 22) {
            text = decodeSegment(samples.data(), count);
        } else {
            // SenseVoice-Small degrades beyond ~25-30s; split long speech cleanly at lowest-energy pauses (12s..22s)
            int pos = 0;
            const int winLen = std::max(160, sr * 120 / 1000); // 120ms RMS window
            const int step   = std::max(80,  sr * 30 / 1000);  // 30ms step
            while (pos < count) {
                int rem = count - pos;
                int end = count;
                if (rem > sr * 24) {
                    int searchLo = pos + sr * 12;
                    int searchHi = std::min(count - winLen, pos + sr * 22);
                    int bestSplit = std::min(count, pos + sr * 18);
                    double bestEnergy = 1e30;
                    for (int s = searchLo; s <= searchHi; s += step) {
                        double e = 0.0;
                        for (int k = 0; k < winLen; ++k) {
                            double v = samples[s + k];
                            e += v * v;
                        }
                        if (e < bestEnergy) {
                            bestEnergy = e;
                            bestSplit = s + winLen / 2;
                        }
                    }
                    end = bestSplit;
                }
                std::string seg = decodeSegment(samples.data() + pos, end - pos);
                if (!seg.empty()) {
                    if (!text.empty() && isAsciiAlnum((unsigned char)text.back()) && isAsciiAlnum((unsigned char)seg.front())) {
                        text.push_back(' ');
                    }
                    text += seg;
                }
                if (end <= pos) break;
                pos = end;
            }
        }

        int32_t outLen = (int32_t)text.size();
        if (!PipeWriteAll(hPipe, &outLen, sizeof(outLen))) break;
        if (outLen > 0 && !PipeWriteAll(hPipe, text.data(), (DWORD)outLen)) break;
        FlushFileBuffers(hPipe);
    }

    fnDestroyRec(rec);
    FreeLibrary(hDll);
    CloseHandle(hPipe);
    return 0;
}

// ============================================================================
// Worker Client (NamedPipe + Parallel Prewarm + 18s Watchdog)
// ============================================================================
class AsrWorkerClient {
public:
    AsrWorkerClient()
        : _hProc(NULL), _hPipe(INVALID_HANDLE_VALUE), _hReadyEvent(NULL),
          _readyOk(false), _pipeSeq(0) {
        InitializeCriticalSection(&_stateCs);
        InitializeCriticalSection(&_ioCs);
    }

    ~AsrWorkerClient() {
        ShutdownWorker(true);
        DeleteCriticalSection(&_stateCs);
        DeleteCriticalSection(&_ioCs);
    }

    void Prewarm() {
        EnterCriticalSection(&_stateCs);
        bool alive = (_hProc != NULL && WaitForSingleObject(_hProc, 0) == WAIT_TIMEOUT && _hPipe != INVALID_HANDLE_VALUE);
        if (!alive) StartWorkerLocked();
        LeaveCriticalSection(&_stateCs);
    }

    bool Transcribe(const std::vector<float>& samples, int sampleRate, DWORD timeoutMs, std::string& outText, std::string& outErr) {
        outText.clear();
        outErr.clear();
        if (samples.empty()) return true;

        ULONGLONG t0 = GetTickCount64();
        HANDLE hWait = NULL;

        EnterCriticalSection(&_stateCs);
        bool alive = (_hProc != NULL && WaitForSingleObject(_hProc, 0) == WAIT_TIMEOUT && _hPipe != INVALID_HANDLE_VALUE);
        if (!alive) StartWorkerLocked();
        if (_hReadyEvent) {
            DuplicateHandle(GetCurrentProcess(), _hReadyEvent, GetCurrentProcess(), &hWait, 0, FALSE, DUPLICATE_SAME_ACCESS);
        }
        LeaveCriticalSection(&_stateCs);

        if (hWait) {
            DWORD wr = WaitForSingleObject(hWait, timeoutMs);
            CloseHandle(hWait);
            if (wr != WAIT_OBJECT_0) {
                LogMessage("Worker ready timed out");
                ShutdownWorker(true);
                outErr = "模型加载超时";
                return false;
            }
        }

        HANDLE hPipe = INVALID_HANDLE_VALUE;
        HANDLE hProcRef = NULL;
        EnterCriticalSection(&_stateCs);
        if (!_readyOk || _hProc == NULL || _hPipe == INVALID_HANDLE_VALUE) {
            outErr = _readyErr.empty() ? "推理子进程未就绪" : _readyErr;
            CleanupLocked(true, false);
            LeaveCriticalSection(&_stateCs);
            return false;
        }
        hPipe = _hPipe;
        hProcRef = _hProc;
        LeaveCriticalSection(&_stateCs);

        ULONGLONG elapsed = GetTickCount64() - t0;
        DWORD remainMs = (elapsed >= timeoutMs) ? 4000 : std::max<DWORD>(4000, timeoutMs - (DWORD)elapsed);

        struct WatchdogCtx {
            AsrWorkerClient* self;
            HANDLE hCancel;
            DWORD waitMs;
            volatile LONG timedOut;
        };
        WatchdogCtx* wctx = new WatchdogCtx();
        wctx->self = this;
        wctx->hCancel = CreateEventW(NULL, TRUE, FALSE, NULL);
        wctx->waitMs = remainMs;
        wctx->timedOut = 0;

        HANDLE hWatch = CreateThread(NULL, 65536, [](LPVOID lp) -> DWORD {
            WatchdogCtx* c = (WatchdogCtx*)lp;
            if (WaitForSingleObject(c->hCancel, c->waitMs) == WAIT_TIMEOUT) {
                InterlockedExchange(&c->timedOut, 1);
                LogMessage("Inference watchdog triggered; killing hung worker");
                c->self->ShutdownWorker(true);
            }
            return 0;
        }, wctx, 0, NULL);

        bool ok = false;
        EnterCriticalSection(&_ioCs);
        do {
            int32_t sr = sampleRate;
            int32_t cnt = (int32_t)samples.size();
            if (!PipeWriteAll(hPipe, &sr, sizeof(sr))) break;
            if (!PipeWriteAll(hPipe, &cnt, sizeof(cnt))) break;
            if (!PipeWriteAll(hPipe, samples.data(), (DWORD)(samples.size() * sizeof(float)))) break;
            FlushFileBuffers(hPipe);

            int32_t outLen = 0;
            if (!PipeReadExact(hPipe, &outLen, sizeof(outLen))) break;
            if (outLen < 0 || outLen > 1024 * 1024) break;
            if (outLen > 0) {
                std::string buf((size_t)outLen, '\0');
                if (!PipeReadExact(hPipe, &buf[0], (DWORD)outLen)) break;
                outText = TrimUtf8(buf);
            }
            ok = true;
        } while (false);
        LeaveCriticalSection(&_ioCs);

        SetEvent(wctx->hCancel);
        if (hWatch) {
            WaitForSingleObject(hWatch, 1000);
            CloseHandle(hWatch);
        }
        bool didTimeout = (InterlockedCompareExchange(&wctx->timedOut, 0, 0) != 0);
        CloseHandle(wctx->hCancel);
        delete wctx;

        if (!ok) {
            if (didTimeout) {
                outErr = "识别超时，已自动重置";
            } else {
                outErr = "推理通信中断";
                EnterCriticalSection(&_stateCs);
                if (_hProc == hProcRef) CleanupLocked(true, false);
                LeaveCriticalSection(&_stateCs);
            }
            return false;
        }
        return true;
    }

    void ShutdownWorker(bool waitSync) {
        EnterCriticalSection(&_stateCs);
        CleanupLocked(false, waitSync);
        LeaveCriticalSection(&_stateCs);
    }

private:
    struct HandshakeCtx {
        AsrWorkerClient* self;
        HANDLE hPipe;
        HANDLE hProc;
        HANDLE hEvent;
    };

    static DWORD WINAPI HandshakeThread(LPVOID lp) {
        HandshakeCtx* ctx = (HandshakeCtx*)lp;
        bool connected = ConnectNamedPipe(ctx->hPipe, NULL) ? true : (GetLastError() == ERROR_PIPE_CONNECTED);
        bool ok = false;
        std::string err;

        if (connected) {
            uint32_t magic = 0;
            if (PipeReadExact(ctx->hPipe, &magic, sizeof(magic))) {
                if (magic == MAGIC_READY) {
                    ok = true;
                } else if (magic == MAGIC_ERROR) {
                    int32_t elen = 0;
                    if (PipeReadExact(ctx->hPipe, &elen, sizeof(elen)) && elen > 0 && elen < 4096) {
                        err.resize((size_t)elen);
                        PipeReadExact(ctx->hPipe, &err[0], (DWORD)elen);
                    } else {
                        err = "模型加载失败";
                    }
                } else {
                    err = "推理子进程握手异常";
                }
            } else {
                err = "推理子进程提前退出";
            }
        } else {
            err = "命名管道连接失败";
        }

        EnterCriticalSection(&ctx->self->_stateCs);
        if (ctx->self->_hProc == ctx->hProc) {
            ctx->self->_readyOk = ok;
            ctx->self->_readyErr = err;
        }
        LeaveCriticalSection(&ctx->self->_stateCs);

        SetEvent(ctx->hEvent);
        CloseHandle(ctx->hEvent);
        delete ctx;
        return 0;
    }

    void StartWorkerLocked() {
        CleanupLocked(true, true);

        LONG seq = InterlockedIncrement(&_pipeSeq);
        wchar_t shortName[96];
        std::swprintf(shortName, 96, L"VoiceType_Native_%lu_%ld", GetCurrentProcessId(), seq);
        std::wstring fullPipe = L"\\\\.\\pipe\\" + std::wstring(shortName);

        HANDLE hPipe = CreateNamedPipeW(
            fullPipe.c_str(), PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            1, 65536, 65536, 0, NULL);
        if (hPipe == INVALID_HANDLE_VALUE) {
            _readyOk = false;
            _readyErr = "无法创建命名管道";
            return;
        }

        std::wstring cmd = L"\"" + GetExePath() + L"\" --worker " + shortName;
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');

        STARTUPINFOW si;
        std::memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi;
        std::memset(&pi, 0, sizeof(pi));

        std::wstring workDir = GetBaseDir();
        if (!CreateProcessW(NULL, cmdBuf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, workDir.c_str(), &si, &pi)) {
            CloseHandle(hPipe);
            _readyOk = false;
            _readyErr = "无法启动推理子进程";
            return;
        }
        CloseHandle(pi.hThread);

        _hProc = pi.hProcess;
        _hPipe = hPipe;
        _readyOk = false;
        _readyErr.clear();
        _hReadyEvent = CreateEventW(NULL, TRUE, FALSE, NULL);

        HandshakeCtx* ctx = new HandshakeCtx();
        ctx->self = this;
        ctx->hPipe = hPipe;
        ctx->hProc = pi.hProcess;
        DuplicateHandle(GetCurrentProcess(), _hReadyEvent, GetCurrentProcess(), &ctx->hEvent, 0, FALSE, DUPLICATE_SAME_ACCESS);

        HANDLE hTh = CreateThread(NULL, 65536, HandshakeThread, ctx, 0, NULL);
        if (hTh) CloseHandle(hTh);
    }

    void CleanupLocked(bool forceKill, bool waitSync) {
        HANDLE hProc = _hProc;
        HANDLE hPipe = _hPipe;
        HANDLE hEv = _hReadyEvent;
        _hProc = NULL;
        _hPipe = INVALID_HANDLE_VALUE;
        _hReadyEvent = NULL;
        _readyOk = false;
        _readyErr.clear();

        if (hEv) { SetEvent(hEv); CloseHandle(hEv); }

        if (hPipe != INVALID_HANDLE_VALUE) {
            if (!forceKill) {
                int32_t stopCmd = 0;
                DWORD w = 0;
                WriteFile(hPipe, &stopCmd, sizeof(stopCmd), &w, NULL);
            }
            CancelIoEx(hPipe, NULL);
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
        }

        if (hProc) {
            struct KillCtx { HANDLE h; bool force; };
            auto doKill = [](HANDLE h, bool force) {
                if (force || WaitForSingleObject(h, 350) == WAIT_TIMEOUT) {
                    TerminateProcess(h, 0);
                    WaitForSingleObject(h, 500);
                }
                CloseHandle(h);
            };
            if (waitSync) {
                doKill(hProc, forceKill);
            } else {
                KillCtx* kc = new KillCtx{ hProc, forceKill };
                HANDLE ht = CreateThread(NULL, 65536, [](LPVOID lp) -> DWORD {
                    KillCtx* k = (KillCtx*)lp;
                    if (k->force || WaitForSingleObject(k->h, 350) == WAIT_TIMEOUT) {
                        TerminateProcess(k->h, 0);
                        WaitForSingleObject(k->h, 500);
                    }
                    CloseHandle(k->h);
                    delete k;
                    return 0;
                }, kc, 0, NULL);
                if (ht) CloseHandle(ht);
                else { doKill(hProc, forceKill); delete kc; }
            }
        }
    }

    CRITICAL_SECTION _stateCs;
    CRITICAL_SECTION _ioCs;
    HANDLE _hProc;
    HANDLE _hPipe;
    HANDLE _hReadyEvent;
    bool _readyOk;
    std::string _readyErr;
    volatile LONG _pipeSeq;
};

// ============================================================================
// Dual-Mode Native Audio Engine (PTT + 24/7 Ultra-Low-RAM MFCC+DTW Wake Word)
// ============================================================================
enum AudioCaptureMode {
    CAP_IDLE = 0,          // Mic closed (or passive)
    CAP_WAKE_STANDBY = 1,  // 24/7 listening for wake word (<1% CPU, <8MB Commit!)
    CAP_PTT = 2,           // Classic Push-to-Talk (Right Alt held)
    CAP_WAKE_DICTATE = 3,  // Hands-free dictation with auto-VAD end-of-speech
    CAP_ENROLL = 4         // Capturing 1 wake-word enrollment utterance
};

class DualAudioEngine {
public:
    static const int SAMPLE_RATE  = 16000;
    static const int CHUNK_MS     = 30;
    static const int CHUNK_SAMPLES = SAMPLE_RATE * CHUNK_MS / 1000; // 480
    static const int CHUNK_BYTES   = CHUNK_SAMPLES * 2;             // 960
    static const int BUF_COUNT     = 6;
    static const int MAX_DICT_SAMPLES = SAMPLE_RATE * 120;          // 120s (2 min) cap with auto-chunking
    static const int PREROLL_SAMPLES  = SAMPLE_RATE / 4;            // 250ms pre-roll

    DualAudioEngine()
        : _hWave(NULL), _hEvent(NULL), _hThread(NULL), _running(0),
          _mode(CAP_IDLE), _currentLevel(0.0f), _peakLevel(0.0f),
          _notifyWnd(NULL), _preferRealtek(true), _wakeThreshold(0.35f),
          _dictStopMs(2200),
          _noiseFloor(0.006f), _standbyHpPrevX(0.0f), _standbyHpPrevY(0.0f),
          _inBurst(false), _burstSilentChunks(0),
          _burstRmsSum(0.0f), _burstRmsCnt(0),
          _lastWakeTick(0), _dictHeardSpeech(false), _dictSilentChunks(0),
          _dictVoiceRunChunks(0), _dictTotalChunks(0), _dictSpeechChunks(0),
          _dictResumeCount(0), _dictSpeechLevel(0.03f),
          _dictFloor(0.006f), _hpPrevX(0.0f), _hpPrevY(0.0f),
          _tailF0Prev(0.0f), _tailF0Last(0.0f), _tailSteadyVoiced(0),
          _enrollInSpeech(false), _enrollSilentChunks(0),
          _prePos(0), _preFilled(0) {
        InitializeCriticalSection(&_cs);
        std::memset(_hdrs, 0, sizeof(_hdrs));
        _preRoll.assign(PREROLL_SAMPLES, 0.0f);
    }

    ~DualAudioEngine() {
        CloseDevice();
        DeleteCriticalSection(&_cs);
    }

    void SetNotifyWindow(HWND hWnd) { _notifyWnd = hWnd; }
    void SetPreferRealtek(bool prefer) { _preferRealtek = prefer; }
    void SetWakeThreshold(float th) { _wakeThreshold = th; }
    void SetDictStopMs(int ms) { _dictStopMs = std::max(1000, std::min(5000, ms)); }
    VoiceWake::MfccDtwEngine& WakeEngine() { return _wakeEngine; }

    float CurrentLevel() const { return _currentLevel; }
    float PeakLevel() const { return _peakLevel; }
    bool IsDeviceOpen() const { return _running != 0; }
    AudioCaptureMode Mode() const { return (AudioCaptureMode)_mode; }

    bool EnsureDeviceOpen() {
        if (_running) return true;

        _hEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
        WAVEFORMATEX fmt;
        std::memset(&fmt, 0, sizeof(fmt));
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 1;
        fmt.nSamplesPerSec = SAMPLE_RATE;
        fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = 2;
        fmt.nAvgBytesPerSec = SAMPLE_RATE * 2;

        UINT devId = SelectCaptureDevice(_preferRealtek, &_activeDeviceName);
        MMRESULT res = waveInOpen(&_hWave, devId, &fmt, (DWORD_PTR)_hEvent, 0, CALLBACK_EVENT);
        if (res != MMSYSERR_NOERROR && devId != WAVE_MAPPER) {
            res = waveInOpen(&_hWave, WAVE_MAPPER, &fmt, (DWORD_PTR)_hEvent, 0, CALLBACK_EVENT);
            _activeDeviceName = L"系统默认麦克风";
        }
        if (res != MMSYSERR_NOERROR) {
            CloseHandle(_hEvent);
            _hEvent = NULL;
            return false;
        }

        for (int i = 0; i < BUF_COUNT; ++i) {
            std::memset(&_hdrs[i], 0, sizeof(WAVEHDR));
            _hdrs[i].lpData = (LPSTR)_bufs[i];
            _hdrs[i].dwBufferLength = CHUNK_BYTES;
            waveInPrepareHeader(_hWave, &_hdrs[i], sizeof(WAVEHDR));
            waveInAddBuffer(_hWave, &_hdrs[i], sizeof(WAVEHDR));
        }

        InterlockedExchange(&_running, 1);
        _hThread = CreateThread(NULL, 65536, ThreadProc, this, 0, NULL);
        waveInStart(_hWave);
        return true;
    }

    void CloseDevice() {
        if (!_running && !_hWave) return;
        InterlockedExchange(&_mode, CAP_IDLE);
        InterlockedExchange(&_running, 0);

        if (_hWave) {
            waveInStop(_hWave);
            waveInReset(_hWave);
        }
        if (_hEvent) SetEvent(_hEvent);
        if (_hThread) {
            WaitForSingleObject(_hThread, 500);
            CloseHandle(_hThread);
            _hThread = NULL;
        }
        if (_hWave) {
            for (int i = 0; i < BUF_COUNT; ++i) {
                waveInUnprepareHeader(_hWave, &_hdrs[i], sizeof(WAVEHDR));
            }
            waveInClose(_hWave);
            _hWave = NULL;
        }
        if (_hEvent) {
            CloseHandle(_hEvent);
            _hEvent = NULL;
        }
        _currentLevel = 0.0f;
        EnterCriticalSection(&_cs);
        _captureBuf.clear();
        _captureBuf.shrink_to_fit();
        _burstBuf.clear();
        _burstBuf.shrink_to_fit();
        LeaveCriticalSection(&_cs);
    }

    bool EnterWakeStandby() {
        if (!EnsureDeviceOpen()) return false;
        EnterCriticalSection(&_cs);
        _inBurst = false;
        _burstSilentChunks = 0;
        _burstRmsSum = 0.0f;
        _burstRmsCnt = 0;
        _standbyHpPrevX = 0.0f;
        _standbyHpPrevY = 0.0f;
        _burstBuf.clear();
        _captureBuf.clear();
        _captureBuf.shrink_to_fit();
        _prePos = 0;
        _preFilled = 0;
        _lastWakeTick = GetTickCount64(); // small grace cooldown when re-entering standby
        LeaveCriticalSection(&_cs);
        InterlockedExchange(&_mode, CAP_WAKE_STANDBY);
        return true;
    }

    bool StartPttCapture() {
        if (!EnsureDeviceOpen()) return false;
        EnterCriticalSection(&_cs);
        _captureBuf.clear();
        _captureBuf.reserve(SAMPLE_RATE * 6);
        _peakLevel = 0.0f;
        LeaveCriticalSection(&_cs);
        InterlockedExchange(&_mode, CAP_PTT);
        return true;
    }

    bool StartWakeDictation() {
        if (!EnsureDeviceOpen()) return false;
        EnterCriticalSection(&_cs);
        _captureBuf.clear();
        _captureBuf.reserve(SAMPLE_RATE * 6);
        _peakLevel = 0.0f;
        _dictHeardSpeech = false;
        _dictSilentChunks = 0;
        _dictVoiceRunChunks = 0;
        _dictTotalChunks = 0;
        _dictSpeechChunks = 0;
        _dictResumeCount = 0;
        _dictSpeechLevel = 0.025f;
        _dictFloor = _noiseFloor;
        _hpPrevX = 0.0f;
        _hpPrevY = 0.0f;
        _tailF0Prev = 0.0f;
        _tailF0Last = 0.0f;
        _tailSteadyVoiced = 0;
        LeaveCriticalSection(&_cs);
        InterlockedExchange(&_mode, CAP_WAKE_DICTATE);
        return true;
    }

    bool StartEnrollCapture() {
        if (!EnsureDeviceOpen()) return false;
        EnterCriticalSection(&_cs);
        _burstBuf.clear();
        _enrollInSpeech = false;
        _enrollSilentChunks = 0;
        _prePos = 0;
        _preFilled = 0;
        LeaveCriticalSection(&_cs);
        InterlockedExchange(&_mode, CAP_ENROLL);
        return true;
    }

    void PauseToIdleMode() {
        InterlockedExchange(&_mode, CAP_IDLE);
    }

    std::vector<float> TakeCapturedAudio(bool closeDeviceAfter) {
        InterlockedExchange(&_mode, CAP_IDLE);
        std::vector<float> out;
        EnterCriticalSection(&_cs);
        out.swap(_captureBuf);
        _captureBuf.shrink_to_fit();
        LeaveCriticalSection(&_cs);
        if (closeDeviceAfter) CloseDevice();
        return out;
    }

    std::vector<float> TakeEnrollAudio() {
        std::vector<float> out;
        EnterCriticalSection(&_cs);
        out.swap(_enrollResult);
        LeaveCriticalSection(&_cs);
        return out;
    }

    std::wstring ActiveDeviceName() const { return _activeDeviceName; }

private:
    static DWORD WINAPI ThreadProc(LPVOID lp) {
        ((DualAudioEngine*)lp)->ReadLoop();
        return 0;
    }

    void PushPreRoll(const float* samples, int count) {
        for (int i = 0; i < count; ++i) {
            _preRoll[_prePos] = samples[i];
            _prePos = (_prePos + 1) % PREROLL_SAMPLES;
            if (_preFilled < PREROLL_SAMPLES) _preFilled++;
        }
    }

    void CopyPreRollTo(std::vector<float>& dst) {
        dst.clear();
        if (_preFilled <= 0) return;
        dst.reserve((size_t)_preFilled + SAMPLE_RATE * 2);
        int start = (_preFilled < PREROLL_SAMPLES) ? 0 : _prePos;
        for (int i = 0; i < _preFilled; ++i) {
            dst.push_back(_preRoll[(start + i) % PREROLL_SAMPLES]);
        }
    }

    void ReadLoop() {
        float tmp[CHUNK_SAMPLES];
        while (_running) {
            WaitForSingleObject(_hEvent, 100);
            if (!_hWave) break;

            for (int i = 0; i < BUF_COUNT; ++i) {
                if (_hdrs[i].dwFlags & WHDR_DONE) {
                    DWORD recorded = _hdrs[i].dwBytesRecorded;
                    if (recorded >= 2) {
                        int n = (int)(recorded / 2);
                        if (n > CHUNK_SAMPLES) n = CHUNK_SAMPLES;
                        const uint8_t* raw = _bufs[i];
                        double sumSq = 0.0;
                        float localPeak = 0.0f;
                        for (int k = 0; k < n; ++k) {
                            int16_t s = (int16_t)(raw[k * 2] | (raw[k * 2 + 1] << 8));
                            float f = s / 32768.0f;
                            tmp[k] = f;
                            float af = std::fabs(f);
                            if (af > localPeak) localPeak = af;
                            sumSq += (double)f * (double)f;
                        }
                        float rms = (float)std::sqrt(sumSq / (double)n);
                        _currentLevel = std::min(1.0f, rms * 5.5f);
                        ProcessChunk(tmp, n, rms, localPeak);
                    }

                    if (_running) {
                        _hdrs[i].dwFlags &= ~WHDR_DONE;
                        _hdrs[i].dwBytesRecorded = 0;
                        waveInAddBuffer(_hWave, &_hdrs[i], sizeof(WAVEHDR));
                    }
                }
            }
        }
    }

    void ProcessChunk(const float* samples, int n, float rms, float localPeak) {
        AudioCaptureMode m = (AudioCaptureMode)InterlockedCompareExchange(&_mode, 0, 0);
        if (m == CAP_IDLE) return;

        if (m == CAP_PTT) {
            bool hitMax = false;
            EnterCriticalSection(&_cs);
            if (localPeak > _peakLevel) _peakLevel = localPeak;
            for (int i = 0; i < n && (int)_captureBuf.size() < MAX_DICT_SAMPLES; ++i) {
                _captureBuf.push_back(samples[i]);
            }
            if ((int)_captureBuf.size() >= MAX_DICT_SAMPLES) hitMax = true;
            LeaveCriticalSection(&_cs);
            if (hitMax && _notifyWnd) {
                InterlockedExchange(&_mode, CAP_IDLE);
                PostMessageW(_notifyWnd, WM_APP_MAX_DUR, 0, 0);
            }
            return;
        }

        if (m == CAP_WAKE_DICTATE) {
            // Skip brief chime tail (~150ms = 5 chunks) so chime doesn't bleed into recording
            bool done = false;
            bool noSpeech = false;
            EnterCriticalSection(&_cs);
            _dictTotalChunks++;
            if (_dictTotalChunks > 5) {
                if (localPeak > _peakLevel) _peakLevel = localPeak;

                // Compute 250Hz high-passed RMS to reject laptop fan / AC / desk low-freq rumble!
                double hpSumSq = 0.0;
                for (int i = 0; i < n; ++i) {
                    float x = samples[i];
                    if ((int)_captureBuf.size() < MAX_DICT_SAMPLES) _captureBuf.push_back(x);
                    float y = 0.90f * (_hpPrevY + x - _hpPrevX);
                    _hpPrevX = x;
                    _hpPrevY = y;
                    hpSumSq += (double)y * (double)y;
                }
                float hpRms = (float)std::sqrt(hpSumSq / (double)std::max(1, n));

                // Dynamically track ambient noise floor even if laptop fan spins up during prewarm!
                if (!_dictHeardSpeech) {
                    if (hpRms < std::max(0.015f, _dictFloor * 2.0f)) {
                        _dictFloor = std::max(0.002f, std::min(0.045f, _dictFloor * 0.88f + hpRms * 0.12f));
                    }
                } else {
                    // Track steady background noise upward slowly during pauses (adapts to fan ramp-up within ~1s)
                    if (hpRms < _dictSpeechLevel * 0.45f) {
                        if (hpRms < _dictFloor) _dictFloor = _dictFloor * 0.85f + hpRms * 0.15f;
                        else _dictFloor = std::min(0.045f, _dictFloor * 0.94f + hpRms * 0.06f);
                    }
                }

                float onsetTh = std::max(0.012f, _dictFloor * 2.2f);
                float holdTh  = std::max(0.010f, std::max(_dictFloor * 1.85f, _dictSpeechLevel * 0.20f));

                bool isUserVoice = false;
                VoiceWake::ChunkVoiceEval ev;
                if (hpRms > (_dictHeardSpeech ? holdTh : onsetTh)) {
                    ev = _wakeEngine.EvaluateVoiceChunk(samples, n);
                    isUserVoice = ev.matchesUser;
                }

                if (!_dictHeardSpeech) {
                    if (isUserVoice) {
                        _dictVoiceRunChunks++;
                        if (_dictVoiceRunChunks >= 2) {
                            _dictHeardSpeech = true;
                            _dictSilentChunks = 0;
                            _dictSpeechChunks += _dictVoiceRunChunks;
                            _dictSpeechLevel = std::max(0.025f, hpRms);
                            _tailF0Last = ev.f0Hz;
                            _tailF0Prev = ev.f0Hz;
                        }
                    } else {
                        _dictVoiceRunChunks = 0;
                        _dictSilentChunks++;
                    }
                } else {
                    if (isUserVoice) {
                        _dictVoiceRunChunks++;
                        _dictSpeechChunks++;
                        if (hpRms > _dictSpeechLevel) _dictSpeechLevel = _dictSpeechLevel * 0.75f + hpRms * 0.25f;
                        else _dictSpeechLevel = _dictSpeechLevel * 0.96f + hpRms * 0.04f;

                        // Track trailing prosody (flat/rising sustained vowel = hesitation/thinking like "呃——"/"就是——")
                        if (ev.f0Hz > 68.0f) {
                            if (_tailF0Last > 68.0f) {
                                _tailF0Prev = _tailF0Prev * 0.7f + _tailF0Last * 0.3f;
                            }
                            _tailF0Last = ev.f0Hz;
                            if (ev.voicing > 0.62f) _tailSteadyVoiced = std::min(20, _tailSteadyVoiced + 1);
                            else _tailSteadyVoiced = std::max(0, _tailSteadyVoiced - 1);
                        }

                        if (_dictVoiceRunChunks >= 2) {
                            // If user paused >= 0.45s and resumed speaking, note they're composing a multi-part thought!
                            if (_dictSilentChunks >= 15) _dictResumeCount++;
                            _dictSilentChunks = 0;
                        } else {
                            _dictSilentChunks++;
                        }
                    } else {
                        _dictVoiceRunChunks = 0;
                        _dictSilentChunks++;
                    }
                }

                // Smart adaptive end-of-speech patience:
                // - Short crisp reply (< 1.8s spoken, no mid-pauses): slightly snappier (0.82x base)
                // - Long/multi-clause explanation (>= 2.5s spoken or already paused once): more patient (+450ms..+750ms)
                // - Trailing hesitation prosody (sustained steady/rising vowel like "呃—"/"那个—"): extra thinking grace (+750ms)
                int smartStopMs = _dictStopMs;
                if (_dictSpeechChunks < 55 && _dictResumeCount == 0) {
                    smartStopMs = (int)(_dictStopMs * 0.82f);
                } else {
                    if (_dictSpeechChunks >= 85) smartStopMs += 450;
                    if (_dictResumeCount >= 1)   smartStopMs += 450;
                }
                bool trailingHesitation = (_tailSteadyVoiced >= 5) && (_tailF0Last >= _tailF0Prev * 0.96f);
                if (trailingHesitation) smartStopMs += 750;
                smartStopMs = std::max(1350, std::min(4200, smartStopMs));

                int stopChunks = smartStopMs / CHUNK_MS;
                if (!_dictHeardSpeech && _dictTotalChunks >= 138) { // ~4.0s wait for speech onset
                    done = true;
                    noSpeech = true;
                } else if (_dictHeardSpeech && _dictSilentChunks >= stopChunks) {
                    done = true;
                } else if ((int)_captureBuf.size() >= MAX_DICT_SAMPLES) {
                    done = true;
                }
            }
            LeaveCriticalSection(&_cs);

            if (done && _notifyWnd) {
                InterlockedExchange(&_mode, CAP_IDLE);
                PostMessageW(_notifyWnd, WM_APP_WAKE_VAD_DONE, noSpeech ? 1 : 0, 0);
            }
            return;
        }

        if (m == CAP_ENROLL) {
            bool captured = false;
            EnterCriticalSection(&_cs);
            float speechTh = std::max(0.011f, _noiseFloor * 2.5f);
            if (!_enrollInSpeech) {
                if (rms < speechTh) {
                    _noiseFloor = std::max(0.003f, std::min(0.035f, _noiseFloor * 0.96f + rms * 0.04f));
                    PushPreRoll(samples, n);
                } else {
                    _enrollInSpeech = true;
                    _enrollSilentChunks = 0;
                    CopyPreRollTo(_burstBuf);
                    _burstBuf.insert(_burstBuf.end(), samples, samples + n);
                }
            } else {
                _burstBuf.insert(_burstBuf.end(), samples, samples + n);
                if (rms < speechTh * 0.85f) _enrollSilentChunks++;
                else _enrollSilentChunks = 0;

                // 420ms silence after phrase OR 2.4s max -> finish sample
                if (_enrollSilentChunks >= 14 || _burstBuf.size() >= (size_t)(SAMPLE_RATE * 2.4f)) {
                    _enrollResult.swap(_burstBuf);
                    _burstBuf.clear();
                    _enrollInSpeech = false;
                    _enrollSilentChunks = 0;
                    captured = true;
                }
            }
            LeaveCriticalSection(&_cs);

            if (captured && _notifyWnd) {
                InterlockedExchange(&_mode, CAP_IDLE);
                PostMessageW(_notifyWnd, WM_APP_ENROLL_CLIP, 0, 0);
            }
            return;
        }

        if (m == CAP_WAKE_STANDBY) {
            // Ultra-low-CPU 250Hz high-pass energy gate: rejects laptop fan / AC rumble so idle stays near 0% CPU!
            std::vector<float> candidateToTest;
            bool hitMaxCap = false;
            float burstAvgHp = 0.0f;
            EnterCriticalSection(&_cs);
            double hpSumSq = 0.0;
            for (int i = 0; i < n; ++i) {
                float x = samples[i];
                float y = 0.90f * (_standbyHpPrevY + x - _standbyHpPrevX);
                _standbyHpPrevX = x;
                _standbyHpPrevY = y;
                hpSumSq += (double)y * (double)y;
            }
            float hpRms = (float)std::sqrt(hpSumSq / (double)std::max(1, n));
            float speechTh = std::max(0.009f, _noiseFloor * 2.4f);
            if (!_inBurst) {
                if (hpRms < speechTh) {
                    _noiseFloor = std::max(0.002f, std::min(0.040f, _noiseFloor * 0.94f + hpRms * 0.06f));
                    PushPreRoll(samples, n);
                } else {
                    _inBurst = true;
                    _burstSilentChunks = 0;
                    _burstRmsSum = hpRms;
                    _burstRmsCnt = 1;
                    CopyPreRollTo(_burstBuf);
                    _burstBuf.insert(_burstBuf.end(), samples, samples + n);
                }
            } else {
                _burstBuf.insert(_burstBuf.end(), samples, samples + n);
                _burstRmsSum += hpRms;
                _burstRmsCnt++;
                if (hpRms < speechTh * 0.85f) _burstSilentChunks++;
                else _burstSilentChunks = 0;

                // Test on pause (300ms silence) or max wake utterance length (2.4s)
                bool paused = (_burstSilentChunks >= 10);
                bool capped = (_burstBuf.size() >= (size_t)(SAMPLE_RATE * 2.4f));
                if (paused || capped) {
                    hitMaxCap = (capped && !paused);
                    burstAvgHp = (_burstRmsCnt > 0) ? (_burstRmsSum / (float)_burstRmsCnt) : hpRms;
                    if (_burstBuf.size() >= (size_t)(SAMPLE_RATE * 0.30f)) {
                        candidateToTest.swap(_burstBuf);
                    }
                    _burstBuf.clear();
                    _inBurst = false;
                    _burstSilentChunks = 0;
                    _burstRmsSum = 0.0f;
                    _burstRmsCnt = 0;
                    _prePos = 0;
                    _preFilled = 0;
                }
            }
            LeaveCriticalSection(&_cs);

            if (!candidateToTest.empty() && _wakeEngine.HasTemplates()) {
                // Personal voiceprint gate BEFORE DTW: blocks fan ramp-up, clicks, TV, and other voices!
                if (!_wakeEngine.VerifyUtteranceVoiceprint(candidateToTest)) {
                    if (hitMaxCap) {
                        // Continuous non-voice noise hit 2.4s cap (e.g. laptop fan spun up) -> adapt noise floor upward!
                        EnterCriticalSection(&_cs);
                        _noiseFloor = std::max(_noiseFloor, std::min(0.045f, burstAvgHp * 0.85f));
                        LeaveCriticalSection(&_cs);
                    }
                } else {
                    ULONGLONG now = GetTickCount64();
                    if (now - _lastWakeTick >= 2500) {
                        float dist = _wakeEngine.MatchUtterance(candidateToTest);
                        if (dist <= _wakeThreshold) {
                            // Auto-bootstrap personal voiceprint from wake utterance if voiceprint.dat wasn't saved yet
                            if (!_wakeEngine.HasVoiceProfile()) {
                                std::vector<std::vector<float>> oneClip(1, candidateToTest);
                                if (_wakeEngine.BuildVoiceProfileFromClips(oneClip)) {
                                    _wakeEngine.SaveVoiceProfile(GetBaseDir() + L"\\voiceprint.dat");
                                    const VoiceWake::VoiceProfile& vp = _wakeEngine.GetVoiceProfile();
                                    char vb[128];
                                    std::snprintf(vb, sizeof(vb), "Voiceprint auto-calibrated from wake: F0=[%.0f..%.0fHz] med=%.0fHz",
                                                  vp.f0Low, vp.f0High, vp.f0Median);
                                    LogMessage(vb);
                                }
                            }
                            _lastWakeTick = now;
                            InterlockedExchange(&_mode, CAP_IDLE);
                            if (_notifyWnd) {
                                PostMessageW(_notifyWnd, WM_APP_WAKE_HIT, (WPARAM)(int)(dist * 1000.0f), 0);
                            }
                        } else if (dist <= _wakeThreshold * 1.25f) {
                            char nb[96];
                            std::snprintf(nb, sizeof(nb), "Wake near-miss: dist=%.3f (thresh=%.3f)", dist, _wakeThreshold);
                            LogMessage(nb);
                        }
                    }
                }
            }
        }
    }

    HWAVEIN _hWave;
    HANDLE _hEvent;
    HANDLE _hThread;
    volatile LONG _running;
    volatile LONG _mode;
    WAVEHDR _hdrs[BUF_COUNT];
    uint8_t _bufs[BUF_COUNT][CHUNK_BYTES];
    CRITICAL_SECTION _cs;

    std::vector<float> _captureBuf;
    std::vector<float> _burstBuf;
    std::vector<float> _enrollResult;
    std::vector<float> _preRoll;
    int _prePos, _preFilled;

    volatile float _currentLevel;
    volatile float _peakLevel;
    HWND _notifyWnd;
    bool _preferRealtek;
    float _wakeThreshold;
    int _dictStopMs;
    float _noiseFloor;
    float _standbyHpPrevX, _standbyHpPrevY;
    bool _inBurst;
    int _burstSilentChunks;
    float _burstRmsSum;
    int _burstRmsCnt;
    ULONGLONG _lastWakeTick;
    bool _dictHeardSpeech;
    int _dictSilentChunks;
    int _dictVoiceRunChunks;
    int _dictTotalChunks;
    int _dictSpeechChunks;
    int _dictResumeCount;
    float _dictSpeechLevel;
    float _dictFloor;
    float _hpPrevX, _hpPrevY;
    float _tailF0Prev, _tailF0Last;
    int _tailSteadyVoiced;
    bool _enrollInSpeech;
    int _enrollSilentChunks;
    std::wstring _activeDeviceName;

    VoiceWake::MfccDtwEngine _wakeEngine;
};

// ============================================================================
// Clipboard & SendInput Text Injection
// ============================================================================
static bool GetClipboardUnicode(std::wstring& out) {
    out.clear();
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
    for (int i = 0; i < 6; ++i) {
        if (OpenClipboard(NULL)) {
            HANDLE hData = GetClipboardData(CF_UNICODETEXT);
            if (hData) {
                const wchar_t* p = (const wchar_t*)GlobalLock(hData);
                if (p) {
                    out = p;
                    GlobalUnlock(hData);
                    CloseClipboard();
                    return true;
                }
            }
            CloseClipboard();
            return false;
        }
        Sleep(20);
    }
    return false;
}

static bool SetClipboardUnicode(const std::wstring& text) {
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    for (int i = 0; i < 8; ++i) {
        if (OpenClipboard(NULL)) {
            EmptyClipboard();
            HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hMem) {
                void* dst = GlobalLock(hMem);
                if (dst) {
                    std::memcpy(dst, text.c_str(), bytes);
                    GlobalUnlock(hMem);
                    if (SetClipboardData(CF_UNICODETEXT, hMem)) {
                        CloseClipboard();
                        return true;
                    }
                }
                GlobalFree(hMem);
            }
            CloseClipboard();
            return false;
        }
        Sleep(30);
    }
    return false;
}

static INPUT MakeKeyInput(WORD vk, bool keyUp) {
    INPUT inp;
    std::memset(&inp, 0, sizeof(inp));
    inp.type = INPUT_KEYBOARD;
    inp.ki.wVk = vk;
    inp.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    inp.ki.dwFlags = keyUp ? KEYEVENTF_KEYUP : 0;
    return inp;
}

static void SendCtrlV() {
    INPUT inputs[6];
    int n = 0;
    if (GetAsyncKeyState(VK_RMENU) & 0x8000) inputs[n++] = MakeKeyInput(VK_RMENU, true);
    if (GetAsyncKeyState(VK_LMENU) & 0x8000) inputs[n++] = MakeKeyInput(VK_LMENU, true);
    inputs[n++] = MakeKeyInput(VK_CONTROL, false);
    inputs[n++] = MakeKeyInput('V', false);
    inputs[n++] = MakeKeyInput('V', true);
    inputs[n++] = MakeKeyInput(VK_CONTROL, true);
    SendInput((UINT)n, inputs, sizeof(INPUT));
}

// ============================================================================
// Per-Pixel Alpha Layered Flowing-Particle Capsule (Ultra-Low CPU & RAM)
// ============================================================================
enum PillMode {
    PILL_HIDDEN = 0,
    PILL_LOADING,
    PILL_RECORDING,
    PILL_TRANSCRIBING,
    PILL_DONE,
    PILL_INFO,
    PILL_ENROLL
};

struct FlowParticle {
    float x, y, vx, vy, size, life, maxLife, hueT, seed;
};

static void AddRoundedRectPath(GraphicsPath& path, float x, float y, float w, float h, float d) {
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static Color LerpPalette(float t, int alpha) {
    t = std::max(0.0f, std::min(1.0f, t));
    int r, g, b = 255;
    if (t < 0.5f) {
        float f = t * 2.0f;
        r = (int)(34 + (68 - 34) * f);
        g = (int)(243 + (138 - 243) * f);
    } else {
        float f = (t - 0.5f) * 2.0f;
        r = (int)(68 + (186 - 68) * f);
        g = (int)(138 + (104 - 138) * f);
    }
    alpha = std::max(0, std::min(255, alpha));
    return Color((BYTE)alpha, (BYTE)r, (BYTE)g, (BYTE)b);
}

static float EvalWaveY(float u, float t, float level, float cy, int layer) {
    float s = std::sin(u * PI_F);
    float env = (s > 0.0f) ? std::pow(s, 1.45f) : 0.0f;
    float amp = (3.0f + level * 15.5f) * env;
    if (layer == 0) {
        float w1 = std::sin(u * 10.5f - t * 7.8f);
        float w2 = std::sin(u * 17.0f + t * 5.2f) * 0.45f;
        return cy + (w1 * 0.68f + w2 * 0.32f) * amp;
    } else if (layer == 1) {
        float w1 = std::sin(u * 8.2f - t * 5.6f + 1.4f);
        float w2 = std::cos(u * 14.5f - t * 8.4f) * 0.40f;
        return cy + (w1 * 0.65f + w2 * 0.35f) * amp * 0.82f;
    } else {
        float w1 = std::sin(u * 13.0f + t * 6.5f + 2.6f);
        return cy + w1 * amp * 0.52f;
    }
}

class OverlayPill {
public:
    static const int PARTICLE_COUNT = 36;

    OverlayPill()
        : _hwnd(NULL), _surface(NULL), _bgNeon(NULL), _bgDone(NULL),
          _fontTime(NULL), _fontText(NULL), _sfLeft(NULL), _sfRight(NULL), _sfEllipsis(NULL),
          _mode(PILL_HIDDEN), _targetLevel(0), _smoothLevel(0), _seconds(0), _time(0),
          _fadeAlpha(0), _fadingOut(false), _visible(false), _rngState(0x9E3779B9u), _intervalMs(33) {}

    ~OverlayPill() { Destroy(); }

    bool Init(HINSTANCE hInst, bool createWindow) {
        _surface = new Bitmap(CANVAS_W, CANVAS_H, PixelFormat32bppPARGB);
        _bgNeon = BakeBackdrop(false);
        _bgDone = BakeBackdrop(true);
        _fontTime = new Font(L"Segoe UI", 9.5f, FontStyleBold, UnitPoint);
        _fontText = new Font(L"Microsoft YaHei UI", 9.5f, FontStyleRegular, UnitPoint);

        _sfLeft = new StringFormat(StringFormatFlagsNoWrap);
        _sfLeft->SetLineAlignment(StringAlignmentCenter);
        _sfRight = new StringFormat(StringFormatFlagsNoWrap);
        _sfRight->SetAlignment(StringAlignmentFar);
        _sfRight->SetLineAlignment(StringAlignmentCenter);
        _sfRight->SetTrimming(StringTrimmingNone);
        _sfEllipsis = new StringFormat(StringFormatFlagsNoWrap);
        _sfEllipsis->SetLineAlignment(StringAlignmentCenter);
        _sfEllipsis->SetTrimming(StringTrimmingEllipsisCharacter);

        InitParticles();

        if (createWindow) {
            WNDCLASSEXW wc;
            std::memset(&wc, 0, sizeof(wc));
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = WndProc;
            wc.hInstance = hInst;
            wc.lpszClassName = L"VoiceTypeOverlayPillWnd";
            RegisterClassExW(&wc);

            DWORD exStyle = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
            _hwnd = CreateWindowExW(exStyle, wc.lpszClassName, L"", WS_POPUP,
                                    0, 0, CANVAS_W, CANVAS_H, NULL, NULL, hInst, this);
            PositionBottomCenter();
        }
        return true;
    }

    void Destroy() {
        if (_hwnd) {
            KillTimer(_hwnd, TIMER_ANIM);
            KillTimer(_hwnd, TIMER_HIDE);
            DestroyWindow(_hwnd);
            _hwnd = NULL;
        }
        delete _surface; _surface = NULL;
        delete _bgNeon; _bgNeon = NULL;
        delete _bgDone; _bgDone = NULL;
        delete _fontTime; _fontTime = NULL;
        delete _fontText; _fontText = NULL;
        delete _sfLeft; _sfLeft = NULL;
        delete _sfRight; _sfRight = NULL;
        delete _sfEllipsis; _sfEllipsis = NULL;
    }

    void ShowStatus(PillMode mode, const std::wstring& msg, UINT autoHideMs) {
        if (!_hwnd) return;
        KillTimer(_hwnd, TIMER_HIDE);
        _fadingOut = false;
        _mode = mode;
        _message = msg;
        PositionBottomCenter();

        if (!_visible) {
            _fadeAlpha = 0.16f;
            RenderAndPush();
            ShowWindow(_hwnd, SW_SHOWNOACTIVATE);
            _visible = true;
        } else {
            RenderAndPush();
        }

        StartAnimTimer();
        if (autoHideMs > 0) SetTimer(_hwnd, TIMER_HIDE, autoHideMs, NULL);
    }

    void UpdateRecording(float level, double seconds) {
        if (_mode != PILL_ENROLL) _mode = PILL_RECORDING;
        _fadingOut = false;
        _targetLevel = std::max(0.0f, std::min(1.0f, level));
        _seconds = seconds;
        StartAnimTimer();
    }

    void BeginFadeOut() {
        if (!_hwnd || !_visible || _mode == PILL_HIDDEN) return;
        KillTimer(_hwnd, TIMER_HIDE);
        _fadingOut = true;
        _intervalMs = 33;
        SetTimer(_hwnd, TIMER_ANIM, _intervalMs, NULL);
    }

    void HidePill() {
        if (!_hwnd) return;
        KillTimer(_hwnd, TIMER_HIDE);
        KillTimer(_hwnd, TIMER_ANIM);
        _fadingOut = false;
        _fadeAlpha = 0.0f;
        _mode = PILL_HIDDEN;
        if (_visible) {
            ShowWindow(_hwnd, SW_HIDE);
            _visible = false;
        }
    }

private:
    float NextRand() {
        _rngState ^= _rngState << 13;
        _rngState ^= _rngState >> 17;
        _rngState ^= _rngState << 5;
        return (float)(_rngState & 0x00FFFFFFu) / (float)0x01000000u;
    }

    void StartAnimTimer() {
        if (!_hwnd) return;
        UINT desired = (_mode == PILL_TRANSCRIBING) ? 65 : ((_mode == PILL_RECORDING || _mode == PILL_ENROLL) ? 33 : 50);
        _intervalMs = desired;
        SetTimer(_hwnd, TIMER_ANIM, _intervalMs, NULL);
    }

    void PositionBottomCenter() {
        RECT wa;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        _left = wa.left + ((wa.right - wa.left) - CANVAS_W) / 2;
        _top = wa.bottom - PILL_H - GLOW_PAD - 24;
    }

    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp) {
        OverlayPill* self = (OverlayPill*)GetWindowLongPtrW(hWnd, GWLP_USERDATA);
        if (msg == WM_NCCREATE) {
            CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
            SetWindowLongPtrW(hWnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return TRUE;
        }
        if (self && msg == WM_TIMER) {
            if (wp == TIMER_ANIM) { self->OnAnimTick(); return 0; }
            if (wp == TIMER_HIDE) { self->BeginFadeOut(); return 0; }
        }
        return DefWindowProcW(hWnd, msg, wp, lp);
    }

    void OnAnimTick() {
        float dt = (float)_intervalMs / 1000.0f;
        StepSim(dt);
        if (_fadingOut) {
            _fadeAlpha -= dt * 5.2f;
            if (_fadeAlpha <= 0.0f) { HidePill(); return; }
        } else if (_fadeAlpha < 1.0f) {
            _fadeAlpha = std::min(1.0f, _fadeAlpha + dt * 7.5f);
        }
        if (_visible) RenderAndPush();
    }

    void InitParticles() {
        for (int i = 0; i < PARTICLE_COUNT; ++i) SpawnParticle(i, true);
    }

    void SpawnParticle(int i, bool randomX) {
        float waveLeft = GLOW_PAD + 44.0f;
        float waveRight = GLOW_PAD + PILL_W - 72.0f;
        float cy = CANVAS_H * 0.5f;

        FlowParticle& p = _particles[i];
        p.x = randomX ? (waveLeft + NextRand() * (waveRight - waveLeft))
                      : (waveLeft + NextRand() * (waveRight - waveLeft) * 0.7f);
        float spread = 3.0f + _smoothLevel * 11.0f;
        p.y = cy + (NextRand() * 2.0f - 1.0f) * spread;
        float speedBoost = (_mode == PILL_TRANSCRIBING) ? 2.4f : (0.65f + _smoothLevel * 1.15f);
        p.vx = (0.75f + NextRand() * 1.35f) * speedBoost;
        p.vy = (NextRand() * 2.0f - 1.0f) * (0.25f + _smoothLevel * 0.55f);
        p.size = 0.9f + NextRand() * (1.15f + _smoothLevel * 0.85f);
        p.maxLife = 0.45f + NextRand() * 0.65f;
        p.life = randomX ? (NextRand() * p.maxLife) : 0.0f;
        float u = std::max(0.0f, std::min(1.0f, (p.x - waveLeft) / std::max(1.0f, waveRight - waveLeft)));
        p.hueT = std::max(0.0f, std::min(1.0f, u * 0.85f + NextRand() * 0.2f));
        p.seed = NextRand() * PI_F * 2.0f;
    }

    void StepSim(float dt) {
        _time += dt;
        float stepScale = dt / 0.033f;

        bool isWaveMode = (_mode == PILL_RECORDING || _mode == PILL_ENROLL);
        if (isWaveMode) {
            float k = (_targetLevel > _smoothLevel) ? 0.55f : 0.22f;
            _smoothLevel += (_targetLevel - _smoothLevel) * k;
        } else if (_mode == PILL_TRANSCRIBING) {
            _smoothLevel += (0.48f - _smoothLevel) * 0.20f;
        } else {
            _smoothLevel += (0.12f - _smoothLevel) * 0.20f;
        }

        float waveLeft = GLOW_PAD + 44.0f;
        float waveRight = GLOW_PAD + PILL_W - 72.0f;
        float waveSpan = waveRight - waveLeft;
        float cy = CANVAS_H * 0.5f;

        for (int i = 0; i < PARTICLE_COUNT; ++i) {
            FlowParticle& p = _particles[i];
            p.life += dt;
            float u = std::max(0.0f, std::min(1.0f, (p.x - waveLeft) / std::max(1.0f, waveSpan)));

            if (isWaveMode) {
                float wy = EvalWaveY(u, _time, _smoothLevel, cy, 0);
                float sm = (1.0f + _smoothLevel * 1.25f) * stepScale;
                p.x += p.vx * sm;
                float swirl = std::sin(_time * 4.2f + p.seed) * (0.35f + _smoothLevel * 0.7f);
                p.y += (p.vy + (wy - p.y) * 0.08f + swirl) * stepScale;
            } else if (_mode == PILL_TRANSCRIBING) {
                p.x += p.vx * 2.2f * stepScale;
                p.y += ((cy - p.y) * 0.12f + std::sin(_time * 8.0f + p.seed) * 0.5f) * stepScale;
            } else {
                p.x += p.vx * 0.6f * stepScale;
                p.y += std::sin(_time * 2.5f + p.seed) * 0.28f * stepScale;
            }

            float minY = GLOW_PAD + 6.0f, maxY = GLOW_PAD + PILL_H - 6.0f;
            if (p.y < minY) { p.y = minY; p.vy = std::fabs(p.vy) * 0.4f; }
            if (p.y > maxY) { p.y = maxY; p.vy = -std::fabs(p.vy) * 0.4f; }

            if (p.life >= p.maxLife || p.x > waveRight) {
                if (isWaveMode) {
                    float rx = 0.03f + NextRand() * 0.86f;
                    p.x = waveLeft + rx * waveSpan;
                    float wy = EvalWaveY(rx, _time, _smoothLevel, cy, (NextRand() < 0.5f) ? 0 : 1);
                    p.y = wy + (NextRand() * 2.0f - 1.0f) * (2.0f + _smoothLevel * 6.5f);
                    p.vx = (0.7f + NextRand() * 1.3f) * (0.7f + _smoothLevel * 0.9f);
                    p.vy = (NextRand() * 2.0f - 1.0f) * (0.3f + _smoothLevel * 0.65f);
                    p.size = 0.9f + NextRand() * (1.1f + _smoothLevel * 0.9f);
                    p.maxLife = 0.42f + NextRand() * 0.65f;
                    p.life = 0.0f;
                    p.hueT = std::max(0.0f, std::min(1.0f, rx * 0.9f + NextRand() * 0.15f));
                    p.seed = NextRand() * PI_F * 2.0f;
                } else if (_mode == PILL_TRANSCRIBING) {
                    float txLeft = GLOW_PAD + 124.0f;
                    float txSpan = (GLOW_PAD + PILL_W - 22.0f) - txLeft;
                    p.x = txLeft + NextRand() * (txSpan * 0.45f);
                    p.y = cy + (NextRand() * 2.0f - 1.0f) * 9.5f;
                    p.vx = 1.6f + NextRand() * 2.1f;
                    p.vy = (NextRand() * 2.0f - 1.0f) * 0.15f;
                    p.size = 0.85f + NextRand() * 1.15f;
                    p.maxLife = 0.42f + NextRand() * 0.45f;
                    p.life = 0.0f;
                    p.hueT = NextRand();
                    p.seed = NextRand() * PI_F * 2.0f;
                } else {
                    SpawnParticle(i, true);
                }
            }
        }
    }

    static Bitmap* BakeBackdrop(bool isDone) {
        Bitmap* bmp = new Bitmap(CANVAS_W, CANVAS_H, PixelFormat32bppPARGB);
        Graphics g(bmp);
        g.Clear(Color(0, 0, 0, 0));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetCompositingQuality(CompositingQualityHighQuality);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

        RectF pillRect((REAL)GLOW_PAD, (REAL)GLOW_PAD, (REAL)PILL_W, (REAL)PILL_H);

        for (int ring = 4; ring >= 1; --ring) {
            float ex = ring * 2.5f;
            RectF gr(pillRect.X - ex, pillRect.Y - ex, pillRect.Width + ex * 2, pillRect.Height + ex * 2);
            int ga = 24 - ring * 5;
            GraphicsPath gp;
            AddRoundedRectPath(gp, gr.X, gr.Y, gr.Width, gr.Height, gr.Height);
            LinearGradientBrush br(gr,
                isDone ? Color((BYTE)ga, 42, 235, 165) : Color((BYTE)ga, 0, 232, 255),
                isDone ? Color((BYTE)ga, 34, 211, 238) : Color((BYTE)ga, 162, 82, 255),
                LinearGradientModeHorizontal);
            Pen pen(&br, 3.0f);
            g.DrawPath(&pen, &gp);
        }

        GraphicsPath pillPath;
        AddRoundedRectPath(pillPath, pillRect.X, pillRect.Y, pillRect.Width, pillRect.Height, pillRect.Height);
        {
            LinearGradientBrush bodyBr(pillRect, Color(234, 15, 19, 32), Color(238, 10, 12, 22), LinearGradientModeVertical);
            g.FillPath(&bodyBr, &pillPath);
        }

        GraphicsState st = g.Save();
        g.SetClip(&pillPath);

        {
            RectF sbr(pillRect.X, pillRect.Y - 1.0f, pillRect.Width, PILL_H * 0.58f);
            RectF sfr(pillRect.X, pillRect.Y, pillRect.Width, PILL_H * 0.52f);
            LinearGradientBrush sBr(sbr, Color(24, 210, 240, 255), Color(0, 210, 240, 255), LinearGradientModeVertical);
            sBr.SetWrapMode(WrapModeTileFlipXY);
            Color cols[3] = { Color(24, 215, 242, 255), Color(7, 215, 242, 255), Color(0, 215, 242, 255) };
            REAL pos[3] = { 0.0f, 0.38f, 1.0f };
            sBr.SetInterpolationColors(cols, pos, 3);
            g.FillRectangle(&sBr, sfr);
        }

        {
            GraphicsPath nebPath;
            nebPath.AddEllipse(pillRect.X + 26.0f, CANVAS_H * 0.5f - 22.0f, 200.0f, 44.0f);
            PathGradientBrush pgb(&nebPath);
            pgb.SetCenterColor(isDone ? Color(34, 48, 232, 165) : Color(42, 38, 196, 255));
            Color surr[1] = { Color(0, 120, 60, 255) };
            int cnt = 1;
            pgb.SetSurroundColors(surr, &cnt);
            g.FillPath(&pgb, &nebPath);
        }
        g.Restore(st);

        {
            LinearGradientBrush rimBr(pillRect,
                isDone ? Color(215, 65, 240, 165) : Color(220, 24, 245, 255),
                isDone ? Color(180, 34, 215, 245) : Color(205, 180, 90, 255),
                LinearGradientModeHorizontal);
            Pen rimPen(&rimBr, 1.45f);
            g.DrawPath(&rimPen, &pillPath);
        }
        return bmp;
    }

    void DrawRibbon(Graphics& g, float x0, float w, float cy, int layer, float glowW, int glowA, Color c0, Color c1) {
        const int segs = 36;
        PointF pts[37];
        for (int i = 0; i <= segs; ++i) {
            float u = i / (float)segs;
            pts[i] = PointF(x0 + u * w, EvalWaveY(u, _time, _smoothLevel, cy, layer));
        }

        RectF gb(x0, cy - 22.0f, w, 44.0f);
        REAL pos4[4] = { 0.0f, 0.14f, 0.86f, 1.0f };

        {
            LinearGradientBrush br(gb, Color(0, 0, 0, 0), Color(0, 0, 0, 0), LinearGradientModeHorizontal);
            Color cols[4] = {
                Color(0, c0.GetR(), c0.GetG(), c0.GetB()),
                Color((BYTE)glowA, c0.GetR(), c0.GetG(), c0.GetB()),
                Color((BYTE)glowA, c1.GetR(), c1.GetG(), c1.GetB()),
                Color(0, c1.GetR(), c1.GetG(), c1.GetB())
            };
            br.SetInterpolationColors(cols, pos4, 4);
            Pen pen(&br, glowW);
            pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
            g.DrawCurve(&pen, pts, segs + 1, 0.45f);
        }
        {
            LinearGradientBrush br(gb, Color(0, 0, 0, 0), Color(0, 0, 0, 0), LinearGradientModeHorizontal);
            Color cols[4] = {
                Color(0, c0.GetR(), c0.GetG(), c0.GetB()),
                c0, c1,
                Color(0, c1.GetR(), c1.GetG(), c1.GetB())
            };
            br.SetInterpolationColors(cols, pos4, 4);
            Pen pen(&br, layer == 0 ? 1.85f : 1.25f);
            pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
            g.DrawCurve(&pen, pts, segs + 1, 0.45f);
        }
        if (layer == 0) {
            int wa = std::min(255, (int)(165 + _smoothLevel * 85));
            LinearGradientBrush br(gb, Color(0, 0, 0, 0), Color(0, 0, 0, 0), LinearGradientModeHorizontal);
            Color cols[4] = {
                Color(0, 225, 250, 255),
                Color((BYTE)wa, 225, 250, 255),
                Color((BYTE)wa, 235, 225, 255),
                Color(0, 235, 225, 255)
            };
            br.SetInterpolationColors(cols, pos4, 4);
            Pen pen(&br, 0.95f);
            g.DrawCurve(&pen, pts, segs + 1, 0.45f);
        }
    }

    void DrawParticles(Graphics& g, float intensity, float clipL, float clipR) {
        float span = std::max(1.0f, clipR - clipL);
        Pen tailPen(Color(255, 255, 255, 255), 1.2f);
        tailPen.SetStartCap(LineCapRound);
        tailPen.SetEndCap(LineCapRound);
        SolidBrush sb(Color(255, 255, 255, 255));

        for (int i = 0; i < PARTICLE_COUNT; ++i) {
            const FlowParticle& p = _particles[i];
            if (p.x < clipL - 4.0f || p.x > clipR + 4.0f) continue;

            float u = std::max(0.0f, std::min(1.0f, (p.x - clipL) / span));
            float edgeFade = std::sin(u * PI_F);
            float lifeT = std::max(0.0f, std::min(1.0f, p.life / std::max(0.01f, p.maxLife)));
            float af = std::sin(lifeT * PI_F) * edgeFade * intensity;
            if (af <= 0.05f) continue;

            float tailLen = (_mode == PILL_TRANSCRIBING) ? 6.5f : (4.0f + _smoothLevel * 4.0f);
            float mx = p.x - p.vx * (tailLen * 0.45f);
            float my = p.y - p.vy * (tailLen * 0.25f);
            float tx = p.x - p.vx * tailLen;
            float ty = p.y - p.vy * (tailLen * 0.5f);

            tailPen.SetWidth(std::max(0.8f, p.size * 0.65f));
            tailPen.SetColor(LerpPalette(p.hueT, (int)(55 * af)));
            g.DrawLine(&tailPen, tx, ty, mx, my);

            tailPen.SetWidth(std::max(0.95f, p.size * 0.85f));
            tailPen.SetColor(LerpPalette(p.hueT, (int)(155 * af)));
            g.DrawLine(&tailPen, mx, my, p.x, p.y);

            float outerR = p.size * 2.8f;
            sb.SetColor(LerpPalette(p.hueT, (int)(28 * af)));
            g.FillEllipse(&sb, p.x - outerR, p.y - outerR, outerR * 2, outerR * 2);

            float midR = p.size * 1.6f;
            sb.SetColor(LerpPalette(p.hueT, (int)(76 * af)));
            g.FillEllipse(&sb, p.x - midR, p.y - midR, midR * 2, midR * 2);

            float coreR = std::max(0.75f, p.size * 0.65f);
            sb.SetColor(Color((BYTE)std::min(255, (int)(248 * af)), 242, 252, 255));
            g.FillEllipse(&sb, p.x - coreR, p.y - coreR, coreR * 2, coreR * 2);
        }
    }

    void RenderFrame(Graphics& g) {
        g.SetCompositingMode(CompositingModeSourceCopy);
        g.DrawImage((_mode == PILL_DONE) ? _bgDone : _bgNeon, 0, 0);
        g.SetCompositingMode(CompositingModeSourceOver);

        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

        RectF pillRect((REAL)GLOW_PAD, (REAL)GLOW_PAD, (REAL)PILL_W, (REAL)PILL_H);
        GraphicsPath clipPath;
        AddRoundedRectPath(clipPath, pillRect.X, pillRect.Y, pillRect.Width, pillRect.Height, pillRect.Height);

        GraphicsState st = g.Save();
        g.SetClip(&clipPath);

        float cy = CANVAS_H * 0.5f;

        if (_mode == PILL_RECORDING) {
            float orbCx = pillRect.X + 26.0f;
            float rPhase = std::fmod(_time * 1.6f, 1.0f);
            float rRad = 5.5f + rPhase * (9.5f + _smoothLevel * 6.5f);
            int rA = (int)((1.0f - rPhase) * (130.0f + _smoothLevel * 90.0f));
            if (rA > 4) {
                Pen rp(Color((BYTE)std::min(255, rA), 34, 243, 255), 1.4f);
                g.DrawEllipse(&rp, orbCx - rRad, cy - rRad, rRad * 2, rRad * 2);
            }
            float hR = 8.5f + _smoothLevel * 3.5f;
            SolidBrush hb(Color(75, 0, 232, 255));
            g.FillEllipse(&hb, orbCx - hR, cy - hR, hR * 2, hR * 2);
            SolidBrush cb(Color(245, 80, 245, 255));
            g.FillEllipse(&cb, orbCx - 4.5f, cy - 4.5f, 9.0f, 9.0f);
            SolidBrush wb(Color(245, 235, 252, 255));
            g.FillEllipse(&wb, orbCx - 2.2f, cy - 2.2f, 4.4f, 4.4f);

            float waveL = pillRect.X + 46.0f;
            float waveR = pillRect.X + pillRect.Width - 74.0f;
            float waveW = waveR - waveL;

            DrawRibbon(g, waveL, waveW, cy, 2, 4.6f, 38, Color(145, 168, 85, 255), Color(145, 236, 72, 153));
            DrawRibbon(g, waveL, waveW, cy, 1, 3.8f, 52, Color(185, 56, 189, 248), Color(185, 139, 92, 246));
            DrawRibbon(g, waveL, waveW, cy, 0, 5.2f, 65, Color(235, 34, 243, 255), Color(235, 168, 85, 255));
            DrawParticles(g, 1.0f, waveL, waveR);

            // Calm, non-anxious single-line duration display (fits 10.0s~60.0s without wrapping)
            wchar_t dur[32];
            std::swprintf(dur, 32, L"%.1fs", _seconds);
            SolidBrush tb(Color(228, 215, 242, 255));
            RectF tr(pillRect.X + pillRect.Width - 80.0f, pillRect.Y, 68.0f, (REAL)PILL_H);
            g.DrawString(dur, -1, _fontTime, tr, _sfRight, &tb);
        } else if (_mode == PILL_ENROLL) {
            float orbCx = pillRect.X + 26.0f;
            float rPhase = std::fmod(_time * 1.4f, 1.0f);
            float rRad = 5.5f + rPhase * (8.5f + _smoothLevel * 6.0f);
            int rA = (int)((1.0f - rPhase) * 180.0f);
            if (rA > 4) {
                Pen rp(Color((BYTE)std::min(255, rA), 186, 104, 255), 1.5f);
                g.DrawEllipse(&rp, orbCx - rRad, cy - rRad, rRad * 2, rRad * 2);
            }
            SolidBrush cb(Color(245, 186, 104, 255));
            g.FillEllipse(&cb, orbCx - 4.5f, cy - 4.5f, 9.0f, 9.0f);
            SolidBrush wb(Color(245, 248, 238, 255));
            g.FillEllipse(&wb, orbCx - 2.0f, cy - 2.0f, 4.0f, 4.0f);

            // Live mini ribbon on right half + prompt on left
            float waveL = pillRect.X + 188.0f;
            float waveR = pillRect.X + pillRect.Width - 16.0f;
            DrawRibbon(g, waveL, waveR - waveL, cy, 0, 4.2f, 55, Color(235, 34, 243, 255), Color(235, 186, 104, 255));
            DrawParticles(g, 0.85f, waveL, waveR);

            SolidBrush tb(Color(245, 236, 246, 255));
            RectF tr(pillRect.X + 44.0f, pillRect.Y, 146.0f, (REAL)PILL_H);
            g.DrawString(_message.c_str(), -1, _fontText, tr, _sfLeft, &tb);
        } else if (_mode == PILL_TRANSCRIBING) {
            float cx = pillRect.X + 26.0f;
            float spin = std::fmod(_time * 320.0f, 360.0f);
            Pen tp(Color(48, 120, 200, 255), 2.0f);
            g.DrawEllipse(&tp, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
            Pen ap1(Color(240, 34, 243, 255), 2.2f);
            ap1.SetStartCap(LineCapRound); ap1.SetEndCap(LineCapRound);
            g.DrawArc(&ap1, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f, spin, 125.0f);
            Pen ap2(Color(215, 180, 100, 255), 1.8f);
            ap2.SetStartCap(LineCapRound); ap2.SetEndCap(LineCapRound);
            g.DrawArc(&ap2, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f, spin + 180.0f, 85.0f);

            SolidBrush tb(Color(244, 234, 248, 255));
            RectF tr(pillRect.X + 46.0f, pillRect.Y, 96.0f, (REAL)PILL_H);
            g.DrawString(L"识别中...", -1, _fontText, tr, _sfLeft, &tb);

            DrawParticles(g, 0.95f, pillRect.X + 124.0f, pillRect.X + pillRect.Width - 18.0f);
        } else {
            DrawParticles(g, 0.22f, pillRect.X + 44.0f, pillRect.X + pillRect.Width - 16.0f);
            Color acc = (_mode == PILL_DONE) ? Color(255, 66, 235, 158)
                      : (_mode == PILL_LOADING) ? Color(255, 245, 190, 72)
                      : Color(255, 56, 200, 255);
            float cx = pillRect.X + 25.0f;
            SolidBrush hb(Color(65, acc.GetR(), acc.GetG(), acc.GetB()));
            g.FillEllipse(&hb, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
            SolidBrush cb(acc);
            g.FillEllipse(&cb, cx - 4.5f, cy - 4.5f, 9.0f, 9.0f);
            SolidBrush sb(Color(220, 255, 255, 255));
            g.FillEllipse(&sb, cx - 1.8f, cy - 1.8f, 3.6f, 3.6f);

            SolidBrush tb(Color(242, 236, 244, 255));
            RectF tr(pillRect.X + 44.0f, pillRect.Y, PILL_W - 58.0f, (REAL)PILL_H);
            g.DrawString(_message.c_str(), -1, _fontText, tr, _sfEllipsis, &tb);
        }

        g.Restore(st);
    }

    void RenderAndPush() {
        if (!_hwnd || !_surface) return;
        { Graphics g(_surface); RenderFrame(g); }

        HDC screenDc = GetDC(NULL);
        HDC memDc = CreateCompatibleDC(screenDc);
        HBITMAP hBmp = NULL;
        _surface->GetHBITMAP(Color(0, 0, 0, 0), &hBmp);
        if (hBmp) {
            HGDIOBJ oldBmp = SelectObject(memDc, hBmp);
            SIZE sz = { CANVAS_W, CANVAS_H };
            POINT ptSrc = { 0, 0 };
            POINT ptDst = { _left, _top };
            BLENDFUNCTION bf;
            bf.BlendOp = AC_SRC_OVER;
            bf.BlendFlags = 0;
            bf.SourceConstantAlpha = (BYTE)std::max(0, std::min(255, (int)(_fadeAlpha * 255.0f)));
            bf.AlphaFormat = AC_SRC_ALPHA;
            UpdateLayeredWindow(_hwnd, screenDc, &ptDst, &sz, memDc, &ptSrc, 0, &bf, ULW_ALPHA);
            SelectObject(memDc, oldBmp);
            DeleteObject(hBmp);
        }
        DeleteDC(memDc);
        ReleaseDC(NULL, screenDc);
    }

    HWND _hwnd;
    Bitmap* _surface;
    Bitmap* _bgNeon;
    Bitmap* _bgDone;
    Font* _fontTime;
    Font* _fontText;
    StringFormat* _sfLeft;
    StringFormat* _sfRight;
    StringFormat* _sfEllipsis;
    FlowParticle _particles[PARTICLE_COUNT];
    PillMode _mode;
    std::wstring _message;
    float _targetLevel, _smoothLevel;
    double _seconds;
    float _time, _fadeAlpha;
    bool _fadingOut, _visible;
    uint32_t _rngState;
    UINT _intervalMs;
    int _left, _top;
};

// ============================================================================
// Main Application State & Dual-Mode Controller
// ============================================================================
struct AsrResultPayload {
    std::string text;
    std::string err;
    bool ok;
};

struct AppState {
    HWND hMsgWnd = NULL;
    HHOOK hKeyHook = NULL;
    NOTIFYICONDATAW nid;
    HICON iconReady = NULL;
    HICON iconWake  = NULL;
    HICON iconRec   = NULL;
    HICON iconBusy  = NULL;

    OverlayPill pill;
    DualAudioEngine audio;
    AsrWorkerClient worker;

    int pttVk = VK_RMENU;
    int idleReleaseSec = 15;
    bool restoreClipboard = true;
    bool wakeEnabled = false;
    int wakeSensitivity = 1; // 0 = strict, 1 = normal, 2 = high
    int wakeStopMs = 2200;   // 1500 / 2200 / 3000 ms pause before auto-stop
    bool preferRealtekMic = true;
    bool wakeChime = true;

    volatile LONG pttHeld = 0;
    volatile LONG busyTranscribing = 0;
    bool enrolling = false;
    std::vector<VoiceWake::WakeTemplate> enrollSamples;
    std::vector<std::vector<float>> enrollRawClips;
    ULONGLONG recStartTick = 0;

    std::wstring lastTranscript;
    std::wstring savedClipText;
    std::wstring pastedClipText;
    bool pendingClipRestore = false;
};

static AppState* g_app = NULL;

static float ComputeAdaptiveThreshold(const VoiceWake::MfccDtwEngine& eng, int sens) {
    float sc = eng.HasTemplates() ? eng.ComputeSelfConsistency() : 0.45f;
    // Calibrate directly from user's real voice self-consistency across the 3 enrolled takes!
    float mul = (sens == 0) ? 1.05f : ((sens == 2) ? 1.35f : 1.20f);
    float minTh = (sens == 0) ? 0.28f : ((sens == 2) ? 0.42f : 0.34f);
    float maxTh = (sens == 0) ? 0.72f : ((sens == 2) ? 0.92f : 0.82f);
    return std::max(minTh, std::min(maxTh, sc * mul));
}

static void RefreshWakeThreshold(AppState& app, bool logIt) {
    float th = ComputeAdaptiveThreshold(app.audio.WakeEngine(), app.wakeSensitivity);
    app.audio.SetWakeThreshold(th);
    if (logIt && app.audio.WakeEngine().HasTemplates()) {
        char b[96];
        std::snprintf(b, sizeof(b), "Wake calibrated: self_consistency=%.3f sens=%d thresh=%.3f",
                      app.audio.WakeEngine().ComputeSelfConsistency(), app.wakeSensitivity, th);
        LogMessage(b);
    }
}

static HICON CreateTrayBadgeIcon(Color accent) {
    Bitmap bmp(32, 32, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.Clear(Color(0, 0, 0, 0));
        SolidBrush bg(Color(255, 34, 34, 42));
        g.FillEllipse(&bg, 1, 1, 30, 30);
        Pen ring(accent, 2.5f);
        g.DrawEllipse(&ring, 2.0f, 2.0f, 27.0f, 27.0f);
        SolidBrush mb(Color(255, 255, 255, 255));
        Pen mp(Color(255, 255, 255, 255), 2.2f);
        g.FillRectangle(&mb, 13, 7, 6, 11);
        g.FillEllipse(&mb, 13, 5, 6, 5);
        g.FillEllipse(&mb, 13, 15, 6, 5);
        g.DrawArc(&mp, 10.0f, 12.0f, 12.0f, 10.0f, 0.0f, 180.0f);
        g.DrawLine(&mp, 16, 22, 16, 26);
        g.DrawLine(&mp, 12, 26, 20, 26);
    }
    HICON hIcon = NULL;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

static std::wstring GetHotkeyName(int vk) {
    switch (vk) {
        case VK_RMENU: return L"右 Alt";
        case VK_RCONTROL: return L"右 Ctrl";
        case VK_F8: return L"F8";
        case VK_F9: return L"F9";
        case VK_CAPITAL: return L"CapsLock";
        default: return L"快捷键";
    }
}

static bool IsAutoStartEnabled() {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;
    wchar_t buf[MAX_PATH * 2] = {0};
    DWORD sz = sizeof(buf), type = 0;
    LONG r = RegQueryValueExW(hKey, L"VoiceType", NULL, &type, (LPBYTE)buf, &sz);
    RegCloseKey(hKey);
    return (r == ERROR_SUCCESS && buf[0] != L'\0');
}

static void SetAutoStart(bool enable) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hKey) != ERROR_SUCCESS)
        return;
    if (enable) {
        std::wstring val = L"\"" + GetExePath() + L"\"";
        RegSetValueExW(hKey, L"VoiceType", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"VoiceType");
    }
    RegCloseKey(hKey);
}

static void LoadConfig(AppState& app) {
    std::wstring path = GetBaseDir() + L"\\config.ini";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD sz = GetFileSize(h, NULL);
    if (sz > 0 && sz < 8192) {
        std::string content(sz, '\0');
        DWORD rd = 0;
        ReadFile(h, &content[0], sz, &rd, NULL);
        size_t pos = 0;
        while (pos < content.size()) {
            size_t nl = content.find('\n', pos);
            std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
            pos = (nl == std::string::npos) ? content.size() : (nl + 1);
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = TrimUtf8(line.substr(0, eq));
            std::string v = TrimUtf8(line.substr(eq + 1));
            if (k == "HotkeyVk") app.pttVk = std::atoi(v.c_str());
            else if (k == "IdleReleaseSec") app.idleReleaseSec = std::atoi(v.c_str());
            else if (k == "RestoreClipboard") app.restoreClipboard = (v == "True" || v == "true" || v == "1");
            else if (k == "WakeEnabled") app.wakeEnabled = (v == "True" || v == "true" || v == "1");
            else if (k == "WakeSensitivity") app.wakeSensitivity = std::max(0, std::min(2, std::atoi(v.c_str())));
            else if (k == "WakeStopMs") app.wakeStopMs = std::max(1000, std::min(5000, std::atoi(v.c_str())));
            else if (k == "PreferRealtekMic") app.preferRealtekMic = (v == "True" || v == "true" || v == "1");
            else if (k == "WakeChime") app.wakeChime = (v == "True" || v == "true" || v == "1");
        }
    }
    CloseHandle(h);
}

static void SaveConfig(const AppState& app) {
    std::wstring path = GetBaseDir() + L"\\config.ini";
    char buf[512];
    int n = std::snprintf(buf, sizeof(buf),
        "HotkeyVk=%d\r\nIdleReleaseSec=%d\r\nRestoreClipboard=%s\r\n"
        "WakeEnabled=%s\r\nWakeSensitivity=%d\r\nWakeStopMs=%d\r\nPreferRealtekMic=%s\r\nWakeChime=%s\r\n",
        app.pttVk, app.idleReleaseSec, app.restoreClipboard ? "True" : "False",
        app.wakeEnabled ? "True" : "False", app.wakeSensitivity, app.wakeStopMs,
        app.preferRealtekMic ? "True" : "False", app.wakeChime ? "True" : "False");
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(h, buf, (DWORD)n, &w, NULL);
        CloseHandle(h);
    }
}

static void UpdateTrayIcon(AppState& app, HICON icon, const std::wstring& tip) {
    app.nid.hIcon = icon;
    std::wcsncpy(app.nid.szTip, tip.c_str(), 127);
    app.nid.szTip[127] = L'\0';
    app.nid.uFlags = NIF_ICON | NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &app.nid);
}

static void UpdateStandbyTray(AppState& app) {
    if (app.wakeEnabled && app.audio.WakeEngine().HasTemplates()) {
        UpdateTrayIcon(app, app.iconWake, L"VoiceType 24h语音唤醒待命中（也可用 " + GetHotkeyName(app.pttVk) + L"）");
    } else {
        UpdateTrayIcon(app, app.iconReady, L"VoiceType 就绪 - 按住 " + GetHotkeyName(app.pttVk) + L" 说话");
    }
}

static void ResumeStandbyOrCloseMic(AppState& app) {
    if (app.wakeEnabled && app.audio.WakeEngine().HasTemplates()) {
        if (!app.audio.EnterWakeStandby()) {
            app.wakeEnabled = false;
            SaveConfig(app);
            app.pill.ShowStatus(PILL_INFO, L"麦克风打开失败，已关闭语音唤醒", 2200);
        }
    } else {
        app.audio.CloseDevice();
    }
    UpdateStandbyTray(app);
}

static void ScheduleOrReleaseWorker(AppState& app) {
    KillTimer(app.hMsgWnd, TIMER_IDLE_UNLOAD);
    if (app.idleReleaseSec <= 0) {
        app.worker.ShutdownWorker(false);
        TrimWorkingSet();
    } else {
        SetTimer(app.hMsgWnd, TIMER_IDLE_UNLOAD, (UINT)(app.idleReleaseSec * 1000), NULL);
    }
}

struct TranscribeJob {
    AppState* app;
    std::vector<float> samples;
    double durationSec;
};

static void SubmitSamplesForAsr(AppState& app, std::vector<float>& samples, double durSec, float peak) {
    if (durSec < 0.25 || samples.size() < 4000) {
        app.pill.HidePill();
        ResumeStandbyOrCloseMic(app);
        ScheduleOrReleaseWorker(app);
        return;
    }
    if (peak < 0.002f) {
        app.pill.ShowStatus(PILL_INFO, L"未检测到声音，请检查麦克风", 1800);
        ResumeStandbyOrCloseMic(app);
        ScheduleOrReleaseWorker(app);
        return;
    }

    InterlockedExchange(&app.busyTranscribing, 1);
    UpdateTrayIcon(app, app.iconBusy, L"VoiceType - 识别中...");
    app.pill.ShowStatus(PILL_TRANSCRIBING, L"识别中...", 0);

    TranscribeJob* job = new TranscribeJob();
    job->app = &app;
    job->samples.swap(samples);
    job->durationSec = durSec;

    HANDLE ht = CreateThread(NULL, 65536, [](LPVOID lp) -> DWORD {
        TranscribeJob* j = (TranscribeJob*)lp;
        AsrResultPayload* payload = new AsrResultPayload();
        ULONGLONG t0 = GetTickCount64();
        DWORD timeoutMs = (DWORD)std::min(60000.0, std::max(18000.0, 14000.0 + j->durationSec * 450.0));
        payload->ok = j->app->worker.Transcribe(j->samples, 16000, timeoutMs, payload->text, payload->err);
        ULONGLONG dt = GetTickCount64() - t0;
        if (dt > 5000) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "Slow transcribe: audio=%.1fs elapsed=%llums", j->durationSec, dt);
            LogMessage(buf);
        }
        PostMessageW(j->app->hMsgWnd, WM_APP_ASR_DONE, 0, (LPARAM)payload);
        delete j;
        return 0;
    }, job, 0, NULL);
    if (ht) CloseHandle(ht);
}

static void StartEnrollFlow(AppState& app) {
    if (app.busyTranscribing) return;
    KillTimer(app.hMsgWnd, TIMER_METER);
    KillTimer(app.hMsgWnd, TIMER_ENROLL_ARM);
    app.enrolling = true;
    app.enrollSamples.clear();
    app.enrollRawClips.clear();
    if (!app.audio.EnsureDeviceOpen()) {
        app.enrolling = false;
        LogMessage("Enroll failed: EnsureDeviceOpen returned false");
        app.pill.ShowStatus(PILL_INFO, L"麦克风打开失败，无法录制唤醒词", 2200);
        return;
    }
    app.audio.PauseToIdleMode();
    UpdateTrayIcon(app, app.iconRec, L"VoiceType - 准备录制唤醒词 (1/3)");
    SetTimer(app.hMsgWnd, TIMER_METER, 33, NULL);
    app.pill.ShowStatus(PILL_ENROLL, L"准备说唤醒词 (1/3)...", 0);
    // 550ms grace delay so the tray menu mouse click never gets recorded as template #1!
    SetTimer(app.hMsgWnd, TIMER_ENROLL_ARM, 550, NULL);
}

static void CancelEnrollFlow(AppState& app) {
    if (!app.enrolling) return;
    app.enrolling = false;
    app.enrollSamples.clear();
    app.enrollRawClips.clear();
    KillTimer(app.hMsgWnd, TIMER_METER);
    KillTimer(app.hMsgWnd, TIMER_ENROLL_ARM);
    app.pill.ShowStatus(PILL_INFO, L"已取消录制唤醒词", 1200);
    ResumeStandbyOrCloseMic(app);
}

static void HandleEnrollClip(AppState& app) {
    if (!app.enrolling) return;
    std::vector<float> clip = app.audio.TakeEnrollAudio();
    VoiceWake::WakeTemplate tpl;
    if (!app.audio.WakeEngine().BuildTemplateFromAudio(clip, tpl)) {
        int step = (int)app.enrollSamples.size() + 1;
        wchar_t msg[64];
        std::swprintf(msg, 64, L"太短或杂音，请重说 (%d/3)...", step);
        app.pill.ShowStatus(PILL_ENROLL, msg, 0);
        SetTimer(app.hMsgWnd, TIMER_ENROLL_ARM, 350, NULL);
        return;
    }

    char logBuf[96];
    std::snprintf(logBuf, sizeof(logBuf), "Enroll sample %d/3 accepted: %d frames (%.2fs)",
                  (int)app.enrollSamples.size() + 1, tpl.numFrames, tpl.numFrames * 0.01f);
    LogMessage(logBuf);

    app.enrollSamples.push_back(std::move(tpl));
    app.enrollRawClips.push_back(std::move(clip));
    int doneCnt = (int)app.enrollSamples.size();
    if (doneCnt < 3) {
        if (app.wakeChime) PlayChimeAsync(1);
        wchar_t msg[64];
        std::swprintf(msg, 64, L"已录 %d 遍，请再说 (%d/3)...", doneCnt, doneCnt + 1);
        app.pill.ShowStatus(PILL_ENROLL, msg, 0);
        UpdateTrayIcon(app, app.iconRec, L"VoiceType - 正在录制唤醒词");
        // Non-blocking 380ms pause so chime completely finishes before arming next pass
        SetTimer(app.hMsgWnd, TIMER_ENROLL_ARM, 380, NULL);
    } else {
        app.enrolling = false;
        KillTimer(app.hMsgWnd, TIMER_METER);
        KillTimer(app.hMsgWnd, TIMER_ENROLL_ARM);
        app.audio.WakeEngine().SetTemplates(app.enrollSamples);
        app.enrollSamples.clear();
        app.audio.WakeEngine().SaveTemplates(GetBaseDir() + L"\\wakeword.dat");
        if (app.audio.WakeEngine().BuildVoiceProfileFromClips(app.enrollRawClips)) {
            app.audio.WakeEngine().SaveVoiceProfile(GetBaseDir() + L"\\voiceprint.dat");
            const VoiceWake::VoiceProfile& vp = app.audio.WakeEngine().GetVoiceProfile();
            std::snprintf(logBuf, sizeof(logBuf), "Voiceprint saved: F0=[%.0f..%.0fHz] med=%.0fHz", vp.f0Low, vp.f0High, vp.f0Median);
            LogMessage(logBuf);
        }
        app.enrollRawClips.clear();
        app.enrollRawClips.shrink_to_fit();
        RefreshWakeThreshold(app, true);
        app.wakeEnabled = true;
        SaveConfig(app);
        if (app.wakeChime) PlayChimeAsync(2);
        app.pill.ShowStatus(PILL_DONE, L"唤醒词已就绪！随时喊一声即可输入", 2800);
        Sleep(260);
        ResumeStandbyOrCloseMic(app);
        SetTimer(app.hMsgWnd, TIMER_TRIM_WS, 3500, NULL);
    }
}

static void StartPttRecording(AppState& app) {
    if (app.busyTranscribing || app.enrolling) return;
    if (app.audio.Mode() == CAP_PTT || app.audio.Mode() == CAP_WAKE_DICTATE) return;
    KillTimer(app.hMsgWnd, TIMER_IDLE_UNLOAD);

    if (!app.audio.StartPttCapture()) {
        InterlockedExchange(&app.pttHeld, 0);
        app.pill.ShowStatus(PILL_INFO, L"麦克风打开失败", 2000);
        return;
    }

    HANDLE ht = CreateThread(NULL, 65536, [](LPVOID lp) -> DWORD {
        ((AppState*)lp)->worker.Prewarm();
        return 0;
    }, &app, 0, NULL);
    if (ht) CloseHandle(ht);

    app.recStartTick = GetTickCount64();
    UpdateTrayIcon(app, app.iconRec, L"VoiceType - 正在聆听...");
    SetTimer(app.hMsgWnd, TIMER_METER, 33, NULL);
    app.pill.ShowStatus(PILL_RECORDING, L"", 0);
    app.pill.UpdateRecording(0.0f, 0.0);
}

static void StopPttOrWakeDictation(AppState& app, bool cancelled, bool noSpeechAutoCancel) {
    AudioCaptureMode m = app.audio.Mode();
    if (m != CAP_PTT && m != CAP_WAKE_DICTATE && !noSpeechAutoCancel) {
        if (m == CAP_IDLE && !cancelled) {
            // Possibly triggered by WM_APP_WAKE_VAD_DONE which already transitioned to CAP_IDLE
        } else {
            return;
        }
    }

    KillTimer(app.hMsgWnd, TIMER_METER);
    double durSec = (GetTickCount64() - app.recStartTick) / 1000.0;
    float peak = app.audio.PeakLevel();
    bool closeAfter = !(app.wakeEnabled && app.audio.WakeEngine().HasTemplates());
    std::vector<float> samples = app.audio.TakeCapturedAudio(closeAfter);

    if (cancelled) {
        app.pill.ShowStatus(PILL_INFO, L"已取消本次录音", 900);
        ResumeStandbyOrCloseMic(app);
        ScheduleOrReleaseWorker(app);
        return;
    }
    if (noSpeechAutoCancel) {
        app.pill.ShowStatus(PILL_INFO, L"未听到内容，已取消", 1100);
        ResumeStandbyOrCloseMic(app);
        ScheduleOrReleaseWorker(app);
        return;
    }

    SubmitSamplesForAsr(app, samples, durSec, peak);
}

static void HandleWakeTriggered(AppState& app) {
    if (app.busyTranscribing || app.enrolling || app.pttHeld) return;
    KillTimer(app.hMsgWnd, TIMER_IDLE_UNLOAD);

    if (app.wakeChime) PlayChimeAsync(0);

    // Parallel pre-warm SenseVoice worker immediately!
    HANDLE ht = CreateThread(NULL, 65536, [](LPVOID lp) -> DWORD {
        ((AppState*)lp)->worker.Prewarm();
        return 0;
    }, &app, 0, NULL);
    if (ht) CloseHandle(ht);

    if (!app.audio.StartWakeDictation()) {
        ResumeStandbyOrCloseMic(app);
        return;
    }

    app.recStartTick = GetTickCount64();
    UpdateTrayIcon(app, app.iconRec, L"VoiceType - 已唤醒，请说话...");
    SetTimer(app.hMsgWnd, TIMER_METER, 33, NULL);
    app.pill.ShowStatus(PILL_RECORDING, L"", 0);
    app.pill.UpdateRecording(0.0f, 0.0);
}

static void ShowTrayMenu(AppState& app) {
    HMENU hMenu = CreatePopupMenu();
    bool wakeActive = (app.wakeEnabled && app.audio.WakeEngine().HasTemplates());
    std::wstring status = wakeActive
        ? (L"状态：24h语音唤醒待命中 + " + GetHotkeyName(app.pttVk))
        : (L"状态：就绪（按住 " + GetHotkeyName(app.pttVk) + L" 说话）");
    AppendMenuW(hMenu, MF_STRING | MF_GRAYED, 0, L"VoiceType 离线语音输入（纯原生双模版）");
    AppendMenuW(hMenu, MF_STRING | MF_GRAYED, 0, status.c_str());
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    // Wake-word submenu
    HMENU hWake = CreatePopupMenu();
    AppendMenuW(hWake, MF_STRING | (wakeActive ? MF_CHECKED : 0), CMD_WAKE_TOGGLE, L"开启 24h 语音唤醒（<10MB 纯C++）");
    AppendMenuW(hWake, MF_STRING, CMD_WAKE_ENROLL,
                app.audio.WakeEngine().HasTemplates() ? L"重新录制 / 更换唤醒词（说 3 遍）" : L"录制唤醒词（说 3 遍）...");
    AppendMenuW(hWake, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hWake, MF_STRING | (app.wakeSensitivity == 0 ? MF_CHECKED : 0), CMD_WAKE_SENS_LOW, L"灵敏度：低误触（严格）");
    AppendMenuW(hWake, MF_STRING | (app.wakeSensitivity == 1 ? MF_CHECKED : 0), CMD_WAKE_SENS_MID, L"灵敏度：标准（推荐）");
    AppendMenuW(hWake, MF_STRING | (app.wakeSensitivity == 2 ? MF_CHECKED : 0), CMD_WAKE_SENS_HI,  L"灵敏度：高灵敏（易唤醒）");
    AppendMenuW(hWake, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hWake, MF_STRING | (app.wakeStopMs == 1500 ? MF_CHECKED : 0), CMD_STOP_15, L"说完停顿结束：1.5 秒（快节奏）");
    AppendMenuW(hWake, MF_STRING | (app.wakeStopMs == 2200 ? MF_CHECKED : 0), CMD_STOP_22, L"说完停顿结束：2.2 秒（推荐）");
    AppendMenuW(hWake, MF_STRING | (app.wakeStopMs == 3000 ? MF_CHECKED : 0), CMD_STOP_30, L"说完停顿结束：3.0 秒（从容思考）");
    AppendMenuW(hWake, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hWake, MF_STRING | (app.preferRealtekMic ? MF_CHECKED : 0), CMD_MIC_REALTEK, L"优先锁定本机 Realtek 麦克风（防蓝牙降音质）");
    AppendMenuW(hWake, MF_STRING | (app.wakeChime ? MF_CHECKED : 0), CMD_WAKE_CHIME, L"唤醒提示音");
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hWake, L"语音唤醒（24h待机）");

    AppendMenuW(hMenu, MF_STRING | (app.lastTranscript.empty() ? MF_GRAYED : 0), CMD_COPY_LAST, L"复制上次识别文字");

    HMENU hHk = CreatePopupMenu();
    AppendMenuW(hHk, MF_STRING | (app.pttVk == VK_RMENU ? MF_CHECKED : 0), CMD_HK_RALT, L"右 Alt（推荐）");
    AppendMenuW(hHk, MF_STRING | (app.pttVk == VK_RCONTROL ? MF_CHECKED : 0), CMD_HK_RCTRL, L"右 Ctrl");
    AppendMenuW(hHk, MF_STRING | (app.pttVk == VK_F8 ? MF_CHECKED : 0), CMD_HK_F8, L"F8");
    AppendMenuW(hHk, MF_STRING | (app.pttVk == VK_F9 ? MF_CHECKED : 0), CMD_HK_F9, L"F9");
    AppendMenuW(hHk, MF_STRING | (app.pttVk == VK_CAPITAL ? MF_CHECKED : 0), CMD_HK_CAPS, L"CapsLock（大写锁定）");
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hHk, L"按住说话快捷键");

    HMENU hRel = CreatePopupMenu();
    AppendMenuW(hRel, MF_STRING | (app.idleReleaseSec == 15 ? MF_CHECKED : 0), CMD_REL_15, L"闲置 15 秒后释放（推荐）");
    AppendMenuW(hRel, MF_STRING | (app.idleReleaseSec == 0 ? MF_CHECKED : 0), CMD_REL_0, L"说完立即释放（极限省内存）");
    AppendMenuW(hRel, MF_STRING | (app.idleReleaseSec == 60 ? MF_CHECKED : 0), CMD_REL_60, L"闲置 60 秒后释放");
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hRel, L"模型内存释放策略");

    AppendMenuW(hMenu, MF_STRING | (app.restoreClipboard ? MF_CHECKED : 0), CMD_RESTORE_CLP, L"输入后自动恢复原剪贴板");
    AppendMenuW(hMenu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0), CMD_AUTOSTART, L"开机自动启动");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, CMD_OPEN_DIR, L"打开程序目录");
    AppendMenuW(hMenu, MF_STRING, CMD_EXIT, L"退出");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(app.hMsgWnd);
    TrackPopupMenu(hMenu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN | TPM_NONOTIFY, pt.x, pt.y, 0, app.hMsgWnd, NULL);
    PostMessageW(app.hMsgWnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
}

static LRESULT CALLBACK KeyboardHookProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode >= 0 && g_app) {
        const KBDLLHOOKSTRUCT* kb = (const KBDLLHOOKSTRUCT*)lp;
        int vk = (int)kb->vkCode;
        if (vk == g_app->pttVk) {
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
                if (g_app->audio.Mode() == CAP_WAKE_DICTATE) {
                    // Tapping PTT hotkey while in wake dictation finishes early immediately!
                    PostMessageW(g_app->hMsgWnd, WM_APP_PTT_UP, 0, 0);
                    return 1;
                }
                if (InterlockedCompareExchange(&g_app->pttHeld, 1, 0) == 0) {
                    PostMessageW(g_app->hMsgWnd, WM_APP_PTT_DOWN, 0, 0);
                }
                return 1;
            }
            if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
                if (InterlockedCompareExchange(&g_app->pttHeld, 0, 1) == 1) {
                    PostMessageW(g_app->hMsgWnd, WM_APP_PTT_UP, 0, 0);
                }
                return 1;
            }
        } else if (vk == VK_RETURN && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
            if (g_app->audio.Mode() == CAP_WAKE_DICTATE) {
                // Pressing Enter during wake dictation finishes early and transcribes immediately!
                PostMessageW(g_app->hMsgWnd, WM_APP_PTT_UP, 0, 0);
                return 1;
            }
        } else if (vk == VK_ESCAPE && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
            AudioCaptureMode m = g_app->audio.Mode();
            if (g_app->pttHeld || m == CAP_WAKE_DICTATE || g_app->enrolling) {
                InterlockedExchange(&g_app->pttHeld, 0);
                PostMessageW(g_app->hMsgWnd, WM_APP_PTT_CANCEL, 0, 0);
                return 1;
            }
        }
    }
    return CallNextHookEx(g_app ? g_app->hKeyHook : NULL, nCode, wp, lp);
}

static LRESULT CALLBACK MainMsgWndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppState* app = g_app;
    if (!app) return DefWindowProcW(hWnd, msg, wp, lp);

    switch (msg) {
        case WM_TRAYICON:
            if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                ShowTrayMenu(*app);
            } else if (lp == WM_LBUTTONDBLCLK) {
                std::wstring m = (app->wakeEnabled && app->audio.WakeEngine().HasTemplates())
                    ? (L"24h语音唤醒待命中 | 也可按住 " + GetHotkeyName(app->pttVk) + L" 说话")
                    : (L"按住 " + GetHotkeyName(app->pttVk) + L" 说话，松开自动上屏");
                app->pill.ShowStatus(PILL_INFO, m, 2200);
            }
            return 0;

        case WM_APP_PTT_DOWN:
            StartPttRecording(*app);
            return 0;

        case WM_APP_PTT_UP:
        case WM_APP_MAX_DUR:
            StopPttOrWakeDictation(*app, false, false);
            return 0;

        case WM_APP_PTT_CANCEL:
            if (app->enrolling) CancelEnrollFlow(*app);
            else StopPttOrWakeDictation(*app, true, false);
            return 0;

        case WM_APP_WAKE_HIT: {
            char lb[64];
            std::snprintf(lb, sizeof(lb), "Wake triggered: dist=%.3f", (int)wp / 1000.0f);
            LogMessage(lb);
            HandleWakeTriggered(*app);
            return 0;
        }

        case WM_APP_WAKE_VAD_DONE:
            StopPttOrWakeDictation(*app, false, (wp != 0));
            return 0;

        case WM_APP_ENROLL_CLIP:
            HandleEnrollClip(*app);
            return 0;

        case WM_APP_ASR_DONE: {
            AsrResultPayload* p = (AsrResultPayload*)lp;
            InterlockedExchange(&app->busyTranscribing, 0);

            if (!p->ok) {
                LogMessage("ASR error: " + p->err);
                app->pill.ShowStatus(PILL_INFO, L"识别出错：" + Utf8ToWide(p->err), 2400);
            } else if (p->text.empty()) {
                app->pill.ShowStatus(PILL_INFO, L"未识别到有效文字", 1200);
            } else {
                std::wstring wtext = Utf8ToWide(p->text);
                app->lastTranscript = wtext;

                KillTimer(hWnd, TIMER_CLIP_RESTORE);
                app->pendingClipRestore = false;
                if (app->restoreClipboard) {
                    if (GetClipboardUnicode(app->savedClipText)) app->pendingClipRestore = true;
                }
                if (SetClipboardUnicode(wtext)) {
                    app->pastedClipText = wtext;
                    Sleep(55);
                    SendCtrlV();
                    if (app->pendingClipRestore) SetTimer(hWnd, TIMER_CLIP_RESTORE, 950, NULL);
                }

                std::wstring preview = (wtext.size() > 14) ? (wtext.substr(0, 14) + L"…") : wtext;
                app->pill.ShowStatus(PILL_DONE, preview, 1100);
            }
            delete p;
            ResumeStandbyOrCloseMic(*app);
            ScheduleOrReleaseWorker(*app);
            return 0;
        }

        case WM_TIMER:
            if (wp == TIMER_METER) {
                AudioCaptureMode m = app->audio.Mode();
                if (m == CAP_PTT || m == CAP_WAKE_DICTATE || m == CAP_ENROLL) {
                    double sec = (GetTickCount64() - app->recStartTick) / 1000.0;
                    app->pill.UpdateRecording(app->audio.CurrentLevel(), sec);
                }
            } else if (wp == TIMER_IDLE_UNLOAD) {
                KillTimer(hWnd, TIMER_IDLE_UNLOAD);
                AudioCaptureMode m = app->audio.Mode();
                if (m != CAP_PTT && m != CAP_WAKE_DICTATE && !app->busyTranscribing) {
                    app->worker.ShutdownWorker(false);
                    TrimWorkingSet();
                }
            } else if (wp == TIMER_CLIP_RESTORE) {
                KillTimer(hWnd, TIMER_CLIP_RESTORE);
                if (app->pendingClipRestore) {
                    app->pendingClipRestore = false;
                    std::wstring cur;
                    if (GetClipboardUnicode(cur) && cur == app->pastedClipText) {
                        SetClipboardUnicode(app->savedClipText);
                    }
                }
            } else if (wp == TIMER_TRIM_WS) {
                KillTimer(hWnd, TIMER_TRIM_WS);
                TrimWorkingSet();
            } else if (wp == TIMER_ENROLL_ARM) {
                KillTimer(hWnd, TIMER_ENROLL_ARM);
                if (app->enrolling) {
                    int step = (int)app->enrollSamples.size() + 1;
                    wchar_t msg[64];
                    std::swprintf(msg, 64, L"请说唤醒词 (%d/3)...", step);
                    app->pill.ShowStatus(PILL_ENROLL, msg, 0);
                    app->audio.StartEnrollCapture();
                }
            }
            return 0;

        case WM_COMMAND: {
            UINT id = LOWORD(wp);
            auto setHotkey = [&](int vk) {
                app->pttVk = vk;
                SaveConfig(*app);
                UpdateStandbyTray(*app);
                app->pill.ShowStatus(PILL_INFO, L"快捷键已切换：" + GetHotkeyName(vk), 1500);
            };
            auto setRel = [&](int sec) {
                app->idleReleaseSec = sec;
                SaveConfig(*app);
                if (sec == 0 && !app->busyTranscribing) {
                    app->worker.ShutdownWorker(false);
                    TrimWorkingSet();
                }
                std::wstring m = (sec == 0) ? L"已设为：说完立即释放内存" : (L"已设为：闲置 " + std::to_wstring(sec) + L" 秒释放");
                app->pill.ShowStatus(PILL_INFO, m, 1500);
            };
            auto setSens = [&](int s, const wchar_t* label) {
                app->wakeSensitivity = s;
                RefreshWakeThreshold(*app, true);
                SaveConfig(*app);
                app->pill.ShowStatus(PILL_INFO, std::wstring(L"唤醒灵敏度：") + label, 1500);
            };

            auto setStopMs = [&](int ms, const wchar_t* label) {
                app->wakeStopMs = ms;
                app->audio.SetDictStopMs(ms);
                SaveConfig(*app);
                app->pill.ShowStatus(PILL_INFO, std::wstring(L"自动停顿结束已设为：") + label, 1500);
            };

            switch (id) {
                case CMD_WAKE_TOGGLE:
                    if (!app->wakeEnabled) {
                        if (!app->audio.WakeEngine().HasTemplates()) {
                            StartEnrollFlow(*app);
                        } else {
                            app->wakeEnabled = true;
                            SaveConfig(*app);
                            ResumeStandbyOrCloseMic(*app);
                            app->pill.ShowStatus(PILL_DONE, L"24h 语音唤醒已开启", 1800);
                            SetTimer(hWnd, TIMER_TRIM_WS, 2500, NULL);
                        }
                    } else {
                        app->wakeEnabled = false;
                        SaveConfig(*app);
                        ResumeStandbyOrCloseMic(*app);
                        TrimWorkingSet();
                        app->pill.ShowStatus(PILL_INFO, L"已关闭语音唤醒（内存已回落 ~2.7MB）", 1800);
                    }
                    break;
                case CMD_WAKE_ENROLL:
                    StartEnrollFlow(*app);
                    break;
                case CMD_WAKE_SENS_LOW: setSens(0, L"低误触（严格）"); break;
                case CMD_WAKE_SENS_MID: setSens(1, L"标准（推荐）"); break;
                case CMD_WAKE_SENS_HI:  setSens(2, L"高灵敏（易唤醒）"); break;
                case CMD_STOP_15: setStopMs(1500, L"1.5 秒"); break;
                case CMD_STOP_22: setStopMs(2200, L"2.2 秒"); break;
                case CMD_STOP_30: setStopMs(3000, L"3.0 秒"); break;
                case CMD_MIC_REALTEK:
                    app->preferRealtekMic = !app->preferRealtekMic;
                    app->audio.SetPreferRealtek(app->preferRealtekMic);
                    SaveConfig(*app);
                    if (app->audio.IsDeviceOpen()) {
                        app->audio.CloseDevice();
                        ResumeStandbyOrCloseMic(*app);
                    }
                    app->pill.ShowStatus(PILL_INFO, app->preferRealtekMic ? L"已锁定本机 Realtek 麦克风" : L"已切回系统默认麦克风", 1800);
                    break;
                case CMD_WAKE_CHIME:
                    app->wakeChime = !app->wakeChime;
                    SaveConfig(*app);
                    break;
                case CMD_COPY_LAST:
                    if (!app->lastTranscript.empty()) {
                        SetClipboardUnicode(app->lastTranscript);
                        app->pill.ShowStatus(PILL_DONE, L"已复制到剪贴板", 1100);
                    }
                    break;
                case CMD_HK_RALT:  setHotkey(VK_RMENU); break;
                case CMD_HK_RCTRL: setHotkey(VK_RCONTROL); break;
                case CMD_HK_F8:    setHotkey(VK_F8); break;
                case CMD_HK_F9:    setHotkey(VK_F9); break;
                case CMD_HK_CAPS:  setHotkey(VK_CAPITAL); break;
                case CMD_REL_15:   setRel(15); break;
                case CMD_REL_0:    setRel(0); break;
                case CMD_REL_60:   setRel(60); break;
                case CMD_RESTORE_CLP:
                    app->restoreClipboard = !app->restoreClipboard;
                    SaveConfig(*app);
                    break;
                case CMD_AUTOSTART:
                    SetAutoStart(!IsAutoStartEnabled());
                    break;
                case CMD_OPEN_DIR:
                    ShellExecuteW(NULL, L"open", L"explorer.exe", GetBaseDir().c_str(), NULL, SW_SHOWNORMAL);
                    break;
                case CMD_EXIT:
                    PostQuitMessage(0);
                    break;
            }
            return 0;
        }
    }
    return DefWindowProcW(hWnd, msg, wp, lp);
}

// ============================================================================
// CLI Self-Tests: KWS Accuracy & Live 24h Standby RAM Measurement
// ============================================================================
static int RunKwsAccuracyTest(int argc, LPWSTR* argv) {
    // --test-kws <enroll1> <enroll2> <enroll3> <pos> <neg1> <neg2>
    if (argc < 8) return 1;
    VoiceWake::MfccDtwEngine kws;
    std::vector<VoiceWake::WakeTemplate> tpls;
    for (int i = 2; i <= 4; ++i) {
        std::vector<float> s; int sr = 16000;
        if (!ReadPcm16MonoWav(argv[i], s, sr)) { std::printf("READ_FAIL=%d\n", i); return 1; }
        VoiceWake::WakeTemplate t;
        if (!kws.BuildTemplateFromAudio(s, t)) { std::printf("TPL_FAIL=%d\n", i); return 1; }
        tpls.push_back(std::move(t));
    }
    kws.SetTemplates(tpls);
    std::printf("SELF_CONSISTENCY=%.3f\n", kws.ComputeSelfConsistency());

    const char* labels[3] = { "POS", "NEG1", "NEG2" };
    for (int i = 0; i < 3; ++i) {
        std::vector<float> s; int sr = 16000;
        if (!ReadPcm16MonoWav(argv[5 + i], s, sr)) { std::printf("READ_FAIL=%s\n", labels[i]); return 1; }
        ULONGLONG t0 = GetTickCount64();
        float d = kws.MatchUtterance(s);
        ULONGLONG dt = GetTickCount64() - t0;
        std::printf("%s_DIST=%.3f TIME_MS=%llu\n", labels[i], d, dt);
    }
    return 0;
}

static int RunLiveStandbyRamTest() {
    // Opens built-in Realtek mic in 24/7 CAP_WAKE_STANDBY with GDI+ initialized, runs 3s, prints EXACT Commit & WS!
    GdiplusStartupInput gsi;
    ULONG_PTR gtok = 0;
    GdiplusStartup(&gtok, &gsi, NULL);

    OverlayPill pill;
    pill.Init(GetModuleHandleW(NULL), false);

    DualAudioEngine audio;
    audio.SetPreferRealtek(true);
    bool opened = audio.EnterWakeStandby();
    Sleep(2000);
    TrimWorkingSet();
    Sleep(1000);

    PROCESS_MEMORY_COUNTERS_EX pmc;
    std::memset(&pmc, 0, sizeof(pmc));
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc));

    std::string devUtf8 = WideToUtf8(audio.ActiveDeviceName());
    std::printf("MIC_OPENED=%d DEVICE=%s\n", opened ? 1 : 0, devUtf8.c_str());
    std::printf("STANDBY_COMMIT_MB=%.2f\n", pmc.PrivateUsage / (1024.0 * 1024.0));
    std::printf("STANDBY_WS_MB=%.2f\n", pmc.WorkingSetSize / (1024.0 * 1024.0));

    audio.CloseDevice();
    pill.Destroy();
    GdiplusShutdown(gtok);
    return opened ? 0 : 1;
}

static int RunVoiceprintTest(int argc, LPWSTR* argv) {
    // --test-voiceprint <enroll1> <enroll2> <otherSentenceSameSpeaker>
    if (argc < 5) return 1;
    std::vector<std::vector<float>> clips;
    for (int i = 2; i <= 3; ++i) {
        std::vector<float> s; int sr = 16000;
        if (!ReadPcm16MonoWav(argv[i], s, sr)) return 1;
        clips.push_back(std::move(s));
    }
    VoiceWake::MfccDtwEngine eng;
    if (!eng.BuildVoiceProfileFromClips(clips)) {
        std::printf("PROFILE_FAIL\n");
        return 1;
    }
    const VoiceWake::VoiceProfile& vp = eng.GetVoiceProfile();
    std::printf("PROFILE_OK F0_MED=%.1f F0_RANGE=[%.1f..%.1f]\n", vp.f0Median, vp.f0Low, vp.f0High);

    // Test 1: Same speaker speaking a COMPLETELY DIFFERENT sentence
    std::vector<float> diffSent; int sr = 16000;
    if (!ReadPcm16MonoWav(argv[4], diffSent, sr)) return 1;
    int spTotal = 0, spVoiced = 0, spMatched = 0;
    for (size_t off = 0; off + 480 <= diffSent.size(); off += 480) {
        spTotal++;
        VoiceWake::ChunkVoiceEval ev = eng.EvaluateVoiceChunk(diffSent.data() + off, 480);
        if (ev.hasVoicing) spVoiced++;
        if (ev.matchesUser) spMatched++;
    }
    std::printf("SAME_SPEAKER_DIFF_WORDS: chunks=%d voiced=%d matched_user=%d\n", spTotal, spVoiced, spMatched);

    // Test 2: Simulated loud laptop fan + broadband noise (50 chunks = 1.5s)
    uint32_t seed = 1234567u;
    int fanMatched = 0;
    float fanChunk[480];
    float lp = 0.0f;
    for (int c = 0; c < 50; ++c) {
        for (int i = 0; i < 480; ++i) {
            seed = seed * 1664525u + 1013904223u;
            float w = ((float)(seed >> 8) / 16777216.0f) * 2.0f - 1.0f;
            lp = lp * 0.85f + w * 0.15f; // pink/fan-like spectrum
            fanChunk[i] = lp * 0.15f;
        }
        VoiceWake::ChunkVoiceEval ev = eng.EvaluateVoiceChunk(fanChunk, 480);
        if (ev.matchesUser) fanMatched++;
    }
    std::printf("FAN_NOISE_50_CHUNKS: false_matches=%d\n", fanMatched);

    // Test 3: Simulated 550Hz non-human tone / ringtone (30 chunks)
    int toneMatched = 0;
    float toneChunk[480];
    for (int c = 0; c < 30; ++c) {
        for (int i = 0; i < 480; ++i) {
            toneChunk[i] = 0.2f * std::sin(2.0f * PI_F * 550.0f * (c * 480 + i) / 16000.0f);
        }
        VoiceWake::ChunkVoiceEval ev = eng.EvaluateVoiceChunk(toneChunk, 480);
        if (ev.matchesUser) toneMatched++;
    }
    std::printf("TONE_550HZ_30_CHUNKS: false_matches=%d\n", toneMatched);
    return 0;
}

static int RunLongAsrTest(int argc, LPWSTR* argv) {
    if (argc < 3) return 2;
    std::vector<float> wav;
    int sr = 16000;
    if (!ReadPcm16MonoWav(argv[2], wav, sr)) {
        std::printf("FAILED_LOAD_WAV\n");
        return 3;
    }
    AsrWorkerClient worker;
    std::string text, err;
    ULONGLONG t0 = GetTickCount64();
    bool ok = worker.Transcribe(wav, sr, 45000, text, err);
    ULONGLONG dt = GetTickCount64() - t0;
    worker.ShutdownWorker(true);
    std::printf("DURATION=%.1fs OK=%d ELAPSED=%llums LEN=%zu\nTEXT=%s\nERR=%s\n",
                wav.size() / 16000.0, ok ? 1 : 0, dt, text.size(), text.c_str(), err.c_str());
    return ok ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        std::wstring cmd = argv[1];
        if (cmd == L"--worker" && argc >= 3) {
            std::wstring pipeName = argv[2];
            LocalFree(argv);
            return RunWorkerProcess(pipeName);
        }
        if (cmd == L"--test-kws") {
            int rc = RunKwsAccuracyTest(argc, argv);
            LocalFree(argv);
            return rc;
        }
        if (cmd == L"--test-voiceprint") {
            int rc = RunVoiceprintTest(argc, argv);
            LocalFree(argv);
            return rc;
        }
        if (cmd == L"--test-standby-ram") {
            LocalFree(argv);
            return RunLiveStandbyRamTest();
        }
        if (cmd == L"--test-long-asr") {
            int rc = RunLongAsrTest(argc, argv);
            LocalFree(argv);
            return rc;
        }
    }
    if (argv) LocalFree(argv);

    SetProcessDPIAware();

    HANDLE hMutex = CreateMutexW(NULL, TRUE, L"Local\\VoiceType_Offline_ASR_Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        MessageBoxW(NULL, L"VoiceType 已经在后台运行（请查看右下角系统托盘图标）。", L"VoiceType", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    std::wstring baseDir = GetBaseDir();
    if (!FileExistsW(baseDir + L"\\model\\model.int8.onnx") || !FileExistsW(baseDir + L"\\model\\tokens.txt")) {
        MessageBoxW(NULL, L"未找到离线模型文件（model\\model.int8.onnx 或 tokens.txt）。", L"VoiceType 错误", MB_OK | MB_ICONERROR);
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    GdiplusStartupInput gsi;
    ULONG_PTR gdiplusToken = 0;
    GdiplusStartup(&gdiplusToken, &gsi, NULL);

    AppState app;
    g_app = &app;
    LoadConfig(app);
    app.audio.SetPreferRealtek(app.preferRealtekMic);
    app.audio.SetDictStopMs(app.wakeStopMs);
    app.audio.WakeEngine().LoadTemplates(baseDir + L"\\wakeword.dat");
    if (app.audio.WakeEngine().LoadVoiceProfile(baseDir + L"\\voiceprint.dat")) {
        const VoiceWake::VoiceProfile& vp = app.audio.WakeEngine().GetVoiceProfile();
        char vb[128];
        std::snprintf(vb, sizeof(vb), "Voiceprint loaded: F0=[%.0f..%.0fHz] med=%.0fHz", vp.f0Low, vp.f0High, vp.f0Median);
        LogMessage(vb);
    }
    RefreshWakeThreshold(app, true);

    WNDCLASSEXW wc;
    std::memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainMsgWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"VoiceTypeHiddenMainWnd";
    RegisterClassExW(&wc);

    app.hMsgWnd = CreateWindowExW(0, wc.lpszClassName, L"VoiceType", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hInst, NULL);
    app.audio.SetNotifyWindow(app.hMsgWnd);
    app.pill.Init(hInst, true);

    app.iconReady = CreateTrayBadgeIcon(Color(255, 66, 200, 125));
    app.iconWake  = CreateTrayBadgeIcon(Color(255, 34, 235, 255));
    app.iconRec   = CreateTrayBadgeIcon(Color(255, 240, 72, 72));
    app.iconBusy  = CreateTrayBadgeIcon(Color(255, 245, 185, 65));

    std::memset(&app.nid, 0, sizeof(app.nid));
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.hMsgWnd;
    app.nid.uID = ID_TRAY_ICON;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAYICON;
    app.nid.hIcon = app.iconReady;
    Shell_NotifyIconW(NIM_ADD, &app.nid);

    app.hKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardHookProc, GetModuleHandleW(NULL), 0);

    ResumeStandbyOrCloseMic(app);

    if (app.wakeEnabled && app.audio.WakeEngine().HasTemplates()) {
        app.pill.ShowStatus(PILL_DONE, L"24h语音唤醒已待命 | 右Alt可用", 2800);
    } else {
        app.pill.ShowStatus(PILL_DONE, L"双模版就绪：右键托盘可录唤醒词", 3000);
    }
    SetTimer(app.hMsgWnd, TIMER_TRIM_WS, 3500, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (app.hKeyHook) UnhookWindowsHookEx(app.hKeyHook);
    app.audio.CloseDevice();
    app.worker.ShutdownWorker(true);
    Shell_NotifyIconW(NIM_DELETE, &app.nid);
    if (app.iconReady) DestroyIcon(app.iconReady);
    if (app.iconWake)  DestroyIcon(app.iconWake);
    if (app.iconRec)   DestroyIcon(app.iconRec);
    if (app.iconBusy)  DestroyIcon(app.iconBusy);
    app.pill.Destroy();
    if (app.hMsgWnd) DestroyWindow(app.hMsgWnd);
    g_app = NULL;

    GdiplusShutdown(gdiplusToken);
    if (hMutex) { ReleaseMutex(hMutex); CloseHandle(hMutex); }
    return 0;
}
