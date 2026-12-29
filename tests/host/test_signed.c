/*
 * The code VCUPDATE.EXE trusts an update by: signature, hashes, release file, zip reader
 * and the server's protocol. Published vectors, then files changed in every way a bad
 * line or a bad person could change them.
 *
 *   test_signed <zip> <folder>   the zip has the files of the folder
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/crc32.h"
#include "velocitycore/ed25519.h"
#include "velocitycore/release.h"
#include "velocitycore/release_key.h"
#include "velocitycore/sha256.h"
#include "velocitycore/sha512.h"
#include "velocitycore/update.h"
#include "velocitycore/zipread.h"

static int checks;
static int failures;

#define CHECK(condition) do { \
    checks++; \
    if (!(condition)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        failures++; \
    } \
} while (0)

/* The private half of VC_RELEASE_TEST_KEY_HEX. scripts\sign-release.ps1 -TestKey has it too. */
static const char test_seed[] = "56656c6f63697479436f726520757064617465207465737473206f6e6c792121";

static void from_hex(const char *hex, vc_u8 *out)
{
    unsigned value;

    for (; *hex; hex += 2) {
        sscanf(hex, "%2x", &value);
        *out++ = (vc_u8)value;
    }
}

static int same_hex(const vc_u8 *bytes, const char *hex)
{
    vc_u8 wanted[64];

    from_hex(hex, wanted);
    return memcmp(bytes, wanted, strlen(hex) / 2) == 0;
}

