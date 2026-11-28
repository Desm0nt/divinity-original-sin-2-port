"""[DOS2] TouchUI.pak on the phone without setup (owner 28.11): the APK carries only OUR changes to Larian's files, the phone rebuilds the pack
from its own Game.pak / Engine.pak (docs/dos2/TOUCHUI_PATCH.md).

Every file of the `touch` set of tools/dos2_touchui_pak.py is made from one or two original files of the player's Switch packages (the PC /
console movies in Game.pak, keyboard_1.json + controller_1.json in Engine.pak) plus our code, layout and art. This tool writes, for each
file, a byte patch from those originals (unpacked: a SWF compares as FWS, its zlib body inflated) to the file the PC build makes: COPY ranges
of the originals and ADD bytes of ours. The APK ships the patch set (assets/touchui-patch.bin); dm/android/dos2_touchui_patch.c checks the
player's TouchUI.pak at every start and rebuilds the files that are missing or differ, from the player's own originals.

Larian's bytes stay out of the APK: `check` searches every ADD run of 32 bytes or more in all of Game.pak's GUI movies and Engine.pak's
profiles (unpacked) and fails on a hit (a run that is Larian's = a wrong or missing source).

  python -I tools/dos2_touchui_delta.py build <TouchUI.pak (the PC build)> <out .bin> [--sw Game.pak] [--engine Engine.pak]
  python -I tools/dos2_touchui_delta.py verify <PC TouchUI.pak> <a pack the phone wrote>   (unpacked file by file)
  python -I tools/dos2_touchui_delta.py apply <out .bin> <dir with Game.pak + Engine.pak> <old TouchUI.pak | -> <new TouchUI.pak>
        (the phone's algorithm in Python: proves the patch set rebuilds the pack's contents, from any old pack or none)

Patch set (little endian): 'DMTP' u32 version 1, u32 file count; per file: u16 name length + name (the package path), u8 kind (0 = raw,
1 = SWF: the result is written CWS, zlib level 9), u32 target length, u32 target CRC-32 (of the unpacked bytes), u8 source count; per
source: u8 package (0 Game.pak, 1 Engine.pak), u16 length + package path, u32 unpacked length, u32 CRC-32; u32 op count; per op: u8 0 =
COPY u32 offset (in the sources laid end to end) u32 length | 1 = ADD u32 length + bytes.
"""
import hashlib, os, struct, sys, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import lspk

GUI = 'Public/Game/GUI/'
BLOCK = 16            # match seed length
LEAK_MIN = 32         # an ADD run this long that occurs in a Larian file = fail


def fnv_fast(b):
    """the file check: CRC-32 (zlib, the same on the phone) of the unpacked bytes, with the length beside it"""
    return zlib.crc32(b) & 0xffffffff


def unpack_swf(d):
    if d[:3] == b'CWS': return b'FWS' + d[3:8] + zlib.decompress(d[8:])
    return d


def pack_swf(raw):
    assert raw[:3] == b'FWS'
    return b'CWS' + raw[3:8] + zlib.compress(raw[8:], 9)


def originals(sw, engine):
    """package path -> (package index, unpacked bytes) of every candidate original"""
    out = {}
    g = lspk.Pak(sw)
    for e in g.entries:
        if e[0].startswith(GUI) and e[0].endswith('.swf'): out[e[0]] = (0, unpack_swf(g.read(e)))
    en = lspk.Pak(engine)
    for e in en.entries:
        if e[0].startswith('PlayerProfiles/') and e[0].endswith('.json'): out[e[0]] = (1, en.read(e))
    return out


