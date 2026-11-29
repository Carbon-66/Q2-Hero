/* osu!mania maps beside a song, to play instead of Q2 Hero's own charts: hand-made ones, or ones
 * made by Mapperatorinator (github.com/OliBomby/Mapperatorinator, an AI that writes osu! maps from
 * a song; it runs on a PC with a graphics card or in Colab, not on a Q2).
 *
 * A map belongs to a song if it sits in the song's folder and its AudioFilename is the song's file,
 * or its own file name begins with the song's (song.osu, song [Hard].osu), or the folder holds no
 * other song. Only osu!mania maps (Mode: 3) are read: their times, columns and hold ends. chart.c
 * turns them into three lanes. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "hero.h"

static const char *const exts[] = { "mp3", "flac", "m4a", "aac", "ogg", "oga", "opus", "wav", "aif", "aiff", "ape", "wv",
                                    "wma", "alac", "mka", "mp2", "dsf", "dff", "m4b", "webm", 0 };
static int audio_name(const char *n) {
    const char *dot = strrchr(n, '.');
    if (!dot) return 0;
    for (int i = 0; exts[i]; ++i)
        if (!strcasecmp(dot + 1, exts[i])) return 1;
    return 0;
}

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') ++i;
    if (i) memmove(s, s + i, n - i + 1);
}

/* an integer, as osu! writes them (a fraction, where one is written, dropped) */
static long num(const char **p) {
    const char *s = *p;
    while (*s == ' ') ++s;
    int neg = *s == '-';
    if (neg || *s == '+') ++s;
    long v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (*s == '.')
        while (*++s >= '0' && *s <= '9') {}
    *p = s;
    return neg ? -v : v;
}

static int by_t(const void *a, const void *b) {
    const OsuNote *x = a, *y = b;
    return x->t < y->t ? -1 : x->t > y->t ? 1 : x->col - y->col;
}

/* one map, or 0 if it isn't osu!mania, can't be read, or isn't this song's */
static int read_map(const char *path, const char *dir, const char *song_file, int only_song, OsuMap *m) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    memset(m, 0, sizeof *m);
    char line[1024], sec[32] = "";
    int mode = 0, cap = 0, audio_ok = 0, audio_named = 0;
    m->keys = 4;
    while (fgets(line, sizeof line, f)) {
        trim(line);
        if (line[0] == '[') {
            snprintf(sec, sizeof sec, "%s", line);
            continue;
        }
        char *colon = strchr(line, ':');
        if (strcmp(sec, "[HitObjects]") && colon) {
            *colon = 0;
            char *v = colon + 1;
            trim(line), trim(v);
            if (!strcmp(line, "Mode")) mode = atoi(v);
            else if (!strcmp(line, "AudioFilename")) {
                audio_ok = !strcasecmp(v, song_file);
                char p[1100]; /* names another file that is there: that one's map */
                snprintf(p, sizeof p, "%s/%s", dir, v);
                FILE *g = audio_ok || !v[0] ? 0 : fopen(p, "rb");
                if (g) fclose(g), audio_named = 1;
            }
            else if (!strcmp(line, "CircleSize")) {
                const char *q = v;
                m->keys = (int)num(&q);
            } else if (!strcmp(line, "Version")) snprintf(m->version, sizeof m->version, "%s", v);
            else if (!strcmp(line, "Creator")) snprintf(m->creator, sizeof m->creator, "%s", v);
            continue;
        }
        if (strcmp(sec, "[HitObjects]") || !line[0]) continue;
        /* x,y,time,type,hitSound,endTime:... (a hold: type & 128) */
        const char *q = line;
        long x = num(&q);
        if (*q++ != ',') continue;
        num(&q);
        if (*q++ != ',') continue;
        long t = num(&q);
        if (*q++ != ',') continue;
        long type = num(&q), end = 0;
        if (*q == ',') {
            ++q;
            num(&q);
            if (*q == ',' && (type & 128)) ++q, end = num(&q);
        }
        if (m->n >= cap) {
            cap = cap ? cap * 2 : 1024;
            OsuNote *p = realloc(m->note, (size_t)cap * sizeof *p);
            if (!p) break;
            m->note = p;
        }
        int keys = m->keys < 1 ? 1 : m->keys > 18 ? 18 : m->keys;
        OsuNote *o = &m->note[m->n++];
        o->t = t / 1000.0f, o->col = (int8_t)clampi((int)(x * keys / 512), 0, keys - 1);
        o->end = (type & 128) && end > t ? end / 1000.0f : 0;
    }
    fclose(f);
    if (!audio_ok && !audio_named) audio_ok = only_song; /* its audio isn't here: the song beside it, or named after */
    if (mode != 3 || !audio_ok || m->n < 16) {
        free(m->note);
        memset(m, 0, sizeof *m);
        return 0;
    }
    qsort(m->note, (size_t)m->n, sizeof *m->note, by_t);
    float span = m->note[m->n - 1].t - m->note[0].t;
    int rows = 0;
    for (int i = 0; i < m->n; ++i) rows += i == 0 || m->note[i].t - m->note[i - 1].t > 0.002f;
    m->rows_per_s = span > 1 ? rows / span : 0;
    return 1;
}

int osu_load(const char *song_path, OsuMaps *out) {
    memset(out, 0, sizeof *out);
    char dir[800];
    snprintf(dir, sizeof dir, "%s", song_path);
    char *slash = strrchr(dir, '/');
    const char *file = slash ? slash + 1 : song_path;
    if (slash) *slash = 0;
    else snprintf(dir, sizeof dir, ".");
    char stem[256];
    snprintf(stem, sizeof stem, "%s", file);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    int songs = 0;
    struct dirent *e;
    while ((e = readdir(d))) songs += e->d_name[0] != '.' && audio_name(e->d_name);
    closedir(d);
    if (!(d = opendir(dir))) return 0;
    while ((e = readdir(d)) && out->n < OSU_MAX) {
        const char *n = e->d_name;
        size_t len = strlen(n);
        if (n[0] == '.' || len < 5 || strcasecmp(n + len - 4, ".osu")) continue;
        char p[1100];
        snprintf(p, sizeof p, "%s/%s", dir, n);
        int named = !strncasecmp(n, stem, strlen(stem));
        if (read_map(p, dir, file, named || songs == 1, &out->map[out->n])) ++out->n;
    }
    closedir(d);
    for (int i = 1; i < out->n; ++i) /* least busy first */
        for (int j = i; j > 0 && out->map[j].rows_per_s < out->map[j - 1].rows_per_s; --j) {
            OsuMap t = out->map[j];
            out->map[j] = out->map[j - 1], out->map[j - 1] = t;
        }
    if (out->n) logf_("osu: %d osu!mania map(s) for %s, the first \"%s\" by %s", out->n, file, out->map[0].version, out->map[0].creator);
    return out->n;
}

int osu_load_one(const char *path, OsuMaps *out) {
    memset(out, 0, sizeof *out);
    if (read_map(path, ".", "", 1, &out->map[0])) out->n = 1;
    return out->n;
}

void osu_free(OsuMaps *m) {
    for (int i = 0; i < m->n; ++i) free(m->map[i].note);
    memset(m, 0, sizeof *m);
}
