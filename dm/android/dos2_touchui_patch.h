// [DOS2] TouchUI.pak brought up to date on the phone (owner 28.11; docs/dos2/TOUCHUI_PATCH.md). The APK carries only OUR changes to
// Larian's files (assets/touchui-patch.bin, made by tools/dos2_touchui_delta.py from the PC build of the pack): per file of the pack, the
// one or two originals it is made from (Game.pak GUI movies, Engine.pak profiles) and a byte patch from them (COPY ranges of the originals
// laid end to end, ADD runs of our bytes). At every start (before the start-files check) the player's romfs/Data/TouchUI.pak is compared file
// by file (length + CRC-32 of the unpacked bytes: a SWF compares inflated); a missing or different file is rebuilt from the player's own
// Game.pak / Engine.pak (each original checked by length + CRC-32 first) and the whole pack is written again to TouchUI.pak.tmp (kept files
// copied as they are on disk, rebuilt ones as one LZ4 literal block, the file list the same way), read back, then renamed over the old one;
// the old one stays as TouchUI.pak.prev. Any failure leaves the old pack as it was (a log line names the file and why). So any older pack
// (0.3.0 .. 0.3.5) or none at all becomes the APK's, without setup on a PC. files/touchui-patch.ok remembers a pack that matched (the patch
// set's CRC, the pack's size and mtime): the next start does nothing. DM_TOUCHUI_PATCH=0: off (A/B only).
// Included by jni_android.c after dm_start_check.h (uses sc_open / sc_pread / sc_lz4_block / sc_read_line / sc_write_line).
#pragma once
#include <zlib.h>

typedef struct { char name[256]; uint32_t off, disk, usize, part, flags, crc; } tp_entry;
typedef struct { int fd; uint64_t size; uint32_t n, list_off; tp_entry *e; } tp_pak;

