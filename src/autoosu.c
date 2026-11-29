/* AutoOsu on the Q2: an osu!mania map for a song, written by AutoOsu's network.
 *
 * AutoOsu (Sihun Lee and Dasaem Jeong, "AutoOsu: Audio-Aware Action Generation for Rhythm Games",
 * ISMIR 2023 late-breaking demo; github.com/issyun/AutoOsu) is a CRNN that learned from 1,126
 * public osu!mania maps where mappers put their notes. Its weights aren't Q2 Hero's to hand out,
 * so they are read from the checkpoint as published, put on the card by its owner:
 * checkpoints/osu_model_v2.pt from that repository, in .hero. The file is a zip (stored, not
 * compressed) of the tensors, data/0, data/1, ..., in the model's own order; each one's size is
 * checked against the model's shapes, so any other file is refused.
 *
 * The network, as models.py OsuModel.infer has it: a log-mel spectrogram at three window sizes
 * (1024, 2048, 4096 samples at 44.1 kHz, 80 bands to 11 kHz, every 10 ms), four convolutions down
 * the bands, a two-layer bidirectional GRU with the beat's phase (in 48ths), the beat's place in the
 * bar and the star rating, which says where notes go; then a two-layer GRU that writes each 10 ms
 * step's keys (none, a tap, a hold's start or end, on each of four columns) one step at a time,
 * each step seeing the one before. The beats come from Q2 Hero's own analysis: AutoOsu was made
 * for a song's one steady tempo, which Q2 Hero fits to its beats.
 *
 * Q2 Hero takes one map at 3.2 stars and thins it to each difficulty (chart.c, as for any osu!
 * map): against the eleven hand-made maps, one map at 3.2 stars did as well as three at 1.6, 2.4
 * and 3.2. The song goes through in chunks of 15 s with 2.5 s heard either side, so a 4-minute
 * song needs about 16 MB besides the 13 MB of weights; the chunks' notes matched the whole song's
 * at once 96-100%. The two directions of each layer run on the Q2's two cores. */
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hero.h"

#define SR 44100
#define HOP 441 /* 10 ms */
#define NM 80   /* mel bands */
#define CORE 2000 /* frames charted a chunk */
#define CTX 200   /* frames heard either side */
#define MARGIN 8  /* the convolutions' reach: 4 layers of +-2 frames */
#define WIN (CORE + 2 * CTX + 2 * MARGIN)
#define H 256
#define G (3 * H)
#define STARS 3.2f
#define RING 8192 /* samples kept: the widest window and then some */

/* ---------------------------------------------------------------------------------------------
 * The weights */
typedef struct {
    float *w, *b; /* the batch norm folded in: w [o][c][5][3] */
    int o, c;
} Conv;
typedef struct {
    const float *wih, *whh, *bhh;
    float *bih; /* with what never changes folded in */
    int in;     /* wih's row length */
} Gru;
struct AoModel {
    float *tensor[47];
    Conv conv[4];
    Gru np[2][2]; /* layer, direction */
    float *np_tbp[2], *np_tbn[2]; /* layer 0: the beat's phase and place, through wih */
    const float *p1w, *p1b, *prew, *preb;
    Gru ns[2];
    float *ns_tbp, *ns_tbn, *ns_tact; /* layer 0: phase, place, the step before's keys */
    const float *q1w, *q1b, *q2w, *q2b;
};

/* the tensors as the checkpoint keeps them, in order (num_batches_tracked are int64, unused) */
#define BN(n) n, n, n, n, 1
static const int tensor_n[47] = {
    360, 8, BN(8), 1920, 16, BN(16), 7680, 32, BN(32), 30720, 64, BN(64),
    49 * 32, 4 * 16, 16, 16, 256, 16, 256 * 32,
    0, /* 35: np_gru, flat */
    128 * 512, 128, 128, 1, 32 * 128, 32,
    0, /* 42: ns_gru, flat */
    65536, 256, 65536, 256,
};
#undef BN
/* the GRUs' flat blocks: every weight in order, then every bias (cuDNN's layout) */
static const int np_ih_in[2] = { 384, 512 };
#define NP_WEIGHTS (2 * (G * 384 + G * H) + 2 * (G * 512 + G * H))
#define NP_FLAT (NP_WEIGHTS + 8 * G)
#define NS_WEIGHTS (G * 448 + G * H + G * H + G * H)
#define NS_FLAT (NS_WEIGHTS + 4 * G)

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned le16(const uint8_t *p) { return p[0] | p[1] << 8; }

static int pread_all(int fd, void *buf, size_t n, long off) {
    if (lseek(fd, off, SEEK_SET) != off) return 0;
    uint8_t *b = buf;
    while (n) {
        ssize_t r = read(fd, b, n);
        if (r <= 0) return 0;
        b += r, n -= (size_t)r;
    }
    return 1;
}

