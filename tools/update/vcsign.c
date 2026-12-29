/*
 * vcsign: signs and checks release files on the developer's PC, with the same
 * src\common\ed25519.c as VCUPDATE.EXE. scripts\sign-release.ps1 runs it.
 *
 *   vcsign public                          prints the public key
 *   vcsign sign   <file>                   prints the signature
 *   vcsign verify <pubhex64> <sighex128> <file>
 *
 * The private key, 64 hex digits, comes from VC_SIGNING_KEY in the environment and never
 * from the command line, which other programs can read. Signing does not take the same
 * time for every key (ed25519.h), so do not run it on a shared computer.
 * Exit code: 0 done or valid, 1 not valid, 2 wrong use or a file error.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/ed25519.h"

#define VCSIGN_EXIT_OK      0
#define VCSIGN_EXIT_INVALID 1
#define VCSIGN_EXIT_ERROR   2

/* Release files are small; the cap keeps a mistaken argument (a zip, a
 * disk image) from being read whole into memory. */
#define VCSIGN_MAX_FILE_BYTES (16ul * 1024ul * 1024ul)

static void vcsign_usage(void)
{
    fputs("usage: vcsign public\n"
          "       vcsign sign <file>\n"
          "       vcsign verify <pubhex64> <sighex128> <file>\n",
          stderr);
}

static int vcsign_hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* Exactly 2 * count hex digits into count bytes, or VC_FALSE. */
static vc_u16 vcsign_parse_hex(const char *text, vc_u8 *out, size_t count)
{
    size_t i;
    int high;
    int low;

    if (strlen(text) != 2u * count) {
        return VC_FALSE;
    }
    for (i = 0u; i < count; ++i) {
        high = vcsign_hex_digit(text[2u * i]);
        low = vcsign_hex_digit(text[2u * i + 1u]);
        if (high < 0 || low < 0) {
            return VC_FALSE;
        }
        out[i] = (vc_u8)((high << 4) | low);
    }
    return VC_TRUE;
}

static void vcsign_print_hex(const vc_u8 *bytes, size_t count)
{
    size_t i;

    for (i = 0u; i < count; ++i) {
        printf("%02x", (unsigned int)bytes[i]);
    }
    putchar('\n');
}

/* Read a whole file in binary mode. Returns a malloc'd buffer (at least one
 * byte, so an empty file is not a null) or NULL with a message printed. */
static vc_u8 *vcsign_read_file(const char *path, vc_u32 *length)
{
    FILE *file;
    long size;
    vc_u8 *buffer;

    file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "vcsign: cannot open %s\n", path);
        return NULL;
    }
    if (fseek(file, 0L, SEEK_END) != 0 || (size = ftell(file)) < 0L ||
        fseek(file, 0L, SEEK_SET) != 0) {
        fprintf(stderr, "vcsign: cannot size %s\n", path);
        fclose(file);
        return NULL;
    }
    if ((unsigned long)size > VCSIGN_MAX_FILE_BYTES) {
        fprintf(stderr, "vcsign: %s is larger than %lu bytes\n", path,
                VCSIGN_MAX_FILE_BYTES);
        fclose(file);
        return NULL;
    }
    buffer = (vc_u8 *)malloc((size_t)size + 1u);
    if (buffer == NULL) {
        fprintf(stderr, "vcsign: out of memory reading %s\n", path);
        fclose(file);
        return NULL;
    }
    if (fread(buffer, 1u, (size_t)size, file) != (size_t)size) {
        fprintf(stderr, "vcsign: cannot read %s\n", path);
        free(buffer);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *length = (vc_u32)size;
    return buffer;
}

static int vcsign_public(const char *seed_hex)
{
    vc_u8 seed[32];
    vc_u8 public_key[32];

    if (!vcsign_parse_hex(seed_hex, seed, sizeof(seed))) {
        fputs("vcsign: VC_SIGNING_KEY must be 64 hex digits\n", stderr);
        return VCSIGN_EXIT_ERROR;
    }
    vc_ed25519_public_key(seed, public_key);
    vcsign_print_hex(public_key, sizeof(public_key));
    return VCSIGN_EXIT_OK;
}

static int vcsign_sign(const char *seed_hex, const char *path)
{
    vc_u8 seed[32];
    vc_u8 public_key[32];
    vc_u8 signature[64];
    vc_u8 *message;
    vc_u32 length;

    if (!vcsign_parse_hex(seed_hex, seed, sizeof(seed))) {
        fputs("vcsign: VC_SIGNING_KEY must be 64 hex digits\n", stderr);
        return VCSIGN_EXIT_ERROR;
    }
    message = vcsign_read_file(path, &length);
    if (message == NULL) {
        return VCSIGN_EXIT_ERROR;
    }
    vc_ed25519_public_key(seed, public_key);
    vc_ed25519_sign(seed, public_key, message, length, signature);

    /* Check the signature before printing it: a signature that does not
     * verify here would be published and then refused by every updater. */
    if (!vc_ed25519_verify(signature, public_key, message, length)) {
        fputs("vcsign: internal error, the new signature does not verify\n",
              stderr);
        free(message);
        return VCSIGN_EXIT_ERROR;
    }
    free(message);
    vcsign_print_hex(signature, sizeof(signature));
    return VCSIGN_EXIT_OK;
}

static int vcsign_verify(const char *public_hex,
                          const char *signature_hex,
                          const char *path)
{
    vc_u8 public_key[32];
    vc_u8 signature[64];
    vc_u8 *message;
    vc_u32 length;
    vc_u16 valid;

    if (!vcsign_parse_hex(public_hex, public_key, sizeof(public_key))) {
        fputs("vcsign: the public key must be 64 hex digits\n", stderr);
        return VCSIGN_EXIT_ERROR;
    }
    if (!vcsign_parse_hex(signature_hex, signature, sizeof(signature))) {
        fputs("vcsign: the signature must be 128 hex digits\n", stderr);
        return VCSIGN_EXIT_ERROR;
    }
    message = vcsign_read_file(path, &length);
    if (message == NULL) {
        return VCSIGN_EXIT_ERROR;
    }
    valid = vc_ed25519_verify(signature, public_key, message, length);
    free(message);
    if (!valid) {
        puts("INVALID");
        return VCSIGN_EXIT_INVALID;
    }
    puts("VALID");
    return VCSIGN_EXIT_OK;
}

int main(int argc, char **argv)
{
    const char *seed = getenv("VC_SIGNING_KEY");

    if (seed == NULL) {
        seed = "";
    }
    if (argc == 2 && strcmp(argv[1], "public") == 0) {
        return vcsign_public(seed);
    }
    if (argc == 3 && strcmp(argv[1], "sign") == 0) {
        return vcsign_sign(seed, argv[2]);
    }
    if (argc == 5 && strcmp(argv[1], "verify") == 0) {
        return vcsign_verify(argv[2], argv[3], argv[4]);
    }
    vcsign_usage();
    return VCSIGN_EXIT_ERROR;
}
