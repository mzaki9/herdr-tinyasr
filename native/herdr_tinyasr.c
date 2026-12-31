#define _GNU_SOURCE
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#endif
#include "tinyasr.h"

#define CLIP_CHUNK_SAMPLES 4096
#define STREAM_CHUNK_SAMPLES 640
#define MAX_PARTIAL_CODEPOINTS 120
#define PIPE_BUF_BYTES 262144

typedef struct {
    float prev_x;
    float prev_y;
    float gain;
} dsp_state;

static void dsp_init(dsp_state *st) {
    st->prev_x = 0.0f;
    st->prev_y = 0.0f;
    st->gain = 1.0f;
}

static void dsp_process(dsp_state *st, float *buf, size_t n) {
    if (n == 0) return;
    const float alpha = 0.969546f;
    double sum_sq = 0.0;
    float peak = 0.0f;
    float px = st->prev_x;
    float py = st->prev_y;

    for (size_t i = 0; i < n; i++) {
        float x = buf[i];
        float y = alpha * (py + x - px);
        px = x;
        py = y;
        buf[i] = y;
        sum_sq += (double)y * (double)y;
        float ay = fabsf(y);
        if (ay > peak) peak = ay;
    }
    st->prev_x = px;
    st->prev_y = py;

    float rms = sqrtf((float)(sum_sq / (double)n));
    float target_gain = st->gain;
    if (rms > 0.008f) {
        target_gain = 0.12f / rms;
        if (target_gain < 0.5f) target_gain = 0.5f;
        if (target_gain > 4.0f) target_gain = 4.0f;
    }
    if (peak > 0.0f && peak * target_gain > 0.92f) {
        float limited = 0.92f / peak;
        if (limited < target_gain) target_gain = limited;
    }

    float start_gain = st->gain;
    float rate = (target_gain < start_gain) ? 0.45f : 0.12f;
    float end_gain = start_gain + (target_gain - start_gain) * rate;
    float step = (end_gain - start_gain) / (float)n;
    float g = start_gain;

    for (size_t i = 0; i < n; i++) {
        g += step;
        float v = buf[i] * g;
        if (v > 0.92f) {
            v = 0.92f + 0.06f * tanhf((v - 0.92f) / 0.06f);
        } else if (v < -0.92f) {
            v = -0.92f + 0.06f * tanhf((v + 0.92f) / 0.06f);
        }
        buf[i] = v;
    }
    st->gain = end_gain;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} strbuf;

static int sb_reserve(strbuf *sb, size_t extra) {
    if (extra > SIZE_MAX - sb->len - 1) return 0;
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap) return 1;
    size_t ncap = sb->cap ? sb->cap : 128;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2) {
            ncap = need;
            break;
        }
        ncap *= 2;
    }
    char *p = realloc(sb->data, ncap);
    if (!p) return 0;
    sb->data = p;
    sb->cap = ncap;
    return 1;
}

static void sb_free(strbuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_reset(strbuf *sb) {
    sb->len = 0;
    if (sb->data) sb->data[0] = '\0';
}

static int sb_push_mem(strbuf *sb, const char *s, size_t n) {
    if (n == 0) return 1;
    if (!sb_reserve(sb, n)) return 0;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 1;
}

static int sb_push_char(strbuf *sb, char c) {
    return sb_push_mem(sb, &c, 1);
}

static int sb_push_utf8(strbuf *sb, uint32_t cp) {
    char out[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    } else {
        return 1;
    }
    return sb_push_mem(sb, out, n);
}

static void sb_trim_spaces(strbuf *sb) {
    while (sb->len > 0 && sb->data[sb->len - 1] == ' ') {
        sb->len--;
    }
    if (sb->data) sb->data[sb->len] = '\0';
}

static void json_skip_ws(const char **p) {
    while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r') (*p)++;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int json_parse_hex4(const char **p, uint32_t *out) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val((*p)[i]);
        if (h < 0) return 0;
        v = (v << 4) | (uint32_t)h;
    }
    *p += 4;
    *out = v;
    return 1;
}

