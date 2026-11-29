/* cmpack.c - context-mixing packer for the Pi program.
 *
 * Every bit of the program is predicted by several models and coded with a
 * range coder. A model looks at a chosen set of the 8 bytes before the
 * current one (its mask), the byte's place inside the 4-byte instruction and
 * the bits of the current byte seen so far. Each such context has a 16-bit
 * cell: a 12-bit probability and a 4-bit count that sets how fast it moves.
 * The models' predictions are mixed in the logistic domain with weights that
 * learn as the data goes by (one weight set per bit position and byte place).
 * All arithmetic is in integers, so src/uncm.S can repeat it exactly.
 *
 * The packer tries the 255 possible masks and keeps the set that packs best.
 *
 * The input has parts (code, text and tables, font). Each part has its own set
 * of models and its own mixer weights, and its own "place" context: in code the
 * byte's place in the 4-byte instruction, in the font the row inside the glyph.
 *
 * The program is packed as ONE part (CODE_END = DATA_END = length): measured on
 * 2026-11-28, three parts save 68 bytes of data but need 108 more bytes of
 * unpacker. The part machinery stays here for experiments; src/uncm.S reads
 * only the one-part form.
 *
 *   cmpack IN OUT CODE_END DATA_END     all three lengths multiples of 4
 * OUT: per part: length in words (2 bytes), place mask, number of models, their
 *      masks; four bytes ending in 255; then the coded bits.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#define TS      (1 << 18)       /* cells per model */
#define MAXM    16              /* inputs per part, with the match model */
#define NPART   3
#define NLIMIT  6
#define XMAX    2047
#define SH      11              /* mixer learning shift */               /* mixer learning shift */

static uint32_t crctab[256];
static void crcinit(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
        crctab[i] = c;
    }
}
static inline uint32_t crcb(uint32_t c, uint8_t b) { return crctab[(c ^ b) & 255] ^ (c >> 8); }

static int16_t squash_t[2 * XMAX + 1];  /* x = -XMAX..XMAX -> 0..4095 */
static int16_t stretch_t[4096];
static void tables(void) {
    /* squash(x) = 4096 / (1 + e^(-x/256)), with e^(x/256) built by repeated multiplication
       in 32.32 fixed point so that the unpacker gets the same numbers */
    const uint64_t C = 4311743107ull;            /* e^(1/256) * 2^32 */
    uint64_t e = 1ull << 32;                      /* e^0 */
    for (int x = 0; x <= XMAX; x++) {
        int pneg = (int)((1ull << 32) / ((e >> 12) + (1ull << 20)));    /* 4096 / (1 + e^(x/256)) */
        squash_t[XMAX - x] = (int16_t)pneg;
        squash_t[XMAX + x] = (int16_t)(4096 - pneg);
        e = (uint64_t)(((unsigned __int128)e * C) >> 32);
    }
    int pi = 0;
    for (int x = -XMAX; x <= XMAX; x++) {
        int s = squash_t[x + XMAX];
        while (pi <= s) stretch_t[pi++] = (int16_t)x;
    }
    while (pi < 4096) stretch_t[pi++] = XMAX;
}

static uint8_t *data; static int n;
static int pstart[NPART + 1];                   /* parts: [pstart[k], pstart[k+1]) */
static const int pmask[NPART] = { 3, 0, 15 };   /* place = (byte number inside the part) & mask */

#ifndef CONF
#define CONF 0
#endif
/* the prediction (stretched) of one model for every bit of one part, and its cell updates */
static void run_model(int mask, int part, int16_t *st, uint8_t *cf) {
    uint16_t *tab = malloc(TS * 2);
    for (int i = 0; i < TS; i++) tab[i] = 2048 << 4;
    int t = 0;
    for (int i = pstart[part]; i < pstart[part + 1]; i++) {
        uint32_t h = crcb(crcb(0, (uint8_t)mask), (uint8_t)((i - pstart[part]) & pmask[part]));
        int mk = mask; const uint8_t *q = data + i;
        do { q--; if (mk & 1) h = crcb(h, q >= data ? *q : 0); mk >>= 1; } while (mk);
        int part1 = 1;
        for (int k = 7; k >= 0; k--) {
            uint32_t s = crcb(h, (uint8_t)part1) & (TS - 1);
            int c = tab[s], p = c >> 4, cnt = c & 15, bit = data[i] >> k & 1;
            st[t] = stretch_t[p];
            cf[t] = (uint8_t)(cnt >= NLIMIT);
            t++;
            p += ((bit ? 4095 - p : -p) * 2) / (2 * cnt + 3);
            if (cnt < NLIMIT) cnt++;
            tab[s] = (uint16_t)(p << 4 | cnt);
            part1 = part1 * 2 + bit;
        }
    }
    free(tab);
}

