#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define BCDEC_IMPLEMENTATION
#include "vendor/bcdec.h"
#include <stdbool.h>

enum {
    ATLAS_SIDE = 1024,
    PACKAGE_ENTRY_SIZE = 80,
    PACKAGE_NAME_SIZE = 64,
    MAX_PACKAGE_BYTES = 256 * 1024 * 1024
};

struct Texture {
    unsigned char *pixels;
    BOOL bc7;
};

struct Rectangle {
    int left, top, right, bottom;
};

/* The PC and PS5 atlases lay out these button cells at the same coordinates.
   The rows below and above also contain localized labels and gameplay icons. */
static const struct Rectangle button_cells[] = {
    {0, 400, 384, 544},
    {384, 448, 768, 496},
    {384, 496, 744, 544}
};

static uint32_t read_u32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
        (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void write_u32(unsigned char *p, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        p[i] = (unsigned char)(value >> (i * 8));
    }
}

static unsigned int get_bits(const unsigned char *block, int bit, int count) {
    unsigned int value = 0;
    for (int i = 0; i < count; ++i, ++bit) {
        value |= ((unsigned int)block[bit / 8] >> (bit % 8) & 1u) << i;
    }
    return value;
}

static void put_bits(unsigned char *block, int bit, int count, unsigned int value) {
    for (int i = 0; i < count; ++i, ++bit) {
        unsigned int mask = 1u << (bit % 8);
        block[bit / 8] = (unsigned char)((block[bit / 8] & ~mask) |
            ((value >> i & 1u) ? mask : 0));
    }
}

static unsigned int neutral_gray(unsigned int r, unsigned int g, unsigned int b) {
    unsigned int strongest = r > g ? r : g;
    if (b > strongest) {
        strongest = b;
    }
    return (3 * strongest + r + g + b + 3) / 6;
}

static BOOL blue_outline(unsigned int r, unsigned int g, unsigned int b) {
    return b > r + 12 && b + 14 >= g;
}

static void gray_palette(const unsigned char *rgba, int channel, unsigned int endpoints[2],
                         unsigned char indices[16]) {
    static const unsigned int weights[] = {0, 21, 43, 64};
    unsigned int smallest = 255, largest = 0;
    for (int i = 0; i < 16; ++i) {
        unsigned int value = rgba[i * 4 + channel];
        if (value < smallest) { smallest = value; }
        if (value > largest) { largest = value; }
    }
    for (int i = 0; i < 16; ++i) {
        unsigned int best = 256;
        for (int j = 0; j < 4; ++j) {
            unsigned int value = ((64 - weights[j]) * smallest + weights[j] * largest + 32) / 64;
            unsigned int error = (unsigned int)abs((int)value - rgba[i * 4 + channel]);
            if (error < best) {
                best = error;
                indices[i] = (unsigned char)j;
            }
        }
    }
    BOOL reverse = indices[0] >= 2;
    endpoints[0] = reverse ? largest : smallest;
    endpoints[1] = reverse ? smallest : largest;
    if (reverse) {
        for (int i = 0; i < 16; ++i) { indices[i] = 3 - indices[i]; }
    }
}

/* BC7 mode 5 stores separate grayscale and alpha indices for resampled glyphs. */
static void encode_gray_block(unsigned char *block, unsigned char rgba[64]) {
    unsigned int color[2], alpha[2];
    unsigned char color_indices[16], alpha_indices[16];
    for (int i = 0; i < 16; ++i) {
        unsigned char *pixel = rgba + i * 4;
        pixel[0] = (unsigned char)neutral_gray(pixel[0], pixel[1], pixel[2]);
    }
    gray_palette(rgba, 0, color, color_indices);
    gray_palette(rgba, 3, alpha, alpha_indices);
    memset(block, 0, 16);
    block[0] = 0x20;
    for (int channel = 0; channel < 3; ++channel) {
        put_bits(block, 8 + channel * 14, 7, color[0] >> 1);
        put_bits(block, 15 + channel * 14, 7, color[1] >> 1);
    }
    put_bits(block, 50, 8, alpha[0]);
    put_bits(block, 58, 8, alpha[1]);
    put_bits(block, 66, 1, color_indices[0]);
    put_bits(block, 97, 1, alpha_indices[0]);
    for (int i = 1; i < 16; ++i) {
        put_bits(block, 65 + 2 * i, 2, color_indices[i]);
        put_bits(block, 96 + 2 * i, 2, alpha_indices[i]);
    }
}