def candidates(name, orig):
    """the originals a target file is made from, by name (tools/dos2_touchui_pak.py: X_p / X_d / X_csp_d from X / X_c; dmSide_p, dmColumn_d
    from the HUD movies they replace; dmtouch_1.json from keyboard_1 + controller_1)"""
    base = name.split('/')[-1].rsplit('.', 1)[0]
    if name.endswith('.json'):
        return [['PlayerProfiles/Eoc/keyboard_1.json', 'PlayerProfiles/Eoc/controller_1.json']]
    stems = [base]
    for suf in ('_csp_d', '_p', '_d', '_t'):
        if base.endswith(suf): stems.append(base[:-len(suf)])
    out = []
    for s in stems:
        for v in (s, s + '_c', s + '_csp', s + '_kb'):
            p = GUI + v + '.swf'
            if p in orig and [p] not in out: out.append([p])
    singles = [c[0] for c in out]
    for i in range(len(singles)):
        for j in range(len(singles)):
            if i != j: out.append([singles[i], singles[j]])
    # libraries a movie may carry inside (tooltip_p: tooltip + tooltipHelper; the HUD side column: hotBar / minimap art)
    for lib in ('tooltipHelper', 'tooltipHelper_kb', 'uiElements', 'texture_lib', 'containerInventory_lib', 'consoleHints_c'):
        p = GUI + lib + '.swf'
        if p in orig:
            for s in singles: out.append([s, p])
    return out