/* The match model: it remembers where the last MINMATCH bytes were seen before and predicts
   that the byte that followed them then follows again. How far to trust it is learned in
   cells chosen by the length of the match so far and the predicted bit. One for the whole file. */
#define MINMATCH 4
#define MHASH (1 << 16)
static int16_t *MST;
static void run_match(void) {
    int *where = calloc(MHASH, sizeof(int));
    uint16_t cell[64 * 2];
    for (int i = 0; i < 128; i++) cell[i] = 2048 << 4;
    int ptr = 0, len = 0, t = 0;
    MST = malloc(n * 8 * 2);
    for (int i = 0; i < n; i++) {
        if (len && data[ptr] == data[i - 1]) { ptr++; if (len < 63) len++; } else len = 0;
        uint32_t h = 0;
        if (i >= MINMATCH) {
            for (int k = MINMATCH; k >= 1; k--) h = crcb(h, data[i - k]);
            h &= MHASH - 1;
            if (!len && where[h]) { ptr = where[h]; len = 1; }
        }
        int part = 1;
        for (int k = 7; k >= 0; k--) {
            int bit = data[i] >> k & 1;
            if (len && ((data[ptr] | 256) >> (k + 1)) == part) {
                int e = data[ptr] >> k & 1;
                uint16_t *c = &cell[len * 2 + e];
                int p = *c >> 4, cnt = *c & 15;
                MST[t] = stretch_t[p];
                p += ((bit ? 4095 - p : -p) * 2) / (2 * cnt + 3);
                if (cnt < NLIMIT) cnt++;
                *c = (uint16_t)(p << 4 | cnt);
            } else MST[t] = 0;
            t++;
            part = part * 2 + bit;
        }
        if (i >= MINMATCH) where[h] = i;
    }
    free(where);
}

#define NCAND 256
static int16_t *ST[NCAND]; static uint8_t *CF[NCAND];      /* for the part being searched */
#define WSTRIDE (CONF ? 2 * MAXM : MAXM)

/* one bit: mix, return the chance of a 1 out of 4096; stv and widx are filled for the update */
static inline int mixp(const int *masks, int m, int32_t *ws, int t, int tp, int *stv, int *widx) {
    int64_t dot = 0;
    stv[0] = MST[t]; widx[0] = 0;
    dot = (int64_t)ws[0] * stv[0];
    for (int j = 1; j < m; j++) {
        stv[j] = ST[masks[j]][tp];
        widx[j] = CONF ? j + (CF[masks[j]][tp] ? MAXM : 0) : j;
        dot += (int64_t)ws[widx[j]] * stv[j];
    }
    int64_t x = dot >> 16;
    if (x > XMAX) x = XMAX; if (x < -XMAX) x = -XMAX;
    return squash_t[x + XMAX];
}
static inline void mixupd(int m, int32_t *ws, const int *stv, const int *widx, int p, int bit) {
    int err = (bit << 12) - p;
    for (int j = 0; j < m; j++) ws[widx[j]] += (stv[j] * err) >> SH;
}

/* range coder with 12-bit probabilities */
static uint64_t low; static uint32_t rng = 0xFFFFFFFFu; static uint8_t cache; static uint64_t csize = 1;
static uint8_t *out; static int outn;
static void shiftlow(void) {
    if ((uint32_t)low < 0xFF000000u || (low >> 32)) {
        uint8_t carry = (uint8_t)(low >> 32), c = cache;
        do { out[outn++] = (uint8_t)(c + carry); c = 0xFF; } while (--csize);
        cache = (uint8_t)(low >> 24);
    }
    csize++; low = (low & 0x00FFFFFFu) << 8;
}
static void encbit(int p1, int bit) {
    uint32_t bound = (rng >> 12) * (uint32_t)(4096 - p1);
    if (!bit) rng = bound; else { low += bound; rng -= bound; }
    while (rng < (1u << 24)) { rng <<= 8; shiftlow(); }
}

/* cost of one part in bytes with the given models (masks[0] is unused: the match model);
   with enc set, the bits are also written */
static double run_part(int part, const int *masks, int m, int enc) {
    static int32_t w[32][2 * MAXM];
    for (int s = 0; s < 32; s++) for (int j = 0; j < 2 * MAXM; j++) w[s][j] = 19660;
    double bits = 0; int stv[MAXM], widx[MAXM];
    int t0 = pstart[part] * 8;
    for (int t = t0; t < pstart[part + 1] * 8; t++) {
        int i = t >> 3, bit = data[i] >> (7 - (t & 7)) & 1;
        int32_t *ws = w[(t & 7) * 4 + ((i - pstart[part]) & pmask[part] & 3)];
        int p = mixp(masks, m, ws, t, t - t0, stv, widx);
        if (enc) encbit(p, bit);
        bits -= log2((bit ? p : 4096 - p) / 4096.0);
        mixupd(m, ws, stv, widx, p, bit);
    }
    return bits / 8;
}

