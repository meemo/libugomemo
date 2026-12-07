// Unit tests for libugomemo. Run with `make test` (built with ASan + UBSan).
// All inputs are synthetic: no real flipnotes are needed or shipped.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ugomemo.h>

#include "vectors.h"

static int failures = 0, checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

static void put16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

static void hex(const u8 *in, size_t len, char *out) {
    for (size_t i = 0; i < len; i++) snprintf(out + i * 2, 3, "%02x", in[i]);
}

// ---- hashing ----

static void test_hashes(void) {
    u8 msg[1280], digest[32];
    char text[65];

    for (size_t v = 0; v < sizeof(HASH_VECTORS) / sizeof(HASH_VECTORS[0]); v++) {
        size_t len = HASH_VECTORS[v].len;
        if (len == 1280) { for (size_t i = 0; i < len; i++) msg[i] = (u8)i; }
        else if (len == 3) memcpy(msg, "abc", 3);
        else memset(msg, 'a', len);

        sha1_hash(msg, len, digest);
        hex(digest, 20, text);
        CHECK(strcmp(text, HASH_VECTORS[v].sha1) == 0);

        sha256_hash(msg, len, digest);
        hex(digest, 32, text);
        CHECK(strcmp(text, HASH_VECTORS[v].sha256) == 0);

        CHECK(get_crc32(msg, len) == HASH_VECTORS[v].crc);
    }
}

// ---- RSA / modular exponentiation ----

static void test_modexp(void) {
    ugomemo_rsa_key key;
    u8 out[128], big[128];

    memset(&key, 0, sizeof(key));
    key.modulus = (u8 *)MODEXP_MOD;
    key.modulus_size = sizeof(MODEXP_MOD);
    key.private_exponent = (u8 *)MODEXP_EXP;
    key.private_exponent_size = sizeof(MODEXP_EXP);
    key.signature_size = 128;

    CHECK(rsa_encrypt(&key, MODEXP_BASE, out) == UGOMEMO_OK);
    CHECK(memcmp(out, MODEXP_OUT_EXP, 128) == 0);

    CHECK(rsa_decrypt(&key, MODEXP_BASE, out) == UGOMEMO_OK);
    CHECK(memcmp(out, MODEXP_OUT_65537, 128) == 0);

    // A value that is not below the modulus is not a valid signature
    memset(big, 0xFF, sizeof(big));
    CHECK(rsa_decrypt(&key, big, out) != UGOMEMO_OK);
    CHECK(rsa_decrypt(&key, MODEXP_MOD, out) != UGOMEMO_OK);

    // No private exponent: signing has to fail, not crash
    key.private_exponent = NULL;
    CHECK(rsa_encrypt(&key, MODEXP_BASE, out) != UGOMEMO_OK);

    // Built-in keys are usable and reject garbage
    ugomemo_rsa_key ppm_key, kwz_key;
    u8 sig[256], dec[256], digest[32];
    memset(sig, 0x11, sizeof(sig));
    memset(digest, 0, sizeof(digest));
    ugomemo_ppm_public_key(&ppm_key);
    ugomemo_kwz_public_key(&kwz_key);
    CHECK(rsa_decrypt(&ppm_key, sig, dec) == UGOMEMO_OK);
    CHECK(rsa_verify_signature(&ppm_key, digest, dec) != UGOMEMO_OK);
    CHECK(rsa_decrypt(&kwz_key, sig, dec) == UGOMEMO_OK);
    CHECK(rsa_verify_signature(&kwz_key, digest, dec) != UGOMEMO_OK);
}

// ---- synthetic PPM ----