/* "<root>/data/<k>": k, else -1 */
static int data_key(const char *name, int len) {
    int i = len;
    while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9') --i;
    if (i == len || i < 6 || memcmp(name + i - 6, "/data/", 6)) return -1;
    int k = 0;
    for (int j = i; j < len; ++j) k = k * 10 + (name[j] - '0');
    return k;
}

static float gelu(float x);
static int fold(AoModel *m);

void ao_free(AoModel *m) {
    if (!m) return;
    for (int i = 0; i < 47; ++i) free(m->tensor[i]);
    for (int i = 0; i < 4; ++i) free(m->conv[i].w), free(m->conv[i].b);
    for (int l = 0; l < 2; ++l) free(m->np[0][l].bih), free(m->np[1][l].bih), free(m->ns[l].bih), free(m->np_tbp[l]), free(m->np_tbn[l]);
    free(m->ns_tbp), free(m->ns_tbn), free(m->ns_tact);
    free(m);
}

AoModel *ao_load(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    AoModel *m = calloc(1, sizeof *m);
    long size = (long)lseek(fd, 0, SEEK_END);
    uint8_t tail[22 + 65535], *cd = 0;
    long tl = size < (long)sizeof tail ? size : (long)sizeof tail;
    const char *why = "not a zip";
    if (!m || tl < 22 || !pread_all(fd, tail, (size_t)tl, size - tl)) goto fail;
    long e = -1; /* the end of the central directory */
    for (long i = tl - 22; i >= 0; --i)
        if (le32(tail + i) == 0x06054b50u) {
            e = i;
            break;
        }
    if (e < 0) goto fail;
    unsigned entries = le16(tail + e + 10);
    uint32_t cd_size = le32(tail + e + 12), cd_off = le32(tail + e + 16);
    if (!(cd = malloc(cd_size)) || !pread_all(fd, cd, cd_size, (long)cd_off)) goto fail;
    why = "not AutoOsu's osu_model checkpoint";
    long at[47];
    uint32_t len[47];
    for (int i = 0; i < 47; ++i) at[i] = -1;
    for (uint32_t p = 0, n = 0; n < entries && p + 46 <= cd_size; ++n) {
        if (le32(cd + p) != 0x02014b50u) goto fail;
        unsigned method = le16(cd + p + 10), nl = le16(cd + p + 28), xl = le16(cd + p + 30), cl = le16(cd + p + 32);
        uint32_t csize = le32(cd + p + 20), loc = le32(cd + p + 42);
        if (p + 46 + nl > cd_size) goto fail;
        int k = data_key((const char *)cd + p + 46, (int)nl);
        if (k >= 0 && k < 47) {
            uint8_t lh[30];
            if (method != 0 || !pread_all(fd, lh, 30, (long)loc) || le32(lh) != 0x04034b50u) goto fail;
            at[k] = (long)loc + 30 + le16(lh + 26) + le16(lh + 28);
            len[k] = csize;
        }
        p += 46 + nl + xl + cl;
    }
    for (int i = 0; i < 47; ++i) {
        int is64 = i == 6 || i == 13 || i == 20 || i == 27;
        long want = i == 35 ? NP_FLAT : i == 42 ? NS_FLAT : tensor_n[i];
        if (at[i] < 0 || len[i] != (uint32_t)(want * (is64 ? 8 : 4))) goto fail;
        if (is64) continue;
        why = "out of memory";
        if (!(m->tensor[i] = malloc((size_t)len[i]))) goto fail;
        why = "can't be read";
        if (!pread_all(fd, m->tensor[i], len[i], at[i])) goto fail;
    }
    free(cd), close(fd);
    if (!fold(m)) {
        ao_free(m), logf_("autoosu: out of memory");
        return 0;
    }
    logf_("autoosu: %s read", path);
    return m;
fail:
    logf_("autoosu: %s: %s", path, why);
    free(cd), close(fd), ao_free(m);
    return 0;
}