static int json_parse_string(const char **p, strbuf *out, int normalize_ws) {
    if (**p != '"') return 0;
    (*p)++;
    while (**p && **p != '"') {
        unsigned char c = (unsigned char)**p;
        if (c == '\\') {
            (*p)++;
            char esc = **p;
            if (!esc) return 0;
            (*p)++;
            switch (esc) {
                case '"': if (out && !sb_push_char(out, '"')) return 0; break;
                case '\\': if (out && !sb_push_char(out, '\\')) return 0; break;
                case '/': if (out && !sb_push_char(out, '/')) return 0; break;
                case 'b': if (out && !sb_push_char(out, '\b')) return 0; break;
                case 'f': if (out && !sb_push_char(out, '\f')) return 0; break;
                case 'n':
                case 'r':
                case 't':
                    if (out) {
                        char ch = normalize_ws ? ' ' : (esc == 'n' ? '\n' : (esc == 'r' ? '\r' : '\t'));
                        if (!sb_push_char(out, ch)) return 0;
                    }
                    break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!json_parse_hex4(p, &cp)) return 0;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if ((*p)[0] == '\\' && (*p)[1] == 'u') {
                            const char *save = *p;
                            *p += 2;
                            uint32_t low = 0;
                            if (json_parse_hex4(p, &low) && low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            } else {
                                *p = save;
                            }
                        }
                    }
                    if (out) {
                        if (normalize_ws && (cp == '\n' || cp == '\r' || cp == '\t')) cp = ' ';
                        if (!sb_push_utf8(out, cp)) return 0;
                    }
                    break;
                }
                default:
                    if (out && !sb_push_char(out, esc)) return 0;
                    break;
            }
        } else {
            (*p)++;
            if (out) {
                char ch = (normalize_ws && (c == '\n' || c == '\r' || c == '\t')) ? ' ' : (char)c;
                if (!sb_push_char(out, ch)) return 0;
            }
        }
    }
    if (**p != '"') return 0;
    (*p)++;
    return 1;
}

static int json_skip_value(const char **p) {
    json_skip_ws(p);
    char c = **p;
    if (c == '"') return json_parse_string(p, NULL, 0);
    if (c == '[') {
        (*p)++;
        json_skip_ws(p);
        if (**p == ']') { (*p)++; return 1; }
        for (;;) {
            if (!json_skip_value(p)) return 0;
            json_skip_ws(p);
            if (**p == ',') { (*p)++; continue; }
            if (**p == ']') { (*p)++; return 1; }
            return 0;
        }
    }
    if (c == '{') {
        (*p)++;
        json_skip_ws(p);
        if (**p == '}') { (*p)++; return 1; }
        for (;;) {
            json_skip_ws(p);
            if (!json_parse_string(p, NULL, 0)) return 0;
            json_skip_ws(p);
            if (**p != ':') return 0;
            (*p)++;
            if (!json_skip_value(p)) return 0;
            json_skip_ws(p);
            if (**p == ',') { (*p)++; continue; }
            if (**p == '}') { (*p)++; return 1; }
            return 0;
        }
    }
    if (strncmp(*p, "true", 4) == 0) { *p += 4; return 1; }
    if (strncmp(*p, "false", 5) == 0) { *p += 5; return 1; }
    if (strncmp(*p, "null", 4) == 0) { *p += 4; return 1; }
    const char *start = *p;
    while (**p && (**p == '-' || **p == '+' || **p == '.' || **p == 'e' || **p == 'E' || isdigit((unsigned char)**p))) {
        (*p)++;
    }
    return *p > start;
}

static int json_parse_bool(const char **p, int *out) {
    json_skip_ws(p);
    if (strncmp(*p, "true", 4) == 0) { *p += 4; *out = 1; return 1; }
    if (strncmp(*p, "false", 5) == 0) { *p += 5; *out = 0; return 1; }
    return json_skip_value(p);
}

