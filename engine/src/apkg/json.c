/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 * Strict canonical framing; no legacy token parser is used on signed input. */
#include "internal.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static int utf8(const unsigned char *p, size_t n, size_t *used) {
    uint32_t v;
    size_t k, i;
    if (p[0] < 0x80) {
        *used = 1;
        return p[0] >= 32;
    }
    if (p[0] >= 0xc2 && p[0] <= 0xdf) {
        k = 2;
        v = p[0] & 31;
    } else if (p[0] >= 0xe0 && p[0] <= 0xef) {
        k = 3;
        v = p[0] & 15;
    } else if (p[0] >= 0xf0 && p[0] <= 0xf4) {
        k = 4;
        v = p[0] & 7;
    } else
        return 0;
    if (n < k)
        return 0;
    for (i = 1; i < k; i++) {
        if ((p[i] & 0xc0) != 0x80)
            return 0;
        v = (v << 6) | (p[i] & 63);
    }
    if ((k == 3 && v < 0x800) || (k == 4 && v < 0x10000) || v > 0x10ffff ||
        (v >= 0xd800 && v <= 0xdfff))
        return 0;
    *used = k;
    return 1;
}
int ak_text_path_valid(const char *text, size_t n) {
    size_t i = 0, used;
    while (i < n) {
        if ((unsigned char)text[i] >= 32 && (unsigned char)text[i] < 0x80) {
            i++;
            continue;
        }
        if (!utf8((const unsigned char *)text + i, n - i, &used))
            return 0;
        i += used;
    }
    return 1;
}
static int string_end(const char *s, size_t n, size_t *at) {
    size_t p = *at + 1, k;
    while (p < n) {
        /* Eight at a time while none is a control character, a quote, a
         * backslash or part of a longer sequence. A borrow between the
         * bytes can only send plain ones to the loop below. */
        while (n - p >= 8) {
            const uint64_t ones = 0x0101010101010101u, high = ones * 0x80;
            uint64_t x, quote, slash;
            memcpy(&x, s + p, 8);
            quote = x ^ ones * '"';
            slash = x ^ ones * '\\';
            if ((x | (x - ones * 32) | (quote - ones) | (slash - ones)) & high)
                break;
            p += 8;
        }
        unsigned char c = (unsigned char)s[p++];
        /* Nearly all of a catalogue: plain characters, with nothing to check. */
        if (c >= 32 && c < 0x80 && c != '"' && c != '\\')
            continue;
        if (c == '"') {
            *at = p;
            return 1;
        }
        if (c == '\\') {
            if (p >= n)
                return 0;
            c = (unsigned char)s[p++];
            if (c && strchr("\"\\bfnrt", c))
                continue;
            if (c != 'u' || p + 4 > n || s[p] != '0' || s[p + 1] != '0')
                return 0;
            {
                char h[3] = {s[p + 2], s[p + 3], 0};
                unsigned char v;
                if (ak_hex(h, &v, 1) || v >= 32 || v == 8 || v == 9 ||
                    v == 10 || v == 12 || v == 13)
                    return 0;
            }
            p += 4;
        } else {
            p--;
            if (!utf8((const unsigned char *)s + p, n - p, &k))
                return 0;
            p += k;
        }
    }
    return 0;
}
static int decode(const char *s, size_t a, size_t b, char *out, size_t cap,
                  size_t *length) {
    size_t p = a + 1, n = 0;
    if (b - a >= 2 && !memchr(s + p, '\\', b - a - 2)) {
        n = b - a - 2;
        if (out) {
            if (n >= cap)
                return -1;
            memcpy(out, s + p, n);
            out[n] = 0;
        }
        if (length)
            *length = n;
        return 0;
    }
    while (p + 1 < b) {
        unsigned char c = (unsigned char)s[p++];
        if (c == '\\') {
            c = (unsigned char)s[p++];
            switch (c) {
            case 'b':
                c = 8;
                break;
            case 'f':
                c = 12;
                break;
            case 'n':
                c = 10;
                break;
            case 'r':
                c = 13;
                break;
            case 't':
                c = 9;
                break;
            case 'u': {
                char h[3] = {s[p + 2], s[p + 3], 0};
                if (ak_hex(h, &c, 1))
                    return -1;
                p += 4;
                break;
            }
            default:
                break;
            }
        }
        if (out) {
            if (n + 1 >= cap)
                return -1;
            out[n] = (char)c;
        }
        n++;
    }
    if (out)
        out[n] = 0;
    if (length)
        *length = n;
    return 0;
}
/* A place for one more token, or -1. */
static int token_add(ak_json *j, size_t start) {
    size_t id = j->count++;
    if (id >= j->capacity) {
        /* No object holds more tokens than half its bytes plus one. */
        size_t most = j->size / 2 + 1, cap = j->capacity * 4;
        ak_token *grown;
        if (most > AK_TOKENS)
            most = AK_TOKENS;
        if (most > j->limit) {
            most = j->limit;
            if (id >= most)
                j->over = 1;
        }
        if (cap > most)
            cap = most;
        if (id >= cap)
            return -1;
        grown = calloc(cap, sizeof *grown);
        if (!grown) {
            j->nomem = 1;
            return -1;
        }
        memcpy(grown, j->tokens, j->capacity * sizeof *grown);
        free(j->tokens);
        j->tokens = grown;
        j->capacity = cap;
    }
    j->tokens[id].start = start;
    j->tokens[id].type = j->text[start];
    return (int)id;
}
/* A key as it compares: its bytes in the text, or decoded into `room` when
 * it holds an escape. -1 for one that is too long or names a NUL. */