/* the checkpoint's tensors into what each step needs */
static int fold(AoModel *m) {
    float **t = m->tensor;
    static const int co[4] = { 8, 16, 32, 64 }, ci[4] = { 3, 8, 16, 32 };
    for (int l = 0; l < 4; ++l) { /* conv, then batch norm (eval): one affine map */
        int b = l * 7;
        Conv *c = &m->conv[l];
        c->o = co[l], c->c = ci[l];
        int per = ci[l] * 15;
        c->w = malloc((size_t)(co[l] * per) * sizeof(float));
        c->b = malloc((size_t)co[l] * sizeof(float));
        if (!c->w || !c->b) return 0;
        for (int o = 0; o < co[l]; ++o) {
            float g = t[b + 2][o] / fsqrt(t[b + 5][o] + 1e-5f);
            for (int j = 0; j < per; ++j) c->w[o * per + j] = t[b][o * per + j] * g;
            c->b[o] = (t[b + 1][o] - t[b + 4][o]) * g + t[b + 3][o];
        }
    }
    const float *bp = t[28], *bn = t[29];
    float d[16], h[16], s = STARS; /* the difficulty, as trained: stars in fifths */
    s = (float)(int)(s / 0.2f + 0.5f) * 0.2f;
    for (int i = 0; i < 16; ++i) h[i] = maxf(0, t[30][i] * s + t[31][i]);
    for (int i = 0; i < 16; ++i) {
        float v = t[33][i];
        for (int j = 0; j < 16; ++j) v += t[32][i * 16 + j] * h[j];
        d[i] = maxf(0, v);
    }
    /* np_gru: weights in order (l0, l0 reverse, l1, l1 reverse), then the biases */
    const float *f = t[35], *fb = t[35] + NP_WEIGHTS;
    for (int l = 0; l < 2; ++l)
        for (int dir = 0; dir < 2; ++dir) {
            Gru *g = &m->np[l][dir];
            g->in = np_ih_in[l];
            g->wih = f, f += G * g->in;
            g->whh = f, f += G * H;
            const float *bih = fb;
            g->bhh = fb + G, fb += 2 * G;
            if (!(g->bih = malloc(G * sizeof(float)))) return 0;
            for (int r = 0; r < G; ++r) {
                float v = bih[r];
                if (l == 0) /* [conv 320, phase 32, place 16, stars 16] */
                    for (int j = 0; j < 16; ++j) v += g->wih[r * 384 + 368 + j] * d[j];
                g->bih[r] = v;
            }
            if (l == 0) {
                float *tp = m->np_tbp[dir] = malloc(49 * G * sizeof(float)), *tn = m->np_tbn[dir] = malloc(4 * G * sizeof(float));
                if (!tp || !tn) return 0;
                for (int p = 0; p < 49; ++p)
                    for (int r = 0; r < G; ++r) {
                        float v = 0;
                        for (int j = 0; j < 32; ++j) v += g->wih[r * 384 + 320 + j] * bp[p * 32 + j];
                        tp[p * G + r] = v;
                    }
                for (int p = 0; p < 4; ++p)
                    for (int r = 0; r < G; ++r) {
                        float v = 0;
                        for (int j = 0; j < 16; ++j) v += g->wih[r * 384 + 352 + j] * bn[p * 16 + j];
                        tn[p * G + r] = v;
                    }
            }
        }
    m->p1w = t[36], m->p1b = t[37], m->prew = t[40], m->preb = t[41];
    /* ns_gru: l0 [conv 320, pre 32, phase 32, place 16, stars 16, keys 32], l1 [h 256] */
    f = t[42], fb = t[42] + NS_WEIGHTS;
    for (int l = 0; l < 2; ++l) {
        Gru *g = &m->ns[l];
        g->in = l ? H : 448;
        g->wih = f, f += G * g->in;
        g->whh = f, f += G * H;
        const float *bih = fb;
        g->bhh = fb + G, fb += 2 * G;
        if (!(g->bih = malloc(G * sizeof(float)))) return 0;
        for (int r = 0; r < G; ++r) {
            float v = bih[r];
            if (!l)
                for (int j = 0; j < 16; ++j) v += g->wih[r * 448 + 400 + j] * d[j];
            g->bih[r] = v;
        }
    }
    const Gru *g = &m->ns[0];
    const float *ae = t[34];
    m->ns_tbp = malloc(49 * G * sizeof(float)), m->ns_tbn = malloc(4 * G * sizeof(float));
    m->ns_tact = malloc(256 * G * sizeof(float));
    if (!m->ns_tbp || !m->ns_tbn || !m->ns_tact) return 0;
    for (int r = 0; r < G; ++r) {
        const float *w = g->wih + r * 448;
        for (int p = 0; p < 49; ++p) {
            float v = 0;
            for (int j = 0; j < 32; ++j) v += w[352 + j] * bp[p * 32 + j];
            m->ns_tbp[p * G + r] = v;
        }
        for (int p = 0; p < 4; ++p) {
            float v = 0;
            for (int j = 0; j < 16; ++j) v += w[384 + j] * bn[p * 16 + j];
            m->ns_tbn[p * G + r] = v;
        }
        for (int p = 0; p < 256; ++p) {
            float v = 0;
            for (int j = 0; j < 32; ++j) v += w[416 + j] * ae[p * 32 + j];
            m->ns_tact[p * G + r] = v;
        }
    }
    m->q1w = t[43], m->q1b = t[44], m->q2w = t[45], m->q2b = t[46];
    /* what the folding used and nothing else needs */
    static const int done[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19, 21, 22, 23, 24, 25, 26,
                                28, 29, 30, 31, 32, 33, 34, 38, 39 };
    for (unsigned i = 0; i < sizeof done / sizeof *done; ++i) free(t[done[i]]), t[done[i]] = 0;
    return 1;
}

/* ---------------------------------------------------------------------------------------------
 * Arithmetic */