static int parse_word_object(const char **p, strbuf *out, int *has_words, strbuf *tmp_key, strbuf *tmp_text) {
    json_skip_ws(p);
    if (**p != '{') return json_skip_value(p);
    (*p)++;
    sb_reset(tmp_text);
    int join = 0;

    json_skip_ws(p);
    if (**p == '}') { (*p)++; return 1; }
    for (;;) {
        json_skip_ws(p);
        sb_reset(tmp_key);
        if (!json_parse_string(p, tmp_key, 0)) return 0;
        json_skip_ws(p);
        if (**p != ':') return 0;
        (*p)++;
        json_skip_ws(p);
        if (tmp_key->len == 4 && strcmp(tmp_key->data, "text") == 0 && **p == '"') {
            sb_reset(tmp_text);
            if (!json_parse_string(p, tmp_text, 1)) return 0;
        } else if (tmp_key->len == 4 && strcmp(tmp_key->data, "join") == 0) {
            if (!json_parse_bool(p, &join)) return 0;
        } else {
            if (!json_skip_value(p)) return 0;
        }
        json_skip_ws(p);
        if (**p == ',') { (*p)++; continue; }
        if (**p == '}') { (*p)++; break; }
        return 0;
    }

    if (tmp_text->len > 0) {
        if (*has_words && !join) {
            if (!sb_push_char(out, ' ')) return 0;
        }
        if (!sb_push_mem(out, tmp_text->data, tmp_text->len)) return 0;
        *has_words = 1;
    }
    return 1;
}

static int parse_word_array(const char **p, strbuf *out, int *has_words) {
    json_skip_ws(p);
    if (**p != '[') return json_skip_value(p);
    (*p)++;
    json_skip_ws(p);
    if (**p == ']') { (*p)++; return 1; }

    strbuf tmp_key = {0};
    strbuf tmp_text = {0};
    int ok = 1;
    for (;;) {
        if (!parse_word_object(p, out, has_words, &tmp_key, &tmp_text)) { ok = 0; break; }
        json_skip_ws(p);
        if (**p == ',') { (*p)++; continue; }
        if (**p == ']') { (*p)++; break; }
        ok = 0;
        break;
    }
    sb_free(&tmp_key);
    sb_free(&tmp_text);
    return ok;
}

static const char *utf8_tail_slice(const char *s, size_t len, size_t max_cp, int *truncated) {
    size_t cp = 0;
    size_t i = len;
    while (i > 0) {
        i--;
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) != 0x80) {
            cp++;
            if (cp == max_cp) {
                *truncated = (i > 0);
                return s + i;
            }
        }
    }
    *truncated = 0;
    return s;
}