def samples(tgt, n=400, w=32):
    if len(tgt) < w + 64: return [tgt[i:i + w] for i in range(0, max(1, len(tgt) - w), w)]
    step = max(1, (len(tgt) - 64 - w) // n)
    return [tgt[i:i + w] for i in range(64, len(tgt) - w, step)]


def select(name, tgt, orig, corpus, spans):
    """the originals a file is made from: the best-covering name candidate (sampled 32-byte windows found in it), then, while samples stay
    uncovered, the original of the whole corpus that holds most of them (a library carried inside, a grafted copy of another movie)"""
    import bisect
    S = samples(tgt); starts = [a for a, _ in spans]
    def cover(c): d = b''.join(orig[x][1] for x in c); return sum(1 for w in S if d.find(w) >= 0)
    pick, got = [], 0
    for c in candidates(name, orig):
        if len(c) != 1: continue
        k = cover(c)
        if k > got: pick, got = list(c), k
    for _ in range(2):
        if got >= len(S) * 0.995: break
        d = b''.join(orig[x][1] for x in pick)
        miss = [w for w in S if d.find(w) < 0][:60]
        votes = {}
        for w in miss:
            o = corpus.find(w)
            if o >= 0:
                k = spans[bisect.bisect_right(starts, o) - 1][1]
                if k not in pick: votes[k] = votes.get(k, 0) + 1
        if not votes: break
        k = max(votes, key=votes.get); n = cover(pick + [k])
        if n <= got: break
        pick.append(k); got = n
    return pick


def delta(src, tgt):
    """greedy block-match: [(0, off, len) | (1, bytes)]"""
    idx = {}
    step = 1 if len(src) < (1 << 19) else 4
    for i in range(0, max(0, len(src) - BLOCK + 1), step):
        idx.setdefault(src[i:i + BLOCK], i)
    ops, lit, j, n = [], bytearray(), 0, len(tgt)
    while j < n:
        k = idx.get(tgt[j:j + BLOCK]) if j + BLOCK <= n else None
        if k is None:
            # also try the 7 alignments before j (the index steps 8): look back in the literal run
            lit.append(tgt[j]); j += 1; continue
        # extend forward, then backward into the literal run
        a, b = k + BLOCK, j + BLOCK
        while a < len(src) and b < n and src[a] == tgt[b]: a += 1; b += 1
        s, t = k, j
        while s > 0 and t > 0 and lit and src[s - 1] == tgt[t - 1]: s -= 1; t -= 1; lit.pop()
        if lit: ops.append((1, bytes(lit))); lit = bytearray()
        if ops and ops[-1][0] == 0 and ops[-1][1] + ops[-1][2] == s: ops[-1] = (0, ops[-1][1], ops[-1][2] + (a - s))
        else: ops.append((0, s, a - s))
        j = b
    if lit: ops.append((1, bytes(lit)))
    return ops


def apply_ops(src, ops):
    out = bytearray()
    for op in ops:
        if op[0] == 0: out += src[op[1]:op[1] + op[2]]
        else: out += op[1]
    return bytes(out)


def leak_hits(ops, corpus, spans):
    """{Larian file: count} of the ADD runs (>= LEAK_MIN) that hold a LEAK_MIN-byte window found in a Larian file; windows of fewer than 8
    distinct byte values (zero runs, fills) do not count"""
    import bisect
    starts = [a for a, _ in spans]; hits = {}
    for o in ops:
        if o[0] != 1 or len(o[1]) < LEAK_MIN: continue
        r = o[1]
        stride = LEAK_MIN // 2 if len(r) < 4096 else 256   # a long run (our art) sampled every 256 B: a Larian piece inside it is longer than that
        for w in list(range(0, len(r) - LEAK_MIN + 1, stride)) + [len(r) - LEAK_MIN]:
            win = r[w:w + LEAK_MIN]
            if len(set(win)) < 8: continue
            at = corpus.find(win)
            if at >= 0: k = spans[bisect.bisect_right(starts, at) - 1][1]; hits[k] = hits.get(k, 0) + 1; break
    return hits


def added(ops): return sum(len(o[1]) for o in ops if o[0] == 1)


def build(touch_pak, out, sw, engine):
    orig = originals(sw, engine)
    names = list(orig); corpus = b'\0'.join(orig[k][1] for k in names); spans = []; at = 0
    for k in names: spans.append((at, k)); at += len(orig[k][1]) + 1
    t = lspk.Pak(touch_pak)
    files, bad, total_add = [], 0, 0
    for e in t.entries:
        name = e[0]; data = t.read(e); kind = 1 if data[:3] == b'CWS' else 0; tgt = unpack_swf(data) if kind else data
        cand = select(name, tgt, orig, corpus, spans)
        for _ in range(5):   # an ADD run that is in a Larian file names another original this file is made from (a grafted symbol, a library)
            src = b''.join(orig[c][1] for c in cand)
            ops = delta(src, tgt) if src else [(1, tgt)]
            hits = leak_hits(ops, corpus, spans)
            more = [k for k in sorted(hits, key=hits.get, reverse=True) if k not in cand]
            if not hits or not more or len(cand) >= 4: break
            cand = cand + [more[0]]
        assert apply_ops(src, ops) == tgt, name
        leaks = sum(hits.values()) if hits else 0
        bad += leaks > 0; total_add += added(ops)
        print('%-4s %-46s %8d B <- %-70s add %7d B, %4d ops%s' % ('ok' if not leaks else 'LEAK', name, len(tgt), ' + '.join(c.split('/')[-1] for c in cand) or '(none)',
                                                               added(ops), len(ops), '' if not leaks else ', ADD runs found in: ' + ', '.join('%s x%d' % (k.split('/')[-1], v) for k, v in hits.items())), flush=True)
        files.append((name, kind, tgt, [(orig[c][0], c, orig[c][1]) for c in cand], ops))
    blob = bytearray(b'DMTP' + struct.pack('<II', 1, len(files)))
    for name, kind, tgt, srcs, ops in files:
        nb = name.encode(); blob += struct.pack('<H', len(nb)) + nb + struct.pack('<BIIB', kind, len(tgt), fnv_fast(tgt), len(srcs))
        for pk, p, d in srcs:
            pb = p.encode(); blob += struct.pack('<BH', pk, len(pb)) + pb + struct.pack('<II', len(d), fnv_fast(d))
        blob += struct.pack('<I', len(ops))
        for o in ops:
            blob += struct.pack('<BII', 0, o[1], o[2]) if o[0] == 0 else struct.pack('<BI', 1, len(o[1])) + o[1]
    Path(out).write_bytes(zlib.compress(bytes(blob), 9))
    print('%s: %d files, %d B of our bytes, patch set %d B (zlib), sha256 %s; %s' % (out, len(files), total_add, os.path.getsize(out),
          hashlib.sha256(Path(out).read_bytes()).hexdigest()[:16], 'LEAKS: %d file(s)' % bad if bad else 'no Larian bytes in the ADD runs'))
    return bad


def read_set(path):
    b = zlib.decompress(Path(path).read_bytes()); o = 0
    def take(fmt):
        nonlocal o; v = struct.unpack_from(fmt, b, o); o += struct.calcsize(fmt); return v
    magic = b[:4]; o = 4; ver, n = take('<II'); assert magic == b'DMTP' and ver == 1
    files = []
    for _ in range(n):
        (ln,) = take('<H'); name = b[o:o + ln].decode(); o += ln
        kind, tlen, th, ns = take('<BIIB'); srcs = []
        for _ in range(ns):
            pk, pl = take('<BH'); p = b[o:o + pl].decode(); o += pl; sl, sh = take('<II'); srcs.append((pk, p, sl, sh))
        (no,) = take('<I'); ops = []
        for _ in range(no):
            (t,) = take('<B')
            if t == 0: ops.append((0,) + take('<II'))
            else: (l,) = take('<I'); ops.append((1, b[o:o + l])); o += l
        files.append((name, kind, tlen, th, srcs, ops))
    return files


def apply_set(setp, data_dir, old, new):
    """the phone's algorithm: keep the old pack's files whose unpacked bytes match, rebuild the others from the originals"""
    files = read_set(setp)
    paks = [lspk.Pak(Path(data_dir) / 'Game.pak'), lspk.Pak(Path(data_dir) / 'Engine.pak')]
    by = [{e[0]: e for e in p.entries} for p in paks]
    have = {}
    if old != '-' and os.path.exists(old):
        o = lspk.Pak(old); have = {e[0]: o.read(e) for e in o.entries}
    out, kept, made = [], 0, 0
    for name, kind, tlen, th, srcs, ops in files:
        cur = have.get(name)
        if cur is not None:
            raw = unpack_swf(cur) if kind else cur
            if len(raw) == tlen and fnv_fast(raw) == th: out.append((name, cur)); kept += 1; continue
        src = b''
        for pk, p, sl, sh in srcs:
            d = paks[pk].read(by[pk][p]); d = unpack_swf(d) if p.endswith('.swf') else d
            assert len(d) == sl and fnv_fast(d) == sh, 'source %s differs' % p
            src += d
        raw = apply_ops(src, ops); assert len(raw) == tlen and fnv_fast(raw) == th, name
        out.append((name, pack_swf(raw) if kind else raw)); made += 1
    import dos2_touchui_pak as tp
    tp.write_pak(new, out)
    print('%s: %d kept, %d rebuilt from the originals' % (new, kept, made))


def verify(ref, new):
    """every file of `new` (a pack the phone wrote) unpacks to the bytes of the same file of `ref` (the PC build), and the file sets match"""
    A, B = lspk.Pak(ref), lspk.Pak(new)
    a = {e[0]: unpack_swf(A.read(e)) for e in A.entries}; b = {e[0]: unpack_swf(B.read(e)) for e in B.entries}
    bad = sorted(n for n in set(a) | set(b) if a.get(n) != b.get(n))
    print('%s vs %s: %d / %d files, %s' % (new, ref, len(b), len(a), 'all equal unpacked' if not bad else 'DIFFER: ' + ' '.join(bad)))
    return 1 if bad else 0


def main():
    a = sys.argv[1:]
    if len(a) >= 3 and a[0] == 'build':
        opt = {'--sw': str(Path(__file__).resolve().parents[2] / 'work' / 'romfs' / 'Data' / 'Game.pak'), '--engine': None}
        rest = [x for x in a[1:]]
        for k in list(opt):
            if k in rest: i = rest.index(k); opt[k] = rest[i + 1]; del rest[i:i + 2]
        eng = opt['--engine'] or str(Path(opt['--sw']).with_name('Engine.pak'))
        sys.exit(1 if build(rest[0], rest[1], opt['--sw'], eng) else 0)
    if len(a) == 3 and a[0] == 'verify': sys.exit(verify(a[1], a[2]))
    if len(a) == 5 and a[0] == 'apply':
        apply_set(a[1], a[2], a[3], a[4]); return
    sys.exit(__doc__)


if __name__ == '__main__':
    main()
