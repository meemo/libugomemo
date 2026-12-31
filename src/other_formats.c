#include <stdlib.h>
#include <string.h>

#include <ugomemo.h>

// Shared UGAR magic for .ugo, .nbf, .npf
static const u8 UGAR_MAGIC[4] = { 'U', 'G', 'A', 'R' };

// XOR cipher key for FS2D .pls/.lst (64 bytes)
static const u8 FS2D_LST_KEY[64] = {
    0xF7, 0x4C, 0x6A, 0x3A, 0xFB, 0x82, 0xA6, 0x37,
    0x6E, 0x11, 0x38, 0xCF, 0xA0, 0xDD, 0x85, 0xC0,
    0xC7, 0x9B, 0xC4, 0xD8, 0xDD, 0x28, 0x8A, 0x87,
    0x53, 0x20, 0xEE, 0xE0, 0x0B, 0xEB, 0x43, 0xA0,
    0xDB, 0x55, 0x0F, 0x75, 0x36, 0x37, 0xEB, 0x35,
    0x6A, 0x34, 0x7F, 0xB5, 0x0F, 0x99, 0xF7, 0xEF,
    0x43, 0x25, 0xCE, 0xA0, 0x29, 0x46, 0xD9, 0xD4,
    0x4D, 0xBB, 0x04, 0x66, 0x68, 0x08, 0xF1, 0xF8,
};

