// Encrypt/decrypt Combat Arms ButeMgr profile files (Profiles\*.prf / *.txt).
// Format (CCryptMgr::DecryptEightByte): Blowfish-ECB over each full 8-byte block,
// trailing nSize % 8 bytes stored as plain text. Key in Final builds: "seungho".
// usage: profilecrypt enc|dec KEY IN OUT
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <vector>

short InitializeBlowfish(unsigned char key[], short keybytes);
void Blowfish_encipher(uint32_t *xl, uint32_t *xr);
void Blowfish_decipher(uint32_t *xl, uint32_t *xr);

int main(int argc, char **argv)
{
    if (argc != 5 || (strcmp(argv[1], "enc") && strcmp(argv[1], "dec"))) {
        fprintf(stderr, "usage: %s enc|dec KEY IN OUT\n", argv[0]);
        return 2;
    }
    bool enc = !strcmp(argv[1], "enc");
    InitializeBlowfish((unsigned char *)argv[2], (short)strlen(argv[2]));
    FILE *f = fopen(argv[3], "rb");
    if (!f) { perror(argv[3]); return 1; }
    std::vector<unsigned char> buf;
    unsigned char tmp[4096];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf.insert(buf.end(), tmp, tmp + n);
    fclose(f);
    for (size_t i = 0; i + 8 <= buf.size(); i += 8) {
        uint32_t l, r;
        memcpy(&l, &buf[i], 4);
        memcpy(&r, &buf[i + 4], 4);
        if (enc) Blowfish_encipher(&l, &r); else Blowfish_decipher(&l, &r);
        memcpy(&buf[i], &l, 4);
        memcpy(&buf[i + 4], &r, 4);
    }
    f = fopen(argv[4], "wb");
    if (!f) { perror(argv[4]); return 1; }
    fwrite(buf.data(), 1, buf.size(), f);
    fclose(f);
    return 0;
}