static float dot(const float *a, const float *b, int n) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    int i = 0;
    for (; i + 4 <= n; i += 4) s0 += a[i] * b[i], s1 += a[i + 1] * b[i + 1], s2 += a[i + 2] * b[i + 2], s3 += a[i + 3] * b[i + 3];
    for (; i < n; ++i) s0 += a[i] * b[i];
    return (s0 + s1) + (s2 + s3);
}
static float sig(float x) { return 1 / (1 + fexp(-x)); }
static float tanh_(float x) { return x > 9 ? 1 : x < -9 ? -1 : 1 - 2 / (fexp(2 * x) + 1); }
static float erf_(float x) { /* Abramowitz & Stegun 7.1.26, within 1.5e-7 */
    float s = x < 0 ? -1 : 1;
    x = fabs_(x);
    float t = 1 / (1 + 0.3275911f * x);
    float y = 1 - (((((1.061405429f * t - 1.453152027f) * t) + 1.421413741f) * t - 0.284496736f) * t + 0.254829592f) * t * fexp(-x * x);
    return s * y;
}
static float gelu(float x) { return 0.5f * x * (1 + erf_(x * 0.70710678f)); }

/* one GRU step: gi is W_ih x + b_ih; h in place */
static void gru_step(const Gru *g, const float *gi, float *h) {
    float n[H], z[H];
    for (int r = 0; r < H; ++r) {
        float hr = dot(g->whh + r * H, h, H) + g->bhh[r];
        float hz = dot(g->whh + (H + r) * H, h, H) + g->bhh[H + r];
        float hn = dot(g->whh + (2 * H + r) * H, h, H) + g->bhh[2 * H + r];
        float rr = sig(gi[r] + hr);
        z[r] = sig(gi[H + r] + hz);
        n[r] = tanh_(gi[2 * H + r] + rr * hn);
    }
    for (int r = 0; r < H; ++r) h[r] = (1 - z[r]) * n[r] + z[r] * h[r];
}

/* ---------------------------------------------------------------------------------------------
 * The spectrogram, as torchaudio's MelSpectrogram (centred, reflected at the ends, periodic Hann,
 * power, HTK mel, no norm) and then log */
static void fft(float *re, float *im, int n, const float *twr, const float *twi) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j], re[j] = t;
            t = im[i], im[i] = im[j], im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int step = n / len;
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < len / 2; ++k) {
                float cr = twr[k * step], ci = twi[k * step];
                float *ar = re + i + k, *ai = im + i + k, *br = re + i + k + len / 2, *bi = im + i + k + len / 2;
                float tr = *br * cr - *bi * ci, ti = *br * ci + *bi * cr;
                *br = *ar - tr, *bi = *ai - ti, *ar += tr, *ai += ti;
            }
    }
}

typedef struct {
    int n;
    float *win, *re, *im, *twr, *twi; /* e^(-2 pi i k / n), k < n / 2 */
    short lo[NM], cnt[NM];
    float *fw[NM];
} Mel;

static double hz2mel(double f) { return 2595.0 * flog((float)(1.0 + f / 700.0)) / 2.30258509; }
static double mel2hz(double m) { return 700.0 * (fexp((float)(m / 2595.0 * 2.30258509)) - 1.0); }

static int mel_init(Mel *m, int n) {
    memset(m, 0, sizeof *m);
    m->n = n;
    m->win = malloc((size_t)n * sizeof(float)), m->re = malloc((size_t)n * sizeof(float)), m->im = malloc((size_t)n * sizeof(float));
    m->twr = malloc((size_t)n / 2 * sizeof(float)), m->twi = malloc((size_t)n / 2 * sizeof(float));
    if (!m->win || !m->re || !m->im || !m->twr || !m->twi) return 0;
    double cr = 1, ci = 0, wr, wi; /* by doubles, the turning stays true */
    {
        double a = -6.283185307179586 / n, a2 = a * a; /* cos and sin of a small angle by series */
        wr = 1 - a2 / 2 + a2 * a2 / 24 - a2 * a2 * a2 / 720, wi = a * (1 - a2 / 6 + a2 * a2 / 120 - a2 * a2 * a2 / 5040);
    }
    for (int k = 0; k < n / 2; ++k) {
        m->twr[k] = (float)cr, m->twi[k] = (float)ci;
        double nr = cr * wr - ci * wi;
        ci = cr * wi + ci * wr, cr = nr;
    }
    for (int i = 0; i < n; ++i) m->win[i] = 0.5f - 0.5f * (i < n / 2 ? m->twr[i] : -m->twr[i - n / 2]);
    int nf = n / 2 + 1;
    double mmax = hz2mel(11000.0), fp[NM + 2];
    for (int i = 0; i < NM + 2; ++i) fp[i] = mel2hz(mmax * i / (NM + 1));
    for (int b = 0; b < NM; ++b) {
        int lo = -1, hi = -1;
        float w[2049];
        for (int k = 0; k < nf; ++k) {
            double f = (double)k * (SR / 2) / (nf - 1);
            double down = (f - fp[b]) / (fp[b + 1] - fp[b]), up = (fp[b + 2] - f) / (fp[b + 2] - fp[b + 1]);
            double v = down < up ? down : up;
            if (v > 0) {
                if (lo < 0) lo = k;
                hi = k;
                w[k - lo] = (float)v;
            }
        }
        if (lo < 0) lo = 0, hi = -1;
        m->lo[b] = (short)lo, m->cnt[b] = (short)(hi - lo + 1);
        if (m->cnt[b] && !(m->fw[b] = malloc((size_t)m->cnt[b] * sizeof(float)))) return 0;
        if (m->cnt[b]) memcpy(m->fw[b], w, (size_t)m->cnt[b] * sizeof(float));
    }
    return 1;
}
static void mel_free(Mel *m) {
    free(m->win), free(m->re), free(m->im), free(m->twr), free(m->twi);
    for (int b = 0; b < NM; ++b) free(m->fw[b]);
}

