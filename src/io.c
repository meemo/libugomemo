#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <ugomemo.h>

#ifndef UGOMEMO_NO_ZLIB
#include <zlib.h>
#endif

// Home of the file data interaction abstraction

// Upper bound for gzip-decompressed input. Real files top out around 5MiB.
#define UGOMEMO_MAX_DECOMPRESSED_SIZE (256 * 1024 * 1024)

u8 read_le8(u8 *buf, size_t pos) {
    return buf[pos];
}

u16 read_le16(u8 *buf, size_t pos) {
    return (u16)buf[pos] | ((u16)buf[pos + 1] << 8);
}

u32 read_le32(u8 *buf, size_t pos) {
    return ((u32)buf[pos + 0] <<  0) | ((u32)buf[pos + 1] << 8) |
           ((u32)buf[pos + 2] << 16) | ((u32)buf[pos + 3] << 24);
}

u32 read_be32(u8 *buf, size_t pos) {
    return ((u32)buf[pos] << 24) | ((u32)buf[pos + 1] << 16) |
           ((u32)buf[pos + 2] << 8) | ((u32)buf[pos + 3]);
}

#ifdef UGOMEMO_NO_ZLIB
// Built without zlib: gzip-compressed input has to be decompressed by the caller.
int decompress_buffer(u8 *input, size_t input_len, u8 **output, size_t *output_len) {
    (void)input; (void)input_len; (void)output_len;
    if (output) *output = NULL;
    return UGOMEMO_INPUT_ERROR;
}
#else
int decompress_buffer(u8 *input, size_t input_len, u8 **output, size_t *output_len) {
    int ret;

    if (output) *output = NULL;
    if (!input || !output || !output_len || !input_len) {
        return UGOMEMO_INPUT_ERROR;
    }

    // Initialize with a reasonable buffer size
    size_t initial_size = input_len < UGOMEMO_MAX_DECOMPRESSED_SIZE / 5 ? input_len * 5 : UGOMEMO_MAX_DECOMPRESSED_SIZE;
    *output = calloc(1, initial_size);
    if (!*output) {
        return UGOMEMO_MEMORY_ERROR;
    }

    z_stream strm = {0};

    // Only this library's own error codes leave this function, never zlib's
    if ((ret = inflateInit2(&strm, 16 + MAX_WBITS)) != Z_OK) {
        free(*output);
        *output = NULL;
        return ret == Z_MEM_ERROR ? UGOMEMO_MEMORY_ERROR : UGOMEMO_INTERNAL_ERROR;
    }

    strm.next_in = (Bytef *)input;
    strm.avail_in = input_len;
    strm.next_out = *output;
    strm.avail_out = initial_size;

    while (1) {
        ret = inflate(&strm, Z_NO_FLUSH);

        if (ret == Z_STREAM_END) {
            break;
        }

        // Corrupt gzip stream errors handled here
        if (ret != Z_OK) {
            inflateEnd(&strm);
            free(*output);
            *output = NULL;
            ERROR("gzip decompression error, ret=%d\n", ret);
            return UGOMEMO_INPUT_ERROR;
        }

        if (strm.avail_out == 0) {
            // Buffer too small, realloc with double size (bounded: gzip bombs)
            if (initial_size >= UGOMEMO_MAX_DECOMPRESSED_SIZE) {
                inflateEnd(&strm);
                free(*output);
                *output = NULL;
                ERROR("gzip output exceeds %d bytes, refusing\n", UGOMEMO_MAX_DECOMPRESSED_SIZE);
                return UGOMEMO_INPUT_ERROR;
            }
            size_t new_size = initial_size * 2;
            if (new_size > UGOMEMO_MAX_DECOMPRESSED_SIZE) new_size = UGOMEMO_MAX_DECOMPRESSED_SIZE;
            uint8_t *new_buf = realloc(*output, new_size);
            if (!new_buf) {
                inflateEnd(&strm);
                free(*output);
                *output = NULL;
                return UGOMEMO_MEMORY_ERROR;
            }

            strm.next_out = new_buf + (initial_size - strm.avail_out);
            strm.avail_out = new_size - (initial_size - strm.avail_out);
            *output = new_buf;
            initial_size = new_size;
        }
    }

    *output_len = strm.total_out;
    inflateEnd(&strm);
    return UGOMEMO_OK;
}
#endif

