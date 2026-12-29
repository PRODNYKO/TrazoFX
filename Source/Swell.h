// Reverse reverb: captura la silaba, la invierte, le aplica reverb e invierte SOLO la cola.
#pragma once
#include <vector>
#include <atomic>
class Swell {
    struct Slot { double start = -1, end = -1, key = 0; int got = 0, len = 0, i = 0, N = 0; float peak = 0, out = 0, gain = 1;
                  std::vector<float> src, tail; std::atomic<bool> captured { false }; bool ready = false; };
    Slot slots[8]; std::vector<float> comb[4], ap[2]; int ci[4] = {}, ai[2] = {}, next = 0, job = -1; float lp[4] = {}, tone = 0;
    double rate = 0;
    Slot* find (const Region& g) { for (auto& s : slots) if (s.start == g.start && s.end == g.end) return &s; return nullptr; }
    static double keyOf (const Region& g, double spb) { return g.p[2] * 13.1 + g.p[3] * 171.7 + g.p[4] * 1931.3 + g.p[5] * 0.77 + spb; }
public:
    void prepare (double sr) {
        if (sr == rate) return; // conserva lo capturado al exportar
        rate = sr;
        for (auto& s : slots) { s.src.assign ((size_t) (sr * 4), 0); s.tail.assign ((size_t) (sr * 8), 0); s.start = -1; s.ready = false; s.captured = false; }
        for (auto& c : comb) c.assign ((size_t) (sr * 0.08), 0);
        for (auto& a : ap) a.assign ((size_t) (sr * 0.02), 0);
    }
    bool isCaptured (double start, double end) const { for (auto& s : slots) if (s.start == start && s.end == end) return s.captured; return false; }
    void render (const Region* regs, int count, double spb, int budget) {
        static const double ms[4] = { 29.7, 37.1, 41.1, 43.7 };
        for (int r = 0; r < count; ++r) {
            const auto& g = regs[r]; Slot* s = g.fx == 0 ? find (g) : nullptr;
            if (! s || ! s->captured) continue;
            const int id = (int) (s - slots);
            if (s->key != keyOf (g, spb) && (job < 0 || job == id)) {
                job = id; s->key = keyOf (g, spb); s->ready = false; s->i = 0; s->peak = s->out = 0; tone = 0;
                s->N = std::min ((int) (g.p[4] * spb), (int) s->tail.size());
                for (auto& c : comb) std::fill (c.begin(), c.end(), 0.0f);
                for (auto& a : ap) std::fill (a.begin(), a.end(), 0.0f);
                for (int k = 0; k < 4; ++k) { ci[k] = 0; lp[k] = 0; } ai[0] = ai[1] = 0;
            }
            if (job != id) continue;
            const float fbk = 0.7f + 0.28f * g.p[3], cut = (float) (1 - std::exp (-6.2831853 * g.p[5] / rate));
            for (; budget > 0 && s->i < s->len + s->N; ++s->i, --budget) {
                const float in = s->i < s->len ? s->src[(size_t) (s->len - 1 - s->i)] : 0.0f;
                float y = 0;
                for (int k = 0; k < 4; ++k) {
                    const int L = std::max (1, (int) (ms[k] * 0.001 * rate * (0.5 + 1.3 * g.p[2])));
                    float& d = comb[k][(size_t) ci[k]]; const float o = d; lp[k] += 0.6f * (o - lp[k]);
                    d = in + lp[k] * fbk; y += o * 0.25f; ci[k] = (ci[k] + 1) % std::min (L, (int) comb[k].size());
                }
                for (int k = 0; k < 2; ++k) {
                    float& d = ap[k][(size_t) ai[k]]; const float o = d; d = y + o * 0.5f; y = o - y * 0.5f;
                    ai[k] = (ai[k] + 1) % (int) (rate * (k == 0 ? 0.005 : 0.0017));
                }
                tone += cut * (y - tone);
                if (s->i >= s->len) { s->tail[(size_t) (s->N - 1 - (s->i - s->len))] = tone; s->peak = std::max (s->peak, std::abs (tone)); }
            }
            if (s->i >= s->len + s->N) { s->ready = true; job = -1; float m = 0; for (int k = 0; k < s->len; ++k) m = std::max (m, std::abs (s->src[(size_t) k])); s->gain = s->peak > 1e-6f ? m / s->peak : 0; }
        }
    }
    void tick (const Region* regs, int count, double beat, double spb, float in, float& out, float& dry) {
        for (int r = 0; r < count; ++r) {
            const auto& g = regs[r];
            if (g.fx != 0) continue;
            Slot* s = find (g);
            if (beat >= g.start && beat < g.end) { // captura durante la region
                if (! s) { s = &slots[next]; if (job == next) job = -1; next = (next + 1) % 8; s->start = g.start; s->end = g.end; s->captured = false; s->ready = false; s->got = 0; s->key = 0; }
                const int k = (int) ((beat - g.start) * spb), max = (int) s->src.size();
                if (s->captured) continue;
                if (k < 64) s->got = 0;
                if (k < max && k <= s->got + 64) { while (s->got <= k) s->src[(size_t) s->got++] = in; }
                const int want = std::min (max, (int) ((g.end - g.start) * spb));
                if (s->got >= want - 64) { s->len = s->got; s->captured = true; }
            } else if (s && s->ready && beat >= g.start - g.p[4] && beat < g.start) {
                const int k = (int) ((beat - g.start + g.p[4]) * spb);
                if (k < 0 || k >= s->N) continue;
                const double x = (double) k / s->N, edge = std::min (1.0, (s->N - k) / (rate * 0.005));
                out += s->tail[(size_t) k] * s->gain * (float) (x * x * edge) * g.p[1] * g.amount;
                dry = 1 + (float) (std::min (1.0, k / (rate * 0.005)) * edge) * (g.p[0] - 1);
            }
        }
    }
};
