/*
 * nsw - minimal Android settings_*.xml editor (text XML and ABX binary XML).
 *
 *   nsw get  <file> <key>            print value, exit 0; exit 1 if missing
 *   nsw set  <file> <key> <value>    set or insert one <setting>, in place
 *   nsw dump <file>                  print file as text XML (ABX is converted)
 *
 * Only the one key is touched. Text files are patched byte-exact. An ABX file
 * is converted to text first; SettingsProvider reads both formats
 * (Xml.resolvePullParser sniffs the "ABX\0" magic) and rewrites ABX itself.
 * Exit: 0 ok, 1 not found (get), 2 usage/io, 3 unparsable, 4 verify failed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

typedef struct { char *p; size_t n, cap; } buf_t;

static void b_need(buf_t *b, size_t add) {
    if (b->n + add + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + add + 1) c *= 2;
        b->p = realloc(b->p, c);
        if (!b->p) { fputs("nsw: out of memory\n", stderr); exit(2); }
        b->cap = c;
    }
}
static void b_add(buf_t *b, const char *s, size_t n) {
    b_need(b, n); memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void b_str(buf_t *b, const char *s) { b_add(b, s, strlen(s)); }

static int read_file(const char *path, buf_t *b) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    char tmp[8192]; ssize_t r;
    while ((r = read(fd, tmp, sizeof tmp)) > 0) b_add(b, tmp, (size_t)r);
    close(fd);
    if (!b->p) b_add(b, "", 0);
    return r < 0 ? -1 : 0;
}

/* ---------------- XML escaping ---------------- */
static void esc_attr(buf_t *o, const char *s, size_t n) {
    char t[16];
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '&': b_str(o, "&amp;"); break;
        case '<': b_str(o, "&lt;"); break;
        case '>': b_str(o, "&gt;"); break;
        case '"': b_str(o, "&quot;"); break;
        case '\n': b_str(o, "&#10;"); break;
        case '\r': b_str(o, "&#13;"); break;
        case '\t': b_str(o, "&#9;"); break;
        default:
            if (c < 0x20) { snprintf(t, sizeof t, "&#%u;", c); b_str(o, t); }
            else b_add(o, (const char *)&c, 1);
        }
    }
}
static void esc_text(buf_t *o, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '&') b_str(o, "&amp;");
        else if (c == '<') b_str(o, "&lt;");
        else if (c == '>') b_str(o, "&gt;");
        else b_add(o, &c, 1);
    }
}

/* Java modified UTF-8 -> UTF-8 (surrogate pairs -> 4 byte, C0 80 -> NUL dropped) */
static void mutf8_to_utf8(buf_t *o, const unsigned char *s, size_t n, int attr) {
    buf_t t = {0};
    for (size_t i = 0; i < n; ) {
        if (i + 5 < n && s[i] == 0xED && (s[i+1] & 0xF0) == 0xA0 &&
            s[i+3] == 0xED && (s[i+4] & 0xF0) == 0xB0) {
            uint32_t hi = 0xD000 | ((s[i+1] & 0x3F) << 6) | (s[i+2] & 0x3F);
            uint32_t lo = 0xD000 | ((s[i+4] & 0x3F) << 6) | (s[i+5] & 0x3F);
            uint32_t cp = 0x10000 + (((hi & 0x3FF) << 10) | (lo & 0x3FF));
            char u[4] = { (char)(0xF0 | (cp >> 18)), (char)(0x80 | ((cp >> 12) & 0x3F)),
                          (char)(0x80 | ((cp >> 6) & 0x3F)), (char)(0x80 | (cp & 0x3F)) };
            b_add(&t, u, 4); i += 6;
        } else if (s[i] == 0xC0 && i + 1 < n && s[i+1] == 0x80) {
            i += 2;
        } else { b_add(&t, (const char *)s + i, 1); i++; }
    }
    if (attr) esc_attr(o, t.p ? t.p : "", t.n); else esc_text(o, t.p ? t.p : "", t.n);
    free(t.p);
}

/* ---------------- ABX -> text ---------------- */
typedef struct { const unsigned char *p; size_t n; } str_t;
typedef struct { str_t *v; size_t n, cap; } tab_t;

static const unsigned char *g; static size_t gn, gi;
static int rd_u8(void)  { if (gi >= gn) return -1; return g[gi++]; }
static int rd_u16(void) { if (gi + 2 > gn) return -1; int v = (g[gi] << 8) | g[gi+1]; gi += 2; return v; }
static int rd_i32(int32_t *v) { if (gi + 4 > gn) return -1; *v = (int32_t)(((uint32_t)g[gi]<<24)|((uint32_t)g[gi+1]<<16)|((uint32_t)g[gi+2]<<8)|g[gi+3]); gi += 4; return 0; }
static int rd_i64(int64_t *v) { if (gi + 8 > gn) return -1; uint64_t x = 0; for (int i = 0; i < 8; i++) x = (x << 8) | g[gi+i]; gi += 8; *v = (int64_t)x; return 0; }

