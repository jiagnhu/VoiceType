#pragma once

#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

namespace VoiceWake {

static const int SAMPLE_RATE = 16000;
static const int FRAME_LEN   = 400;   // 25 ms
static const int HOP_LEN     = 160;   // 10 ms (100 fps)
static const int FFT_N       = 512;
static const int HALF_FFT    = FFT_N / 2 + 1;
static const int NUM_MEL     = 26;
static const int NUM_CEP     = 13;    // c1..c13 (skip c0 energy for volume invariance)
static const int FEAT_DIM    = NUM_CEP * 2; // 13 MFCC + 13 Delta-MFCC = 26
static const float PI_V      = 3.14159265358979323846f;

struct WakeTemplate {
    int numFrames = 0;
    std::vector<float> feats; // numFrames * FEAT_DIM (CMVN + L2-normalized)
};

struct VoiceProfile {
    bool valid = false;
    float f0Median = 150.0f;
    float f0Low = 75.0f;
    float f0High = 340.0f;
    float mfccMean[NUM_CEP];
    float mfccStd[NUM_CEP];

    VoiceProfile() {
        std::memset(mfccMean, 0, sizeof(mfccMean));
        for (int i = 0; i < NUM_CEP; ++i) mfccStd[i] = 2.0f;
    }
};

struct ChunkVoiceEval {
    bool hasVoicing = false;
    bool matchesUser = false;
    float voicing = 0.0f;
    float f0Hz = 0.0f;
    float timbreDist = 9.9f;
};

class MfccDtwEngine {
public:
    MfccDtwEngine() {
        InitTables();
    }

    bool HasTemplates() const {
        return !_templates.empty();
    }

    size_t TemplateCount() const {
        return _templates.size();
    }

    void ClearTemplates() {
        _templates.clear();
    }

    bool HasVoiceProfile() const { return _profile.valid; }
    const VoiceProfile& GetVoiceProfile() const { return _profile; }

    // Normalized autocorrelation pitch (70..380 Hz) & harmonic voicing strength [0..1]
    static void EstimatePitchVoicing(const float* x, int n, float& outVoicing, float& outF0) {
        outVoicing = 0.0f;
        outF0 = 0.0f;
        if (n < 260) return;

        // Remove DC mean
        double mean = 0.0;
        for (int i = 0; i < n; ++i) mean += x[i];
        mean /= (double)n;

        float buf[512];
        int len = std::min(n, 480);
        double totalE = 0.0;
        for (int i = 0; i < len; ++i) {
            buf[i] = (float)(x[i] - mean);
            totalE += (double)buf[i] * (double)buf[i];
        }
        if (totalE < 1e-6) return;

        // Lag 42 (~381 Hz) to Lag 228 (~70 Hz) at 16 kHz
        const int minLag = 42;
        const int maxLag = std::min(228, len / 2 - 2);
        const int win = len - maxLag;
        if (win < 120) return;

        double e0 = 0.0;
        for (int i = 0; i < win; ++i) e0 += (double)buf[i] * (double)buf[i];
        if (e0 < 1e-7) return;

        float bestR = 0.0f;
        int bestLag = 0;
        // Stride-2 coarse search then refine around peak for blazing speed (~0.04ms!)
        for (int lag = minLag; lag <= maxLag; lag += 2) {
            double num = 0.0, e1 = 0.0;
            for (int i = 0; i < win; ++i) {
                double a = buf[i];
                double b = buf[i + lag];
                num += a * b;
                e1 += b * b;
            }
            if (e1 < 1e-7) continue;
            float r = (float)(num / std::sqrt(e0 * e1));
            if (r > bestR) { bestR = r; bestLag = lag; }
        }

        // Refine +/- 1 sample around coarse peak
        if (bestLag > minLag) {
            int rStart = std::max(minLag, bestLag - 1);
            int rEnd = std::min(maxLag, bestLag + 1);
            for (int lag = rStart; lag <= rEnd; ++lag) {
                double num = 0.0, e1 = 0.0;
                for (int i = 0; i < win; ++i) {
                    double a = buf[i];
                    double b = buf[i + lag];
                    num += a * b;
                    e1 += b * b;
                }
                if (e1 < 1e-7) continue;
                float r = (float)(num / std::sqrt(e0 * e1));
                if (r > bestR) { bestR = r; bestLag = lag; }
            }
        }

        outVoicing = bestR;
        if (bestLag > 0) outF0 = (float)SAMPLE_RATE / (float)bestLag;
    }