static void decode_bc7_block(const unsigned char *block, unsigned char *pixels, int stride) {
    _Alignas(8) unsigned char aligned[16];
    memcpy(aligned, block, sizeof(aligned));
    bcdec_bc7(aligned, pixels, stride);
}

static void neutralize_bc7(unsigned char *block, BOOL blue_only) {
    static const int color_bits[] = {4, 6, 5, 7, 5, 7, 7, 5};
    static const int endpoint_count[] = {6, 4, 6, 4, 2, 2, 2, 4};
    static const int color_start[] = {5, 8, 9, 10, 8, 8, 7, 14};
    int mode = 0;
    while (mode < 8 && (block[0] & (1u << mode)) == 0) { ++mode; }
    if (mode == 8) {
        return;
    }
    if ((mode == 4 || mode == 5) && get_bits(block, mode + 1, 2) != 0) {
        unsigned char rgba[64];
        decode_bc7_block(block, rgba, 16);
        for (int i = 0; i < 16; ++i) {
            unsigned char *p = rgba + i * 4;
            if (!blue_only || (p[3] && blue_outline(p[0], p[1], p[2]))) {
                encode_gray_block(block, rgba);
                return;
            }
        }
        return;
    }
    int bits = color_bits[mode];
    int count = endpoint_count[mode];
    unsigned int maximum = (1u << bits) - 1;
    for (int i = 0; i < count; ++i) {
        int offset = color_start[mode] + i * bits;
        unsigned int r = get_bits(block, offset, bits);
        unsigned int g = get_bits(block, offset + count * bits, bits);
        unsigned int b = get_bits(block, offset + 2 * count * bits, bits);
        if (!blue_only || blue_outline(r * 255 / maximum, g * 255 / maximum, b * 255 / maximum)) {
            unsigned int gray = neutral_gray(r, g, b);
            for (int channel = 0; channel < 3; ++channel) {
                put_bits(block, offset + channel * count * bits, bits, gray);
            }
        }
    }
}

static BOOL find_texture(unsigned char *pkg, size_t size, const char *name,
                         uint32_t width, uint32_t height, struct Texture *texture) {
    if (size < 8) {
        return FALSE;
    }
    uint32_t count = read_u32(pkg + 4);
    if (count > (size - 8) / PACKAGE_ENTRY_SIZE) {
        return FALSE;
    }
    size_t table_end = 8 + (size_t)count * PACKAGE_ENTRY_SIZE;
    for (uint32_t i = 0; i < count; ++i) {
        unsigned char *entry = pkg + 8 + (size_t)i * PACKAGE_ENTRY_SIZE;
        if (strncmp((const char *)entry, name, PACKAGE_NAME_SIZE) != 0) {
            continue;
        }
        uint32_t length = read_u32(entry + 64);
        uint32_t stored = read_u32(entry + 68);
        uint32_t offset = read_u32(entry + 72);
        if (offset < table_end || offset > size || length > size - offset ||
            length != stored || read_u32(entry + 76) != 0 || length < width * height ||
            memcmp(pkg + offset, "RYHP", 4) != 0) {
            return FALSE;
        }
        unsigned char *data = pkg + offset;
        for (size_t j = 8; j < 4096 && j + sizeof("PTexture2D") + sizeof("RGBA8") <= length; ++j) {
            if (memcmp(data + j, "PTexture2D", sizeof("PTexture2D")) != 0 ||
                read_u32(data + j - 8) != width || read_u32(data + j - 4) != height) {
                continue;
            }
            const char *format = (const char *)data + j + sizeof("PTexture2D");
            BOOL bc7 = memcmp(format, "BC7", sizeof("BC7")) == 0;
            if (!bc7 && memcmp(format, "RGBA8", sizeof("RGBA8")) != 0) {
                return FALSE;
            }
            size_t pixel_bytes = width * height * (bc7 ? 1u : 4u);
            if (length < pixel_bytes || length - pixel_bytes < j + 32 ||
                length - pixel_bytes > 4096) {
                return FALSE;
            }
            texture->pixels = data + length - pixel_bytes;
            texture->bc7 = bc7;
            return TRUE;
        }
        return FALSE;
    }
    return FALSE;
}