/* ---------------------------------------------------------------------------------------------
 * A song */
typedef struct {
    AoModel *m;
    Mel mel[3];
    float *ring; /* the samples, at their index & (RING - 1) */
    long got;    /* samples so far */
    float *feat; /* frames [fbase, fbase + fcount): [3][80] each */
    long fbase;
    int fcount;
    long frames_made; /* frames computed */
    long next;        /* the next chunk's first frame */
    float beat_ms, off_ms;
    float h1[H], h2[H];
    int tok;
    /* the keys written: per frame, its token */
    uint8_t *keys;
    long nkeys, cap;
    int failed;
    volatile int *cancel;
    volatile float *progress;
    volatile float heard; /* the decoder's: how much of the song so far */
} Job;

static float sample(const Job *j, long i, long total) {
    if (i < 0) i = -i;
    if (total >= 0 && i >= total) i = 2 * (total - 1) - i;
    return j->ring[i & (RING - 1)];
}

/* frame t from the samples around t * HOP; total: the song's samples once known, else -1 */
static void make_frame(Job *j, long t, long total, float *out) {
    for (int s = 0; s < 3; ++s) {
        Mel *m = &j->mel[s];
        int n = m->n;
        long c = t * HOP - n / 2;
        for (int i = 0; i < n; ++i) m->re[i] = (sample(j, c + i, total) + 1e-9f) * m->win[i], m->im[i] = 0;
        fft(m->re, m->im, n, m->twr, m->twi);
        for (int k = 0; k <= n / 2; ++k) m->re[k] = m->re[k] * m->re[k] + m->im[k] * m->im[k];
        for (int b = 0; b < NM; ++b) {
            float v = 0;
            for (int k = 0; k < m->cnt[b]; ++k) v += m->fw[b][k] * m->re[m->lo[b] + k];
            out[s * NM + b] = v > 1e-30f ? flog(v) : -69.0f;
        }
    }
}

static void conv_layer(const Conv *c, const float *in, int T, int F, float *out) {
    /* in [c][T][F], zero beyond; out [o][T][F/2] */
    int Fo = F / 2;
    for (int o = 0; o < c->o; ++o) {
        float *op = out + (size_t)o * T * Fo;
        for (int i = 0; i < T * Fo; ++i) op[i] = c->b[o];
        for (int ch = 0; ch < c->c; ++ch) {
            const float *ip = in + (size_t)ch * T * F, *w = c->w + (o * c->c + ch) * 15;
            for (int kt = 0; kt < 5; ++kt)
                for (int t = 0; t < T; ++t) {
                    int ts = t + kt - 2;
                    if (ts < 0 || ts >= T) continue;
                    const float *row = ip + (size_t)ts * F;
                    float *orow = op + (size_t)t * Fo;
                    float w0 = w[kt * 3], w1 = w[kt * 3 + 1], w2 = w[kt * 3 + 2];
                    orow[0] += w1 * row[0] + w2 * row[1];
                    for (int f = 1; f < Fo; ++f) orow[f] += w0 * row[2 * f - 1] + w1 * row[2 * f] + w2 * row[2 * f + 1];
                }
        }
        for (int i = 0; i < T * Fo; ++i) op[i] = maxf(op[i], 0);
    }
}

static int phase_of(const Job *j, long t) {
    double x = (t * 10.0 - j->off_ms) / j->beat_ms;
    double fr = x - (double)(long)x;
    if (fr < 0) fr += 1;
    int p = (int)(fr / 0.02083 + 0.5);
    return p > 48 ? 48 : p;
}
static int place_of(const Job *j, long t) {
    double x = (t * 10.0 - j->off_ms) / j->beat_ms;
    long b = (long)x;
    if ((double)b > x) --b;
    return (int)(((b % 4) + 4) % 4);
}

/* W x for TILE frames at once: out[k][r] = W[r] . x[idx[k]], four rows at a time, so each
 * frame's x is read once for four rows and the rows stay in the cache across the frames */