static void tp_close(tp_pak *p) { if (p->fd >= 0) close(p->fd); free(p->e); p->fd = -1; p->e = NULL; p->n = 0; }
// v13 footer pack (Larian's Switch packages, ours): footer = u32 header size + "LSPK"; header = version, list offset, list size, parts, ...
static int tp_open(const char *path, tp_pak *p, char *why, size_t wn) {
    memset(p, 0, sizeof *p); p->fd = sc_open(path, &p->size, why, wn); if (p->fd < 0) return -1;
    uint8_t foot[8], h[16]; uint32_t hs, ver, flo, fls, nf;
    if (p->size < 48 || sc_pread(p->fd, foot, 8, p->size - 8) || memcmp(foot + 4, "LSPK", 4)) { snprintf(why, wn, "no package footer"); goto bad; }
    memcpy(&hs, foot, 4); if (hs < 24 || hs > p->size || sc_pread(p->fd, h, 16, p->size - hs)) { snprintf(why, wn, "header"); goto bad; }
    memcpy(&ver, h, 4); memcpy(&flo, h + 4, 4); memcpy(&fls, h + 8, 4);
    if (ver != 13 || fls < 4 || (uint64_t)flo + fls > p->size || sc_pread(p->fd, &nf, 4, flo) || nf > 100000) { snprintf(why, wn, "version %u / file list", ver); goto bad; }
    { uint8_t *comp = malloc(fls - 4), *list = malloc((size_t)nf * 280 + 1); long got = -1;
      if (comp && list && !sc_pread(p->fd, comp, fls - 4, (uint64_t)flo + 4)) got = sc_lz4_block(comp, fls - 4, list, (size_t)nf * 280);
      if (got == (long)((size_t)nf * 280) && (p->e = calloc(nf ? nf : 1, sizeof *p->e)))
          for (uint32_t i = 0; i < nf; i++) { const uint8_t *r = list + (size_t)i * 280; memcpy(p->e[i].name, r, 255); p->e[i].name[255] = 0; memcpy(&p->e[i].off, r + 256, 24); }
      free(comp); free(list);
      if (!p->e) { snprintf(why, wn, "file list does not unpack"); goto bad; } }
    p->n = nf; p->list_off = flo; return 0;
bad: tp_close(p); return -1;
}
static const tp_entry *tp_find(const tp_pak *p, const char *name) { for (uint32_t i = 0; i < p->n; i++) if (!strcmp(p->e[i].name, name)) return &p->e[i]; return NULL; }
// the stored bytes of an entry (part 0 only: Larian's Switch Game / Engine and our pack are one part)
static uint8_t *tp_disk(const tp_pak *p, const tp_entry *e) {
    if (e->part || (uint64_t)e->off + e->disk > p->size) return NULL;
    uint8_t *b = malloc(e->disk ? e->disk : 1); if (b && sc_pread(p->fd, b, e->disk, e->off)) { free(b); b = NULL; } return b;
}
static uint8_t *tp_read(const tp_pak *p, const tp_entry *e, uint32_t *len) {
    uint8_t *d = tp_disk(p, e); if (!d) return NULL;
    if ((e->flags & 15) == 0 || !e->usize) { *len = e->disk; return d; }
    if ((e->flags & 15) != 2) { free(d); return NULL; }
    uint8_t *u = malloc(e->usize ? e->usize : 1); const long got = u ? sc_lz4_block(d, e->disk, u, e->usize) : -1; free(d);
    if (got != (long)e->usize) { free(u); return NULL; }
    *len = e->usize; return u;
}
// CWS -> FWS + the inflated body (the SWF header's length field = the whole uncompressed file); anything else is returned as it is
static uint8_t *tp_unswf(uint8_t *d, uint32_t n, uint32_t *out) {
    if (n < 8 || memcmp(d, "CWS", 3)) { *out = n; return d; }
    uint32_t full; memcpy(&full, d + 4, 4); if (full < 8 || full > (256u << 20)) { free(d); return NULL; }
    uint8_t *r = malloc(full); uLongf got = full - 8;
    if (!r || uncompress(r + 8, &got, d + 8, n - 8) != Z_OK || got != full - 8) { free(r); free(d); return NULL; }
    memcpy(r, "FWS", 3); memcpy(r + 3, d + 3, 5); free(d); *out = full; return r;
}
static uint8_t *tp_swf_pack(const uint8_t *raw, uint32_t n, uint32_t *out) {
    uLongf cap = compressBound(n - 8); uint8_t *c = malloc(cap + 8); if (!c) return NULL;
    if (compress2(c + 8, &cap, raw + 8, n - 8, 9) != Z_OK) { free(c); return NULL; }
    memcpy(c, "CWS", 3); memcpy(c + 3, raw + 3, 5); *out = (uint32_t)cap + 8; return c;
}
// one LZ4 block that is all literals (a valid block any LZ4 decoder reads; the engine's own reads it like Larian's)
static uint8_t *tp_lz4_lit(const uint8_t *s, uint32_t n, uint32_t *out) {
    uint8_t *b = malloc((size_t)n + n / 255 + 16), *o = b; if (!b) return NULL;
    if (n >= 15) { *o++ = 0xf0; uint32_t r = n - 15; while (r >= 255) { *o++ = 255; r -= 255; } *o++ = (uint8_t)r; } else *o++ = (uint8_t)(n << 4);
    memcpy(o, s, n); o += n; *out = (uint32_t)(o - b); return b;
}
static uint32_t tp_crc(const uint8_t *b, uint32_t n) { return (uint32_t)crc32(0L, b, n); }

typedef struct { const uint8_t *p, *end; int bad; } tp_rd;
static uint32_t tp_u(tp_rd *r, int n) { uint32_t v = 0; if (r->end - r->p < n) { r->bad = 1; return 0; } memcpy(&v, r->p, n); r->p += n; return v; }
static const uint8_t *tp_bytes(tp_rd *r, uint32_t n) { if ((uint32_t)(r->end - r->p) < n) { r->bad = 1; return NULL; } const uint8_t *q = r->p; r->p += n; return q; }

static uint8_t *tp_load_set(const char *path, size_t *len, uint32_t *crc) {
    uint64_t sz; char why[64]; const int fd = sc_open(path, &sz, why, sizeof why); if (fd < 0) return NULL;
    uint8_t *z = malloc(sz ? sz : 1); if (!z || sc_pread(fd, z, sz, 0)) { free(z); close(fd); return NULL; } close(fd);
    *crc = tp_crc(z, (uint32_t)sz);
    z_stream s; memset(&s, 0, sizeof s); size_t cap = sz * 4 + 65536; uint8_t *o = malloc(cap); if (!o || inflateInit(&s) != Z_OK) { free(z); free(o); return NULL; }
    s.next_in = z; s.avail_in = (uInt)sz; int rc;
    do { if (s.total_out == cap) { cap *= 2; uint8_t *q = realloc(o, cap); if (!q) { rc = Z_MEM_ERROR; break; } o = q; }
         s.next_out = o + s.total_out; s.avail_out = (uInt)(cap - s.total_out); rc = inflate(&s, Z_NO_FLUSH); } while (rc == Z_OK);
    *len = s.total_out; inflateEnd(&s); free(z);
    if (rc != Z_STREAM_END) { free(o); return NULL; }
    return o;
}