int file_init(ugomemo_file **file, char *path, bool writable) {
    int res = UGOMEMO_OK;
    ugomemo_file *init_file;

    init_file = (ugomemo_file *) calloc(1, sizeof(ugomemo_file));
    if (init_file == NULL) {
        ERROR("Failed to allocate memory for file.\n");
        return UGOMEMO_MEMORY_ERROR;
    }

    init_file->path = path;
    init_file->is_writable = writable;
    init_file->current_offset = 0;

    if (writable)
        init_file->file = fopen(init_file->path, "wb");
    else
        init_file->file = fopen(init_file->path, "rb");

    if (!init_file->file) {
        ERROR("Failed to open file: %s\n", init_file->path);
        free(init_file);
        return UGOMEMO_INPUT_ERROR;
    }

    *file = init_file;

    return res;
}

// Inflates file->data in place while it looks like gzip, looping because of
// the double gzip oopsie.
static int file_inflate(ugomemo_file *file) {
    int decompress_count = 0;

    file->was_compressed = false;
    while (file->size >= 2 && file->data[0] == 0x1F && file->data[1] == 0x8B) {
        if (decompress_count >= 10) {
            ERROR("Failed to decompress file after 10 inflates\n");
            return UGOMEMO_INPUT_ERROR;
        }

        u8 *compressed_file_data = file->data;
        file->compressed_size = file->size;
        file->data = NULL;
        int res = decompress_buffer(
            compressed_file_data, file->compressed_size,
            &file->data, &file->size
        );
        free(compressed_file_data);
        if (res != 0 || file->data == NULL) {
            ERROR("Failed to decompress file. res=%d\n", res);
            free(file->data);
            file->data = NULL;
            file->size = 0;
            return res != 0 ? res : UGOMEMO_INPUT_ERROR;
        }
        file->was_compressed = true;
        decompress_count++;
    }

    return UGOMEMO_OK;
}

int file_read(ugomemo_file *file) {
    long end;

    // Nothing to read from: not opened, or already read (the handle is closed after one read)
    if (file == NULL || file->file == NULL) return UGOMEMO_INPUT_ERROR;

    // Get file size
    if (fseek(file->file, 0L, SEEK_END) != 0 || (end = ftell(file->file)) < 0) {
        ERROR("Failed to determine file size\n");
        return UGOMEMO_INPUT_ERROR;
    }
    file->size = (size_t)end;
    fseek(file->file, 0L, SEEK_SET);
    if (file->size == 0) {
        ERROR("File is 0 bytes\n");
        return UGOMEMO_INPUT_ERROR;
    } else if (file->size > UGOMEMO_MAX_DECOMPRESSED_SIZE) {
        ERROR("File is larger than %d bytes, refusing\n", UGOMEMO_MAX_DECOMPRESSED_SIZE);
        file->size = 0;
        return UGOMEMO_INPUT_ERROR;
    }

    // Allocate memory
    file->data = (u8 *) calloc(file->size, sizeof(u8));
    if (file->data == NULL) {
        ERROR("Failed to allocate memory for file\n");
        file->size = 0;
        return UGOMEMO_MEMORY_ERROR;
    }

    // Read file data
    size_t bytes_read = fread(file->data, sizeof(u8), file->size, file->file);
    fclose(file->file);
    file->file = NULL;
    if (bytes_read != file->size) {
        ERROR("Failed to read entire file: got %zu of %zu bytes\n", bytes_read, file->size);
        // file_free() frees data too, so it must not be left dangling here
        free(file->data);
        file->data = NULL;
        file->size = 0;
        return UGOMEMO_INPUT_ERROR;
    }

    return file_inflate(file);
}

// Creates a read-only file object from a copy of a memory buffer (gzip is
// inflated like file_read() does). Free with file_free().
int file_init_mem(ugomemo_file **file, const u8 *data, size_t size) {
    ugomemo_file *f;
    int res;

    if (file == NULL || data == NULL || size == 0 || size > UGOMEMO_MAX_DECOMPRESSED_SIZE)
        return UGOMEMO_INPUT_ERROR;

    f = (ugomemo_file *) calloc(1, sizeof(ugomemo_file));
    if (f == NULL) return UGOMEMO_MEMORY_ERROR;

    f->data = (u8 *) malloc(size);
    if (f->data == NULL) {
        free(f);
        return UGOMEMO_MEMORY_ERROR;
    }
    memcpy(f->data, data, size);
    f->size = size;

    res = file_inflate(f);
    if (res != UGOMEMO_OK) {
        file_free(&f);
        return res;
    }

    *file = f;
    return UGOMEMO_OK;
}

// Overflow-safe "does [offset, offset + size) fit in the file" check
static inline bool file_fits(const ugomemo_file *f, size_t offset, size_t size) {
    return offset <= f->size && size <= f->size - offset;
}