#define TILE 64
static void proj(const float *w, int stride, int n_in, int rows, const float *x, int xs, const int *idx, int nk,
                 float *out, int os) {
    int r = 0;
    for (; r + 4 <= rows; r += 4) {
        const float *w0 = w + (size_t)r * stride, *w1 = w0 + stride, *w2 = w1 + stride, *w3 = w2 + stride;
        for (int k = 0; k < nk; ++k) {
            const float *v = x + (size_t)idx[k] * xs;
            float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
            for (int i = 0; i < n_in; ++i) {
                float a = v[i];
                s0 += w0[i] * a, s1 += w1[i] * a, s2 += w2[i] * a, s3 += w3[i] * a;
            }
            float *o = out + (size_t)k * os + r;
            o[0] = s0, o[1] = s1, o[2] = s2, o[3] = s3;
        }
    }
    for (; r < rows; ++r)
        for (int k = 0; k < nk; ++k) out[(size_t)k * os + r] = dot(w + (size_t)r * stride, x + (size_t)idx[k] * xs, n_in);
}

typedef struct {
    const AoModel *m;
    const Gru *g;
    const float *x; /* [T][xs] */
    int xs, T, dir, l;
    const uint8_t *bp, *bn;
    float *out; /* [T][512], this direction's half */
    float *gt;  /* [TILE][G], scratch */
} DirArgs;

static void *run_dir(void *p) {
    DirArgs *a = p;
    float h[H];
    int idx[TILE];
    memset(h, 0, sizeof h);
    int in = a->l ? 512 : 320;
    for (int s0 = 0; s0 < a->T; s0 += TILE) {
        int nk = a->T - s0 < TILE ? a->T - s0 : TILE;
        for (int k = 0; k < nk; ++k) idx[k] = a->dir ? a->T - 1 - (s0 + k) : s0 + k;
        proj(a->g->wih, a->g->in, in, G, a->x, a->xs, idx, nk, a->gt, G);
        for (int k = 0; k < nk; ++k) {
            float *gi = a->gt + (size_t)k * G;
            int t = idx[k];
            if (!a->l) {
                const float *tp = a->m->np_tbp[a->dir] + a->bp[t] * G, *tn = a->m->np_tbn[a->dir] + a->bn[t] * G;
                for (int r = 0; r < G; ++r) gi[r] += a->g->bih[r] + tp[r] + tn[r];
            } else
                for (int r = 0; r < G; ++r) gi[r] += a->g->bih[r];
            gru_step(a->g, gi, h);
            memcpy(a->out + (size_t)t * 512 + a->dir * H, h, sizeof h);
        }
    }
    return 0;
}

static int emit(Job *j, int tok) {
    if (j->nkeys >= j->cap) {
        long c = j->cap ? j->cap * 2 : 32768;
        uint8_t *k = realloc(j->keys, (size_t)c);
        if (!k) return 0;
        j->keys = k, j->cap = c;
    }
    j->keys[j->nkeys++] = (uint8_t)tok;
    return 1;
}