// One blank keyframe, no audio. Returns a malloc'd buffer.
static u8 *make_ppm(size_t *size_out, u16 frame_count) {
    size_t table = (size_t)frame_count * 4;
    size_t frame_size = 1 + 96;                       // header + line encodings, all lines empty
    size_t anim_size = 8 + table + frame_size * frame_count;
    size_t sfx_start = 0x6A0 + anim_size;
    size_t sound_header = (sfx_start + frame_count + 3) & ~(size_t)3;
    size_t bgm = 4 + 16;                              // audio header + 16 bytes of ADPCM
    size_t size = sound_header + 0x20 + bgm + 128 + 16;
    u8 *d = (u8 *)calloc(size, 1);

    memcpy(d, "PARA", 4);
    put32(d + 4, (u32)anim_size);
    put32(d + 8, (u32)bgm);
    put16(d + 12, (u16)(frame_count - 1));
    put16(d + 14, 0x24);
    d[0x14] = 'A'; d[0x2A] = 'B'; d[0x40] = 'C';      // root / parent / current names
    memset(d + 0x66 + 3, '0', 13);                    // parent filename body
    memset(d + 0x78 + 3, '0', 13);                    // current filename body
    put16(d + 0x6A0, (u16)table);
    for (u16 i = 0; i < frame_count; i++) {
        put32(d + 0x6A8 + i * 4, (u32)(frame_size * i));
        d[0x6A8 + table + frame_size * i] = (i == 0) ? 0x83 : 0x03;  // keyframe first, then diffs; white paper
    }
    put32(d + sound_header, (u32)bgm);
    d[sound_header + 16] = 3;
    for (size_t i = 0; i < 16; i++) d[sound_header + 0x20 + 4 + i] = (u8)(i * 37);
    *size_out = size;
    return d;
}

static void exercise_ppm(ppm_ctx *c) {
    static u8 l1[PPM_LAYER_SIZE], l2[PPM_LAYER_SIZE], p1[PPM_LAYER_SIZE], p2[PPM_LAYER_SIZE];
    static rgb24_pixel out[PPM_LAYER_SIZE];
    memset(p1, 0, sizeof(p1));
    memset(p2, 0, sizeof(p2));
    for (uint i = 0; i < ppm_get_frame_count(c); i++) {
        ppm_decode_frame(c, i, out, p1, p2, l1, l2);
        memcpy(p1, l1, sizeof(l1));
        memcpy(p2, l2, sizeof(l2));
    }
    for (int t = -1; t < 5; t++) { u32 n = 0; ugomemo_free(ppm_decode_track_alloc(c, t, &n)); }
    ugomemo_free(ppm_decode_frame_alloc(c, 0));
}

static void test_ppm(void) {
    size_t size;
    u8 *d = make_ppm(&size, 3);

    ppm_ctx *c = ppm_open_mem(d, size);
    CHECK(c != NULL);
    if (c) {
        CHECK(ppm_get_frame_count(c) == 3);
        CHECK(strcmp(ppm_get_current_username(c), "C") == 0);
        CHECK(strcmp(ppm_get_root_username(c), "A") == 0);
        CHECK(ppm_get_timestamp(c) == 946684800ULL);
        CHECK(ppm_get_signature_valid(c) == false);
        CHECK(ppm_get_track_size(c, 0) == 20);

        rgb24_pixel *px = ppm_decode_frame_alloc(c, 2);
        CHECK(px != NULL);
        if (px) CHECK(px[0].red == 0xFF && px[PPM_LAYER_SIZE - 1].blue == 0xFF);
        ugomemo_free(px);
        CHECK(ppm_decode_frame_alloc(c, 3) == NULL);

        u32 n = 0;
        i16 *audio = ppm_decode_track_alloc(c, 0, &n);
        CHECK(audio != NULL && n == 32);
        ugomemo_free(audio);
        CHECK(ppm_decode_track_alloc(c, 1, &n) == NULL);
        ppm_close(c);
    }

    // Every truncation and a sweep of single-byte corruptions must be handled cleanly
    for (size_t cut = 0; cut < size; cut += (cut < 0x700 ? 1 : 7)) {
        ppm_ctx *t = ppm_open_mem(d, cut);
        if (t) { exercise_ppm(t); ppm_close(t); }
    }
    for (size_t pos = 0; pos < size; pos++) {
        if (pos >= 0xA0 && pos < 0x6A0) continue;     // thumbnail, not interpreted
        u8 saved = d[pos];
        for (int k = 0; k < 2; k++) {
            d[pos] = k ? 0xFF : (u8)(saved ^ 0x80);
            ppm_ctx *t = ppm_open_mem(d, size);
            if (t) { exercise_ppm(t); ppm_close(t); }
        }
        d[pos] = saved;
    }

    CHECK(ppm_open_mem(NULL, 10) == NULL);
    CHECK(ppm_open_mem(d, 0) == NULL);
    CHECK(ppm_open(NULL) == NULL);
    CHECK(ppm_open("/nonexistent/ugomemo-test") == NULL);
    ppm_close(NULL);
    free(d);
}