static int rd_raw_str(str_t *s) {
    int l = rd_u16(); if (l < 0 || gi + (size_t)l > gn) return -1;
    s->p = g + gi; s->n = (size_t)l; gi += (size_t)l; return 0;
}
static int rd_interned(tab_t *t, str_t *s) {
    int r = rd_u16(); if (r < 0) return -1;
    if (r == 0xFFFF) {
        if (rd_raw_str(s)) return -1;
        if (t->n == t->cap) { t->cap = t->cap ? t->cap * 2 : 64; t->v = realloc(t->v, t->cap * sizeof(str_t)); if (!t->v) return -1; }
        t->v[t->n++] = *s; return 0;
    }
    if ((size_t)r >= t->n) return -1;
    *s = t->v[r]; return 0;
}
static void b64(buf_t *o, const unsigned char *s, size_t n) {
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)s[i] << 16 | (i+1 < n ? (uint32_t)s[i+1] << 8 : 0) | (i+2 < n ? s[i+2] : 0);
        char c[4] = { A[(v>>18)&63], A[(v>>12)&63], i+1 < n ? A[(v>>6)&63] : '=', i+2 < n ? A[v&63] : '=' };
        b_add(o, c, 4);
    }
}

static int abx_to_text(const unsigned char *in, size_t n, buf_t *o) {
    g = in; gn = n; gi = 4;
    tab_t tab = {0}; int depth = 0, open = 0, rc = -1;
    b_str(o, "<?xml version='1.0' encoding='UTF-8' standalone='yes' ?>\n");
    for (;;) {
        int tok = rd_u8(); if (tok < 0) break;
        int type = tok & 0x0F, dt = tok & 0xF0; str_t s; char tmp[64];
        if (type == 0) continue;                  /* START_DOCUMENT */
        if (type == 1) { rc = (depth == 0) ? 0 : -1; break; } /* END_DOCUMENT */
        if (type == 2) {                          /* START_TAG */
            if (dt != 0x30 || rd_interned(&tab, &s) || depth >= 256) break;
            if (open) b_str(o, ">\n");
            for (int i = 0; i < depth; i++) b_str(o, "  ");
            b_str(o, "<"); mutf8_to_utf8(o, s.p, s.n, 0);
            depth++; open = 1;
        } else if (type == 3) {                   /* END_TAG */
            if (dt != 0x30 || rd_interned(&tab, &s) || depth == 0) break;
            depth--;
            if (open) { b_str(o, " />\n"); open = 0; }
            else { for (int i = 0; i < depth; i++) b_str(o, "  "); b_str(o, "</"); mutf8_to_utf8(o, s.p, s.n, 0); b_str(o, ">\n"); }
        } else if (type == 4) {                   /* TEXT */
            if (rd_raw_str(&s)) break;
            if (open) { b_str(o, ">"); open = 0; }
            mutf8_to_utf8(o, s.p, s.n, 0);
        } else if (type == 15) {                  /* ATTRIBUTE */
            str_t name, v; int32_t i32; int64_t i64; if (!open || rd_interned(&tab, &name)) break;
            #define HEAD() do { b_str(o, " "); mutf8_to_utf8(o, name.p, name.n, 0); b_str(o, "=\""); } while (0)
            switch (dt) {
            case 0x10: continue;
            case 0xC0: HEAD(); b_str(o, "true\""); break;
            case 0xD0: HEAD(); b_str(o, "false\""); break;
            case 0x60: if (rd_i32(&i32)) goto done; HEAD(); snprintf(tmp, sizeof tmp, "%d\"", i32); b_str(o, tmp); break;
            case 0x70: if (rd_i32(&i32)) goto done; HEAD(); snprintf(tmp, sizeof tmp, "%x\"", (unsigned)i32); b_str(o, tmp); break;
            case 0x80: if (rd_i64(&i64)) goto done; HEAD(); snprintf(tmp, sizeof tmp, "%lld\"", (long long)i64); b_str(o, tmp); break;
            case 0x90: if (rd_i64(&i64)) goto done; HEAD(); snprintf(tmp, sizeof tmp, "%llx\"", (unsigned long long)i64); b_str(o, tmp); break;
            case 0xA0: { if (rd_i32(&i32)) goto done; float f; memcpy(&f, &i32, 4); HEAD(); snprintf(tmp, sizeof tmp, "%g\"", f); b_str(o, tmp); break; }
            case 0xB0: { if (rd_i64(&i64)) goto done; double d; memcpy(&d, &i64, 8); HEAD(); snprintf(tmp, sizeof tmp, "%g\"", d); b_str(o, tmp); break; }
            case 0x20: if (rd_raw_str(&v)) goto done; HEAD(); mutf8_to_utf8(o, v.p, v.n, 1); b_str(o, "\""); break;
            case 0x30: if (rd_interned(&tab, &v)) goto done; HEAD(); mutf8_to_utf8(o, v.p, v.n, 1); b_str(o, "\""); break;
            case 0x40: case 0x50: {
                int l = rd_u16(); if (l < 0 || gi + (size_t)l > gn) goto done;
                HEAD();
                if (dt == 0x40) { for (int i = 0; i < l; i++) { snprintf(tmp, sizeof tmp, "%02x", g[gi+i]); b_str(o, tmp); } }
                else b64(o, g + gi, (size_t)l);
                b_str(o, "\""); gi += (size_t)l; break; }
            default: goto done;
            }
        } else break;
    }
done:
    free(tab.v);
    return rc;
}