static int key_at(const ak_json *j, size_t a, size_t b, char room[256],
                  const char **key, size_t *n) {
    *key = j->text + a + 1;
    *n = b - a - 2;
    if (!memchr(*key, '\\', *n))
        return *n < 256 ? 0 : -1;
    if (decode(j->text, a, b, room, 256, n) || memchr(room, 0, *n))
        return -1;
    *key = room;
    return 0;
}
static int parse(ak_json *j, size_t *p, unsigned depth) {
    int id;
    if (depth > 32 || *p >= j->size) {
        j->count++;
        return -1;
    }
    if ((id = token_add(j, *p)) < 0)
        return -1;
    if (j->text[*p] == '"') {
        if (!string_end(j->text, j->size, p))
            return -1;
    } else if (j->text[*p] == '{' || j->text[*p] == '[') {
        char end = j->text[(*p)++] == '{' ? '}' : ']';
        if (*p < j->size && j->text[*p] == end)
            (*p)++;
        else {
            char rooms[2][256];
            const char *key, *last = NULL;
            size_t n, nlast = 0;
            int turn = 0;
            for (;;) {
                if (end == '}') {
                    size_t a = *p, b = *p;
                    int k;
                    if (a >= j->size || j->text[a] != '"' ||
                        !string_end(j->text, j->size, &b) || b - a > 1048576)
                        return -1;
                    if (key_at(j, a, b, rooms[turn], &key, &n))
                        return -1;
                    /* Keys ascend, each once. */
                    if (last) {
                        int order = memcmp(last, key, nlast < n ? nlast : n);
                        if (order > 0 || (!order && nlast >= n))
                            return -1;
                    }
                    last = key;
                    nlast = n;
                    turn = !turn;
                    if (depth >= 32 || (k = token_add(j, a)) < 0)
                        return -1;
                    j->tokens[k].end = b;
                    j->tokens[k].next = j->count;
                    *p = b;
                    if (*p >= j->size || j->text[(*p)++] != ':')
                        return -1;
                }
                if (parse(j, p, depth + 1) < 0)
                    return -1;
                if (*p >= j->size)
                    return -1;
                if (j->text[*p] == end) {
                    (*p)++;
                    break;
                }
                if (j->text[(*p)++] != ',')
                    return -1;
            }
        }
    } else {
        const char *v = j->text + *p;
        size_t n = j->size - *p;
        if (n >= 4 && !memcmp(v, "true", 4))
            *p += 4;
        else if (n >= 5 && !memcmp(v, "false", 5))
            *p += 5;
        else if (n >= 4 && !memcmp(v, "null", 4))
            *p += 4;
        else
            return -1;
    }
    j->tokens[id].end = *p;
    j->tokens[id].next = j->count;
    return id;
}
int ak_json_parse(const void *v, size_t n, ak_json *j) {
    return ak_json_parse_within(v, n, j, SIZE_MAX);
}
int ak_json_parse_within(const void *v, size_t n, ak_json *j, size_t memory) {
    size_t p = 0;
    memset(j, 0, sizeof *j);
    if (!v || !n || n > AK_MAX)
        return -1;
    j->limit = memory / 2 / sizeof *j->tokens;
    if (j->limit < 16)
        j->limit = 16;
    j->text = ak_copy(v, n);
    j->capacity = n / 2 + 1;
    if (j->capacity > 4096)
        j->capacity = 4096; /* grows in parse() up to AK_TOKENS */
    j->tokens = calloc(j->capacity, sizeof *j->tokens);
    j->size = n;
    if (!j->text || !j->tokens) {
        ak_json_free(j);
        errno = ENOMEM;
        return -2;
    }
    if (parse(j, &p, 1) < 0 || p != n) {
        int nomem = j->nomem, over = j->over;
        ak_json_free(j);
        if (nomem)
            errno = ENOMEM;
        return nomem ? -2 : over ? -3 : -1;
    }
    /* The array grows fourfold; a large object keeps only what it uses. */
    if (j->capacity - j->count > 1024) {
        ak_token *fit = realloc(j->tokens, j->count * sizeof *fit);
        if (fit) {
            j->tokens = fit;
            j->capacity = j->count;
        }
    }
    return 0;
}
void ak_json_free(ak_json *j) {
    free(j->text);
    free(j->tokens);
    memset(j, 0, sizeof *j);
}
int ak_member(const ak_json *j, int obj, const char *key) {
    size_t i;
    if (obj < 0 || (size_t)obj >= j->count || j->tokens[obj].type != '{')
        return -1;
    for (i = (size_t)obj + 1; i < j->tokens[obj].next;) {
        int k = (int)i;
        i++;
        if (i >= j->count)
            return -1;
        if (ak_equal(j, k, key))
            return (int)i;
        i = j->tokens[i].next;
    }
    return -1;
}
int ak_string(const ak_json *j, int i, char *o, size_t n) {
    size_t l;
    if (i < 0 || (size_t)i >= j->count || j->tokens[i].type != '"')
        return -1;
    if (decode(j->text, j->tokens[i].start, j->tokens[i].end, o, n, &l))
        return -1;
    return memchr(o, 0, l) ? -1 : 0;
}
/* No length limit: payload paths reach 4095 bytes. An unescaped token is
 * compared in place; an escaped one is decoded into a buffer of its raw
 * size, which bounds the decoded size. */