static BOOL replace_buttons(unsigned char *pkg, size_t size, struct Texture ps5) {
    struct Texture pc;
    if (!find_texture(pkg, size, "icons.dds.phyre", ATLAS_SIDE, ATLAS_SIDE, &pc)) {
        return FALSE;
    }
    for (size_t i = 0; i < ARRAYSIZE(button_cells); ++i) {
        const struct Rectangle *area = &button_cells[i];
        for (int y = area->top; y < area->bottom; y += 4) {
            for (int x = area->left; x < area->right; x += 4) {
                size_t block = ((size_t)(y / 4) * (ATLAS_SIDE / 4) + (size_t)x / 4) * 16;
                if (pc.bc7) {
                    memcpy(pc.pixels + block, ps5.pixels + block, 16);
                    neutralize_bc7(pc.pixels + block, TRUE);
                } else {
                    unsigned char decoded[64];
                    decode_bc7_block(ps5.pixels + block, decoded, 16);
                    for (int pixel = 0; pixel < 16; ++pixel) {
                        unsigned char *p = decoded + pixel * 4;
                        if (blue_outline(p[0], p[1], p[2])) {
                            p[0] = p[1] = p[2] = (unsigned char)neutral_gray(p[0], p[1], p[2]);
                        }
                    }
                    for (int row = 0; row < 4; ++row) {
                        size_t pixel = ((size_t)(y + row) * ATLAS_SIDE + (size_t)x) * 4;
                        memcpy(pc.pixels + pixel, decoded + row * 16, 16);
                    }
                }
            }
        }
    }
    return TRUE;
}

static BOOL read_lz4_length(const unsigned char **src, const unsigned char *end, size_t *length) {
    if (*length != 15) {
        return TRUE;
    }
    unsigned char next;
    do {
        if (*src == end) {
            return FALSE;
        }
        next = *(*src)++;
        *length += next;
    } while (next == 255);
    return TRUE;
}

static BOOL decode_lz4(const unsigned char *src, size_t size, unsigned char *dst, size_t capacity) {
    const unsigned char *end = src + size;
    size_t written = 0;
    while (src < end) {
        unsigned char token = *src++;
        size_t literals = token >> 4;
        if (!read_lz4_length(&src, end, &literals) || literals > (size_t)(end - src) ||
            literals > capacity - written) {
            return FALSE;
        }
        memcpy(dst + written, src, literals);
        written += literals;
        src += literals;
        if (src == end) {
            return written == capacity;
        }
        if (end - src < 2) {
            return FALSE;
        }
        unsigned int distance = src[0] | (unsigned int)src[1] << 8;
        src += 2;
        size_t match = token & 15;
        if (!read_lz4_length(&src, end, &match) || distance == 0 || distance > written ||
            match + 4 > capacity - written) {
            return FALSE;
        }
        for (size_t i = 0; i < match + 4; ++i, ++written) {
            dst[written] = dst[written - distance];
        }
    }
    return FALSE;
}

struct PkaMember {
    unsigned char name[64], hash[32];
    uint64_t offset;
    uint32_t compressed, size, flags;
};

