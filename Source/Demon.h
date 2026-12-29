// Demon: pitch y formantes independientes (PSOLA), saturacion y EQ. Latencia fija kN.
#pragma once
#include "Engine.h"
namespace trazo {
static constexpr int Demon = 5, kN = 2048, kHop = 512;
class DemonFx {
public:
    int lastPeriod() const { return period; }
private:
    struct Eq { float b0=1,b1=0,b2=0,a1=0,a2=0,z1=0,z2=0;
        float run (float x) { const float y = b0*x+z1; z1 = b1*x-a1*y+z2; z2 = b2*x-a2*y; return y; }
        void set (int type, double f, double db, double sr) { // 0 grave, 1 campana, 2 agudo
            const double A = std::pow (10.0, db/40), w = 6.283185307*f/sr, c = std::cos (w), al = std::sin (w)/1.6, s = 2*std::sqrt (A)*al;
            double n0,n1,n2,d0,d1,d2;
            if (type == 1) { n0=1+al*A; n1=-2*c; n2=1-al*A; d0=1+al/A; d1=-2*c; d2=1-al/A; }
            else { const double g = type == 0 ? 1 : -1;
                n0=A*((A+1)-g*(A-1)*c+s); n1=g*2*A*((A-1)-g*(A+1)*c); n2=A*((A+1)-g*(A-1)*c-s);
                d0=(A+1)+g*(A-1)*c+s; d1=-g*2*((A-1)+g*(A+1)*c); d2=(A+1)+g*(A-1)*c-s; }
            b0=(float)(n0/d0); b1=(float)(n1/d0); b2=(float)(n2/d0); a1=(float)(d1/d0); a2=(float)(d2/d0); } };
    static constexpr int R = 8192; // PSOLA: granos de dos ciclos, sincronizados con el tono
    float in[R] = {}, ola[R] = {}, dl[2][kN] = {}, warm = 0; int pos = 0; long long now = 0; double rate = 48000, ts = 0, ta = 0, f0at = -1e9; int period = 0; Eq eq[6];
    float at_ (double t) const { const long long a = (long long) std::floor (t); const float f = (float) (t - a); return in[a & (R-1)] * (1 - f) + in[(a+1) & (R-1)] * f; }
    int detect (long long c, int maxT) const { // YIN; 0 = sin tono (consonante, aire o silencio)
        const int minT = (int) (rate / 500); const long long a = c - maxT; double sum = 0, e = 0; int best = 0; double bestV = 0.35;
        for (int i = 0; i < maxT; ++i) { const float v = in[(a+i) & (R-1)]; e += v * v; }
        if (e / maxT < 1e-6) return 0;
        static constexpr int M = 1024; double v[M];
        for (int lag = 1; lag <= maxT && lag < M; ++lag) {
            double d = 0; for (int k = 0; k < maxT; ++k) { const float x = in[(a+k) & (R-1)] - in[(a+k+lag) & (R-1)]; d += x * x; }
            sum += d; v[lag] = sum > 0 ? d * lag / sum : 1;
        }
        const int top = std::min (maxT, M - 1);
        for (int lag = minT; lag <= top; ++lag) // primer valle profundo (estandar YIN)
            if (v[lag] < 0.15) { while (lag < top && v[lag+1] < v[lag]) ++lag; return lag; }
        for (int lag = minT; lag <= top; ++lag) if (v[lag] < bestV) { bestV = v[lag]; best = lag; }
        return best;
    }
    void grains (float semis, float formant, bool keep) {
        const int maxT = std::min ((int) (rate / 75), (int) (kN / 3.2));
        const double r = std::pow (2.0, semis / 12), fr = std::clamp (std::pow (2.0, formant / 12) * (keep ? 1.0 : r), 0.5, 2.0);
        if (ts < now - kN + maxT) ts = ta = (double) (now - 2 * maxT);
        while (ts + 2 * maxT <= now) {
            if (ts - f0at >= 256) { period = detect ((long long) ts, maxT); f0at = ts; }
            const bool voiced = period > 0; const int T = voiced ? period : (int) (rate * 0.005);
            if (! voiced || std::abs (ta - ts) > 2 * T) ta = ts;
            while (voiced && ta < ts - T / 2) { // siguiente marca: el ciclo que mas se parece al anterior
                const long long prev = (long long) ta, guess = prev + T; long long pick = guess; double top = -1e30;
                for (long long k = guess - T / 8; k <= guess + T / 8; ++k) {
                    double c = 0; for (int n = -T / 2; n < T / 2; ++n) c += in[(prev+n) & (R-1)] * in[(k+n) & (R-1)];
                    const double score = c - std::abs ((double) (k - guess)) * 1e-6;
                    if (score > top) { top = score; pick = k; }
                }
                ta = (double) pick;
            }
            const double f = voiced ? fr : 1.0, hopOut = voiced ? T / r : T;
            const float gain = voiced && r < 1 ? (float) (1 / std::sqrt (r)) : 1.0f;
            const long long c = (long long) std::llround (ts);
            for (int n = -T; n < T; ++n) ola[(c+n) & (R-1)] += at_ (ta + n * f) * (0.5f + 0.5f * std::cos (3.14159265f * n / T)) * gain;
            ts += hopOut;
        }
    }
public:
    void prepare (double sr) { rate = sr; std::fill (in, in + R, 0.0f); std::fill (ola, ola + R, 0.0f); std::fill (dl[0], dl[0] + kN, 0.0f); std::fill (dl[1], dl[1] + kN, 0.0f); pos = period = 0; now = 0; ts = ta = 0; f0at = -1e9; warm = 0; }
    // p: 0 pitch,1 fine,2 formant,3 preservar,4 drive,5 tipo,6 calidez,7 low,8 lowmid,9 highmid,10 high,11 presence,12 air,13 dry,14 wet,15 salida
    void process (float* const* io, int n, double ppq, double bpm, bool playing, const Region* regs, int count) {
        const double spb = rate * 60 / bpm;
        auto at = [&] (double b, double pad) -> const Region* { for (int i = 0; playing && i < count; ++i) if (regs[i].fx == Demon && b >= regs[i].start - pad && b < regs[i].end + pad) return &regs[i]; return nullptr; };
        const Region* cur = nullptr;
        for (int i = 0; i < n; ++i) {
            const float x = 0.5f * (io[0][i] + io[1][i]);
            const float dryL = dl[0][pos], dryR = dl[1][pos];
            dl[0][pos] = io[0][i]; dl[1][pos] = io[1][i]; pos = (pos + 1) % kN;
            in[now & (R-1)] = x; const long long o = now - kN; const float y = o >= 0 ? ola[o & (R-1)] : 0.0f; if (o >= 0) ola[o & (R-1)] = 0; ++now;
            if (auto* g = at (ppq + (i - kN) / spb, 2 * kN / spb)) grains (g->p[0] + g->p[1] / 100, g->p[2], g->p[3] > 0.5f);
            const double beat = ppq + (i - kN) / spb; // tiempo de la muestra que sale
            const Region* g = at (beat, 0);
            float out[2] = { dryL, dryR };
            if (g) {
                const float* p = g->p;
                if (g != cur) { cur = g;
                    static const int type[6] = { 0, 1, 1, 2, 1, 2 }; static const double f[6] = { 150, 400, 1800, 5000, 3500, 10000 };
                    for (int k = 0; k < 6; ++k) eq[k].set (type[k], std::min (f[k], rate * 0.45), p[7 + k], rate); }
                const float drive = 1 + p[4] * 12, bias = p[5] == 1 ? 0.3f : 0.0f;
                float s = y * drive + bias;
                s = p[5] == 2 ? std::clamp (s, -0.7f, 0.7f) : std::tanh (s) - std::tanh (bias);
                s = y + p[4] * (s / std::sqrt (drive) - y); // en paralelo: drive 0 = limpio
                warm += 0.45f * (s - warm); s += p[6] * (warm - s);
                for (auto& e : eq) s = e.run (s);
                const float w = (float) std::clamp (std::min (beat - g->start, g->end - beat) * spb / (rate * 0.008), 0.0, 1.0) * g->amount;
                const float level = std::pow (10.0f, p[15] / 20);
                for (int c = 0; c < 2; ++c) out[c] += w * ((p[13] * out[c] + p[14] * s) * level - out[c]);
            }
            io[0][i] = out[0]; io[1][i] = out[1];
        }
    }
};
}