static int atomic_replace(const char *tmp_path, const char *dst_path) {
#ifdef _WIN32
    return MoveFileExA(tmp_path, dst_path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(tmp_path, dst_path) == 0;
#endif
}

static void write_partial_if_changed(const char *partial_file, const strbuf *text, strbuf *last_partial, int *has_partial) {
    if (!partial_file || partial_file[0] == '\0' || text->len == 0) return;

    int truncated = 0;
    const char *tail = utf8_tail_slice(text->data, text->len, MAX_PARTIAL_CODEPOINTS, &truncated);
    size_t tail_len = (size_t)((text->data + text->len) - tail);

    const char *ellipsis = "\xE2\x80\xA6";
    size_t el_len = truncated ? 3 : 0;

    if (*has_partial && last_partial->len == el_len + tail_len) {
        int same = 1;
        if (el_len && memcmp(last_partial->data, ellipsis, el_len) != 0) same = 0;
        if (same && memcmp(last_partial->data + el_len, tail, tail_len) != 0) same = 0;
        if (same) return;
    }

    size_t p_len = strlen(partial_file);
    char *tmp_path = malloc(p_len + 5);
    if (!tmp_path) return;
    memcpy(tmp_path, partial_file, p_len);
    memcpy(tmp_path + p_len, ".tmp", 5);

    FILE *f = fopen(tmp_path, "wb");
    if (!f) {
        free(tmp_path);
        return;
    }
    int ok = 1;
    if (el_len && fwrite(ellipsis, 1, el_len, f) != el_len) ok = 0;
    if (ok && tail_len && fwrite(tail, 1, tail_len, f) != tail_len) ok = 0;
    if (fclose(f) != 0) ok = 0;

    if (ok && atomic_replace(tmp_path, partial_file)) {
        sb_reset(last_partial);
        if (el_len) sb_push_mem(last_partial, ellipsis, el_len);
        sb_push_mem(last_partial, tail, tail_len);
        *has_partial = 1;
    } else {
        remove(tmp_path);
    }
    free(tmp_path);
}

static void handle_stream_events(const char *json, const char *partial_file, strbuf *last_partial, int *has_partial) {
    if (!json || json[0] == '\0') return;
    const char *p = json;
    json_skip_ws(&p);
    if (*p != '[') return;
    p++;
    json_skip_ws(&p);
    if (*p == ']') return;

    strbuf key = {0};
    strbuf type_val = {0};
    strbuf commit_buf = {0};
    strbuf partial_buf = {0};

    for (;;) {
        json_skip_ws(&p);
        if (*p != '{') {
            if (!json_skip_value(&p)) break;
        } else {
            p++;
            sb_reset(&type_val);
            sb_reset(&commit_buf);
            sb_reset(&partial_buf);
            int commit_has = 0;
            int partial_has = 0;

            json_skip_ws(&p);
            if (*p == '}') {
                p++;
            } else {
                for (;;) {
                    json_skip_ws(&p);
                    sb_reset(&key);
                    if (!json_parse_string(&p, &key, 0)) goto done;
                    json_skip_ws(&p);
                    if (*p != ':') goto done;
                    p++;
                    json_skip_ws(&p);
                    if (key.len == 4 && strcmp(key.data, "type") == 0 && *p == '"') {
                        sb_reset(&type_val);
                        if (!json_parse_string(&p, &type_val, 0)) goto done;
                    } else if (key.len == 5 && strcmp(key.data, "words") == 0 && *p == '[') {
                        if (!parse_word_array(&p, &commit_buf, &commit_has)) goto done;
                    } else if ((key.len == 4 && strcmp(key.data, "open") == 0) ||
                               (key.len == 4 && strcmp(key.data, "tail") == 0)) {
                        if (!parse_word_array(&p, &partial_buf, &partial_has)) goto done;
                    } else {
                        if (!json_skip_value(&p)) goto done;
                    }
                    json_skip_ws(&p);
                    if (*p == ',') { p++; continue; }
                    if (*p == '}') { p++; break; }
                    goto done;
                }
            }

            if (type_val.len == 6 && strcmp(type_val.data, "commit") == 0) {
                sb_trim_spaces(&commit_buf);
                if (commit_buf.len > 0) {
                    if (partial_file && partial_file[0] != '\0' && *has_partial) {
                        remove(partial_file);
                    }
                    sb_reset(last_partial);
                    *has_partial = 0;
                    printf("COMMIT\t%s\n", commit_buf.data);
                    fflush(stdout);
                }
            } else if (type_val.len == 7 && strcmp(type_val.data, "partial") == 0) {
                sb_trim_spaces(&partial_buf);
                if (partial_buf.len > 0) {
                    write_partial_if_changed(partial_file, &partial_buf, last_partial, has_partial);
                }
            }
        }

        json_skip_ws(&p);
        if (*p == ',') { p++; continue; }
        break;
    }

done:
    sb_free(&key);
    sb_free(&type_val);
    sb_free(&commit_buf);
    sb_free(&partial_buf);
}

static void prepare_stdin_pipe(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#elif defined(F_SETPIPE_SZ)
    (void)fcntl(STDIN_FILENO, F_SETPIPE_SZ, PIPE_BUF_BYTES);
#endif
}

static uint32_t detect_threads(int req) {
    if (req > 0) return (uint32_t)req;
    const char *env = getenv("TINYASR_THREADS");
    if (env && env[0] != '\0') {
        int t = atoi(env);
        if (t > 0) return (uint32_t)t;
    }
    int cpus = 1;
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    cpus = (int)si.dwNumberOfProcessors;
#elif defined(__APPLE__)
    int p = 0;
    size_t sz = sizeof(p);
    if (sysctlbyname("hw.perflevel0.physicalcpu", &p, &sz, NULL, 0) == 0 && p > 0) {
        cpus = p;
    } else if (sysctlbyname("hw.physicalcpu", &p, &sz, NULL, 0) == 0 && p > 0) {
        cpus = p;
    } else {
        long n = sysconf(_SC_NPROCESSORS_ONLN);
        if (n > 0) cpus = (int)n;
    }
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n > 0) cpus = (int)n;
#endif
    if (cpus < 1) cpus = 1;
    if (cpus > 4) cpus = 4;
    return (uint32_t)cpus;
}