// ---- synthetic KWZ ----

static size_t put_section(u8 *d, size_t pos, const char *magic, u8 type, u32 size) {
    memcpy(d + pos, magic, 3);
    d[pos + 3] = type;
    put32(d + pos + 4, size);
    return pos + 8;
}

// frame_count frames; layer A of frame 0 is one type-1 tile stream, the rest are empty.
static u8 *make_kwz(size_t *size_out, u16 frame_count) {
    size_t layer = 2400;                              // 1200 tiles * 16 bits (type 1 + 13-bit index)
    size_t kmc_data = layer;
    size_t audio = 64;
    size_t size = 8 + 204 + 8 + (size_t)frame_count * 28 + 8 + 4 + kmc_data + 8 + 28 + audio + 256;
    u8 *d = (u8 *)calloc(size + 8, 1);
    size_t pos, body;

    // KFH
    pos = put_section(d, 0, "KFH", 0x14, 204);
    body = pos;
    d[body + 16 + 30] = 'R'; d[body + 16 + 52] = 'P'; d[body + 16 + 74] = 'C';
    memset(d + body + 112, 'a', 28 * 3);              // three filenames
    put16(d + body + 196, frame_count);
    put32(d + body, get_crc32(d + body + 4, 200));
    pos += 204;

    // KMI
    pos = put_section(d, pos, "KMI", 0x05, (u32)frame_count * 28);
    for (u16 i = 0; i < frame_count; i++) {
        u8 *e = d + pos + (size_t)i * 28;
        put32(e, 0x100 | (i == 0 ? 0x70 : 0));        // white paper, layer A colour 1 = black; frame 0 is not a diff
        put16(e + 4, i == 0 ? (u16)layer : 0);
    }
    pos += (size_t)frame_count * 28;

    // KMC: tile type 1 with line index 1 for every tile -> bits 001 + 13-bit index
    pos = put_section(d, pos, "KMC", 0x02, (u32)(4 + kmc_data));
    for (size_t i = 0; i < 1200; i++) put16(d + pos + 4 + i * 2, (u16)(1 | (1 << 3)));
    put32(d + pos, get_crc32(d + pos + 4, kmc_data));
    pos += 4 + kmc_data;

    // KSN
    pos = put_section(d, pos, "KSN", 0x01, (u32)(28 + audio));
    put32(d + pos + 4, (u32)audio);                   // BGM size
    for (size_t i = 0; i < audio; i++) d[pos + 28 + i] = (u8)(i * 29 + 3);
    put32(d + pos + 24, get_crc32(d + pos + 28, audio));
    pos += 28 + audio;

    *size_out = pos + 256;
    return d;
}

static void exercise_kwz(kwz_ctx *c) {
    static u8 l[3][KWZ_LAYER_SIZE], q[3][KWZ_LAYER_SIZE];
    static rgb24_pixel out[KWZ_LAYER_SIZE];
    memset(q, 0, sizeof(q));
    for (uint i = 0; i < kwz_get_frame_count(c); i++) {
        kwz_decode_frame(c, i, out, q[0], q[1], q[2], l[0], l[1], l[2]);
        memcpy(q, l, sizeof(l));
    }
    for (int t = -1; t < 6; t++) { u32 n = 0; ugomemo_free(kwz_decode_track_alloc(c, t, 0, &n)); }
    { u32 n = 0; ugomemo_free(kwz_decode_track_alloc(c, 0, -1, &n)); }
}