int ak_equal(const ak_json *j, int i, const char *s) {
    char small[256], *b = small;
    size_t raw, n = strlen(s);
    int equal;
    if (i < 0 || (size_t)i >= j->count || j->tokens[i].type != '"')
        return 0;
    raw = j->tokens[i].end - j->tokens[i].start - 2; /* without quotes */
    /* An escape only makes the text shorter than its token. */
    if (raw < n || (raw == n && memcmp(j->text + j->tokens[i].start + 1, s, n)))
        return 0;
    if (!memchr(j->text + j->tokens[i].start + 1, '\\', raw))
        return raw == n;
    if (raw >= sizeof small && !(b = malloc(raw + 1))) {
        errno = ENOMEM;
        return 0;
    }
    equal = !ak_string(j, i, b, raw + 1) && !strcmp(b, s);
    if (b != small)
        free(b);
    return equal;
}
/* A payload path. Bytes that are UTF-8 are a string; other bytes, a name in
 * one of AROS's 8-bit character sets, are {"encoding":"hex","value":"..."},
 * the form the framing gives them (docs/fusion/serialization.md). Each path
 * has one spelling: a string cannot hold the others, and UTF-8 bytes in the
 * hex form are refused. */
int ak_path_string(const ak_json *j, int i, char *o, size_t n) {
    static const char *const fields[] = {"encoding", "value"};
    int v;
    size_t size;
    if (i < 0 || (size_t)i >= j->count || j->tokens[i].type != '{')
        return ak_string(j, i, o, n);
    v = ak_member(j, i, "value");
    if (!ak_fields(j, i, fields, 2) ||
        !ak_equal(j, ak_member(j, i, "encoding"), "hex") ||
        j->tokens[v].type != '"')
        return -1;
    size = j->tokens[v].end - j->tokens[v].start - 2;
    if (!size || size % 2 || size / 2 >= n)
        return -1;
    for (size_t k = 0; k < size / 2; k++) {
        const char *h = j->text + j->tokens[v].start + 1 + 2 * k;
        char two[3] = {h[0], h[1], 0};
        unsigned char byte;
        if (ak_hex(two, &byte, 1) || !byte)
            return -1;
        o[k] = (char)byte;
    }
    o[size / 2] = 0;
    return ak_text_path_valid(o, size / 2) ? -1 : 0;
}
int ak_path_equal(const ak_json *j, int i, const char *s) {
    char *path;
    int equal;
    if (i < 0 || (size_t)i >= j->count || j->tokens[i].type != '{')
        return ak_equal(j, i, s);
    if (!(path = malloc(AK_PATH)))
        return 0; /* errno is ENOMEM */
    equal = !ak_path_string(j, i, path, AK_PATH) && !strcmp(path, s);
    free(path);
    return equal;
}
/* `path`, which ak_valid_path accepts, as JSON. */
void ak_buf_path(ak_buf *b, const char *path) {
    if (ak_text_path_valid(path, strlen(path))) {
        ak_buf_put(b, "\"", 1);
        ak_buf_put(b, path, strlen(path));
        ak_buf_put(b, "\"", 1);
        return;
    }
    ak_buf_add(b, "{\"encoding\":\"hex\",\"value\":\"");
    for (size_t i = 0; path[i]; i++)
        ak_buf_add(b, "%02x", (unsigned char)path[i]);
    ak_buf_add(b, "\"}");
}
int ak_u64(const ak_json *j, int i, uint64_t *out) {
    char s[21];
    uint64_t v = 0;
    size_t k;
    if (ak_string(j, i, s, sizeof s) || !*s || (s[0] == '0' && s[1]))
        return -1;
    for (k = 0; s[k]; k++) {
        unsigned d = (unsigned)(s[k] - '0');
        if (d > 9 || v > (UINT64_MAX - d) / 10)
            return -1;
        v = v * 10 + d;
    }
    *out = v;
    return 0;
}
int ak_hex(const char *s, unsigned char *o, size_t n) {
    size_t i;
    if (strlen(s) != n * 2)
        return -1;
    for (i = 0; i < n; i++) {
        unsigned a, b;
        char x = s[2 * i], y = s[2 * i + 1];
        a = x >= '0' && x <= '9'   ? (unsigned)(x - '0')
            : x >= 'a' && x <= 'f' ? (unsigned)(x - 'a' + 10)
                                   : 99;
        b = y >= '0' && y <= '9'   ? (unsigned)(y - '0')
            : y >= 'a' && y <= 'f' ? (unsigned)(y - 'a' + 10)
                                   : 99;
        if (a > 15 || b > 15)
            return -1;
        o[i] = (unsigned char)(a * 16 + b);
    }
    return 0;
}
void ak_tohex(const unsigned char *p, size_t n, char *s) {
    static const char h[] = "0123456789abcdef";
    size_t i;
    for (i = 0; i < n; i++) {
        s[2 * i] = h[p[i] >> 4];
        s[2 * i + 1] = h[p[i] & 15];
    }
    s[n * 2] = 0;
}
int ak_empty(const ak_json *j, int i) {
    return i >= 0 && (j->tokens[i].type == '[' || j->tokens[i].type == '{') &&
           j->tokens[i].next == (size_t)i + 1;
}
int ak_fields(const ak_json *j, int obj, const char *const *fields, size_t n) {
    size_t i, k, count = 0;
    if (obj < 0 || j->tokens[obj].type != '{')
        return 0;
    for (i = (size_t)obj + 1; i < j->tokens[obj].next;) {
        int found = 0;
        for (k = 0; k < n; k++)
            if (ak_equal(j, (int)i, fields[k]))
                found = 1;
        if (!found)
            return 0;
        count++;
        i++;
        i = j->tokens[i].next;
    }
    return count == n;
}
int ak_object(const ak_json *j, const char *type) {
    static const char *const f[] = {"body", "format", "requires", "schema",
                                    "type"};
    return ak_fields(j, 0, f, 5) &&
           ak_equal(j, ak_member(j, 0, "format"), "apkg-json-1") &&
           ak_equal(j, ak_member(j, 0, "schema"), "1") &&
           ak_equal(j, ak_member(j, 0, "type"), type) &&
           ak_empty(j, ak_member(j, 0, "requires")) &&
           j->tokens[ak_member(j, 0, "body")].type == '{';
}

int ak_fields_optional(const ak_json *j, int obj, const char *const *required,
                       size_t nr, const char *const *optional, size_t no) {
    size_t i, k, count = 0;
    if (obj < 0 || j->tokens[obj].type != '{')
        return 0;
    for (k = 0; k < nr; k++)
        if (ak_member(j, obj, required[k]) < 0)
            return 0;
    for (i = (size_t)obj + 1; i < j->tokens[obj].next;) {
        int known = 0;
        for (k = 0; k < nr; k++)
            if (ak_equal(j, (int)i, required[k]))
                known = 1;
        for (k = 0; k < no; k++)
            if (ak_equal(j, (int)i, optional[k]))
                known = 1;
        if (!known)
            return 0;
        count++;
        i = j->tokens[i + 1].next;
    }
    return count >= nr;
}
