// Motor DSP sin dependencias: cada efecto actua solo dentro de sus regiones y se encadenan.
#pragma once
#include <vector>
#include <cmath>
#include <algorithm>

namespace trazo {
enum Fx { Reverse, Stutter, Tape, Phone, Throw, NumFx };
struct Region { double start = 0, end = 0; int fx = 0; float amount = 1.0f; }; // en negras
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
            ch.echo.prepare ((int) (sr * 3));
            ch.hp.set (true, 300, sr); ch.lp.set (false, 3400, sr);
        }
    }
    void process (float* const* io, int n, double ppq, double bpm, bool playing, const Region* regs, int count) {
        const double spb = rate * 60.0 / bpm, fade = rate * 0.004;
        const int echoTime = (int) (spb * 0.75) - 1;
        for (int i = 0; i < n; ++i) {
            const double beat = ppq + i / spb;
            double t[NumFx] = {}, len[NumFx] = {}, wet[NumFx] = {};
            for (int r = 0; r < count && playing; ++r) {
                const auto& g = regs[r];
                if (beat < g.start || beat >= g.end || wet[g.fx] > 0) continue;
                t[g.fx] = (beat - g.start) * spb; len[g.fx] = (g.end - g.start) * spb;
                wet[g.fx] = std::clamp (std::min (t[g.fx], len[g.fx] - t[g.fx]) / fade, 0.0, 1.0) * g.amount;
            }
            for (int c = 0; c < 2; ++c) {
                auto& ch = chans[c];
                float x = io[c][i];
                for (int fx = Reverse; fx <= Tape; ++fx) {
                    ch.hist[fx].push (x);
                    if (wet[fx] <= 0) continue;
                    double back = 0;
                    if (fx == Reverse) back = 2.0 * t[fx] + 1.0;
                    if (fx == Stutter) back = t[fx] - std::fmod (t[fx], spb * 0.5);
                    if (fx == Tape)    back = t[fx] * t[fx] / (2.0 * len[fx]);
                    x += (float) wet[fx] * (ch.hist[fx].read ((int) back) - x);
                }
                const float tel = std::tanh (3.0f * ch.lp.run (ch.hp.run (x))) * 0.6f;
                x += (float) wet[Phone] * (tel - x);
                const float tail = ch.echo.read (echoTime);
                ch.echo.push (x * (float) wet[Throw] + tail * 0.45f);
                io[c][i] = x + tail;
            }
        }
    }
private:
    struct Chan { Ring hist[3], echo; Biquad hp, lp; } chans[2];
    double rate = 48000;
};
}