/* ---------------- text patching ---------------- */
static const char *find_sub(const char *h, const char *hend, const char *needle) {
    size_t nl = strlen(needle);
    for (; h + nl <= hend; h++) if (!memcmp(h, needle, nl)) return h;
    return NULL;
}
/* end of a start tag beginning at p (points to '<'), honours quotes; returns index of '>' */
static const char *tag_end(const char *p, const char *end) {
    char q = 0;
    for (; p < end; p++) {
        if (q) { if (*p == q) q = 0; }
        else if (*p == '"' || *p == '\'') q = *p;
        else if (*p == '>') return p;
    }
    return NULL;
}
static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* Locate <setting ... name="key" ...>; returns start of tag and sets *tend (index of '>') */
static const char *find_setting(const buf_t *t, const char *key, const char **tend) {
    const char *p = t->p, *end = t->p + t->n;
    char pat[512]; snprintf(pat, sizeof pat, " name=\"%s\"", key);
    char pat2[512]; snprintf(pat2, sizeof pat2, " name='%s'", key);
    while ((p = find_sub(p, end, "<setting")) != NULL) {
        if (p + 8 >= end || !is_ws(p[8])) { p += 8; continue; }
        const char *e = tag_end(p, end); if (!e) return NULL;
        if (find_sub(p, e, pat) || find_sub(p, e, pat2)) { *tend = e; return p; }
        p = e;
    }
    return NULL;
}
/* find attribute ` attr="` in [p,e); returns pointer to the space before attr; value range via vs/ve */
static const char *find_attr(const char *p, const char *e, const char *attr, const char **vs, const char **ve) {
    char pat[64]; snprintf(pat, sizeof pat, " %s=", attr);
    const char *a = find_sub(p, e, pat);
    if (!a) return NULL;
    const char *q = a + strlen(pat);
    if (q >= e || (*q != '"' && *q != '\'')) return NULL;
    char quote = *q; const char *s = q + 1, *x = s;
    while (x < e && *x != quote) x++;
    if (x >= e) return NULL;
    *vs = s; *ve = x; return a;
}

static int unesc_eq(const char *s, const char *e, const char *want) {
    /* compare raw (only handles plain values; enough for 0/1 flags) */
    return (size_t)(e - s) == strlen(want) && !memcmp(s, want, (size_t)(e - s));
}

static int do_get(const buf_t *t, const char *key, buf_t *val) {
    const char *te; const char *p = find_setting(t, key, &te);
    if (!p) return 1;
    const char *vs, *ve;
    if (!find_attr(p, te, "value", &vs, &ve)) return 1;
    b_add(val, vs, (size_t)(ve - vs));
    return 0;
}