static void test_kwz(void) {
    size_t size;
    u8 *d = make_kwz(&size, 2);

    kwz_ctx *c = kwz_open_mem(d, size);
    CHECK(c != NULL);
    if (c) {
        CHECK(kwz_get_frame_count(c) == 2);
        CHECK(strcmp(kwz_get_current_username(c), "C") == 0);
        CHECK(kwz_get_creation_timestamp(c) == 946684800ULL);
        // Only the "no KTN section" notice is expected
        for (u32 i = 0; i < kwz_get_error_count(c); i++) {
            int severity = -1;
            CHECK(kwz_get_error(c, i, &severity) != NULL && severity == UGOMEMO_SEVERITY_NOTICE);
        }
        CHECK(kwz_get_signature_valid(c) == false);

        // Line 1 is {0,0,0,0,0,0,1,0}: pixel 6 of every 8 is layer A colour 1 (black), the rest paper
        rgb24_pixel *px = kwz_decode_frame_alloc(c, 0);
        CHECK(px != NULL);
        if (px) {
            CHECK(px[0].red == 0xFF && px[6].red == 0x14 && px[7].red == 0xFF);
            CHECK(px[KWZ_LAYER_SIZE - 2].red == 0x14);
        }
        ugomemo_free(px);

        // Frame 1 is a diff with empty layers: identical picture
        px = kwz_decode_frame_alloc(c, 1);
        CHECK(px != NULL && px[6].red == 0x14);
        ugomemo_free(px);
        CHECK(kwz_decode_frame_alloc(c, 2) == NULL);

        u32 n = 0;
        i16 *audio = kwz_decode_track_alloc(c, 0, 0, &n);
        CHECK(audio != NULL && n >= 64 * 2 && n <= 64 * 4);
        ugomemo_free(audio);
        CHECK(kwz_decode_track_alloc(c, 1, 0, &n) == NULL);
        CHECK(kwz_decode_track_alloc(c, 9, 0, &n) == NULL);
        kwz_close(c);
    }

    for (size_t cut = 0; cut < size; cut += (cut < 300 ? 1 : 5)) {
        kwz_ctx *t = kwz_open_mem(d, cut);
        if (t) { exercise_kwz(t); kwz_close(t); }
    }
    for (size_t pos = 0; pos < size - 256; pos++) {
        if (pos > 600 && pos < size - 256 - 110 && pos % 9) continue;   // thin out the KMC body
        u8 saved = d[pos];
        for (int k = 0; k < 2; k++) {
            d[pos] = k ? 0xFF : (u8)(saved ^ 0x80);
            kwz_ctx *t = kwz_open_mem(d, size);
            if (t) { exercise_kwz(t); kwz_close(t); }
        }
        d[pos] = saved;
    }

    CHECK(kwz_open_mem(NULL, 10) == NULL);
    CHECK(kwz_open(NULL) == NULL);
    CHECK(kwz_open("/nonexistent/ugomemo-test") == NULL);
    kwz_close(NULL);
    free(d);
}

// ---- file I/O ----

static void test_io(void) {
    // A read that comes up short used to free the buffer twice. sysfs files
    // report 4096 bytes and return fewer; skipped where there is no such file.
    const char *short_read = "/sys/kernel/mm/transparent_hugepage/enabled";
    FILE *f = fopen(short_read, "rb");
    if (f) {
        fclose(f);
        CHECK(kwz_open(short_read) == NULL);
        CHECK(ppm_open(short_read) == NULL);
    }
    CHECK(kwz_open("/") == NULL);
    CHECK(strcmp(ugomemo_version(), UGOMEMO_VERSION) == 0);

    // A truncated gzip stream is an error, not a crash
    static const u8 bad_gzip[] = { 0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x01 };
    CHECK(ppm_open_mem(bad_gzip, sizeof(bad_gzip)) == NULL);
    CHECK(kwz_open_mem(bad_gzip, sizeof(bad_gzip)) == NULL);
}

// ---- other formats ----

static void test_other_formats(void) {
    u8 d[64];
    nbf_file nbf;
    npf_file npf;
    static rgb24_pixel out[NBF_WIDTH * NBF_HEIGHT];

    memset(d, 0, sizeof(d));
    memcpy(d, "UGAR", 4);

    // palette + image lengths that wrap a 32-bit sum
    put32(d + 8, 0xFFFFFFF0);
    put32(d + 12, 0x20);
    CHECK(nbf_parse(d, sizeof(d), &nbf) != UGOMEMO_OK);
    CHECK(npf_parse(d, sizeof(d), &npf) != UGOMEMO_OK);

    // valid header, image far smaller than a full frame: decode must refuse
    put32(d + 8, 4);
    put32(d + 12, 8);
    CHECK(nbf_parse(d, sizeof(d), &nbf) == UGOMEMO_OK);
    CHECK(nbf_decode(&nbf, out) != UGOMEMO_OK);
}

int main(void) {
    test_hashes();
    test_modexp();
    test_ppm();
    test_kwz();
    test_io();
    test_other_formats();

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