/* the chunk whose charted frames begin at j->next; total: frames in the song, once known */
static int run_chunk(Job *j, long total) {
    const AoModel *m = j->m;
    long s = j->next, e_core = s + CORE;
    if (total >= 0 && e_core > total) e_core = total;
    long a = s - CTX < 0 ? 0 : s - CTX, e = e_core + CTX;
    if (total >= 0 && e > total) e = total;
    long a2 = a - MARGIN < 0 ? 0 : a - MARGIN, e2 = e + MARGIN;
    if (total >= 0 && e2 > total) e2 = total;
    int Tc = (int)(e2 - a2), T = (int)(e - a), lead = (int)(a - a2);
    int ok = 0;
    float *b0 = malloc((size_t)Tc * 320 * sizeof(float)), *b1 = malloc((size_t)Tc * 320 * sizeof(float));
    float *x = malloc((size_t)T * 320 * sizeof(float)), *l0 = malloc((size_t)T * 512 * sizeof(float)), *l1 = malloc((size_t)T * 512 * sizeof(float));
    float *gt = malloc((size_t)2 * TILE * G * sizeof(float)), *nsx = malloc((size_t)TILE * 352 * sizeof(float));
    float *np1 = malloc((size_t)TILE * 128 * sizeof(float));
    uint8_t *bp = malloc((size_t)T), *bn = malloc((size_t)T);
    if (!b0 || !b1 || !x || !l0 || !l1 || !bp || !bn || !gt || !nsx || !np1) goto out;
    /* the spectrogram's three channels: [c][t][80] */
    for (int c = 0; c < 3; ++c)
        for (int t = 0; t < Tc; ++t) memcpy(b0 + ((size_t)c * Tc + t) * NM, j->feat + (size_t)(a2 + t - j->fbase) * 240 + c * NM, NM * sizeof(float));
    conv_layer(&m->conv[0], b0, Tc, 80, b1);
    conv_layer(&m->conv[1], b1, Tc, 40, b0);
    conv_layer(&m->conv[2], b0, Tc, 20, b1);
    conv_layer(&m->conv[3], b1, Tc, 10, b0); /* [64][Tc][5] */
    for (int t = 0; t < T; ++t)
        for (int c = 0; c < 64; ++c)
            for (int f = 0; f < 5; ++f) x[(size_t)t * 320 + c * 5 + f] = b0[((size_t)c * Tc + t + lead) * 5 + f];
    for (int t = 0; t < T; ++t) bp[t] = (uint8_t)phase_of(j, a + t), bn[t] = (uint8_t)place_of(j, a + t);
    /* where notes go: both directions at once, one on each core */
    for (int l = 0; l < 2; ++l) {
        DirArgs d[2];
        for (int dir = 0; dir < 2; ++dir)
            d[dir] = (DirArgs){ m, &m->np[l][dir], l ? l0 : x, l ? 512 : 320, T, dir, l, bp, bn, l ? l1 : l0, gt + (size_t)dir * TILE * G };
        pthread_t th;
        int two = !pthread_create(&th, 0, run_dir, &d[1]);
        run_dir(&d[0]);
        if (two) pthread_join(th, 0);
        else run_dir(&d[1]);
        if (j->cancel && *j->cancel) goto out;
    }
    /* which keys, step by step: what doesn't hang on the step before, a tile at a time */
    const Gru *g0 = &m->ns[0], *g1 = &m->ns[1];
    float gi[G], u[H];
    int idx[TILE];
    for (long t0 = s; t0 < e_core; t0 += TILE) {
        int nk = e_core - t0 < TILE ? (int)(e_core - t0) : TILE;
        for (int k = 0; k < nk; ++k) idx[k] = (int)(t0 - a) + k;
        proj(m->p1w, 512, 512, 128, l1, 512, idx, nk, np1, 128);
        for (int k = 0; k < nk; ++k) {
            float *v = np1 + (size_t)k * 128, *o = nsx + (size_t)k * 352;
            for (int r = 0; r < 128; ++r) v[r] = gelu(v[r] + m->p1b[r]);
            memcpy(o, x + (size_t)idx[k] * 320, 320 * sizeof(float));
            for (int r = 0; r < 32; ++r) o[320 + r] = gelu(dot(m->prew + r * 128, v, 128) + m->preb[r]);
        }
        int seq[TILE];
        for (int k = 0; k < nk; ++k) seq[k] = k;
        proj(g0->wih, 448, 352, G, nsx, 352, seq, nk, gt, G);
        for (int k = 0; k < nk; ++k) {
            int i = idx[k];
            const float *gk = gt + (size_t)k * G, *tp = m->ns_tbp + bp[i] * G, *tn = m->ns_tbn + bn[i] * G, *ta = m->ns_tact + j->tok * G;
            for (int r = 0; r < G; ++r) gi[r] = gk[r] + g0->bih[r] + tp[r] + tn[r] + ta[r];
            gru_step(g0, gi, j->h1);
            for (int r = 0; r < G; ++r) gi[r] = dot(g1->wih + (size_t)r * H, j->h1, H) + g1->bih[r];
            gru_step(g1, gi, j->h2);
            for (int r = 0; r < H; ++r) u[r] = gelu(dot(m->q1w + r * H, j->h2, H) + m->q1b[r]);
            int best = 0;
            float bv = -1e30f;
            for (int r = 0; r < 256; ++r) {
                float v = dot(m->q2w + r * H, u, H) + m->q2b[r];
                if (v > bv) bv = v, best = r;
            }
            j->tok = best;
            if (!emit(j, best)) goto out;
        }
        if (j->cancel && *j->cancel) goto out;
    }
    j->next = e_core;
    ok = 1;
out:
    free(b0), free(b1), free(x), free(l0), free(l1), free(bp), free(bn), free(gt), free(nsx), free(np1);
    return ok;
}

/* frames no chunk to come needs go; the buffer has room for the next */
static void drop_frames(Job *j) {
    long keep = j->next - CTX - MARGIN;
    if (keep <= j->fbase) return;
    int k = (int)(keep - j->fbase);
    if (k > j->fcount) k = j->fcount;
    memmove(j->feat, j->feat + (size_t)k * 240, (size_t)(j->fcount - k) * 240 * sizeof(float));
    j->fbase += k, j->fcount -= k;
}

/* the frames whose samples are all here (all of them, once the song's length is known), and
 * each chunk once the frames after it that it hears are made */
static void add_frames(Job *j, long total) {
    long nf = total >= 0 ? 1 + total / HOP : (j->got - 2048) / HOP;
    while (j->frames_made < nf && !j->failed) {
        if (j->fcount >= WIN + 8) { /* can't be: a chunk runs before */
            j->failed = 1;
            break;
        }
        make_frame(j, j->frames_made, total, j->feat + (size_t)j->fcount * 240);
        ++j->fcount, ++j->frames_made;
        if (total < 0 && j->frames_made >= j->next + CORE + CTX + MARGIN) {
            if (!run_chunk(j, -1)) j->failed = 1;
            else drop_frames(j);
        }
    }
}

static void ao_sink(const int16_t *pcm, unsigned n, void *ctx) {
    Job *j = ctx;
    while (n && !j->failed) { /* a piece at a time: the ring holds what the frames still need */
        unsigned k = n < 1024 ? n : 1024;
        for (unsigned i = 0; i < k; ++i) j->ring[(j->got + i) & (RING - 1)] = pcm[i] / 32768.0f;
        j->got += k, pcm += k, n -= k;
        add_frames(j, -1);
    }
    if (j->progress) *j->progress = 0.95f * j->heard;
}