static int run_clip(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s clip <model.tzf> <vad.onnx> <lang> [threads] [beam] [input.f32|-]\n", argv[0]);
        return 1;
    }
    const char *model_path = argv[2];
    const char *vad_path = argv[3];
    const char *lang = argv[4];
    uint32_t threads = detect_threads(argc >= 6 ? atoi(argv[5]) : 0);
    uint32_t beam = argc >= 7 ? (uint32_t)(atoi(argv[6]) > 0 ? atoi(argv[6]) : 0) : 0;
    const char *input_path = argc >= 8 ? argv[7] : "-";

    FILE *in = stdin;
    int close_in = 0;
    if (strcmp(input_path, "-") != 0) {
        in = fopen(input_path, "rb");
        if (!in) {
            fprintf(stderr, "failed to open input: %s\n", input_path);
            return 1;
        }
        close_in = 1;
    } else {
        prepare_stdin_pipe();
    }

    char err[512] = {0};
    tinyasr_models *m = tinyasr_load_file(model_path, vad_path, err, sizeof err);
    if (!m) {
        fprintf(stderr, "load failed: %s\n", err);
        if (close_in) fclose(in);
        return 1;
    }
    tinyasr_set_threads(m, threads);

    tinyasr_file *af = tinyasr_file_new(m, lang, beam, err, sizeof err);
    if (!af) {
        fprintf(stderr, "file_new failed: %s\n", err);
        tinyasr_free(m);
        if (close_in) fclose(in);
        return 1;
    }

    float buf[CLIP_CHUNK_SAMPLES];
    dsp_state dsp;
    dsp_init(&dsp);
    strbuf out = {0};
    int has_words = 0;

    for (;;) {
        size_t n = fread(buf, sizeof(float), CLIP_CHUNK_SAMPLES, in);
        if (n == 0) break;
        dsp_process(&dsp, buf, n);
        tinyasr_file_push(af, buf, n);
        const char *res;
        while ((res = tinyasr_file_next(af)) != NULL) {
            const char *p = res;
            parse_word_array(&p, &out, &has_words);
        }
    }

    tinyasr_file_finish(af);
    const char *res;
    while ((res = tinyasr_file_next(af)) != NULL) {
        const char *p = res;
        parse_word_array(&p, &out, &has_words);
    }

    sb_trim_spaces(&out);
    if (out.len > 0) {
        printf("%s\n", out.data);
        fflush(stdout);
    }

    sb_free(&out);
    tinyasr_file_free(af);
    tinyasr_free(m);
    if (close_in) fclose(in);
    return 0;
}

static int run_stream(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s stream <model.tzf> <vad.onnx> <lang> [threads] [beam] [partial_file]\n", argv[0]);
        return 1;
    }
    const char *model_path = argv[2];
    const char *vad_path = argv[3];
    const char *lang = argv[4];
    uint32_t threads = detect_threads(argc >= 6 ? atoi(argv[5]) : 0);
    uint32_t beam = argc >= 7 ? (uint32_t)(atoi(argv[6]) > 0 ? atoi(argv[6]) : 1) : 1;
    const char *partial_file = argc >= 8 ? argv[7] : NULL;

    prepare_stdin_pipe();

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

    float buf[STREAM_CHUNK_SAMPLES];
    dsp_state dsp;
    dsp_init(&dsp);
    strbuf last_partial = {0};
    int has_partial = 0;

    for (;;) {
        size_t n = fread(buf, sizeof(float), STREAM_CHUNK_SAMPLES, stdin);
        if (n == 0) break;
        dsp_process(&dsp, buf, n);
        const char *ev = tinyasr_session_push(s, buf, n);
        if (ev && ev[0] != '\0' && strcmp(ev, "[]") != 0) {
            handle_stream_events(ev, partial_file, &last_partial, &has_partial);
        }
    }

    const char *fin = tinyasr_session_finish(s);
    if (fin && fin[0] != '\0' && strcmp(fin, "[]") != 0) {
        handle_stream_events(fin, partial_file, &last_partial, &has_partial);
    }

    if (partial_file && partial_file[0] != '\0') {
        remove(partial_file);
    }

    sb_free(&last_partial);
    tinyasr_session_free(s);
    tinyasr_free(m);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <clip|stream> <model.tzf> <vad.onnx> <lang> [threads] [beam] [input|partial_file]\n", argv[0]);
        return 1;
    }
    if (strcmp(argv[1], "clip") == 0) return run_clip(argc, argv);
    if (strcmp(argv[1], "stream") == 0) return run_stream(argc, argv);
    fprintf(stderr, "unknown command: %s\n", argv[1]);
    return 1;
}