    // Build personal voiceprint profile (F0 range + raw MFCC timbre statistics) from 1 or more audio clips
    bool BuildVoiceProfileFromClips(const std::vector<std::vector<float>>& clips) {
        std::vector<float> f0s;
        std::vector<float> rawMfccs; // N * NUM_CEP
        float cep[NUM_CEP];

        for (size_t c = 0; c < clips.size(); ++c) {
            std::vector<float> trimmed;
            TrimSilence(clips[c], trimmed);
            if (trimmed.size() < (size_t)480) continue;

            for (size_t off = 0; off + 480 <= trimmed.size(); off += 160) {
                float v = 0.0f, f0 = 0.0f;
                EstimatePitchVoicing(trimmed.data() + off, 480, v, f0);
                if (v >= 0.48f && f0 >= 70.0f && f0 <= 380.0f) {
                    f0s.push_back(f0);
                    ComputeSingleRawMfcc(trimmed.data() + off + 40, cep);
                    rawMfccs.insert(rawMfccs.end(), cep, cep + NUM_CEP);
                }
            }
        }

        if (f0s.size() < 8) return false;

        std::sort(f0s.begin(), f0s.end());
        float medF0 = f0s[f0s.size() / 2];
        float p10 = f0s[f0s.size() / 10];
        float p90 = f0s[(f0s.size() * 9) / 10];

        VoiceProfile vp;
        vp.valid = true;
        vp.f0Median = medF0;
        // Allow natural pitch inflection (~0.62x .. 1.65x around speaker's range)
        vp.f0Low  = std::max(68.0f, std::min(p10 * 0.72f, medF0 * 0.62f));
        vp.f0High = std::min(385.0f, std::max(p90 * 1.42f, medF0 * 1.65f));

        size_t n = f0s.size();
        for (int d = 0; d < NUM_CEP; ++d) {
            double s = 0.0;
            for (size_t i = 0; i < n; ++i) s += rawMfccs[i * NUM_CEP + d];
            vp.mfccMean[d] = (float)(s / (double)n);
        }
        for (int d = 0; d < NUM_CEP; ++d) {
            double vSum = 0.0;
            for (size_t i = 0; i < n; ++i) {
                double diff = rawMfccs[i * NUM_CEP + d] - vp.mfccMean[d];
                vSum += diff * diff;
            }
            // Floor std moderately so timbre discrimination stays sharp without over-tightening
            vp.mfccStd[d] = std::max(1.1f, (float)std::sqrt(vSum / (double)n));
        }

        _profile = vp;
        return true;
    }

