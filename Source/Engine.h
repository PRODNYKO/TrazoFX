// Motor DSP sin dependencias: cada efecto actua solo dentro de sus regiones y se encadenan.
#pragma once
#include <vector>
#include <atomic>
#include "Params.h"
#include <cmath>
#include <algorithm>
#include <cmath>

namespace trazo {
enum Fx { Reverse, Stutter, Tape, Phone, Throw, NumFx };
struct Region { double start = 0, end = 0; int fx = 0; float amount = 1.0f; float p[7] = {}; }; // en negras
#include "Swell.h"
static constexpr int kMaxRegions = 128;

struct Ring {
    std::vector<float> d; int w = 0;
    void prepare (int n) { d.assign ((size_t) n, 0.0f); w = 0; }
    void push (float x) { w = (w + 1) % (int) d.size(); d[(size_t) w] = x; }
    float read (int back) const { const int n = (int) d.size(); back = std::clamp (back, 0, n - 1); return d[(size_t) ((w - back + n) % n)]; }
};

struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set (bool high, double f, double sr) {
        const double w = 6.283185307 * f / sr, c = std::cos (w), al = std::sin (w) / 1.414, a0 = 1 + al;
        b1 = (float) ((high ? -(1 + c) : (1 - c)) / a0);
        b0 = b2 = (float) (std::abs ((double) b1) / 2);
        a1 = (float) (-2 * c / a0); a2 = (float) ((1 - al) / a0); z1 = z2 = 0;
    }
    float run (float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};

class Engine {
public:
    void prepare (double sr) {
        rate = sr;
        for (auto& ch : chans) {
            for (auto& h : ch.hist) h.prepare ((int) (sr * 30));
            ch.echo.prepare ((int) (sr * 6));
            ch.hp.set (true, 300, sr); ch.lp.set (false, 3400, sr);
        }
        swell.prepare (sr); echoNow = echoOld = 0; xf = 1;
    }
    void process (float* const* io, int n, double ppq, double bpm, bool playing, const Region* regs, int count) {
        const double spb = rate * 60.0 / bpm, fade = rate * 0.004;
        swell.render (regs, count, spb, n * 8 + 2048);
        for (int i = 0; i < n; ++i) {
            const double beat = ppq + i / spb;
            double t[NumFx] = {}, len[NumFx] = {}, wet[NumFx] = {};
            const Region* a[NumFx] = {};
            for (int r = 0; r < count && playing; ++r) {
                const auto& g = regs[r];
                if (beat < g.start || beat >= g.end || a[g.fx] != nullptr) continue;
                a[g.fx] = &g; t[g.fx] = (beat - g.start) * spb; len[g.fx] = (g.end - g.start) * spb;
                wet[g.fx] = std::clamp (std::min (t[g.fx], len[g.fx] - t[g.fx]) / fade, 0.0, 1.0);
            }
            float sw = 0, swDry = 1;
            if (playing) swell.tick (regs, count, beat, spb, 0.5f * (io[0][i] + io[1][i]), sw, swDry);

            if (a[Throw]) { div = kThrowDiv[(int) a[Throw]->p[0]]; fb = a[Throw]->p[1]; width = a[Throw]->p[2]; level = a[Throw]->p[4]; }
            const int target = std::max (1, (int) std::lround (spb * div));
            if (echoNow == 0) echoNow = echoOld = target;
            if (xf >= 1 && target != echoNow) { echoOld = echoNow; echoNow = target; xf = 0; } // cambio de tempo sin clicks
            xf = std::min (1.0, xf + 1.0 / (rate * 0.03));

            float x[2], tail[2];
            for (int c = 0; c < 2; ++c) {
                auto& ch = chans[c];
                x[c] = io[c][i] * swDry + sw;
                for (int fx = Stutter; fx <= Tape; ++fx) {
                    ch.hist[fx].push (x[c]);
                    if (! a[fx]) continue;
                    const float* p = a[fx]->p;
                    if (fx == Tape) { // misma curva que antes; DRY solo cambia la mezcla
                        const float old = ch.hist[fx].read ((int) (t[fx] * t[fx] / (2.0 * len[fx])));
                        x[c] += (float) wet[fx] * a[fx]->amount * (1.0f - p[0]) * (old - x[c]);
                    } else if (p[0] >= 1) {
                        const double L = spb * kStutDiv[(int) p[0]] / (1 << (int) p[1]), pos = std::fmod (t[fx], L);
                        const int rep = (int) (t[fx] / L) % ((int) p[3] + 1);
                        const double edge = std::min (rate * 0.003, L * p[2] * 0.25);
                        const double env = std::clamp (std::min (pos, L * p[2] - pos) / edge, 0.0, 1.0);
                        const float s = ch.hist[fx].read ((int) std::lround (rep * L)) * (float) (env * std::pow (1.0 - 0.5 * p[6], rep));
                        x[c] += (float) wet[fx] * (p[4] * x[c] + p[5] * s - x[c]);
                    }
                }
                const float tel = std::tanh (3.0f * ch.lp.run (ch.hp.run (x[c]))) * 0.6f; // PHONE: sin cambios
                if (a[Phone]) x[c] += (float) wet[Phone] * a[Phone]->amount * (tel - x[c]);
                tail[c] = ch.echo.read (echoOld - 1) * (float) (1 - xf) + ch.echo.read (echoNow - 1) * (float) xf;
            }
            const float send = (float) wet[Throw], mono = 0.5f * (x[0] + x[1]);
            chans[0].echo.push ((x[0] + width * (mono - x[0])) * send + fb * (tail[0] + width * (tail[1] - tail[0])));
            chans[1].echo.push (x[1] * (1 - width) * send + fb * (tail[1] + width * (tail[0] - tail[1])));
            for (int c = 0; c < 2; ++c) {
                const float dry = a[Throw] ? 1 + send * (a[Throw]->p[3] - 1) : 1.0f;
                io[c][i] = x[c] * dry + tail[c] * level;
            }
        }
    }
    Swell swell;
private:
    struct Chan { Ring hist[3], echo; Biquad hp, lp; } chans[2];
    double div = 1, xf = 1; float fb = 0.4f, width = 0.5f, level = 1; int echoNow = 0, echoOld = 0;
    double rate = 48000;
};
}