static int do_set(buf_t *t, const char *key, const char *value, int *changed) {
    const char *te; const char *p = find_setting(t, key, &te);
    buf_t out = {0}; *changed = 1;
    if (p) {
        const char *vs, *ve, *b64s, *b64e;
        const char *b = find_attr(p, te, "valueBase64", &b64s, &b64e);
        const char *a = find_attr(p, te, "value", &vs, &ve);
        if (a && !b && unesc_eq(vs, ve, value)) { *changed = 0; free(out.p); return 0; }
        if (a) {
            b_add(&out, t->p, (size_t)(vs - t->p)); b_str(&out, value);
            b_add(&out, ve, (size_t)(t->p + t->n - ve));
        } else {
            const char *n1, *n2; const char *na = find_attr(p, te, "name", &n1, &n2);
            const char *ins = na ? n2 + 1 : te;
            b_add(&out, t->p, (size_t)(ins - t->p)); b_str(&out, " value=\""); b_str(&out, value); b_str(&out, "\"");
            b_add(&out, ins, (size_t)(t->p + t->n - ins));
        }
        if (b) { /* drop stale base64 twin */
            buf_t t2 = {0}; const char *o = out.p;
            const char *s1, *s2; const char *ba = find_attr(o, o + out.n, "valueBase64", &s1, &s2);
            if (ba) { b_add(&t2, o, (size_t)(ba - o)); b_add(&t2, s2 + 1, (size_t)(o + out.n - (s2 + 1))); free(out.p); out = t2; }
        }
    } else {
        /* new entry: id = max(id)+1 */
        long long maxid = 0; const char *q = t->p, *end = t->p + t->n;
        while ((q = find_sub(q, end, "<setting")) != NULL) {
            const char *e = tag_end(q, end); if (!e) break;
            const char *vs, *ve;
            if (q + 8 < end && is_ws(q[8]) && find_attr(q, e, "id", &vs, &ve)) { long long v = atoll(vs); if (v > maxid) maxid = v; }
            q = e;
        }
        const char *close = NULL, *s = t->p, *last;
        while ((last = find_sub(s, end, "</settings>")) != NULL) { close = last; s = last + 1; }
        if (!close) return 3;
        const char *ls = close; while (ls > t->p && ls[-1] != '\n') ls--;
        if (ls != close) { const char *x = ls; while (x < close && is_ws(*x)) x++; if (x != close) ls = close; }
        char line[1024];
        int ln = snprintf(line, sizeof line, "  <setting id=\"%lld\" name=\"%s\" value=\"%s\" package=\"android\" />\n", maxid + 1, key, value);
        b_add(&out, t->p, (size_t)(ls - t->p));
        if (ls == close && (ls == t->p || ls[-1] != '\n')) b_str(&out, "\n");
        b_add(&out, line, (size_t)ln);
        b_add(&out, ls, (size_t)(t->p + t->n - ls));
    }
    free(t->p); *t = out; return 0;
}

static int write_inplace(const char *path, const buf_t *t) {
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < t->n) { ssize_t w = write(fd, t->p + off, t->n - off); if (w <= 0) { close(fd); return -1; } off += (size_t)w; }
    fsync(fd); close(fd); return 0;
}

static int load_text(const char *path, buf_t *t) {
    buf_t raw = {0};
    if (read_file(path, &raw)) { fprintf(stderr, "nsw: cannot read %s\n", path); return 2; }
    if (raw.n >= 4 && !memcmp(raw.p, "ABX\0", 4)) {
        int r = abx_to_text((const unsigned char *)raw.p, raw.n, t);
        free(raw.p);
        if (r) { fprintf(stderr, "nsw: bad ABX in %s\n", path); return 3; }
        return 0;
    }
    if (!find_sub(raw.p, raw.p + raw.n, "<settings")) { fprintf(stderr, "nsw: not a settings file: %s\n", path); free(raw.p); return 3; }
    *t = raw; return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) goto usage;
    const char *cmd = argv[1], *path = argv[2]; buf_t t = {0};
    int r = load_text(path, &t); if (r) return r;
    if (!strcmp(cmd, "dump")) { fwrite(t.p, 1, t.n, stdout); return 0; }
    if (!strcmp(cmd, "get") && argc == 4) {
        buf_t v = {0}; if (do_get(&t, argv[3], &v)) return 1;
        fwrite(v.p, 1, v.n, stdout); fputc('\n', stdout); return 0;
    }
    if (!strcmp(cmd, "set") && argc == 5) {
        for (const char *c = argv[3]; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '.')) { fputs("nsw: bad key\n", stderr); return 2; }
        for (const char *c = argv[4]; *c; c++) if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z'))) { fputs("nsw: bad value\n", stderr); return 2; }
        int changed; r = do_set(&t, argv[3], argv[4], &changed); if (r) return r;
        if (!changed) { puts("unchanged"); return 0; }
        if (write_inplace(path, &t)) { fprintf(stderr, "nsw: cannot write %s\n", path); return 2; }
        buf_t chk = {0}; r = load_text(path, &chk); if (r) return 4;
        buf_t v = {0}; if (do_get(&chk, argv[3], &v) || strcmp(v.p, argv[4])) return 4;
        puts("changed"); return 0;
    }
usage:
    fputs("usage: nsw get|set|dump <file> [key [value]]\n", stderr); return 2;
}