    // Evaluate a single 30ms (480-sample) chunk against user's harmonic voiceprint
    ChunkVoiceEval EvaluateVoiceChunk(const float* samples, int n) const {
        ChunkVoiceEval ev;
        EstimatePitchVoicing(samples, n, ev.voicing, ev.f0Hz);

        // Non-harmonic noises (laptop fan, keyboard click, AC hum, rustling) fail voicing < 0.42!
        if (ev.voicing < 0.42f || ev.f0Hz < 68.0f || ev.f0Hz > 385.0f) {
            ev.hasVoicing = false;
            ev.matchesUser = false;
            return ev;
        }
        ev.hasVoicing = true;

        if (!_profile.valid) {
            // Even before profile is built, requiring real harmonic voicing blocks all non-voice noise!
            ev.matchesUser = true;
            ev.timbreDist = 0.0f;
            return ev;
        }

        bool f0Ok = (ev.f0Hz >= _profile.f0Low && ev.f0Hz <= _profile.f0High);
        float cep[NUM_CEP];
        int off = (n >= FRAME_LEN) ? ((n - FRAME_LEN) / 2) : 0;
        if (n >= FRAME_LEN) {
            ComputeSingleRawMfcc(samples + off, cep);
            double sumSq = 0.0;
            for (int d = 0; d < NUM_CEP; ++d) {
                double z = (cep[d] - _profile.mfccMean[d]) / (double)_profile.mfccStd[d];
                sumSq += z * z;
            }
            ev.timbreDist = (float)std::sqrt(sumSq / (double)NUM_CEP);
        } else {
            ev.timbreDist = 1.5f;
        }

        // Reject unnaturally pure single-frequency tones/beeps (voicing > 0.975) and check pitch + timbre
        ev.matchesUser = f0Ok && (ev.voicing < 0.975f) && (ev.timbreDist <= 2.25f);
        return ev;
    }

    // Verify that a candidate wake utterance genuinely contains the user's harmonic voiceprint
    // (blocks laptop fan bursts, clicks, TV/background noise, and other speakers before DTW)
    bool VerifyUtteranceVoiceprint(const std::vector<float>& samples, int* outUserChunks = nullptr, int* outVoicedChunks = nullptr) const {
        if (samples.size() < 480 * 4) {
            if (outUserChunks) *outUserChunks = 0;
            if (outVoicedChunks) *outVoicedChunks = 0;
            return false;
        }
        float peak = 0.0f;
        for (size_t i = 0; i < samples.size(); ++i) {
            float a = std::fabs(samples[i]);
            if (a > peak) peak = a;
        }
        float energyFloor = std::max(0.007f, peak * 0.10f);
        int voicedChunks = 0;
        int userChunks = 0;
        for (size_t off = 0; off + 480 <= samples.size(); off += 480) {
            double sumSq = 0.0;
            for (int k = 0; k < 480; ++k) {
                float x = samples[off + k];
                sumSq += (double)x * (double)x;
            }
            float rms = (float)std::sqrt(sumSq / 480.0);
            if (rms < energyFloor) continue;
            ChunkVoiceEval ev = EvaluateVoiceChunk(samples.data() + off, 480);
            if (ev.hasVoicing) voicedChunks++;
            if (ev.matchesUser) userChunks++;
        }
        if (outUserChunks) *outUserChunks = userChunks;
        if (outVoicedChunks) *outVoicedChunks = voicedChunks;
        if (userChunks < 4) return false;
        if (_profile.valid && voicedChunks > 0) {
            if (userChunks < std::max(4, (int)(voicedChunks * 0.30f))) return false;
        }
        return true;
    }

    bool SaveVoiceProfile(const std::wstring& path) const {
        if (!_profile.valid) return false;
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD w = 0;
        uint32_t magic = 0x31505657u; // "WVP1"
        uint32_t dim = NUM_CEP;
        bool ok = WriteFile(h, &magic, sizeof(magic), &w, NULL) &&
                  WriteFile(h, &dim, sizeof(dim), &w, NULL) &&
                  WriteFile(h, &_profile.f0Median, sizeof(float), &w, NULL) &&
                  WriteFile(h, &_profile.f0Low, sizeof(float), &w, NULL) &&
                  WriteFile(h, &_profile.f0High, sizeof(float), &w, NULL) &&
                  WriteFile(h, _profile.mfccMean, sizeof(_profile.mfccMean), &w, NULL) &&
                  WriteFile(h, _profile.mfccStd, sizeof(_profile.mfccStd), &w, NULL);
        CloseHandle(h);
        return ok;
    }