// XOR cipher key for FS3D .lst (61 bytes)
static const u8 FS3D_LST_KEY[61] = {
    0xF7, 0x4C, 0x6A, 0x3A, 0xFB, 0x82, 0xA6, 0x37,
    0x6E, 0x11, 0x38, 0xCF, 0xA0, 0xDD, 0x85, 0xC0,
    0xC7, 0x9B, 0xC4, 0xD8, 0xDD, 0x28, 0x8A, 0x87,
    0x53, 0x20, 0xEE, 0xE0, 0x0B, 0xEB, 0x43, 0xA0,
    0xDB, 0x55, 0x0F, 0x75, 0x36, 0x37, 0xEB, 0x35,
    0x6A, 0x34, 0x7F, 0xB5, 0x0F, 0x99, 0xF7, 0xEF,
    0x43, 0x25, 0xCE, 0xA0, 0x29, 0x46, 0xD9, 0xD4,
    0x4D, 0xBB, 0x04, 0x66, 0x68,
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// .ugo parser
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int ugo_parse(u8 *data, size_t size, ugo_file *out) {
    if (data == NULL || out == NULL || size < 16) return UGOMEMO_INPUT_ERROR;
    if (memcmp(data, UGAR_MAGIC, 4) != 0) return UGOMEMO_INPUT_ERROR;

    out->section_count = read_le32(data, 4);
    out->palette_data_length = read_le32(data, 8);
    out->image_data_length = read_le32(data, 12);

    size_t menu_offset = 16;
    out->menu_data_length = out->palette_data_length;
    // Written so that the u32 lengths cannot wrap where size_t is 32 bits
    if (out->menu_data_length > size - menu_offset) return UGOMEMO_INPUT_ERROR;
    out->menu_data = data + menu_offset;

    size_t embed_offset = menu_offset + out->menu_data_length;
    out->embed_data_length = out->image_data_length;
    if (out->embed_data_length > size - embed_offset)
        out->embed_data_length = size - embed_offset;
    out->embed_data = data + embed_offset;

    return UGOMEMO_OK;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// .nbf parser and decoder
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Convert RGB555 to RGB24
static inline rgb24_pixel rgb555_to_rgb24(u16 color) {
    rgb24_pixel p;
    p.red   = ((color >> 0) & 0x1F) << 3;
    p.green = ((color >> 5) & 0x1F) << 3;
    p.blue  = ((color >> 10) & 0x1F) << 3;
    return p;
}

// The palette holds 16-bit colors; an index is at most 8 bits wide, so a
// count that does not fit the u16 field is capped instead of truncated.
static u16 ugar_color_count(u32 palette_length) {
    u32 count = palette_length / 2;
    return count > 0xFFFF ? 0xFFFF : (u16)count;
}

int nbf_parse(u8 *data, size_t size, nbf_file *out) {
    if (data == NULL || out == NULL || size < 16) return UGOMEMO_INPUT_ERROR;
    if (memcmp(data, UGAR_MAGIC, 4) != 0) return UGOMEMO_INPUT_ERROR;

    out->section_count = read_le32(data, 4);
    out->palette_length = read_le32(data, 8);
    out->image_length = read_le32(data, 12);

    // 64-bit sum: the two u32 lengths must not wrap
    if ((u64)16 + out->palette_length + out->image_length > size) return UGOMEMO_INPUT_ERROR;

    out->palette_data = data + 16;
    out->image_data = data + 16 + out->palette_length;
    out->color_count = ugar_color_count(out->palette_length);

    return UGOMEMO_OK;
}

int nbf_decode(nbf_file *nbf, rgb24_pixel *output) {
    if (nbf == NULL || output == NULL || nbf->image_data == NULL) return UGOMEMO_INPUT_ERROR;
    if (nbf->image_length < NBF_WIDTH * NBF_HEIGHT) return UGOMEMO_INPUT_ERROR;

    for (int i = 0; i < NBF_WIDTH * NBF_HEIGHT; i++) {
        u8 idx = nbf->image_data[i];
        if (idx >= nbf->color_count) {
            output[i] = (rgb24_pixel){0, 0, 0};
        } else {
            u16 color = read_le16(nbf->palette_data, idx * 2);
            output[i] = rgb555_to_rgb24(color);
        }
    }
    return UGOMEMO_OK;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// .npf parser and decoder
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int npf_parse(u8 *data, size_t size, npf_file *out) {
    if (data == NULL || out == NULL || size < 16) return UGOMEMO_INPUT_ERROR;
    if (memcmp(data, UGAR_MAGIC, 4) != 0) return UGOMEMO_INPUT_ERROR;

    out->section_count = read_le32(data, 4);
    out->palette_length = read_le32(data, 8);
    out->image_length = read_le32(data, 12);

    // 64-bit sum: the two u32 lengths must not wrap
    if ((u64)16 + out->palette_length + out->image_length > size) return UGOMEMO_INPUT_ERROR;

    out->palette_data = data + 16;
    out->image_data = data + 16 + out->palette_length;
    out->color_count = ugar_color_count(out->palette_length);

    // Infer dimensions from image data length (each byte = 2 pixels)
    if (out->image_length > 0x100000) return UGOMEMO_INPUT_ERROR;
    u32 total_pixels = out->image_length * 2;
    out->width = 0;
    out->height = 0;

    if (total_pixels == 32 * 32) {
        out->width = 32; out->height = 32;
    } else if (total_pixels == 64 * 48) {
        out->width = 64; out->height = 48;
    } else if (total_pixels == 256 * 192) {
        out->width = 256; out->height = 192;
    } else {
        for (int w = 256; w >= 8; w /= 2) {
            if (total_pixels % w == 0) {
                out->width = w;
                out->height = total_pixels / w;
                break;
            }
        }
    }

    // No image data, or a pixel count that is not a multiple of 8
    if (out->width == 0 || out->height == 0) return UGOMEMO_INPUT_ERROR;

    return UGOMEMO_OK;
}

// Color of one 4-bit NPF pixel: index 0 is transparent and an index past the
// palette has no color, both come out black (as nbf_decode() does).
static rgb24_pixel npf_pixel(const npf_file *npf, u8 idx) {
    if (idx == 0 || idx >= npf->color_count) return (rgb24_pixel){0, 0, 0};
    return rgb555_to_rgb24(read_le16(npf->palette_data, (size_t)idx * 2));
}

int npf_decode(npf_file *npf, rgb24_pixel *output) {
    int pixel = 0;
    int total;

    if (npf == NULL || output == NULL || npf->image_data == NULL) return UGOMEMO_INPUT_ERROR;
    if (npf->width <= 0 || npf->height <= 0) return UGOMEMO_INPUT_ERROR;
    // Every output pixel must come from the image data (2 pixels per byte)
    if ((u64)npf->width * (u64)npf->height > (u64)npf->image_length * 2) return UGOMEMO_INPUT_ERROR;
    total = npf->width * npf->height;

    for (u32 i = 0; i < npf->image_length && pixel < total; i++) {
        u8 byte = npf->image_data[i];
        // Nibbles reversed: high nibble = pixel #1, low nibble = pixel #2
        u8 idx1 = byte >> 4;
        u8 idx2 = byte & 0x0F;

        if (pixel < total) output[pixel++] = npf_pixel(npf, idx1);
        if (pixel < total) output[pixel++] = npf_pixel(npf, idx2);
    }
    return UGOMEMO_OK;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FS2D .pls/.lst XOR cipher
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int fs2d_lst_decrypt(u8 *data, size_t size, u8 **output, size_t *output_len) {
    if (data == NULL || output == NULL || output_len == NULL || size < 2) return UGOMEMO_INPUT_ERROR;

    size_t data_len = size - 2;
    u8 *decrypted = (u8 *) calloc(data_len + 1, sizeof(u8));
    if (decrypted == NULL) return UGOMEMO_MEMORY_ERROR;

    for (size_t i = 0; i < data_len; i++) {
        decrypted[i] = data[i] ^ FS2D_LST_KEY[i % 64];
    }
    decrypted[data_len] = '\0';

    size_t content_len = data_len;
    while (content_len > 0 && decrypted[content_len - 1] == '\0')
        content_len--;

    *output = decrypted;
    *output_len = content_len;
    return UGOMEMO_OK;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FS3D .lst XOR cipher
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int fs3d_lst_decrypt(u8 *data, size_t size, u8 **output, size_t *output_len) {
    if (data == NULL || output == NULL || output_len == NULL || size < 6) return UGOMEMO_INPUT_ERROR;

    size_t data_len = size - 6;
    u8 *decrypted = (u8 *) calloc(data_len + 2, sizeof(u8));
    if (decrypted == NULL) return UGOMEMO_MEMORY_ERROR;

    for (size_t i = 0; i < data_len; i++) {
        decrypted[i] = data[6 + i] ^ FS3D_LST_KEY[i % 61];
    }
    decrypted[data_len] = '\0';

    size_t content_len = data_len;
    while (content_len > 0 && decrypted[content_len - 1] == '\0')
        content_len--;

    *output = decrypted;
    *output_len = content_len;
    return UGOMEMO_OK;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// .kwzpcf parser
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int kwzpcf_parse(u8 *data, size_t size, kwzpcf_file *out) {
    size_t pos = 0;
    int capacity = 16;

    if (data == NULL || out == NULL) return UGOMEMO_INPUT_ERROR;

    out->entry_count = 0;
    out->entries = (kwzpcf_entry *) calloc(capacity, sizeof(kwzpcf_entry));
    if (out->entries == NULL) return UGOMEMO_MEMORY_ERROR;

    while (size - pos >= 8) {
        u8 *magic = data + pos;
        u32 section_size = read_le32(data, pos + 4);
        pos += 8;

        if (section_size > size - pos) break;

        if (out->entry_count >= capacity) {
            capacity *= 2;
            kwzpcf_entry *new_entries = realloc(out->entries, capacity * sizeof(kwzpcf_entry));
            if (new_entries == NULL) {
                kwzpcf_free(out);
                return UGOMEMO_MEMORY_ERROR;
            }
            out->entries = new_entries;
        }

        kwzpcf_entry *e = &out->entries[out->entry_count];
        memset(e, 0, sizeof(kwzpcf_entry));

        if (memcmp(magic, "KPCF", 4) == 0) {
            // A KPCF section starts with a 512-byte URL field; one too short
            // to hold it is skipped instead of yielding an entry with no URL.
            if (section_size < 512) {
                pos += section_size;
                continue;
            }
            e->is_cert = false;
            e->url = (char *) calloc(513, sizeof(char));
            if (e->url == NULL) {
                kwzpcf_free(out);
                return UGOMEMO_MEMORY_ERROR;
            }
            memcpy(e->url, data + pos, 512);
            e->data = data + pos + 512;
            e->data_size = section_size - 512;
        } else if (memcmp(magic, "KDER", 4) == 0) {
            e->is_cert = true;
            e->url = NULL;
            e->data = data + pos;
            e->data_size = section_size;
        } else {
            pos += section_size;
            continue;
        }

        out->entry_count++;
        pos += section_size;
    }

    return UGOMEMO_OK;
}

// Safe to call twice: the struct is left empty
void kwzpcf_free(kwzpcf_file *f) {
    if (f == NULL) return;
    if (f->entries != NULL) {
        for (int i = 0; i < f->entry_count; i++) {
            free(f->entries[i].url);
        }
        free(f->entries);
    }
    f->entries = NULL;
    f->entry_count = 0;
}