static unsigned char *extract_pka_package(FILE *pka, const char *name, size_t *length) {
    unsigned char record[96];
    struct PkaMember members[64] = {0};
    uint32_t count = 0;
    if (_fseeki64(pka, 0, SEEK_SET) != 0 || fread(record, 1, 8, pka) != 8 ||
        read_u32(record) != 0x7ff7cf0d) {
        return NULL;
    }
    uint32_t packages = read_u32(record + 4);
    for (uint32_t i = 0; i < packages && i < 100000; ++i) {
        if (fread(record, 1, 36, pka) != 36) {
            return NULL;
        }
        uint32_t file_count = read_u32(record + 32);
        if (file_count > 10000) {
            return NULL;
        }
        if (strncmp((const char *)record, name, 32) == 0) {
            if (count != 0 || file_count > ARRAYSIZE(members)) {
                return NULL;
            }
            count = file_count;
            for (uint32_t j = 0; j < count; ++j) {
                if (fread(record, 1, 96, pka) != 96) {
                    return NULL;
                }
                memcpy(members[j].name, record, 64);
                memcpy(members[j].hash, record + 64, 32);
            }
        } else if (_fseeki64(pka, (int64_t)file_count * 96, SEEK_CUR) != 0) {
            return NULL;
        }
    }
    if (count == 0 || packages > 100000 || fread(record, 1, 4, pka) != 4) {
        return NULL;
    }
    uint32_t hashes = read_u32(record);
    uint32_t found = 0;
    for (uint32_t i = 0; i < hashes && found < count; ++i) {
        if (fread(record, 1, 52, pka) != 52) {
            return NULL;
        }
        for (uint32_t j = 0; j < count; ++j) {
            struct PkaMember *member = &members[j];
            if (member->offset == 0 && memcmp(record, member->hash, 32) == 0) {
                member->offset = read_u32(record + 32) | (uint64_t)read_u32(record + 36) << 32;
                member->compressed = read_u32(record + 40);
                member->size = read_u32(record + 44);
                member->flags = read_u32(record + 48);
                ++found;
            }
        }
    }
    if (found != count) {
        return NULL;
    }
    size_t size = 8 + count * PACKAGE_ENTRY_SIZE;
    for (uint32_t j = 0; j < count; ++j) {
        if (members[j].offset == 0 || members[j].offset > INT64_MAX ||
            members[j].size > 8 * 1024 * 1024 || members[j].compressed > 8 * 1024 * 1024) {
            return NULL;
        }
        size += members[j].size;
        if (size > MAX_PACKAGE_BYTES) {
            return NULL;
        }
    }
    unsigned char *pkg = calloc(1, size);
    if (pkg == NULL) {
        return NULL;
    }
    write_u32(pkg + 4, count);
    size_t cursor = 8 + count * PACKAGE_ENTRY_SIZE;
    for (uint32_t j = 0; j < count; ++j) {
        struct PkaMember *member = &members[j];
        unsigned char *entry = pkg + 8 + j * PACKAGE_ENTRY_SIZE;
        unsigned char *data = pkg + cursor;
        if (_fseeki64(pka, (int64_t)member->offset, SEEK_SET) != 0) {
            free(pkg);
            return NULL;
        }
        BOOL raw = member->flags == 0 && member->compressed == member->size;
        unsigned char *stored = raw ? data : malloc(member->compressed);
        BOOL ok = stored != NULL && fread(stored, 1, member->compressed, pka) == member->compressed &&
            (raw || (member->flags == 4 && decode_lz4(stored, member->compressed, data, member->size)));
        if (!raw) {
            free(stored);
        }
        if (!ok) {
            free(pkg);
            return NULL;
        }
        memcpy(entry, member->name, 64);
        write_u32(entry + 64, member->size);
        write_u32(entry + 68, member->size);
        write_u32(entry + 72, (uint32_t)cursor);
        cursor += member->size;
    }
    *length = size;
    return pkg;
}