    bool LoadVoiceProfile(const std::wstring& path) {
        _profile = VoiceProfile();
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD rd = 0;
        uint32_t magic = 0, dim = 0;
        VoiceProfile vp;
        bool ok = ReadFile(h, &magic, sizeof(magic), &rd, NULL) && magic == 0x31505657u &&
                  ReadFile(h, &dim, sizeof(dim), &rd, NULL) && dim == NUM_CEP &&
                  ReadFile(h, &vp.f0Median, sizeof(float), &rd, NULL) &&
                  ReadFile(h, &vp.f0Low, sizeof(float), &rd, NULL) &&
                  ReadFile(h, &vp.f0High, sizeof(float), &rd, NULL) &&
                  ReadFile(h, vp.mfccMean, sizeof(vp.mfccMean), &rd, NULL) &&
                  ReadFile(h, vp.mfccStd, sizeof(vp.mfccStd), &rd, NULL);
        CloseHandle(h);
        if (!ok) return false;
        vp.valid = true;
        _profile = vp;
        return true;
    }

    // Trim leading/trailing low-energy silence from a recorded clip before feature extraction
    static void TrimSilence(const std::vector<float>& in, std::vector<float>& out) {
        out.clear();
        if (in.size() < (size_t)FRAME_LEN) return;

        float maxRms = 0.0f;
        int nFrames = (int)((in.size() - FRAME_LEN) / HOP_LEN) + 1;
        std::vector<float> rms(nFrames, 0.0f);
        for (int f = 0; f < nFrames; ++f) {
            int off = f * HOP_LEN;
            double sum = 0.0;
            for (int i = 0; i < FRAME_LEN; ++i) {
                float v = in[off + i];
                sum += (double)v * (double)v;
            }
            rms[f] = (float)std::sqrt(sum / FRAME_LEN);
            if (rms[f] > maxRms) maxRms = rms[f];
        }
        if (maxRms < 0.003f) return;

        float thresh = std::max(0.004f, maxRms * 0.14f);
        int first = 0;
        while (first < nFrames && rms[first] < thresh) first++;
        int last = nFrames - 1;
        while (last > first && rms[last] < thresh) last--;

        // Keep 3 frames (30ms) soft padding on both ends
        first = std::max(0, first - 3);
        last = std::min(nFrames - 1, last + 3);
        if (last - first < 12) return; // < 120ms too short

        size_t startIdx = (size_t)first * HOP_LEN;
        size_t endIdx = std::min(in.size(), (size_t)last * HOP_LEN + FRAME_LEN);
        out.assign(in.begin() + startIdx, in.begin() + endIdx);
    }

    bool BuildTemplateFromAudio(const std::vector<float>& rawAudio, WakeTemplate& outTpl) const {
        std::vector<float> trimmed;
        TrimSilence(rawAudio, trimmed);
        if (trimmed.size() < (size_t)(SAMPLE_RATE * 0.32f)) return false;

        int nFrames = ExtractNormalizedFeatures(trimmed.data(), (int)trimmed.size(), outTpl.feats);
        if (nFrames < 30 || nFrames > 260) return false;
        outTpl.numFrames = nFrames;
        return true;
    }

    void SetTemplates(const std::vector<WakeTemplate>& tpls) {
        _templates = tpls;
    }