/* The unpacker's algorithm, step by step as src/uncm.S does it. Used to check the output. */
static int check(const uint8_t *pk) {
    const uint8_t *hp = pk;
    uint8_t *o = calloc(n + 32, 1); o += 16;
    static uint16_t (*cells)[TS]; static uint16_t mcell[128]; static int where[MHASH];
    cells = malloc(sizeof(uint16_t) * TS * NPART * MAXM);
    for (int j = 0; j < NPART * MAXM; j++) for (int i = 0; i < TS; i++) cells[j][i] = 0x8000;
    for (int i = 0; i < 128; i++) mcell[i] = 0x8000;
    memset(where, 0, sizeof where);
    /* find the start of the coded bits */
    const uint8_t *src = hp;
    while (src[3] != 255) src += 4 + src[3];
    src += 4;
    uint32_t code = 0, range = 0xFFFFFFFFu;
    for (int k = 0; k < 4; k++) code = code << 8 | *src++;
    int ptr = 0, len = 0, i = 0, slot0 = 0; uint32_t mh = 0, hs[MAXM];
    for (int part = 0; hp[3] != 255; part++) {
        int plen = (hp[0] | hp[1] << 8) * 4, pm = hp[2], m = hp[3]; const uint8_t *masks = hp + 4;
        static int32_t w[32][2 * MAXM];
        for (int s = 0; s < 32; s++) for (int j = 0; j < 2 * MAXM; j++) w[s][j] = 19660;
        int base = i;
        for (; i < base + plen; i++) {
            if (len) { if (o[ptr] == o[i - 1]) { ptr++; if (len < 63) len++; } else len = 0; }
            if (i >= 4) {
                mh = 0; for (int k = 4; k >= 1; k--) mh = crcb(mh, o[i - k]);
                mh &= MHASH - 1;
                if (!len && where[mh]) { ptr = where[mh]; len = 1; }
            }
            int place = (i - base) & pm;
            for (int j = 0; j < m; j++) {
                uint32_t h = crcb(crcb(0, masks[j]), (uint8_t)place); int mk = masks[j]; const uint8_t *q = o + i;
                do { q--; if (mk & 1) h = crcb(h, *q); mk >>= 1; } while (mk);
                hs[j] = h;
            }
            int part1 = 1;
            for (int k = 7; k >= 0; k--) {
                int32_t *ws = w[(7 - k) * 4 + (place & 3)];
                int stv[MAXM + 1], widx[MAXM + 1]; uint16_t *cp[MAXM + 1];
                stv[0] = 0; cp[0] = 0; widx[0] = 0;
                if (len && ((o[ptr] | 256) >> (k + 1)) == part1) { cp[0] = &mcell[len * 2 + (o[ptr] >> k & 1)]; stv[0] = stretch_t[*cp[0] >> 4]; }
                int64_t dot = (int64_t)ws[0] * stv[0];
                for (int j = 0; j < m; j++) {
                    cp[j + 1] = &cells[slot0 + j][crcb(hs[j], (uint8_t)part1) & (TS - 1)];
                    stv[j + 1] = stretch_t[*cp[j + 1] >> 4];
                    widx[j + 1] = CONF ? j + 1 + ((*cp[j + 1] & 15) >= NLIMIT ? MAXM : 0) : j + 1;
                    dot += (int64_t)ws[widx[j + 1]] * stv[j + 1];
                }
                int64_t x = dot >> 16; if (x > XMAX) x = XMAX; if (x < -XMAX) x = -XMAX;
                int p = squash_t[x + XMAX];
                uint32_t bound = (range >> 12) * (uint32_t)(4096 - p); int bit;
                if (code < bound) { range = bound; bit = 0; } else { code -= bound; range -= bound; bit = 1; }
                while (range < (1u << 24)) { range <<= 8; code = code << 8 | *src++; }
                int err = (bit << 12) - p;
                for (int j = 0; j <= m; j++) {
                    ws[widx[j]] += (stv[j] * err) >> SH;
                    if (cp[j]) { int c = *cp[j], pp = c >> 4, cnt = c & 15;
                        pp += ((bit ? 4095 - pp : -pp) * 2) / (2 * cnt + 3); if (cnt < NLIMIT) cnt++; *cp[j] = (uint16_t)(pp << 4 | cnt); }
                }
                part1 = part1 * 2 + bit;
            }
            o[i] = (uint8_t)part1;
            if (i >= 4) where[mh] = i;
        }
        slot0 += m;
        hp += 4 + m;
    }
    return memcmp(o, data, n) == 0;
}

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "cmpack IN OUT CODE_END DATA_END [masks-from OLD_OUT]\n"); return 1; }
    FILE *f = fopen(argv[1], "rb"); data = malloc(1 << 22); n = (int)fread(data, 1, 1 << 22, f); fclose(f);
    pstart[0] = 0; pstart[1] = atoi(argv[3]); pstart[2] = atoi(argv[4]); pstart[3] = n;
    crcinit(); tables(); run_match();
    for (int c = 0; c < NCAND; c++) { ST[c] = malloc(n * 8 * 2); CF[c] = malloc(n * 8); }
    out = malloc(n + 65536); outn = 0;
    uint8_t *hdr = malloc(4096); int hn = 0;
    const uint8_t *old = 0;
    if (argc > 6) { FILE *g = fopen(argv[6], "rb"); uint8_t *ob = malloc(1 << 16); fread(ob, 1, 1 << 16, g); fclose(g); old = ob; }
    double total = 0;
    for (int part = 0; part < NPART; part++) {
        int masks[MAXM], m = 1; double best = 1e18;
        masks[0] = -1;
        if (old) {                                  /* estimate only, with the models of an earlier run */
            /* OLD_OUT is in the one-part form: number of models, then their masks */
            for (int j = 0; part == 0 && j < old[0]; j++) { masks[m++] = old[1 + j]; run_model(old[1 + j], part, ST[old[1 + j]], CF[old[1 + j]]); }
            best = pstart[part + 1] > pstart[part] ? run_part(part, masks, m, 0) : 0;   /* an empty part costs nothing */
        } else {
            for (int c = 0; c < NCAND; c++) run_model(c, part, ST[c], CF[c]);
            if (pstart[part + 1] > pstart[part]) best = run_part(part, masks, m, 0);
            while (m < MAXM && pstart[part + 1] > pstart[part]) {
                int bm = -1; double bc = best;
                for (int c = 0; c < NCAND; c++) {
                    int dup = 0; for (int j = 1; j < m; j++) if (masks[j] == c) dup = 1;
                    if (dup) continue;
                    masks[m] = c; double v = run_part(part, masks, m + 1, 0);
                    if (v < bc) { bc = v; bm = c; }
                }
                if (bm < 0 || best - bc < 2) break;         /* a model must pay for its mask byte */
                masks[m++] = bm; best = bc;
                for (int r = 1; r < m - 1; r++) {            /* try replacing earlier choices */
                    int keep = masks[r], bestc = keep;
                    for (int c = 0; c < NCAND; c++) {
                        int dup = 0; for (int j = 1; j < m; j++) if (j != r && masks[j] == c) dup = 1;
                        if (dup) continue;
                        masks[r] = c; double v = run_part(part, masks, m, 0);
                        if (v < best - 1) { best = v; bestc = c; }
                    }
                    masks[r] = bestc;
                }
            }
        }
        fprintf(stderr, "part %d: %d bytes -> %.0f with %d models\n", part, pstart[part + 1] - pstart[part], best, m - 1);
        total += best;
        int words = (pstart[part + 1] - pstart[part]) / 4;
        hdr[hn++] = (uint8_t)words; hdr[hn++] = (uint8_t)(words >> 8); hdr[hn++] = (uint8_t)pmask[part]; hdr[hn++] = (uint8_t)(m - 1);
        for (int j = 1; j < m; j++) hdr[hn++] = (uint8_t)masks[j];
        if (!old) run_part(part, masks, m, 1);
    }
    hdr[hn++] = 0; hdr[hn++] = 0; hdr[hn++] = 0; hdr[hn++] = 255;      /* end of the descriptions */
    if (old) { printf("%.0f\n", total + hn); return 0; }
    for (int k = 0; k < 5; k++) shiftlow();
    uint8_t *pk = malloc(outn + hn + 64); int pkn = 0;
    memcpy(pk, hdr, hn); pkn = hn;
    memcpy(pk + pkn, out + 1, outn - 1); pkn += outn - 1;
    memset(pk + pkn, 0, 8);
    if (!check(pk)) { fprintf(stderr, "the packed data does not unpack to the input\n"); return 1; }
    f = fopen(argv[2], "wb");
    if (pstart[1] == n) {       /* one part (what src/uncm.S reads): number of models, masks, coded bits */
        fputc(hdr[3], f); fwrite(hdr + 4, 1, hdr[3], f); fwrite(out + 1, 1, outn - 1, f);
        pkn = 1 + hdr[3] + outn - 1;
    } else fwrite(pk, 1, pkn, f);
    fclose(f);
    fprintf(stderr, "%d -> %d bytes\n", n, pkn);
    return 0;
}