static BOOL replace_pc_playstation_buttons(unsigned char *pkg, size_t size, struct Texture ps5) {
    enum { PC_WIDTH = 512, PC_HEIGHT = 1024 };
    struct Texture pc;
    if (!find_texture(pkg, size, "buttons_conv.dds.phyre", PC_WIDTH, PC_HEIGHT, &pc) || !pc.bc7) {
        return FALSE;
    }
    /* Recolor the original face-button pixels so the footprint and alignment
       of all four prompts match the PC PlayStation layout. */
    for (int y = 768; y < 1024; y += 4) {
        for (int x = 0; x < 64; x += 4) {
            size_t block = ((size_t)(y / 4) * (PC_WIDTH / 4) + (size_t)x / 4) * 16;
            neutralize_bc7(pc.pixels + block, FALSE);
        }
    }
    /* Create and Options have distinct PS5 artwork. Fill a full PC cell
       from each native PS5 cell and remove its color treatment. */
    static const struct {
        int y, source_x, source_y;
    } cells[] = {
        {768, 672, 496}, /* Options */
        {832, 720, 448}  /* Create */
    };
    for (size_t c = 0; c < ARRAYSIZE(cells); ++c) {
        unsigned char glyph[48 * 48 * 4];
        for (int y = 0; y < 48; y += 4) {
            for (int x = 0; x < 48; x += 4) {
                int source_x = cells[c].source_x + x;
                int source_y = cells[c].source_y + y;
                size_t block = ((size_t)(source_y / 4) * (ATLAS_SIDE / 4) +
                                (size_t)source_x / 4) * 16;
                decode_bc7_block(ps5.pixels + block, glyph + (y * 48 + x) * 4, 48 * 4);
            }
        }
        for (int y = 0; y < 64; y += 4) {
            for (int x = 0; x < 64; x += 4) {
                unsigned char rgba[64];
                for (int row = 0; row < 4; ++row) {
                    for (int col = 0; col < 4; ++col) {
                        int source = ((y + row) * 48 / 64 * 48 + (x + col) * 48 / 64) * 4;
                        memcpy(rgba + (row * 4 + col) * 4, glyph + source, 4);
                    }
                }
                size_t block = ((size_t)((cells[c].y + y) / 4) * (PC_WIDTH / 4) +
                                (size_t)(128 + x) / 4) * 16;
                encode_gray_block(pc.pixels + block, rgba);
            }
        }
    }
    return TRUE;
}

static unsigned char *read_package(const wchar_t *path, size_t *size) {
    FILE *stream = _wfopen(path, L"rb");
    if (stream == NULL) {
        return NULL;
    }
    unsigned char *pkg = NULL;
    if (fseek(stream, 0, SEEK_END) == 0) {
        long length = ftell(stream);
        if (length > 0 && length <= MAX_PACKAGE_BYTES && fseek(stream, 0, SEEK_SET) == 0) {
            pkg = malloc((size_t)length);
            if (pkg != NULL && fread(pkg, 1, (size_t)length, stream) != (size_t)length) {
                free(pkg);
                pkg = NULL;
            }
            *size = (size_t)length;
        }
    }
    fclose(stream);
    return pkg;
}

static BOOL path_from_root(wchar_t path[MAX_PATH], const wchar_t *root, const wchar_t *suffix) {
    int length = swprintf(path, MAX_PATH, L"%ls\\%ls", root, suffix);
    return length >= 0 && length < MAX_PATH;
}

static BOOL write_override(const wchar_t *destination, const unsigned char *pkg, size_t size) {
    wchar_t temp[MAX_PATH];
    int length = swprintf(temp, MAX_PATH, L"%ls.%lu.tmp", destination, (unsigned long)GetCurrentProcessId());
    if (length < 0 || length >= MAX_PATH) {
        return FALSE;
    }
    HANDLE file = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(file, pkg, (DWORD)size, &written, NULL) && written == size;
    BOOL closed = CloseHandle(file);
    ok = ok && closed && MoveFileExW(temp, destination, MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(temp);
    }
    return ok;
}