    // Score a candidate audio utterance against all enrolled templates; lower = better match
    float MatchUtterance(const std::vector<float>& rawAudio, float* outBestDist = NULL) const {
        if (_templates.empty()) return 9.9f;

        std::vector<float> trimmed;
        TrimSilence(rawAudio, trimmed);
        if (trimmed.size() < (size_t)(SAMPLE_RATE * 0.22f)) return 9.9f;

        std::vector<float> candFeats;
        int candN = ExtractNormalizedFeatures(trimmed.data(), (int)trimmed.size(), candFeats);
        if (candN < 16) return 9.9f;

        float best = 9.9f;
        for (size_t k = 0; k < _templates.size(); ++k) {
            const WakeTemplate& tpl = _templates[k];
            float d = ComputeBandedDtw(candFeats.data(), candN, tpl.feats.data(), tpl.numFrames);
            if (d < best) best = d;

            // If candidate has a brief filler/noise before the wake word, also test trailing window
            if (candN > (int)(tpl.numFrames * 1.18f) && tpl.numFrames >= 20) {
                int targetSamples = std::min((int)trimmed.size(), (int)((tpl.numFrames + 6) * HOP_LEN + FRAME_LEN));
                int startOff = (int)trimmed.size() - targetSamples;
                if (startOff > HOP_LEN * 5) {
                    std::vector<float> tailFeats;
                    int tailN = ExtractNormalizedFeatures(trimmed.data() + startOff, targetSamples, tailFeats);
                    if (tailN >= 16) {
                        float dt = ComputeBandedDtw(tailFeats.data(), tailN, tpl.feats.data(), tpl.numFrames);
                        if (dt < best) best = dt;
                    }
                }
            }
        }
        if (outBestDist) *outBestDist = best;
        return best;
    }

    // Compute median pairwise consistency among enrolled templates (robust to 1 outlier take)
    float ComputeSelfConsistency() const {
        if (_templates.size() < 2) return 0.35f;
        std::vector<float> dists;
        for (size_t i = 0; i < _templates.size(); ++i) {
            for (size_t j = i + 1; j < _templates.size(); ++j) {
                float d = ComputeBandedDtw(_templates[i].feats.data(), _templates[i].numFrames,
                                         _templates[j].feats.data(), _templates[j].numFrames);
                if (d < 5.0f) dists.push_back(d);
            }
        }
        if (dists.empty()) return 0.45f;
        std::sort(dists.begin(), dists.end());
        return dists[dists.size() / 2];
    }

    bool SaveTemplates(const std::wstring& path) const {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return false;

        DWORD w = 0;
        uint32_t magic = 0x31574B57u; // "WKW1"
        uint32_t cnt = (uint32_t)_templates.size();
        uint32_t dim = FEAT_DIM;
        bool ok = WriteFile(h, &magic, sizeof(magic), &w, NULL) &&
                  WriteFile(h, &cnt, sizeof(cnt), &w, NULL) &&
                  WriteFile(h, &dim, sizeof(dim), &w, NULL);
        for (size_t i = 0; ok && i < _templates.size(); ++i) {
            uint32_t nf = (uint32_t)_templates[i].numFrames;
            ok = WriteFile(h, &nf, sizeof(nf), &w, NULL) &&
                 WriteFile(h, _templates[i].feats.data(), (DWORD)(_templates[i].feats.size() * sizeof(float)), &w, NULL);
        }
        CloseHandle(h);
        return ok;
    }

    bool LoadTemplates(const std::wstring& path) {
        _templates.clear();
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return false;

        DWORD rd = 0;
        uint32_t magic = 0, cnt = 0, dim = 0;
        if (!ReadFile(h, &magic, sizeof(magic), &rd, NULL) || magic != 0x31574B57u ||
            !ReadFile(h, &cnt, sizeof(cnt), &rd, NULL) || cnt == 0 || cnt > 10 ||
            !ReadFile(h, &dim, sizeof(dim), &rd, NULL) || dim != FEAT_DIM) {
            CloseHandle(h);
            return false;
        }

        std::vector<WakeTemplate> loaded;
        loaded.reserve(cnt);
        for (uint32_t i = 0; i < cnt; ++i) {
            uint32_t nf = 0;
            if (!ReadFile(h, &nf, sizeof(nf), &rd, NULL) || nf < 12 || nf > 300) {
                CloseHandle(h);
                return false;
            }
            WakeTemplate t;
            t.numFrames = (int)nf;
            t.feats.resize((size_t)nf * FEAT_DIM);
            DWORD need = (DWORD)(t.feats.size() * sizeof(float));
            if (!ReadFile(h, t.feats.data(), need, &rd, NULL) || rd != need) {
                CloseHandle(h);
                return false;
            }
            loaded.push_back(std::move(t));
        }
        CloseHandle(h);
        _templates.swap(loaded);
        return true;
    }

private:
    struct MelFilter {
        int startBin;
        int endBin;
        std::vector<float> weights;
    };

