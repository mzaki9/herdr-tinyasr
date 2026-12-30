#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include "tinyasr.h"

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static float *read_f32_pcm(const char *path, size_t *out_n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    size_t n = (size_t)sz / sizeof(float);
    float *buf = malloc(n * sizeof(float));
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, sizeof(float), n, f) != n) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *out_n = n;
    return buf;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s <model.tzf> <vad.onnx> <lang> <audio.f32> [threads]\n", argv[0]);
        return 1;
    }
    const char *model_path = argv[1];
    const char *vad_path = argv[2];
    const char *lang = argv[3];
    const char *pcm_path = argv[4];
    uint32_t threads = argc >= 6 ? (uint32_t)atoi(argv[5]) : 4;

    char err[512] = {0};
    double t0 = now_sec();
    tinyasr_models *m = tinyasr_load_file(model_path, vad_path, err, sizeof err);
    if (!m) {
        fprintf(stderr, "load failed: %s\n", err);
        return 1;
    }
    tinyasr_set_threads(m, threads);
    double t1 = now_sec();

    size_t n = 0;
    float *pcm = read_f32_pcm(pcm_path, &n);
    if (!pcm) {
        fprintf(stderr, "failed to read pcm: %s\n", pcm_path);
        tinyasr_free(m);
        return 1;
    }
    double dur = (double)n / 16000.0;

    printf("version: %u | languages:", tinyasr_version());
    uint32_t lc = tinyasr_lang_count(m);
    for (uint32_t i = 0; i < lc; i++) printf(" %s", tinyasr_lang(m, i));
    printf("\nload: %.3f s | audio: %.2f s | threads: %u\n", t1 - t0, dur, threads);

    double t2 = now_sec();
    tinyasr_file *af = tinyasr_file_new(m, lang, 0, err, sizeof err);
    if (!af) {
        fprintf(stderr, "file_new failed: %s\n", err);
        free(pcm);
        tinyasr_free(m);
        return 1;
    }

    const size_t chunk = 16000;
    for (size_t off = 0; off < n; off += chunk) {
        size_t take = (off + chunk <= n) ? chunk : (n - off);
        tinyasr_file_push(af, pcm + off, take);
        const char *res;
        while ((res = tinyasr_file_next(af)) != NULL) {
            printf("CHUNK: %s\n", res);
        }
    }
    tinyasr_file_finish(af);
    const char *res;
    while ((res = tinyasr_file_next(af)) != NULL) {
        printf("FINAL: %s\n", res);
    }
    double t3 = now_sec();

    double elapsed = t3 - t2;
    printf("transcribe: %.3f s (%.1fx realtime)\n", elapsed, elapsed > 0 ? dur / elapsed : 0.0);

    tinyasr_file_free(af);
    free(pcm);
    tinyasr_free(m);
    return 0;
}
