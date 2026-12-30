#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "tinyasr.h"

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s <model.tzf> <vad.onnx> <lang> [threads] [beam]\n", argv[0]);
        return 1;
    }
    const char *model_path = argv[1];
    const char *vad_path = argv[2];
    const char *lang = argv[3];
    uint32_t threads = argc >= 5 ? (uint32_t)atoi(argv[4]) : 4;
    uint32_t beam = argc >= 6 ? (uint32_t)atoi(argv[5]) : 1;

    char err[512] = {0};
    tinyasr_models *m = tinyasr_load_file(model_path, vad_path, err, sizeof err);
    if (!m) {
        fprintf(stderr, "load failed: %s\n", err);
        return 1;
    }
    tinyasr_set_threads(m, threads);

    tinyasr_session *s = tinyasr_session_new(m, lang, NULL, beam, 0, err, sizeof err);
    if (!s) {
        fprintf(stderr, "session_new failed: %s\n", err);
        tinyasr_free(m);
        return 1;
    }

    float buf[640];
    while (!feof(stdin)) {
        size_t n = fread(buf, sizeof(float), 640, stdin);
        if (n == 0) break;
        const char *ev = tinyasr_session_push(s, buf, n);
        if (ev && ev[0] != '\0' && strcmp(ev, "[]") != 0) {
            printf("EV: %s\n", ev);
            fflush(stdout);
        }
    }

    const char *fin = tinyasr_session_finish(s);
    if (fin && fin[0] != '\0' && strcmp(fin, "[]") != 0) {
        printf("EV: %s\n", fin);
        fflush(stdout);
    }

    tinyasr_session_free(s);
    tinyasr_free(m);
    return 0;
}