    float _hamming[FRAME_LEN];
    MelFilter _mel[NUM_MEL];
    float _dct[NUM_CEP][NUM_MEL];
    std::vector<WakeTemplate> _templates;
    VoiceProfile _profile;

    void ComputeSingleRawMfcc(const float* frame400, float* outCep13) const {
        float re[FFT_N], im[FFT_N];
        float power[HALF_FFT];
        float logMel[NUM_MEL];
        std::memset(re, 0, sizeof(re));
        std::memset(im, 0, sizeof(im));

        float prev = frame400[0];
        for (int i = 0; i < FRAME_LEN; ++i) {
            float cur = frame400[i];
            re[i] = (cur - 0.97f * prev) * _hamming[i];
            prev = cur;
        }
        Fft512(re, im);
        for (int k = 0; k < HALF_FFT; ++k) {
            power[k] = re[k] * re[k] + im[k] * im[k];
        }
        for (int m = 0; m < NUM_MEL; ++m) {
            float e = 0.0f;
            const MelFilter& mf = _mel[m];
            for (int k = mf.startBin; k <= mf.endBin; ++k) {
                e += power[k] * mf.weights[k - mf.startBin];
            }
            logMel[m] = std::log(e + 1e-8f);
        }
        for (int c = 0; c < NUM_CEP; ++c) {
            float sum = 0.0f;
            for (int m = 0; m < NUM_MEL; ++m) sum += _dct[c][m] * logMel[m];
            outCep13[c] = sum;
        }
    }

    static float HzToMel(float hz) {
        return 2595.0f * std::log10(1.0f + hz / 700.0f);
    }

    static float MelToHz(float mel) {
        return 700.0f * (std::pow(10.0f, mel / 2595.0f) - 1.0f);
    }

    void InitTables() {
        for (int i = 0; i < FRAME_LEN; ++i) {
            _hamming[i] = 0.54f - 0.46f * std::cos(2.0f * PI_V * i / (FRAME_LEN - 1));
        }

        float melMin = HzToMel(100.0f);
        float melMax = HzToMel(7200.0f);
        int bins[NUM_MEL + 2];
        for (int i = 0; i < NUM_MEL + 2; ++i) {
            float m = melMin + (melMax - melMin) * i / (float)(NUM_MEL + 1);
            float hz = MelToHz(m);
            int b = (int)std::floor((FFT_N + 1) * hz / (float)SAMPLE_RATE);
            bins[i] = std::max(0, std::min(HALF_FFT - 1, b));
        }

        for (int m = 0; m < NUM_MEL; ++m) {
            int left = bins[m];
            int center = std::max(left + 1, bins[m + 1]);
            int right = std::max(center + 1, bins[m + 2]);
            right = std::min(HALF_FFT - 1, right);
            _mel[m].startBin = left;
            _mel[m].endBin = right;
            _mel[m].weights.assign((size_t)(right - left + 1), 0.0f);
            for (int k = left; k <= center && k <= right; ++k) {
                _mel[m].weights[k - left] = (float)(k - left) / (float)std::max(1, center - left);
            }
            for (int k = center; k <= right; ++k) {
                _mel[m].weights[k - left] = (float)(right - k) / (float)std::max(1, right - center);
            }
        }

        // DCT-II for c1 .. c13 (skipping c0 energy)
        float scale = std::sqrt(2.0f / (float)NUM_MEL);
        for (int c = 0; c < NUM_CEP; ++c) {
            int k = c + 1; // c1..c13
            for (int m = 0; m < NUM_MEL; ++m) {
                _dct[c][m] = scale * std::cos(PI_V * k * (m + 0.5f) / (float)NUM_MEL);
            }
        }
    }