static BOOL same_override(const wchar_t *path, const unsigned char *pkg, size_t size) {
    size_t existing_size = 0;
    unsigned char *existing = read_package(path, &existing_size);
    BOOL equal = existing != NULL && existing_size == size && memcmp(existing, pkg, size) == 0;
    free(existing);
    return equal;
}

static const char *prepare_dualsense_assets(const wchar_t *root, const wchar_t *output) {
    wchar_t path[MAX_PATH], destination[MAX_PATH], prompt_destination[MAX_PATH];
    if (!path_from_root(path, root, L"data\\asset\\D3D11\\assets.pka") ||
        !path_from_root(destination, output, L"I_SYSTEM.pkg") ||
        !path_from_root(prompt_destination, output, L"I_PH3.pkg")) {
        return "The Reverie game folder path is too long.";
    }
    FILE *pka = _wfopen(path, L"rb");
    if (pka == NULL) {
        return "Could not open assets.pka. Put the installer next to the game's data folder.";
    }
    size_t size = 0;
    unsigned char *pkg = NULL;
    if (path_from_root(path, root, L"data\\asset\\D3D11\\I_SYSTEM.pkg")) {
        pkg = read_package(path, &size);
        if (!pkg && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            fclose(pka);
            return "Cannot read existing I_SYSTEM.pkg.";
        }
    }
    if (pkg == NULL) {
        pkg = extract_pka_package(pka, "I_SYSTEM.pkg", &size);
    }
    struct Texture ps5;
    if (pkg == NULL || !find_texture(pkg, size, "icons_PS5_conv.dds.phyre",
                                    ATLAS_SIDE, ATLAS_SIDE, &ps5) || !ps5.bc7 ||
        !replace_buttons(pkg, size, ps5)) {
        fclose(pka);
        free(pkg);
        return "Could not read the supported PC and PS5 atlases in I_SYSTEM.pkg.";
    }
    size_t prompt_size = 0;
    unsigned char *prompt_pkg = NULL;
    if (path_from_root(path, root, L"data\\asset\\D3D11\\I_PH3.pkg")) {
        prompt_pkg = read_package(path, &prompt_size);
        if (!prompt_pkg && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            free(pkg);
            fclose(pka);
            return "Cannot read existing I_PH3.pkg.";
        }
    }
    if (prompt_pkg == NULL) {
        prompt_pkg = extract_pka_package(pka, "I_PH3.pkg", &prompt_size);
    }
    fclose(pka);
    if (prompt_pkg == NULL || !replace_pc_playstation_buttons(prompt_pkg, prompt_size, ps5)) {
        free(pkg);
        free(prompt_pkg);
        return "Could not read the PC button atlas in I_PH3.pkg.";
    }
    BOOL present = GetFileAttributesW(destination) != INVALID_FILE_ATTRIBUTES;
    BOOL prompts_present = GetFileAttributesW(prompt_destination) != INVALID_FILE_ATTRIBUTES;
    BOOL ok = (!present || same_override(destination, pkg, size)) &&
        (!prompts_present || same_override(prompt_destination, prompt_pkg, prompt_size));
    if (ok && !prompts_present) {
        ok = write_override(prompt_destination, prompt_pkg, prompt_size);
    }
    if (ok && !present && !write_override(destination, pkg, size)) {
        if (!prompts_present) {
            DeleteFileW(prompt_destination);
        }
        ok = FALSE;
    }
    free(pkg);
    free(prompt_pkg);
    if (!ok) {
        return "The icon override could not be installed. An existing override may occupy the path.";
    }
    return NULL;
}


int wmain(int argc, wchar_t **argv) {
    if (argc != 3) return 2;
    const char *error = prepare_dualsense_assets(argv[1], argv[2]);
    if (error != NULL) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }
    return 0;
}
