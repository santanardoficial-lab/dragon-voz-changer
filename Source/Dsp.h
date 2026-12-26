#pragma once
#include <juce_dsp/juce_dsp.h>

// YIN fundamental detector + TD-PSOLA shifter. No allocation after prepare().
struct Tuner {
    static constexpr int SIZE = 1 << 15, MASK = SIZE - 1;
    std::vector<float> in[2], out[2], mono, frame, diff;
    double sr = 48000, nextSyn = 0, mark = 0;
    juce::int64 n = 0; int dec = 1, maxP = 700, latency = 1404, hop = 512, count = 0;
    float f0 = 0, period = 240;

    void prepare (double rate) {
        sr = rate; dec = sr > 60000 ? 2 : 1;
        maxP = (int) (sr / 70.0) + 1; latency = 2 * maxP + 4; hop = 256 * dec;
        for (int c = 0; c < 2; ++c) { in[c].assign (SIZE, 0.f); out[c].assign (SIZE, 0.f); }
        mono.assign (SIZE, 0.f); frame.assign (4096, 0.f); diff.assign (2048, 0.f);
        n = 0; count = 0; nextSyn = mark = 0; f0 = 0; period = (float) (sr / 200.0);
    }

    void detect() {
        const int tMax = maxP / dec, tMin = (int) (sr / dec / 1100.0), W = 1024, len = W + tMax;
        float energy = 0;
        for (int i = 0; i < len; ++i) {
            frame[(size_t) i] = mono[(size_t) ((n - (juce::int64) (len - i) * dec) & MASK)];
            energy += frame[(size_t) i] * frame[(size_t) i];
        }
        f0 = 0;
        if (energy / len < 1.0e-5f) return;
        float sum = 0; diff[0] = 1;
        for (int t = 1; t <= tMax; ++t) {
            float d = 0;
            for (int i = 0; i < W; ++i) { const float x = frame[(size_t) i] - frame[(size_t) (i + t)]; d += x * x; }
            sum += d; diff[(size_t) t] = sum > 0 ? d * t / sum : 1.f;
        }
        for (int t = juce::jmax (2, tMin); t < tMax; ++t) {
            if (diff[(size_t) t] < 0.15f) {
                while (t + 1 < tMax && diff[(size_t) t + 1] < diff[(size_t) t]) ++t;
                const float a = diff[(size_t) t - 1], b = diff[(size_t) t], c = diff[(size_t) t + 1], q = a - 2 * b + c;
                const float tau = t + (std::abs (q) > 1.0e-9f ? 0.5f * (a - c) / q : 0.f);
                period = tau * dec; f0 = (float) (sr / period);
                return;
            }
        }
    }

    // Writes one input frame, returns true when a new pitch estimate is ready
    bool push (float l, float r) {
        const auto i = (size_t) (n & MASK);
        in[0][i] = l; in[1][i] = r; mono[i] = 0.5f * (l + r); ++n;
        if (++count < hop) return false;
        count = 0; detect(); return true;
    }

    // Call after push(). ratio = pitch factor, formant = spectral factor (0.75..1.32)
    void pull (double ratio, float formant, float& l, float& r) {
        const double P = juce::jlimit (16.0, (double) maxP, (double) period);
        while (nextSyn + P <= (double) n) {
            while (mark + P * 0.5 < nextSyn) mark += P;
            while (mark - P * 0.5 > nextSyn) mark -= P;
            double m = mark;
            while (m + P * formant + 2 > (double) n) m -= P;
            const int half = (int) P;
            const auto src = (juce::int64) m, dst = (juce::int64) nextSyn + latency;
            for (int k = -half; k < half; ++k) {
                const float w = (0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * k / half)) / (float) juce::jmax (1.0, ratio);
                const float pos = k * formant; const int ip = (int) std::floor (pos); const float fr = pos - ip;
                for (int c = 0; c < 2; ++c) {
                    const float a = in[c][(size_t) ((src + ip) & MASK)], b = in[c][(size_t) ((src + ip + 1) & MASK)];
                    out[c][(size_t) ((dst + k) & MASK)] += w * (a + fr * (b - a));
                }
            }
            nextSyn += P / ratio;
        }
        const auto i = (size_t) ((n - 1) & MASK);
        l = out[0][i]; r = out[1][i]; out[0][i] = out[1][i] = 0;
    }
};