int file_read_le8(ugomemo_file *f, u8 *res) {
    if (!file_fits(f, f->current_offset, 1))
        return UGOMEMO_INPUT_ERROR;

    *res = f->data[f->current_offset];
    f->current_offset += 1;

    return UGOMEMO_OK;
}

int file_read_le16(ugomemo_file *f, u16 *res) {
    if (!file_fits(f, f->current_offset, 2))
        return UGOMEMO_INPUT_ERROR;

    *res = (u16)f->data[f->current_offset] | ((u16)f->data[f->current_offset + 1] << 8);
    f->current_offset += 2;

    return UGOMEMO_OK;
}

int file_read_le32(ugomemo_file *f, u32 *res) {
    if (!file_fits(f, f->current_offset, 4))
        return UGOMEMO_INPUT_ERROR;

    *res = ((u32)f->data[f->current_offset + 0] <<  0) | ((u32)f->data[f->current_offset + 1] << 8) |
           ((u32)f->data[f->current_offset + 2] << 16) | ((u32)f->data[f->current_offset + 3] << 24);
    f->current_offset += 4;

    return UGOMEMO_OK;
}

// This may seem like excessive abstraction, but this is mostly for the bounds checking and consistency
int file_read_buf(ugomemo_file *f, u8 **res, size_t size) {
    if (!file_fits(f, f->current_offset, size))
        return UGOMEMO_INPUT_ERROR;

    *res = f->data + f->current_offset;
    f->current_offset += size;

    return UGOMEMO_OK;
}

// Read from a specific offset not using the stored offset
int file_read_buf_absolute(ugomemo_file *f, u8 **res, size_t offset, size_t size) {
    if (!file_fits(f, offset, size))
        return UGOMEMO_INPUT_ERROR;

    *res = f->data + offset;

    return UGOMEMO_OK;
}

// Simply checks if that size fits in the remaining buffer
int file_test_size(ugomemo_file *f, size_t size) {
    if (!file_fits(f, f->current_offset, size))
        return UGOMEMO_INPUT_ERROR;
    else
        return UGOMEMO_OK;
}

int file_increment_offset(ugomemo_file *f, size_t amount) {
    if (!file_fits(f, f->current_offset, amount))
        return UGOMEMO_INPUT_ERROR;

    f->current_offset += amount;

    return UGOMEMO_OK;
}

size_t file_get_offset(ugomemo_file *f) {
    return f->current_offset;
}

int file_set_offset(ugomemo_file *f, size_t offset) {
    if (offset > f->size)
        return UGOMEMO_INPUT_ERROR;

    f->current_offset = offset;

    return UGOMEMO_OK;
}

int file_sha256(ugomemo_file *f, size_t offset, size_t size, u8 *digest) {
    if (!file_fits(f, offset, size))
        return UGOMEMO_INPUT_ERROR;

    sha256_hash(f->data + offset, size, digest);

    return UGOMEMO_OK;
}

int file_sha1(ugomemo_file *f, size_t offset, size_t size, u8 *digest) {
    if (!file_fits(f, offset, size))
        return UGOMEMO_INPUT_ERROR;

    sha1_hash(f->data + offset, size, digest);
    return UGOMEMO_OK;
}

int file_crc32(ugomemo_file *f, size_t offset, size_t size, u32 *out) {
    if (!file_fits(f, offset, size))
        return UGOMEMO_INPUT_ERROR;

    *out = get_crc32(f->data + offset, size);

    return UGOMEMO_OK;
}

int file_write(ugomemo_file *f, u8 *data, size_t size) {
    if (f == NULL || data == NULL) return UGOMEMO_INPUT_ERROR;
    if (size == 0) return UGOMEMO_OK;  // Nothing to do
    if (size > ((size_t)1 << 40)) return UGOMEMO_INPUT_ERROR;  // Unreasonable size

    if (f->file == NULL || fwrite(data, 1, size, f->file) != size) return UGOMEMO_INPUT_ERROR;
    f->current_offset += size;

    return UGOMEMO_OK;
}

void ugomemo_free(void *ptr) {
    free(ptr);
}

const char *ugomemo_version(void) {
    return UGOMEMO_VERSION;
}

void file_free(ugomemo_file **file) {
    if (file == NULL || *file == NULL) return;
    ugomemo_file *f = *file;
    if (f->file != NULL) {
        fclose(f->file);
        f->file = NULL;
    }

    free(f->data);
    free(f);
    *file = NULL;
}