/* the song's tempo, one steady one fitted to the beats, and where its bars begin */
static void tempo(const Analysis *a, float *beat_ms, float *off_ms) {
    double n = a->nbeats, sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < a->nbeats; ++i) sx += i, sy += a->beat[i], sxx += (double)i * i, sxy += i * (double)a->beat[i];
    double k = (n * sxy - sx * sy) / (n * sxx - sx * sx), c = (sy - k * sx) / n;
    int k0 = chart_bar_start(a);
    *beat_ms = (float)(k * 1000), *off_ms = (float)((c + k0 * k) * 1000);
}

static int write_map(const Job *j, const char *path, float bpm) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "osu file format v14\n\n[General]\nAudioFilename: \nMode: 3\n\n[Metadata]\nTitle:\nArtist:\nCreator:AutoOsu\n"
               "Version:AutoOsu %.1f\n\n[Difficulty]\nCircleSize:4\nOverallDifficulty:5\n\n[TimingPoints]\n%.0f,%.6f,4,2,1,40,1,0\n\n[HitObjects]\n",
            STARS, j->off_ms, 60000.0 / bpm);
    long open[4] = { -1, -1, -1, -1 }; /* a hold begun on each column: its frame */
    int n = 0;
    for (long t = 0; t < j->nkeys; ++t) {
        int tok = j->keys[t];
        for (int k = 0; k < 4 && tok; ++k) {
            int v = tok >> (2 * k) & 3, x = 64 + k * 128;
            if (v == 3 && open[k] >= 0) {
                fprintf(f, "%d,192,%ld,128,0,%ld:0:0:0:0:\n", x, open[k] * 10, t * 10);
                open[k] = -1, ++n;
            } else if (v == 2) {
                if (open[k] >= 0) fprintf(f, "%d,192,%ld,1,0,0:0:0:0:\n", x, open[k] * 10), ++n;
                open[k] = t;
            } else if (v) /* a tap, or an end with no start: a tap, as AutoOsu's own writer has it */
                fprintf(f, "%d,192,%ld,1,0,0:0:0:0:\n", x, t * 10), ++n;
        }
    }
    for (int k = 0; k < 4; ++k)
        if (open[k] >= 0) fprintf(f, "%d,192,%ld,1,0,0:0:0:0:\n", 64 + k * 128, open[k] * 10), ++n;
    if (fclose(f)) return 0;
    return n;
}

int ao_chart(AoModel *m, const char *song, const Analysis *a, const char *out_osu, volatile int *cancel, volatile float *progress) {
    if (!m || a->nbeats < 8) return -1;
    uint64_t t0 = now_us();
    Job *j = calloc(1, sizeof *j);
    if (!j) return -1;
    j->m = m, j->cancel = cancel;
    tempo(a, &j->beat_ms, &j->off_ms);
    int r = -1;
    j->ring = calloc(RING, sizeof(float));
    j->feat = malloc((size_t)(WIN + 8) * 240 * sizeof(float));
    int mel_ok = 1;
    for (int s = 0; s < 3; ++s) mel_ok &= mel_init(&j->mel[s], 1024 << s);
    if (j->ring && j->feat && mel_ok && j->beat_ms > 150 && j->beat_ms < 2000) {
        SongInfo info;
        j->progress = progress;
        int d = dec_pcm(song, SR, 1, &info, ao_sink, j, cancel, &j->heard);
        if (d == 0 && !j->failed) {
            long total = j->got, frames = 1 + total / HOP;
            add_frames(j, total);
            while (!j->failed && j->next < frames && !(cancel && *cancel)) {
                if (!run_chunk(j, frames)) j->failed = 1;
                else drop_frames(j);
            }
        }
        if (cancel && *cancel) r = 1;
        else if (d == 0 && !j->failed) {
            float bpm = 60000.0f / j->beat_ms;
            int n = write_map(j, out_osu, bpm);
            r = n > 0 ? 0 : -1;
            if (progress) *progress = 1;
            logf_("autoosu: %s: %d notes at %.2f BPM from %.1f s of song in %.1f s", song, n, bpm, j->nkeys / 100.0,
                  (now_us() - t0) / 1e6);
        } else
            logf_("autoosu: %s: %s", song, j->failed ? "out of memory" : "can't be decoded");
    }
    for (int s = 0; s < 3; ++s) mel_free(&j->mel[s]);
    free(j->ring), free(j->feat), free(j->keys), free(j);
    return r;
}

/* where the checkpoint is, if it's on the card */
const char *ao_model_file(void) {
    static const char *const names[] = { "osu_model_v2.pt", "autoosu.pt", 0 };
    for (int i = 0; names[i]; ++i)
        if (access(names[i], R_OK) == 0) return names[i];
    return 0;
}
