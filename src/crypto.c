#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <ugomemo.h>

// Self-contained SHA-1, SHA-256, CRC32 and RSA (modular exponentiation), so
// the library has no dependency on OpenSSL or GMP. None of this is constant
// time: do not use rsa_encrypt() where a private key must be protected from
// timing side channels.

// ---- SHA-256 ----

static const u32 SHA256_K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROTR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
#define ROTL32(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

static void sha256_block(u32 *h, const u8 *p) {
    u32 w[64], a, b, c, d, e, f, g, hh, t1, t2;

    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) | ((u32)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ROTR32(w[i - 15], 7) ^ ROTR32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ROTR32(w[i - 2], 17) ^ ROTR32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (int i = 0; i < 64; i++) {
        t1 = hh + (ROTR32(e, 6) ^ ROTR32(e, 11) ^ ROTR32(e, 25)) + ((e & f) ^ (~e & g)) + SHA256_K[i] + w[i];
        t2 = (ROTR32(a, 2) ^ ROTR32(a, 13) ^ ROTR32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

static void sha1_block(u32 *h, const u8 *p) {
    u32 w[80], a, b, c, d, e, f, k, t;

    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) | ((u32)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = ROTL32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
    for (int i = 0; i < 80; i++) {
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else             { f = b ^ c ^ d;                   k = 0xCA62C1D6; }
        t = ROTL32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROTL32(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

// Shared Merkle-Damgard driver: both hashes use 64-byte blocks and a 64-bit
// big-endian bit length.
static void md_hash(void (*block)(u32 *, const u8 *), u32 *h, const u8 *data, size_t len) {
    u8 tail[128];
    size_t full = len / 64, rem = len % 64, tail_len;
    u64 bits = (u64)len * 8;

    for (size_t i = 0; i < full; i++) block(h, data + i * 64);

    memset(tail, 0, sizeof(tail));
    if (rem) memcpy(tail, data + full * 64, rem);
    tail[rem] = 0x80;
    tail_len = (rem < 56) ? 64 : 128;
    for (int i = 0; i < 8; i++) tail[tail_len - 1 - i] = (u8)(bits >> (8 * i));
    block(h, tail);
    if (tail_len == 128) block(h, tail + 64);
}

void sha256_hash(u8 *data, size_t data_len, u8 *digest) {
    u32 h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    md_hash(sha256_block, h, data, data_len);
    for (int i = 0; i < 8; i++) {
        digest[i * 4] = (u8)(h[i] >> 24); digest[i * 4 + 1] = (u8)(h[i] >> 16);
        digest[i * 4 + 2] = (u8)(h[i] >> 8); digest[i * 4 + 3] = (u8)h[i];
    }
}

void sha1_hash(u8 *data, size_t data_len, u8 *digest) {
    u32 h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    md_hash(sha1_block, h, data, data_len);
    for (int i = 0; i < 5; i++) {
        digest[i * 4] = (u8)(h[i] >> 24); digest[i * 4 + 1] = (u8)(h[i] >> 16);
        digest[i * 4 + 2] = (u8)(h[i] >> 8); digest[i * 4 + 3] = (u8)h[i];
    }
}

// ---- CRC32 (IEEE 802.3, same as zlib's crc32) ----

u32 get_crc32(u8 *buffer, size_t length) {
    static u32 table[256];
    static bool table_ready = false;
    u32 crc = 0xFFFFFFFF;

    if (!table_ready) {
        // Racing initialisers all write the same values, so this is thread safe in practice
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        table_ready = true;
    }

    for (size_t i = 0; i < length; i++)
        crc = table[(crc ^ buffer[i]) & 0xFF] ^ (crc >> 8);

    return crc ^ 0xFFFFFFFF;
}

// ---- Big number modular exponentiation (Montgomery, 32-bit limbs) ----

#define BN_MAX_LIMBS 128  // up to 4096-bit moduli

// Loads big-endian bytes into little-endian limbs. Fails if the value needs more than n limbs.
static int bn_load(u32 *out, size_t n, const u8 *in, size_t len) {
    while (len > 0 && in[0] == 0) { in++; len--; }
    if (len > n * 4) return 1;
    memset(out, 0, n * sizeof(u32));
    for (size_t i = 0; i < len; i++)
        out[i / 4] |= (u32)in[len - 1 - i] << (8 * (i % 4));
    return 0;
}

static int bn_cmp(const u32 *a, const u32 *b, size_t n) {
    for (size_t i = n; i-- > 0;) {
        if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    }
    return 0;
}

static void bn_sub(u32 *a, const u32 *b, size_t n) {
    u64 borrow = 0;
    for (size_t i = 0; i < n; i++) {
        u64 d = (u64)a[i] - b[i] - borrow;
        a[i] = (u32)d;
        borrow = (d >> 32) & 1;
    }
}

// r = 2r mod m
static void bn_double_mod(u32 *r, const u32 *m, size_t n) {
    u32 carry = 0;
    for (size_t i = 0; i < n; i++) {
        u32 next = r[i] >> 31;
        r[i] = (r[i] << 1) | carry;
        carry = next;
    }
    if (carry || bn_cmp(r, m, n) >= 0) bn_sub(r, m, n);
}

// out = a * b * R^-1 mod m, where R = 2^(32n). out may alias a or b.
static void bn_montmul(u32 *out, const u32 *a, const u32 *b, const u32 *m, u32 m0inv, size_t n) {
    u32 t[BN_MAX_LIMBS + 2];
    memset(t, 0, (n + 2) * sizeof(u32));

    for (size_t i = 0; i < n; i++) {
        u64 uv, c = 0;
        for (size_t j = 0; j < n; j++) {
            uv = (u64)t[j] + (u64)a[j] * b[i] + c;
            t[j] = (u32)uv;
            c = uv >> 32;
        }
        uv = (u64)t[n] + c;
        t[n] = (u32)uv;
        t[n + 1] = (u32)(uv >> 32);

        u32 q = t[0] * m0inv;
        uv = (u64)t[0] + (u64)q * m[0];
        c = uv >> 32;
        for (size_t j = 1; j < n; j++) {
            uv = (u64)t[j] + (u64)q * m[j] + c;
            t[j - 1] = (u32)uv;
            c = uv >> 32;
        }
        uv = (u64)t[n] + c;
        t[n - 1] = (u32)uv;
        t[n] = t[n + 1] + (u32)(uv >> 32);
    }

    if (t[n] || bn_cmp(t, m, n) >= 0) bn_sub(t, m, n);
    memcpy(out, t, n * sizeof(u32));
}

// out (out_len bytes, big-endian, zero padded) = base^exp mod mod.
// The modulus must be odd, and base must be smaller than the modulus.
static int bn_modexp(const u8 *base, size_t base_len, const u8 *exp, size_t exp_len,
                     const u8 *mod, size_t mod_len, u8 *out, size_t out_len) {
    u32 m[BN_MAX_LIMBS], x[BN_MAX_LIMBS], acc[BN_MAX_LIMBS], r2[BN_MAX_LIMBS], one[BN_MAX_LIMBS];
    size_t n;
    u32 m0inv;

    while (mod_len > 0 && mod[0] == 0) { mod++; mod_len--; }
    if (mod_len == 0 || mod_len > BN_MAX_LIMBS * 4) return UGOMEMO_INPUT_ERROR;
    if ((mod[mod_len - 1] & 1) == 0) return UGOMEMO_INPUT_ERROR;
    if (mod_len > out_len) return UGOMEMO_INPUT_ERROR;
    n = (mod_len + 3) / 4;

    bn_load(m, n, mod, mod_len);
    if (bn_load(x, n, base, base_len) != 0 || bn_cmp(x, m, n) >= 0) return UGOMEMO_INPUT_ERROR;

    // -m^-1 mod 2^32 by Newton iteration (m is odd)
    m0inv = m[0];
    for (int i = 0; i < 5; i++) m0inv *= 2 - m[0] * m0inv;
    m0inv = (u32)0 - m0inv;

    // acc = R mod m, r2 = R^2 mod m
    memset(acc, 0, n * sizeof(u32));
    acc[0] = 1;
    if (bn_cmp(acc, m, n) >= 0) acc[0] = 0;  // modulus of 1
    for (size_t i = 0; i < n * 32; i++) bn_double_mod(acc, m, n);
    memcpy(r2, acc, n * sizeof(u32));
    for (size_t i = 0; i < n * 32; i++) bn_double_mod(r2, m, n);

    bn_montmul(x, x, r2, m, m0inv, n);  // to Montgomery form

    while (exp_len > 0 && exp[0] == 0) { exp++; exp_len--; }
    for (size_t i = 0; i < exp_len; i++) {
        for (int bit = 7; bit >= 0; bit--) {
            bn_montmul(acc, acc, acc, m, m0inv, n);
            if ((exp[i] >> bit) & 1) bn_montmul(acc, acc, x, m, m0inv, n);
        }
    }

    memset(one, 0, n * sizeof(u32));
    one[0] = 1;
    bn_montmul(acc, acc, one, m, m0inv, n);  // out of Montgomery form

    memset(out, 0, out_len);
    for (size_t i = 0; i < n * 4 && i < out_len; i++)
        out[out_len - 1 - i] = (u8)(acc[i / 4] >> (8 * (i % 4)));

    return UGOMEMO_OK;
}

// ---- RSA ----

static const u8 RSA_PUBLIC_EXPONENT[3] = { 0x01, 0x00, 0x01 };  // 65537

// Public-key operation on a signature. A signature that is not smaller than
// the modulus is invalid: the output is zeroed and an error returned.
int rsa_decrypt(const ugomemo_rsa_key *key, const u8 *sig_data, u8 *decrypted_out) {
    int res = bn_modexp(sig_data, key->signature_size, RSA_PUBLIC_EXPONENT, sizeof(RSA_PUBLIC_EXPONENT),
                        key->modulus, key->modulus_size, decrypted_out, key->signature_size);
    if (res != UGOMEMO_OK) memset(decrypted_out, 0, key->signature_size);
    return res;
}

int rsa_encrypt(const ugomemo_rsa_key *key, const u8 *plaintext, u8 *signature_out) {
    int res;
    if (key->private_exponent == NULL) return UGOMEMO_INPUT_ERROR;
    res = bn_modexp(plaintext, key->signature_size, key->private_exponent, key->private_exponent_size,
                    key->modulus, key->modulus_size, signature_out, key->signature_size);
    if (res != UGOMEMO_OK) memset(signature_out, 0, key->signature_size);
    return res;
}

int rsa_verify_signature(const ugomemo_rsa_key *key, const u8 *hash, const u8 *decrypted_signature) {
    size_t ps = key->padding_start;
    size_t asn_offset = ps + 1;
    size_t hash_offset = asn_offset + key->asn_header_size;

    if (decrypted_signature[0] != 0x00) return UGOMEMO_SIGNATURE_ERROR_1;
    if (decrypted_signature[1] != 0x01) return UGOMEMO_SIGNATURE_ERROR_1;

    for (size_t i = 2; i < ps; i++) {
        if (decrypted_signature[i] != 0xFF) return UGOMEMO_SIGNATURE_ERROR_1;
    }

    if (decrypted_signature[ps] != 0x00) return UGOMEMO_SIGNATURE_ERROR_1;

    if (memcmp(key->asn_header, decrypted_signature + asn_offset, key->asn_header_size) != 0)
        return UGOMEMO_SIGNATURE_ERROR_1;

    if (memcmp(hash, decrypted_signature + hash_offset, key->hash_size) != 0)
        return UGOMEMO_SIGNATURE_ERROR_2;

    return UGOMEMO_OK;
}

void rsa_create_pkcs1_padding(const ugomemo_rsa_key *key, const u8 *hash, u8 *padded_out) {
    size_t ps = key->padding_start;
    size_t asn_offset = ps + 1;
    size_t hash_offset = asn_offset + key->asn_header_size;

    padded_out[0] = 0x00;
    padded_out[1] = 0x01;

    for (size_t i = 2; i < ps; i++) {
        padded_out[i] = 0xFF;
    }

    padded_out[ps] = 0x00;
    memcpy(padded_out + asn_offset, key->asn_header, key->asn_header_size);
    memcpy(padded_out + hash_offset, hash, key->hash_size);
}

// Generate an RSA signature over file_data using the given key.
// use_sha256: true for KWZ (SHA-256), false for PPM (SHA-1).
int rsa_generate_signature(const ugomemo_rsa_key *key, const u8 *file_data, size_t file_size,
                           u8 *signature_out, bool use_sha256) {
    u8 hash[SHA256_SIZE];  // big enough for both SHA-256 and SHA-1
    u8 *padded = (u8 *)calloc(key->signature_size, 1);
    if (!padded) return UGOMEMO_MEMORY_ERROR;

    if (use_sha256)
        sha256_hash((u8*)file_data, file_size, hash);
    else
        sha1_hash((u8*)file_data, file_size, hash);

    rsa_create_pkcs1_padding(key, hash, padded);
    int res = rsa_encrypt(key, padded, signature_out);

    free(padded);
    return res;
}

// ---- DER public key loading (SubjectPublicKeyInfo, RSA) ----

// Reads one DER tag + length. On success *pos is at the start of the content.
static int der_read(const u8 *d, size_t size, size_t *pos, u8 tag, size_t *len) {
    size_t p = *pos, l;
    if (p + 2 > size || d[p] != tag) return 1;
    l = d[p + 1];
    p += 2;
    if (l & 0x80) {
        size_t count = l & 0x7F;
        if (count == 0 || count > 4 || count > size - p) return 1;
        l = 0;
        for (size_t i = 0; i < count; i++) l = (l << 8) | d[p++];
    }
    if (l > size - p) return 1;
    *pos = p;
    *len = l;
    return 0;
}

int ugomemo_rsa_key_load_public_der(const char *path, ugomemo_rsa_key *key) {
    u8 buf[4096];
    size_t size, pos = 0, len;

    FILE *f = fopen(path, "rb");
    if (!f) return UGOMEMO_INPUT_ERROR;
    size = fread(buf, 1, sizeof(buf), f);
    fclose(f);

    // SEQUENCE { SEQUENCE algorithm, BIT STRING { SEQUENCE { INTEGER n, INTEGER e } } }
    if (der_read(buf, size, &pos, 0x30, &len)) return UGOMEMO_INPUT_ERROR;
    if (der_read(buf, size, &pos, 0x30, &len)) return UGOMEMO_INPUT_ERROR;
    pos += len;  // algorithm identifier is not inspected
    if (der_read(buf, size, &pos, 0x03, &len) || len < 1) return UGOMEMO_INPUT_ERROR;
    pos += 1;    // unused-bits count
    if (der_read(buf, size, &pos, 0x30, &len)) return UGOMEMO_INPUT_ERROR;
    if (der_read(buf, size, &pos, 0x02, &len) || len == 0) return UGOMEMO_INPUT_ERROR;

    while (len > 1 && buf[pos] == 0) { pos++; len--; }
    key->modulus = (u8 *)malloc(len);
    if (!key->modulus) return UGOMEMO_MEMORY_ERROR;
    memcpy(key->modulus, buf + pos, len);
    key->modulus_size = len;

    return UGOMEMO_OK;
}

void ugomemo_rsa_key_free(ugomemo_rsa_key *key) {
    if (!key) return;
    free(key->modulus);
    free(key->private_exponent);
    free(key->asn_header);
    key->modulus = NULL;
    key->private_exponent = NULL;
    key->asn_header = NULL;
}
