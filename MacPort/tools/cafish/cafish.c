/* Combat Arms TwoFish file crypt (CCryptMgrTwoFish, LIBS/CryptMgr).
 * Key/IV: SHARED/COMBAT_CRYPT_KEY.h, passed in CA_TWOFISH_KEY / CA_TWOFISH_IV (not in this repo). CBC mode, fresh IV per file.
 *   almost-dec/almost-enc : only the 16-byte aligned prefix is ciphered, tail stays plain (rez layer)
 *   stream-dec/stream-enc : Encrypt()/DecryptSixteenBytes() format, last byte = bytes used in final block
 * usage: cafish MODE IN OUT
 * build: clang -O2 -D_M_IX86=600 -o cafish cafish.c cryptmgr_twofish_impl.c
 *        (without _M_IX86 the TwoFish code assumes big-endian and produces garbage) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cryptmgr_twofish_impl.h"


int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "usage: %s almost-dec|almost-enc|stream-dec|stream-enc IN OUT\n", argv[0]); return 2; }
    const char *mode = argv[1];
    int enc = strstr(mode, "enc") != NULL;
    const char *KEY = getenv("CA_TWOFISH_KEY"), *IV = getenv("CA_TWOFISH_IV");
    if (!KEY || strlen(KEY) != 64 || !IV || strlen(IV) != 32) {
        fprintf(stderr, "set CA_TWOFISH_KEY (64 hex) and CA_TWOFISH_IV (32 hex) from SHARED/COMBAT_CRYPT_KEY.h\n");
        return 2;
    }
    twofish_keyInstance key; twofish_cipherInstance ci;
    twofish_cipherInit(&ci, TWOFISH_MODE_CBC, IV);
    twofish_makeKey(&key, enc ? TWOFISH_DIR_ENCRYPT : TWOFISH_DIR_DECRYPT, TWOFISH_MAX_KEY_BITS, KEY);
    FILE *f = fopen(argv[2], "rb"); if (!f) { perror(argv[2]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *in = malloc(n + 32), *out = malloc(n + 64);
    if (fread(in, 1, n, f) != (size_t)n) { perror("read"); return 1; }
    fclose(f);
    long outn = 0;
    if (!strncmp(mode, "almost", 6)) {
        long al = n & ~15L;
        for (long i = 0; i < al; i += 16)
            (enc ? twofish_blockEncrypt : twofish_blockDecrypt)(&ci, &key, in + i, TWOFISH_BLOCK_SIZE, out + i);
        memcpy(out + al, in + al, n - al); outn = n;
    } else if (enc) {
        /* istream loop in CCryptMgrTwoFish::Encrypt: n/16 full blocks + one (possibly empty) tail block */
        long blocks = n / 16 + 1;
        for (long b = 0; b < blocks; b++) {
            unsigned char blk[16] = {0}; long k = n - b * 16; if (k > 16) k = 16;
            memcpy(blk, in + b * 16, k);
            twofish_blockEncrypt(&ci, &key, blk, TWOFISH_BLOCK_SIZE, out + outn); outn += 16;
        }
        out[outn++] = (unsigned char)(n % 16);
    } else {
        if (n < 17) { fprintf(stderr, "too short\n"); return 1; }
        long blocks = (n - 1) / 16; int last = in[n - 1];
        for (long b = 0; b < blocks; b++) {
            twofish_blockDecrypt(&ci, &key, in + b * 16, TWOFISH_BLOCK_SIZE, out + outn);
            outn += (b == blocks - 1) ? last : 16;
        }
    }
    f = fopen(argv[3], "wb"); fwrite(out, 1, outn, f); fclose(f);
    return 0;
}