    static void Fft512(float* re, float* im) {
        // Bit-reversal permutation
        int j = 0;
        for (int i = 0; i < FFT_N; ++i) {
            if (i < j) {
                std::swap(re[i], re[j]);
                std::swap(im[i], im[j]);
            }
            int m = FFT_N >> 1;
            while (m >= 1 && j >= m) { j -= m; m >>= 1; }
            j += m;
        }
        for (int len = 2; len <= FFT_N; len <<= 1) {
            float ang = -2.0f * PI_V / (float)len;
            float wlenRe = std::cos(ang);
            float wlenIm = std::sin(ang);
            int half = len >> 1;
            for (int i = 0; i < FFT_N; i += len) {
                float wRe = 1.0f, wIm = 0.0f;
                for (int k = 0; k < half; ++k) {
                    int u = i + k;
                    int v = u + half;
                    float tRe = re[v] * wRe - im[v] * wIm;
                    float tIm = re[v] * wIm + im[v] * wRe;
                    re[v] = re[u] - tRe;
                    im[v] = im[u] - tIm;
                    re[u] += tRe;
                    im[u] += tIm;
                    float nextRe = wRe * wlenRe - wIm * wlenIm;
                    wIm = wRe * wlenIm + wIm * wlenRe;
                    wRe = nextRe;
                }
            }
        }
    }

    int ExtractNormalizedFeatures(const float* samples, int nSamples, std::vector<float>& outFeats) const {
        if (nSamples < FRAME_LEN) return 0;
        int nFrames = (nSamples - FRAME_LEN) / HOP_LEN + 1;
        if (nFrames <= 0) return 0;

        std::vector<float> cep((size_t)nFrames * NUM_CEP, 0.0f);
        float re[FFT_N], im[FFT_N];
        float power[HALF_FFT];
        float logMel[NUM_MEL];

        for (int f = 0; f < nFrames; ++f) {
            int off = f * HOP_LEN;
            std::memset(re, 0, sizeof(re));
            std::memset(im, 0, sizeof(im));

            float prev = (off > 0) ? samples[off - 1] : samples[0];
            for (int i = 0; i < FRAME_LEN; ++i) {
                float cur = samples[off + i];
                re[i] = (cur - 0.97f * prev) * _hamming[i];
                prev = cur;
            }

            Fft512(re, im);
            for (int k = 0; k < HALF_FFT; ++k) {
                power[k] = re[k] * re[k] + im[k] * im[k];
            }

            for (int m = 0; m < NUM_MEL; ++m) {
                float e = 0.0f;
                const MelFilter& mf = _mel[m];
                for (int k = mf.startBin; k <= mf.endBin; ++k) {
                    e += power[k] * mf.weights[k - mf.startBin];
                }
                logMel[m] = std::log(e + 1e-8f);
            }

            float* dst = &cep[(size_t)f * NUM_CEP];
            for (int c = 0; c < NUM_CEP; ++c) {
                float sum = 0.0f;
                for (int m = 0; m < NUM_MEL; ++m) {
                    sum += _dct[c][m] * logMel[m];
                }
                dst[c] = sum;
            }
        }

        // Pack 13 static + 13 delta features
        outFeats.assign((size_t)nFrames * FEAT_DIM, 0.0f);
        for (int f = 0; f < nFrames; ++f) {
            int fm2 = std::max(0, f - 2);
            int fm1 = std::max(0, f - 1);
            int fp1 = std::min(nFrames - 1, f + 1);
            int fp2 = std::min(nFrames - 1, f + 2);

            float* dst = &outFeats[(size_t)f * FEAT_DIM];
            const float* c0 = &cep[(size_t)f * NUM_CEP];
            const float* cm2 = &cep[(size_t)fm2 * NUM_CEP];
            const float* cm1 = &cep[(size_t)fm1 * NUM_CEP];
            const float* cp1 = &cep[(size_t)fp1 * NUM_CEP];
            const float* cp2 = &cep[(size_t)fp2 * NUM_CEP];

            for (int c = 0; c < NUM_CEP; ++c) {
                dst[c] = c0[c];
                dst[NUM_CEP + c] = ((-2.0f * cm2[c] - cm1[c] + cp1[c] + 2.0f * cp2[c]) * 0.1f);
            }
        }

        // Per-utterance CMVN (Cepstral Mean & Variance Normalization)
        float mean[FEAT_DIM] = {0};
        float var[FEAT_DIM] = {0};
        for (int f = 0; f < nFrames; ++f) {
            const float* v = &outFeats[(size_t)f * FEAT_DIM];
            for (int d = 0; d < FEAT_DIM; ++d) mean[d] += v[d];
        }
        float invN = 1.0f / (float)nFrames;
        for (int d = 0; d < FEAT_DIM; ++d) mean[d] *= invN;

        for (int f = 0; f < nFrames; ++f) {
            const float* v = &outFeats[(size_t)f * FEAT_DIM];
            for (int d = 0; d < FEAT_DIM; ++d) {
                float diff = v[d] - mean[d];
                var[d] += diff * diff;
            }
        }
        float invStd[FEAT_DIM];
        for (int d = 0; d < FEAT_DIM; ++d) {
            float s = std::sqrt(var[d] * invN);
            float weight = (d < NUM_CEP) ? 1.0f : 0.65f; // slightly softer weight on deltas
            invStd[d] = weight / std::max(0.05f, s);
        }

        // Apply CMVN + L2-normalize each frame vector for cosine distance
        for (int f = 0; f < nFrames; ++f) {
            float* v = &outFeats[(size_t)f * FEAT_DIM];
            float normSq = 0.0f;
            for (int d = 0; d < FEAT_DIM; ++d) {
                float x = (v[d] - mean[d]) * invStd[d];
                v[d] = x;
                normSq += x * x;
            }
            float invNorm = 1.0f / std::sqrt(normSq + 1e-8f);
            for (int d = 0; d < FEAT_DIM; ++d) v[d] *= invNorm;
        }
        return nFrames;
    }