typedef struct { const char *name; uint8_t *disk; uint32_t disk_len, usize, flags; const tp_entry *keep; } tp_out;

// Returns 0 = the pack is (now) the APK's, 1 = left as it was (logged), -1 = no patch set / off.
static int dos2_touchui_patch(const char *romfs, const char *files_dir) {
    const char *e = getenv("DM_TOUCHUI_PATCH"); if (e && *e == '0') { LOG("boot: touchui-patch: off (DM_TOUCHUI_PATCH=0)"); return -1; }
    char setp[1200], pakp[1300], gp[1300], ep[1300], okf[1200], tmp[1320], prev[1320];
    snprintf(setp, sizeof setp, "%s/touchui-patch.bin", files_dir); snprintf(okf, sizeof okf, "%s/touchui-patch.ok", files_dir);
    snprintf(pakp, sizeof pakp, "%s/Data/TouchUI.pak", romfs); snprintf(gp, sizeof gp, "%s/Data/Game.pak", romfs); snprintf(ep, sizeof ep, "%s/Data/Engine.pak", romfs);
    snprintf(tmp, sizeof tmp, "%s.tmp", pakp); snprintf(prev, sizeof prev, "%s.prev", pakp);
    size_t sl = 0; uint32_t scrc = 0; uint8_t *set = tp_load_set(setp, &sl, &scrc);
    if (!set) { LOG("boot: touchui-patch: no patch set in %s (this APK carries none)", setp); return -1; }
    struct stat st; char want[96], have[96];
    snprintf(want, sizeof want, "%08x %lld %lld", scrc, stat(pakp, &st) ? -1LL : (long long)st.st_size, stat(pakp, &st) ? 0LL : (long long)st.st_mtime);
    sc_read_line(okf, have, sizeof have);
    if (!strcmp(want, have)) { free(set); LOG("boot: touchui-patch: TouchUI.pak matched patch set %08x before (unchanged since)", scrc); return 0; }
    const uint64_t t0 = now_ns();
    tp_rd r = {set, set + sl, 0}; tp_pak old = {.fd = -1}, src[2] = {{.fd = -1}, {.fd = -1}}; int src_open[2] = {0, 0};
    char why[256] = ""; int rc = 1, kept = 0, made = 0; tp_out *out = NULL; uint32_t nf = 0;
    if (memcmp(tp_bytes(&r, 4) ? set : (const uint8_t *)"????", "DMTP", 4) || tp_u(&r, 4) != 1) { LOG("【红】boot: touchui-patch: %s is not a patch set v1", setp); goto done; }
    nf = tp_u(&r, 4); out = calloc(nf ? nf : 1, sizeof *out); if (!out || nf > 10000) goto done;
    const int have_old = !tp_open(pakp, &old, why, sizeof why);
    if (!have_old) LOG("boot: touchui-patch: TouchUI.pak not usable (%s): the whole pack is made from Game.pak / Engine.pak", why);
    for (uint32_t i = 0; i < nf; i++) {
        const uint32_t nl = tp_u(&r, 2); const uint8_t *nm = tp_bytes(&r, nl); const uint32_t kind = tp_u(&r, 1), tlen = tp_u(&r, 4), tcrc = tp_u(&r, 4), ns = tp_u(&r, 1);
        if (r.bad || nl == 0 || nl > 255) { LOG("【红】boot: touchui-patch: the patch set is cut short (file %u)", i); goto done; }
        char *name = malloc(nl + 1); memcpy(name, nm, nl); name[nl] = 0; out[i].name = name;
        struct { uint32_t pk, len, crc; char path[256]; } sv[4]; uint32_t nsv = 0;
        for (uint32_t k = 0; k < ns; k++) { const uint32_t pk = tp_u(&r, 1), pl = tp_u(&r, 2); const uint8_t *pp = tp_bytes(&r, pl); const uint32_t l = tp_u(&r, 4), c = tp_u(&r, 4);
            if (r.bad || pl > 255 || k >= 4) { LOG("【红】boot: touchui-patch: bad source of %s", name); goto done; }
            sv[nsv].pk = pk; sv[nsv].len = l; sv[nsv].crc = c; memcpy(sv[nsv].path, pp, pl); sv[nsv].path[pl] = 0; nsv++; }
        const uint32_t nops = tp_u(&r, 4); const uint8_t *ops = r.p;
        for (uint32_t k = 0; k < nops && !r.bad; k++) { if (tp_u(&r, 1) == 0) { tp_u(&r, 4); tp_u(&r, 4); } else tp_bytes(&r, tp_u(&r, 4)); }
        if (r.bad) { LOG("【红】boot: touchui-patch: the ops of %s are cut short", name); goto done; }
        // the player's copy: kept as it is on disk when its unpacked bytes are the APK's
        const tp_entry *cur = have_old ? tp_find(&old, name) : NULL;
        if (cur) { uint32_t n = 0; uint8_t *d = tp_read(&old, cur, &n); if (d && kind) d = tp_unswf(d, n, &n);
            const int same = d && n == tlen && tp_crc(d, n) == tcrc; free(d);
            if (same) { out[i].keep = cur; kept++; continue; } }
        // rebuilt from the originals
        uint8_t *sb = NULL; uint32_t sn = 0; int ok = 1;
        for (uint32_t k = 0; k < nsv && ok; k++) {
            const uint32_t pk = sv[k].pk & 1;
            if (!src_open[pk]) { src_open[pk] = 1; if (tp_open(pk ? ep : gp, &src[pk], why, sizeof why)) LOG("【红】boot: touchui-patch: %s not usable: %s", pk ? "Engine.pak" : "Game.pak", why); }
            const tp_entry *se = src[pk].fd >= 0 ? tp_find(&src[pk], sv[k].path) : NULL; uint32_t n = 0; uint8_t *d = se ? tp_read(&src[pk], se, &n) : NULL;
            if (d && strlen(sv[k].path) > 4 && !strcmp(sv[k].path + strlen(sv[k].path) - 4, ".swf")) d = tp_unswf(d, n, &n);
            if (!d || n != sv[k].len || tp_crc(d, n) != sv[k].crc) { LOG("【红】boot: touchui-patch: %s: its original %s %s (another game version?): the pack is left as it was", name, sv[k].path, d ? "differs" : "is missing"); ok = 0; free(d); break; }
            uint8_t *q = realloc(sb, (size_t)sn + n); if (!q) { free(d); ok = 0; break; } sb = q; memcpy(sb + sn, d, n); sn += n; free(d);
        }
        uint8_t *t = ok ? malloc(tlen ? tlen : 1) : NULL; uint32_t tn = 0; tp_rd o = {ops, r.p, 0};
        for (uint32_t k = 0; t && k < nops; k++) {
            if (tp_u(&o, 1) == 0) { const uint32_t off = tp_u(&o, 4), len = tp_u(&o, 4); if ((uint64_t)off + len > sn || (uint64_t)tn + len > tlen) { ok = 0; break; } memcpy(t + tn, sb + off, len); tn += len; }
            else { const uint32_t len = tp_u(&o, 4); const uint8_t *b = tp_bytes(&o, len); if (!b || (uint64_t)tn + len > tlen) { ok = 0; break; } memcpy(t + tn, b, len); tn += len; }
        }
        free(sb);
        if (!ok || !t || tn != tlen || tp_crc(t, tn) != tcrc) { if (ok) LOG("【红】boot: touchui-patch: %s did not come out right: the pack is left as it was", name); free(t); goto done; }
        uint32_t pn = tn; uint8_t *packed = kind ? tp_swf_pack(t, tn, &pn) : t; if (kind) free(t);
        if (!packed) goto done;
        uint32_t dl = 0; out[i].disk = tp_lz4_lit(packed, pn, &dl); free(packed); if (!out[i].disk) goto done;
        out[i].disk_len = dl; out[i].usize = pn; out[i].flags = 0x42; made++;
    }
    if (!made && have_old && old.n == nf) {   // every file the APK's and nothing else in the pack
        snprintf(want, sizeof want, "%08x %lld %lld", scrc, (long long)old.size, stat(pakp, &st) ? 0LL : (long long)st.st_mtime);
        sc_write_line(okf, want); LOG("boot: touchui-patch: TouchUI.pak is the APK's (%u files, patch set %08x)", nf, scrc); rc = 0; goto done;
    }
    { // the new pack: kept files copied from the old one, rebuilt ones, 64-byte aligned, then the list (one LZ4 literal block) and the footer
        const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0664); if (fd < 0) { LOG("【红】boot: touchui-patch: cannot write %s (errno %d)", tmp, errno); goto done; }
        uint8_t *tab = calloc(nf ? nf : 1, 280); uint64_t at = 0; int wok = tab != NULL; static const uint8_t zero[64] = {0};
        for (uint32_t i = 0; i < nf && wok; i++) {
            uint8_t *d = out[i].disk; uint32_t dl = out[i].disk_len, us = out[i].usize, fl = out[i].flags;
            if (out[i].keep) { d = tp_disk(&old, out[i].keep); dl = out[i].keep->disk; us = out[i].keep->usize; fl = out[i].keep->flags; if (!d) { wok = 0; break; } }
            if (at + dl > 0xffffffffu || write(fd, d, dl) != (ssize_t)dl) wok = 0;
            uint8_t *row = tab + (size_t)i * 280; snprintf((char *)row, 256, "%s", out[i].name);
            const uint32_t v[6] = {(uint32_t)at, dl, us, 0, fl, tp_crc(d, dl)}; memcpy(row + 256, v, 24);
            at += dl; if (out[i].keep) free(d);
            const uint32_t padn = (uint32_t)(-at & 63); if (padn && write(fd, zero, padn) != (ssize_t)padn) wok = 0; at += padn;
        }
        uint32_t ll = 0; uint8_t *lz = wok ? tp_lz4_lit(tab, nf * 280, &ll) : NULL;
        const uint32_t lo = (uint32_t)at, fls = ll + 4; uint8_t foot[40] = {0};
        { const uint32_t h[3] = {13, lo, fls}; memcpy(foot, h, 12); foot[12] = 1; const uint32_t hs = 40; memcpy(foot + 32, &hs, 4); memcpy(foot + 36, "LSPK", 4); }
        if (!lz || write(fd, &nf, 4) != 4 || write(fd, lz, ll) != (ssize_t)ll || write(fd, foot, 40) != 40) wok = 0;
        free(tab); free(lz); if (fsync(fd)) wok = 0; close(fd);
        tp_pak chk = {.fd = -1}; int rb = wok && !tp_open(tmp, &chk, why, sizeof why) && chk.n == nf;   // read the new pack back before it replaces the old one
        for (uint32_t i = 0; rb && i < nf; i++) { uint32_t n; uint8_t *d = tp_read(&chk, &chk.e[i], &n); rb = d && !strcmp(chk.e[i].name, out[i].name); free(d); }
        tp_close(&chk);
        if (!rb) { unlink(tmp); LOG("【红】boot: touchui-patch: the new pack did not write / read back (%s): TouchUI.pak left as it was", why); goto done; }
        if (have_old) { tp_close(&old); unlink(prev); if (rename(pakp, prev)) LOG("boot: touchui-patch: the old pack not kept as .prev (errno %d)", errno); }
        if (rename(tmp, pakp)) { LOG("【红】boot: touchui-patch: rename %s failed (errno %d)", tmp, errno); if (have_old) rename(prev, pakp); unlink(tmp); goto done; }
        snprintf(want, sizeof want, "%08x %lld %lld", scrc, stat(pakp, &st) ? -1LL : (long long)st.st_size, stat(pakp, &st) ? 0LL : (long long)st.st_mtime);
        sc_write_line(okf, want);
        LOG("boot: touchui-patch: TouchUI.pak brought up to date: %d file(s) kept, %d rebuilt from Game.pak / Engine.pak + the patch set %08x, %u in all, %.0f ms%s",
            kept, made, scrc, nf, (now_ns() - t0) / 1e6, have_old ? " (the old pack kept as TouchUI.pak.prev)" : "");
        rc = 0;
    }
done:
    for (uint32_t i = 0; out && i < nf; i++) { free((void *)out[i].name); free(out[i].disk); }
    free(out); tp_close(&old); tp_close(&src[0]); tp_close(&src[1]); free(set);
    return rc;
}
