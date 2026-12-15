// CrowdEngine.h - "Crowd Choir" DSP, plain C++17 (no JUCE dependency).
//
// Idea: a real crowd is many different people singing the same line a little
// late, a little out of tune (slowly drifting), with different voice colours,
// standing at different places in a big room. We model exactly that:
//   * N voices read one shared delay line (20..110 ms late, spread out)
//   * each voice has slow, random delay modulation = natural pitch drift
//     (NO pitch-shifter, so no robotic/"laser" artefacts)
//   * each voice has its own formant colour + darkening low-pass
//   * a de-esser sits before the crowd and after it, so S/SH never turn
//     into hissy "sssss" when many copies are stacked
//   * a modulated 8-line FDN reverb places the crowd in a hall

#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace crowd
{
constexpr int   kMaxVoices  = 32;
constexpr float kTwoPi      = 6.28318530717958647692f;
constexpr float kMinDelayMs = 22.0f;
constexpr float kHallGain   = 1.0f;

struct Params
{
    int   voices      = 20;      // 4..32
    float timingMs    = 55.f;    // 10..90   how spread out the crowd is in time
    float driftCents  = 14.f;    // 0..40    how out-of-tune people are
    float warmthHz    = 6500.f;  // 2k..14k  crowd brightness
    float deEss       = 0.85f;   // 0..1
    float width       = 0.85f;   // 0..1
    float hallSeconds = 2.8f;    // 0.6..6   reverb time
    float hallMix     = 0.45f;   // 0..1
    float crowdGain   = 0.63f;   // linear
    float dryGain     = 1.0f;    // linear
};

namespace detail
{
inline float coefFromHz  (float hz, float sr) { return 1.0f - std::exp (-kTwoPi * hz / sr); }
inline float coefFromSec (float s,  float sr) { return 1.0f - std::exp (-1.0f / (s * sr)); }
inline float frac (float x) { return x - std::floor (x); }

struct Smoothed
{
    float value = 0.f, target = 0.f, coef = 0.01f;
    void setTime (float seconds, float sr) { coef = coefFromSec (seconds, sr); }
    void snap (float v) { value = target = v; }
    inline float next() { value += coef * (target - value); return value; }
};

struct Biquad
{
    float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f, z1 = 0.f, z2 = 0.f;
    void reset() { z1 = z2 = 0.f; }

    void setHighpass (float sr, float f, float q)
    {
        const float w = kTwoPi * f / sr, c = std::cos (w), al = std::sin (w) / (2.f * q);
        const float a0 = 1.f + al;
        b0 = (1.f + c) * 0.5f / a0;
        b1 = -(1.f + c) / a0;
        b2 = b0;
        a1 = -2.f * c / a0;
        a2 = (1.f - al) / a0;
    }

    void setLowpass (float sr, float f, float q)
    {
        const float w = kTwoPi * f / sr, c = std::cos (w), al = std::sin (w) / (2.f * q);
        const float a0 = 1.f + al;
        b0 = (1.f - c) * 0.5f / a0;
        b1 = (1.f - c) / a0;
        b2 = b0;
        a1 = -2.f * c / a0;
        a2 = (1.f - al) / a0;
    }

    void setPeaking (float sr, float f, float q, float gainDb)
    {
        const float A = std::pow (10.f, gainDb / 40.f);
        const float w = kTwoPi * f / sr, c = std::cos (w), al = std::sin (w) / (2.f * q);
        const float a0 = 1.f + al / A;
        b0 = (1.f + al * A) / a0;
        b1 = -2.f * c / a0;
        b2 = (1.f - al * A) / a0;
        a1 = b1;
        a2 = (1.f - al / A) / a0;
    }

    inline float process (float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// Level-independent split-band de-esser: compares energy above 3.6 kHz with
// total energy; only when the ratio says "this is an S/SH" is the high band
// turned down. Vowels and low/mid content pass untouched.
struct DeEsser
{
    Biquad hpA, hpB, lpA, lpB;   // Linkwitz-Riley 4th-order crossover: low + high sum back flat
    float envHF = 0.f, envFull = 0.f, gain = 1.f, atk = 0.f, rel = 0.f, gAtk = 0.f, gRel = 0.f;

    void prepare (float sr)
    {
        hpA.setHighpass (sr, 3600.f, 0.7071f);  hpB.setHighpass (sr, 3600.f, 0.7071f);
        lpA.setLowpass  (sr, 3600.f, 0.7071f);  lpB.setLowpass  (sr, 3600.f, 0.7071f);
        hpA.reset();  hpB.reset();  lpA.reset();  lpB.reset();
        atk  = coefFromSec (0.0005f, sr);
        rel  = coefFromSec (0.020f,  sr);
        gAtk = coefFromSec (0.001f,  sr);
        gRel = coefFromSec (0.030f,  sr);
        envHF = envFull = 0.f;
        gain = 1.f;
    }

    inline float process (float x, float amount)
    {
        const float band = hpB.process (hpA.process (x));
        const float low  = lpB.process (lpA.process (x));
        const float ah = std::fabs (band), af = std::fabs (x);
        envHF   += (ah > envHF   ? atk : rel) * (ah - envHF);
        envFull += (af > envFull ? atk : rel) * (af - envFull);

        const float ratio = envHF / (envFull + 1e-5f);
        constexpr float thr = 0.35f;
        float target = 1.f;
        if (ratio > thr)
        {
            const float t = thr / ratio;
            target = t * std::sqrt (t);                 // t^1.5
        }
        target = 1.f - amount * (1.f - target);
        gain += (target < gain ? gAtk : gRel) * (target - gain);
        return low + band * gain;
    }
};

struct Voice
{
    float delayU = 0.f, pan = 0.f, gain = 1.f, lpFactor = 1.f;
    float ph1 = 0.f, ph2 = 0.f, inc1 = 0.f, inc2 = 0.f, invInc1 = 0.f, invInc2 = 0.f;
    Biquad formant;
    float lp1 = 0.f, lp2 = 0.f, act = 0.f, gL = 0.7071f, gR = 0.7071f, lpC = 0.5f;
};

// 8-line feedback delay network, Hadamard mixing, damped + gently modulated.
class Hall
{
public:
    static constexpr int N = 8;

    void prepare (float sampleRate)
    {
        sr = sampleRate;
        static const float ms[N] = { 41.3f, 48.7f, 56.9f, 63.1f, 71.3f, 79.7f, 91.1f, 107.3f };
        modDepth = 0.0006f * sr;
        for (int i = 0; i < N; ++i)
        {
            len[i] = ms[i] * 0.001f * sr;
            int size = 1;
            while ((float) size < len[i] + modDepth + 8.f) size <<= 1;
            buf[i].assign ((size_t) size, 0.f);
            mask[i] = size - 1;
            wp[i] = 0;
            lp[i] = 0.f;
            ph[i] = (float) i * 0.79f;
            inc[i] = kTwoPi * (0.11f + 0.05f * (float) i) / sr;
        }
        dampA = coefFromHz (4500.f, sr);
        setRT60 (2.8f);
    }

    void setRT60 (float t)
    {
        t = std::max (t, 0.1f);
        for (int i = 0; i < N; ++i)
            fb[i] = std::pow (10.f, -3.f * (len[i] / sr) / t);
    }

    inline void process (float in, float& outL, float& outR)
    {
        static const float inG[N] = { .4f, .4f, -.4f, .4f, -.4f, -.4f, .4f, -.4f };
        float x[N], y[N];
        for (int i = 0; i < N; ++i)
        {
            ph[i] += inc[i];
            if (ph[i] > kTwoPi) ph[i] -= kTwoPi;
            const float d  = len[i] + modDepth * std::sin (ph[i]);
            const float rp = (float) wp[i] - d;
            const int   i0 = (int) std::floor (rp);
            const float f  = rp - (float) i0;
            const float a  = buf[i][(size_t) (i0 & mask[i])];
            const float b  = buf[i][(size_t) ((i0 + 1) & mask[i])];
            const float v  = a + f * (b - a);
            lp[i] += dampA * (v - lp[i]);
            x[i] = lp[i];
            y[i] = lp[i] * fb[i];
        }
        for (int h = 1; h < N; h <<= 1)
            for (int i = 0; i < N; i += h * 2)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = y[j], b = y[j + h];
                    y[j] = a + b;
                    y[j + h] = a - b;
                }
        for (int i = 0; i < N; ++i)
        {
            buf[i][(size_t) wp[i]] = in * inG[i] + y[i] * 0.35355339f;
            wp[i] = (wp[i] + 1) & mask[i];
        }
        outL = 0.35f * (x[0] - x[1] + x[2] - x[3] + x[4] - x[5] + x[6] - x[7]);
        outR = 0.35f * (x[0] + x[1] - x[2] - x[3] + x[4] + x[5] - x[6] - x[7]);
    }

private:
    float sr = 48000.f, dampA = 0.4f, modDepth = 0.f;
    std::vector<float> buf[N];
    int   mask[N] {}, wp[N] {};
    float len[N] {}, fb[N] {}, lp[N] {}, ph[N] {}, inc[N] {};
};
} // namespace detail

class Engine
{
public:
    void prepare (double sampleRate)
    {
        using namespace detail;
        sr = (float) sampleRate;

        int len = 1;
        while ((float) len < 0.3f * sr) len <<= 1;
        delayBuf.assign ((size_t) len, 0.f);
        mask = len - 1;
        wpos = 0;
        msToSamp = sr * 0.001f;

        uint32_t rng = 0x9E3779B9u;
        auto rnd = [&rng]() { rng = rng * 1664525u + 1013904223u; return (float) (rng >> 8) * (1.0f / 16777216.0f); };

        for (int i = 0; i < kMaxVoices; ++i)
        {
            auto& v = voices[(size_t) i];
            v.delayU   = frac (0.5f  + (float) i * 0.6180339887f + (rnd() - 0.5f) * 0.10f);
            v.pan      = frac (0.37f + (float) i * 0.7548776662f + (rnd() - 0.5f) * 0.10f) * 2.f - 1.f;
            v.gain     = 0.65f + 0.35f * rnd();
            v.lpFactor = 0.8f + 0.4f * rnd();
            const float f1 = 0.22f + 0.50f * rnd(), f2 = 0.55f + 0.90f * rnd();
            v.ph1 = rnd() * kTwoPi;  v.ph2 = rnd() * kTwoPi;
            v.inc1 = kTwoPi * f1 / sr;  v.inc2 = kTwoPi * f2 / sr;
            v.invInc1 = 1.f / v.inc1;   v.invInc2 = 1.f / v.inc2;
            v.formant.setPeaking (sr, 450.f + 2200.f * rnd(), 1.2f, -3.f + 7.f * rnd());
            v.formant.reset();
            v.lp1 = v.lp2 = 0.f;  v.act = 0.f;
        }

        inHp.setHighpass (sr, 90.f, 0.707f);
        inHp.reset();
        deEssIn.prepare (sr);
        deEssL.prepare (sr);
        deEssR.prepare (sr);
        hall.prepare (sr);
        actCoef = coefFromSec (0.05f, sr);

        timingSm.setTime (0.8f, sr);  driftSm.setTime (0.15f, sr);
        crowdSm.setTime (0.02f, sr);  drySm.setTime (0.02f, sr);  hallMixSm.setTime (0.05f, sr);
        lastRT = -1.f;                 // force hall RT to be re-applied after prepare
        setParams (p);
        timingSm.snap (p.timingMs);  driftSm.snap (p.driftCents);
        crowdSm.snap (p.crowdGain);  drySm.snap (p.dryGain);  hallMixSm.snap (p.hallMix);
        norm = 1.f;
    }

    void setParams (const Params& np)
    {
        p = np;
        p.voices      = std::clamp (p.voices, 1, kMaxVoices);
        p.timingMs    = std::clamp (p.timingMs, 0.f, 90.f);
        p.driftCents  = std::clamp (p.driftCents, 0.f, 40.f);
        p.warmthHz    = std::clamp (p.warmthHz, 500.f, 0.45f * sr);
        p.deEss       = std::clamp (p.deEss, 0.f, 1.f);
        p.width       = std::clamp (p.width, 0.f, 1.f);
        p.hallSeconds = std::clamp (p.hallSeconds, 0.2f, 8.f);
        p.hallMix     = std::clamp (p.hallMix, 0.f, 1.f);
        timingSm.target = p.timingMs;  driftSm.target = p.driftCents;
        crowdSm.target = p.crowdGain;  drySm.target = p.dryGain;  hallMixSm.target = p.hallMix;
        if (p.hallSeconds != lastRT) { hall.setRT60 (p.hallSeconds); lastRT = p.hallSeconds; }
    }

    // In-place safe (inL == outL is fine).
    void process (const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        using namespace detail;
        for (int v = 0; v < kMaxVoices; ++v)
        {
            auto& V = voices[(size_t) v];
            const float pan = V.pan * p.width;
            const float ang = (pan + 1.f) * 0.25f * 3.14159265f;
            V.gL = std::cos (ang);
            V.gR = std::sin (ang);
            V.lpC = coefFromHz (std::min (p.warmthHz * V.lpFactor, 0.45f * sr), sr);
        }

        for (int s = 0; s < n; ++s)
        {
            const float dl = inL[s], dr = inR[s];

            // crowd feed: mono, de-essed, rumble removed
            float feed = deEssIn.process (0.5f * (dl + dr), p.deEss);
            feed = inHp.process (feed);
            delayBuf[(size_t) wpos] = feed;

            const float timing = timingSm.next();
            const float cents  = driftSm.next();
            const float r      = 0.5f * (std::pow (2.f, cents / 1200.f) - 1.f);

            float wl = 0.f, wr = 0.f, sumSq = 0.f;
            for (int v = 0; v < kMaxVoices; ++v)
            {
                auto& V = voices[(size_t) v];
                const float tgt = v < p.voices ? 1.f : 0.f;
                V.act += actCoef * (tgt - V.act);
                if (tgt == 0.f && V.act < 1e-4f)
                {
                    V.act = 0.f;  V.lp1 = V.lp2 = 0.f;  V.formant.reset();
                    continue;
                }

                V.ph1 += V.inc1;  if (V.ph1 > kTwoPi) V.ph1 -= kTwoPi;
                V.ph2 += V.inc2;  if (V.ph2 > kTwoPi) V.ph2 -= kTwoPi;

                const float d = (kMinDelayMs + V.delayU * timing) * msToSamp
                              + r * (V.invInc1 * std::sin (V.ph1) + V.invInc2 * std::sin (V.ph2));

                float y = readHermite (d);
                y = V.formant.process (y);
                V.lp1 += V.lpC * (y - V.lp1);
                V.lp2 += V.lpC * (V.lp1 - V.lp2);

                const float g = V.act * V.gain;
                y = V.lp2 * g;
                wl += y * V.gL;
                wr += y * V.gR;
                sumSq += g * g;
            }

            norm = std::min (1.f / std::sqrt (sumSq + 1e-6f), 10.f);
            wl *= norm;  wr *= norm;

            wl = deEssL.process (wl, p.deEss * 0.7f);
            wr = deEssR.process (wr, p.deEss * 0.7f);

            float rl = 0.f, rr = 0.f;
            hall.process (0.5f * (wl + wr), rl, rr);
            const float hm = hallMixSm.next();
            const float cl = wl + hm * kHallGain * rl;
            const float cr = wr + hm * kHallGain * rr;

            const float cg = crowdSm.next(), dg = drySm.next();
            outL[s] = dl * dg + cl * cg;
            outR[s] = dr * dg + cr * cg;

            wpos = (wpos + 1) & mask;
        }
    }

private:
    inline float readHermite (float delaySamples) const
    {
        const float rp = (float) wpos - delaySamples;
        const int   i  = (int) std::floor (rp);
        const float f  = rp - (float) i;
        const float xm1 = delayBuf[(size_t) ((i - 1) & mask)];
        const float x0  = delayBuf[(size_t) (i & mask)];
        const float x1  = delayBuf[(size_t) ((i + 1) & mask)];
        const float x2  = delayBuf[(size_t) ((i + 2) & mask)];
        const float c = (x1 - xm1) * 0.5f;
        const float v = x0 - x1;
        const float w = c + v;
        const float a = w + v + (x2 - x0) * 0.5f;
        const float bNeg = w + a;
        return ((((a * f) - bNeg) * f + c) * f + x0);
    }

    float sr = 48000.f, msToSamp = 48.f, actCoef = 0.001f, norm = 1.f, lastRT = -1.f;
    Params p;
    std::vector<float> delayBuf;
    int mask = 0, wpos = 0;
    std::array<detail::Voice, kMaxVoices> voices;
    detail::Biquad   inHp;
    detail::DeEsser  deEssIn, deEssL, deEssR;
    detail::Hall     hall;
    detail::Smoothed timingSm, driftSm, crowdSm, drySm, hallMixSm;
};
} // namespace crowd