    static float ComputeBandedDtw(const float* a, int n, const float* b, int m) {
        if (n <= 0 || m <= 0) return 9.9f;
        float ratio = (float)n / (float)m;
        if (ratio < 0.50f || ratio > 1.80f) return 9.9f;

        const float INF = 1e9f;
        int band = std::max(12, std::abs(n - m) + (int)(0.30f * std::max(n, m)));
        std::vector<float> prev((size_t)m + 1, INF);
        std::vector<float> curr((size_t)m + 1, INF);
        prev[0] = 0.0f;

        for (int i = 1; i <= n; ++i) {
            std::fill(curr.begin(), curr.end(), INF);
            int centerJ = (int)((float)i * (float)m / (float)n);
            int jStart = std::max(1, centerJ - band);
            int jEnd = std::min(m, centerJ + band);
            const float* ai = a + (size_t)(i - 1) * FEAT_DIM;

            for (int j = jStart; j <= jEnd; ++j) {
                const float* bj = b + (size_t)(j - 1) * FEAT_DIM;
                float dot = 0.0f;
                for (int d = 0; d < FEAT_DIM; ++d) dot += ai[d] * bj[d];
                float cost = 1.0f - dot; // cosine distance in [0, 2]
                // Symmetric DTW weighting: diagonal step = 2*cost, insertion/deletion = cost -> total weight = n + m exactly!
                float diag = prev[j - 1] + 2.0f * cost;
                float up   = prev[j] + cost;
                float left = curr[j - 1] + cost;
                curr[j] = std::min(diag, std::min(up, left));
            }
            prev.swap(curr);
        }

        if (prev[m] >= INF * 0.5f) return 9.9f;
        return prev[m] / (float)(n + m);
    }
};

} // namespace VoiceWake