/* FIPS 180-4 examples, and the check value of CRC-32. */
static void hashes(void)
{
    static const char two_blocks[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    struct vc_sha256 h;
    struct vc_sha512 k;
    vc_u8 digest[64];
    unsigned i;

    vc_sha256_init(&h);
    vc_sha256_update(&h, "abc", 3);
    vc_sha256_final(&h, digest);
    CHECK(same_hex(digest, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    vc_sha256_init(&h);
    vc_sha256_final(&h, digest);
    CHECK(same_hex(digest, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    vc_sha256_init(&h);
    for (i = 0; two_blocks[i]; i++) { /* in pieces, as a download comes */
        vc_sha256_update(&h, two_blocks + i, 1);
    }
    vc_sha256_final(&h, digest);
    CHECK(same_hex(digest, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    vc_sha512_init(&k);
    vc_sha512_update(&k, (const vc_u8 *)"abc", 3);
    vc_sha512_final(&k, digest);
    CHECK(same_hex(digest, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                           "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"));
    CHECK(vc_crc32((const vc_u8 *)"123456789", 9) == 0xCBF43926ul);
}

/* RFC 8032 section 7.1, tests 1 to 3. */
static void signatures(void)
{
    static const struct {
        const char *seed, *key, *message, *signature;
    } known[] = {
        { "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
          "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
          "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46b"
          "d25bf5f0595bbe24655141438e7a100b" },
        { "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
          "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
          "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c"
          "387b2eaeb4302aeeb00d291612bb0c00" },
        { "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
          "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
          "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc659"
          "4a7c15e9716ed28dc027beceea1ec40a" }
    };
    vc_u8 seed[32];
    vc_u8 key[32];
    vc_u8 message[2];
    vc_u8 signature[64];
    vc_u32 length;
    int i;
    int n;

    for (i = 0; i < 3; i++) {
        from_hex(known[i].seed, seed);
        from_hex(known[i].message, message);
        length = strlen(known[i].message) / 2;
        vc_ed25519_public_key(seed, key);
        CHECK(same_hex(key, known[i].key));
        vc_ed25519_sign(seed, key, message, length, signature);
        CHECK(same_hex(signature, known[i].signature));
        CHECK(vc_ed25519_verify(signature, key, message, length));
    }
    for (n = 0; n < 64; n += 5) {
        signature[n] ^= 4;
        CHECK(!vc_ed25519_verify(signature, key, message, 2));
        signature[n] ^= 4;
    }
    message[1] ^= 1;
    CHECK(!vc_ed25519_verify(signature, key, message, 2));
}

static const char body[] =
    "[VelocityCoreRelease]\r\nSchema=1\r\nApp=velocitycore\r\nVersion=0.1.3\r\nBuild=1a2b3c4d\r\n\r\n"
    "[Family.win32]\r\nFile=VelocityCore-0.1.3-win32.zip\r\nSize=213065\r\n"
    "Sha256=10e83650fa4558a2ef5e0ce00076723016a106929f4ea6ab7ecc3e7eba8eb283\r\n\r\n";

static void sign(const char *text, const char *tail, char *out)
{
    vc_u8 seed[32];
    vc_u8 key[32];
    vc_u8 signature[64];
    int i;

    from_hex(test_seed, seed);
    vc_ed25519_public_key(seed, key);
    vc_ed25519_sign(seed, key, (const vc_u8 *)text, strlen(text), signature);
    out += sprintf(out, "%s[Signature]\r\nEd25519=", text);
    for (i = 0; i < 64; i++) {
        out += sprintf(out, "%02x", signature[i]);
    }
    strcpy(out, tail);
}

static void release_file(void)
{
    char text[1200];
    char other[1000];
    vc_u8 key[32];
    vc_u8 seed[32];
    vc_u32 covered = 0;
    vc_u32 length;
    vc_u32 i;
    int passed = 0;
    struct vc_release_info info;

    CHECK(vc_release_hex_digest(VC_RELEASE_TEST_KEY_HEX, key));
    from_hex(test_seed, seed);
    vc_ed25519_public_key(seed, seed);
    CHECK(memcmp(seed, key, 32) == 0);
    /* This program is built as a release is. No key must read as no key. */
    CHECK(strcmp(VC_RELEASE_PUBLIC_KEY_HEX, VC_RELEASE_TEST_KEY_HEX) != 0);
    CHECK(!vc_release_hex_digest("", key));
    CHECK(vc_release_hex_digest(VC_RELEASE_TEST_KEY_HEX, key));

    sign(body, "\r\n", text);
    length = strlen(text);
    CHECK(vc_release_verify(text, length, key, &covered));
    CHECK(covered == strlen(body));
    CHECK(vc_release_read(text, covered, "velocitycore", "win32", &info));
    CHECK(strcmp(info.version, "0.1.3") == 0 && strcmp(info.build, "1a2b3c4d") == 0);
    CHECK(strcmp(info.file, "VelocityCore-0.1.3-win32.zip") == 0 && info.size == 213065ul);
    CHECK(info.sha256[0] == 0x10 && info.sha256[31] == 0x83);
    CHECK(!vc_release_read(text, covered, "velocity9x", "win32", &info));
    CHECK(!vc_release_read(text, covered, "velocitycore", "win16", &info));

    /* Any change to the signed part (every ninth byte, as each takes a while) */
    for (i = 0; i < covered; i += 9) {
        text[i] ^= 1;
        passed += vc_release_verify(text, length, key, &covered);
        text[i] ^= 1;
    }
    CHECK(passed == 0);
    /* and every shorter file but the one without its last line end. */
    for (i = 0; i + 2 < length; i++) {
        passed += vc_release_verify(text, i, key, &covered);
    }
    CHECK(passed == 0);
    key[3] ^= 1;
    CHECK(!vc_release_verify(text, length, key, &covered));
    key[3] ^= 1;
    sign(body, "\r\n[Family.win32]\r\nFile=other.zip\r\n", text);
    CHECK(!vc_release_verify(text, strlen(text), key, &covered));

    /* Signed, but not a release this program may read. */
    strcpy(other, body);
    memcpy(strstr(other, "File=Velo"), "File=..\\..", 10);
    CHECK(!vc_release_read(other, strlen(other), "velocitycore", "win32", &info));
    strcpy(other, body);
    strstr(other, "Schema=1")[7] = '2';
    CHECK(!vc_release_read(other, strlen(other), "velocitycore", "win32", &info));
    strcpy(other, body);
    memcpy(strstr(other, "Size=213065"), "Size=0     ", 11);
    CHECK(!vc_release_read(other, strlen(other), "velocitycore", "win32", &info));
}

static void protocol(void)
{
    static const char reply[] = "[update]\r\nstatus=update\r\nlatest = 0.1.3 \r\n\r\n[package]\r\n"
                                "file=a.zip\r\nstatus=no\r\n";
    static const char answer[] = "HTTP/1.1 200 OK\r\nServer: x\r\nContent-Length: 5\r\n\r\nhello";
    struct vc_update_url url;
    char value[16];
    vc_u32 status;
    vc_u32 at;
    vc_u32 length;
    vc_u32 i;

    CHECK(vc_update_version_compare("0.1.10", "0.1.9") == 1);
    CHECK(vc_update_version_compare("0.1.2", "0.1.2") == 0);
    CHECK(vc_update_version_compare("0.9.9", "1.0.0") == -1);
    CHECK(vc_update_version_compare("0.1.2x", "0.1.1") == -2);
    CHECK(vc_update_version_compare("", "0.1.1") == -2);
    CHECK(vc_update_ini_value(reply, sizeof reply - 1, "update", "status", value, sizeof value) &&
          strcmp(value, "update") == 0);
    CHECK(vc_update_ini_value(reply, sizeof reply - 1, "UPDATE", "Latest", value, sizeof value) &&
          strcmp(value, "0.1.3") == 0);
    CHECK(!vc_update_ini_value(reply, sizeof reply - 1, "update", "file", value, sizeof value));
    CHECK(!vc_update_ini_value(reply, sizeof reply - 1, "update", "status", value, 6));
    CHECK(vc_update_url_split("http://a.example:81/v9update/get/1/x.zip", &url) &&
          strcmp(url.host, "a.example") == 0 && url.port == 81 &&
          strcmp(url.path, "/v9update/get/1/x.zip") == 0);
    CHECK(!vc_update_url_split("https://a.example/", &url));
    CHECK(!vc_update_url_split("http://a.example/a b", &url));
    CHECK(!vc_update_url_split("http://a.example/a\r\nHost: b", &url));
    CHECK(vc_update_report_code_valid("V9X-4F7K2Q") && vc_update_report_code_valid("V9X-000000"));
    CHECK(!vc_update_report_code_valid("V9X-4F7K2") && !vc_update_report_code_valid("V9X-4F7K2QQ"));
    CHECK(!vc_update_report_code_valid("V9X-4F7KIQ") && !vc_update_report_code_valid("V9X-4f7k2q"));
    CHECK(!vc_update_report_code_valid("") && !vc_update_report_code_valid("V9Y-4F7K2Q"));
    CHECK(vc_update_url_encode("a b", value, sizeof value) && strcmp(value, "a%20b") == 0);
    for (i = 0; i < sizeof answer - 6; i++) {
        CHECK(!vc_update_http_head(answer, i, &status, &at, &length));
    }
    CHECK(vc_update_http_head(answer, sizeof answer - 1, &status, &at, &length) && status == 200 &&
          length == 5 && strcmp(answer + at, "hello") == 0);
}

static vc_u8 *read_file(const char *path, vc_u32 *length)
{
    FILE *f = fopen(path, "rb");
    vc_u8 *bytes;

    if (!f) {
        printf("FAIL cannot open %s\n", path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    *length = ftell(f);
    rewind(f);
    bytes = (vc_u8 *)malloc(*length + 1);
    fread(bytes, 1, *length, f);
    fclose(f);
    return bytes;
}

/* 1: every file came out as it is in the folder. 0: something was refused. -1: a file
 * came out wrong, and nobody said so. */
static int whole(const vc_u8 *bytes, vc_u32 length, vc_u8 *const *files, const vc_u32 *lengths)
{
    static const char *const names[] = { "LICENSE.TXT", "TEST.EXE" };
    static struct vc_inflate_state state;
    struct vc_zip zip;
    struct vc_zip_entry entry;
    char name[13];
    vc_u8 *out;
    vc_u32 made;
    vc_u16 i;
    int n;
    int result = 1;

    if (vc_zip_open(&zip, bytes, length) != VC_ZIP_OK || zip.entry_count != 2) {
        return 0;
    }
    for (i = 0; i < 2 && result == 1; i++) {
        if (vc_zip_entry_at(&zip, i, &entry) != VC_ZIP_OK || !vc_zip_package_name(&entry, name) ||
            entry.uncompressed_size > 0x100000ul) {
            return 0;
        }
        n = strcmp(name, names[0]) == 0 ? 0 : strcmp(name, names[1]) == 0 ? 1 : -1;
        if (n < 0) {
            return 0;
        }
        out = (vc_u8 *)malloc(entry.uncompressed_size + 1);
        if (vc_zip_extract(&zip, i, &state, out, entry.uncompressed_size, &made) != VC_ZIP_OK) {
            result = 0;
        } else if (made != lengths[n] || memcmp(out, files[n], made) != 0) {
            result = -1;
        }
        free(out);
    }
    return result;
}

static void zip_file(const char *path, const char *folder)
{
    char name[600];
    vc_u8 *files[2];
    vc_u32 lengths[2];
    vc_u32 length;
    vc_u8 *zip = read_file(path, &length);
    vc_u32 step;
    vc_u32 i;
    int wrong = 0;
    int taken = 0;
    static const struct {
        const char *stored;
        const char *name; /* 0: refused */
    } paths[] = {
        { "VelocityCore/VCSETUP.EXE", "VCSETUP.EXE" }, { "VelocityCore\\README.TXT", "README.TXT" },
        { "VCSETUP.EXE", 0 }, { "Other/VCSETUP.EXE", 0 }, { "VelocityCore/", 0 },
        { "VelocityCore/../WIN.INI", 0 }, { "VelocityCore/a/b.txt", 0 },
        { "VelocityCore\\C:\\A.TXT", 0 }, { "VelocityCore/CON", 0 },
        { "VelocityCore/TOOLONGNAME.EXE", 0 }, { "", 0 }
    };
    struct vc_zip_entry entry;
    char short_name[13];

    sprintf(name, "%s\\LICENSE.TXT", folder);
    files[0] = read_file(name, &lengths[0]);
    sprintf(name, "%s\\TEST.EXE", folder);
    files[1] = read_file(name, &lengths[1]);
    CHECK(whole(zip, length, files, lengths) == 1);

    /* Changed or cut short anywhere, it is refused or gives the same files. */
    step = length / 2000 + 1;
    for (i = 0; i < length; i += i + 600 > length ? 1 : step) { /* the directory: every byte */
        zip[i] ^= 0x41;
        wrong += whole(zip, length, files, lengths) < 0;
        zip[i] ^= 0x41;
        taken += whole(zip, i, files, lengths) != 0;
    }
    CHECK(wrong == 0);
    CHECK(taken == 0);
    CHECK(whole(zip, length, files, lengths) == 1);

    memset(&entry, 0, sizeof entry);
    for (i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        entry.name = (const vc_u8 *)paths[i].stored;
        entry.name_length = (vc_u16)strlen(paths[i].stored);
        if (paths[i].name) {
            CHECK(vc_zip_package_name(&entry, short_name) && strcmp(short_name, paths[i].name) == 0);
        } else {
            CHECK(!vc_zip_package_name(&entry, short_name));
        }
    }
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        printf("Use: test_signed <zip> <folder>\n");
        return 1;
    }
    hashes();
    signatures();
    release_file();
    protocol();
    zip_file(argv[1], argv[2]);
    printf("test_signed: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
