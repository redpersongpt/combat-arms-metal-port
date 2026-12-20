// test_ltbasedefs - the SDK string helpers of ENGINE/sdk/inc/ltbasedefs.h on LP64
// (patches/ENGINE/sdk/inc/ltbasedefs.h.patch, PLAN_1TO1.md B1 / WP-FINAL acceptance).
//
// SAFE_STRCPY(dest, src) chose between LTStrCpy(dest, src, sizeof(dest)) and strcpy with
// `sizeof(dest) > 4`: on Win32 that meant "an array of more than 4 bytes" (a pointer is 4 bytes),
// on LP64 every pointer passed the test and the copy was cut to sizeof(char*) - 1 = 7 characters.
// The patched macro tests the type; the Win32 behaviour must come back for every kind of dest:
//   char[8]    array > 4 bytes  -> LTStrCpy, truncated to 7 characters + NUL (as on Windows)
//   char[64]   array            -> LTStrCpy, whole string
//   char[4]    array of 4 bytes -> strcpy (sizeof == 4, like Win32)
//   char*      pointer          -> strcpy, whole string (not 7 characters)
//   ptr + off  pointer prvalue  -> strcpy, whole string
//   member     array member     -> LTStrCpy with the member's size
// Each dest is followed by canary bytes that must stay untouched.
// Built twice (mk/tests.mk): test_ltbasedefs with Final_BR's -D_FINAL (the shipped client's
// branches: no truncation ASSERTs, the wide LTStrCpy has no NULL checks) and test_ltbasedefs_release
// with Release_BR's (the #ifndef _FINAL branches: NULL source -> ""). The truncating copies and
// concatenations (LTStrnCpy, LTStrCat, LTStrnCat) must behave the same in both.
#include "ltbasedefs.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static const char *kLong = "Colt_1911A1_MEU_Long_Ammo_Name";   // 30 characters

struct Guarded8  { char buf[8];  char canary[8]; };
struct Guarded64 { char buf[64]; char canary[8]; };
struct Guarded4  { char buf[4];  char canary[8]; };
struct WithMember { char szName[16]; char canary[8]; };

static bool CanaryOk(const char *p) { for (int i = 0; i < 8; ++i) if (p[i] != (char)0xA5) return false; return true; }

int main()
{
	{   // char[8]: LTStrCpy, 7 characters + NUL
		Guarded8 g; memset(&g, 0xA5, sizeof(g));
		SAFE_STRCPY(g.buf, kLong);
		CHECK(strcmp(g.buf, "Colt_19") == 0);
		CHECK(CanaryOk(g.canary));
		printf("  char[8]   -> \"%s\"\n", g.buf);
	}
	{   // char[64]: whole string
		Guarded64 g; memset(&g, 0xA5, sizeof(g));
		SAFE_STRCPY(g.buf, kLong);
		CHECK(strcmp(g.buf, kLong) == 0);
		CHECK(CanaryOk(g.canary));
		printf("  char[64]  -> \"%s\"\n", g.buf);
	}
	{   // char[4]: sizeof(dest) == 4 -> strcpy (Win32 semantics), a short string fits
		Guarded4 g; memset(&g, 0xA5, sizeof(g));
		SAFE_STRCPY(g.buf, "abc");
		CHECK(strcmp(g.buf, "abc") == 0);
		CHECK(CanaryOk(g.canary));
	}
	{   // char*: strcpy, the whole string (the LP64 bug cut it to 7 characters)
		Guarded64 g; memset(&g, 0xA5, sizeof(g));
		char *p = g.buf;
		SAFE_STRCPY(p, kLong);
		CHECK(strcmp(g.buf, kLong) == 0);
		CHECK(CanaryOk(g.canary));
		printf("  char*     -> \"%s\"\n", g.buf);
	}
	{   // pointer + offset (prvalue char*): strcpy
		Guarded64 g; memset(&g, 0xA5, sizeof(g));
		char *p = g.buf;
		p[0] = 'X';
		SAFE_STRCPY(p + 1, kLong);
		CHECK(g.buf[0] == 'X' && strcmp(g.buf + 1, kLong) == 0);
		CHECK(CanaryOk(g.canary));
		printf("  ptr+off   -> \"%s\"\n", g.buf);
	}
	{   // array member through a pointer to the struct: LTStrCpy with sizeof(member) = 16
		WithMember w; memset(&w, 0xA5, sizeof(w));
		WithMember *pw = &w;
		SAFE_STRCPY(pw->szName, kLong);
		CHECK(strlen(w.szName) == 15 && strncmp(w.szName, kLong, 15) == 0);
		CHECK(CanaryOk(w.canary));
		printf("  member    -> \"%s\"\n", w.szName);
	}
	{   // LTStrCpy itself: NUL-terminated truncation, NULL source -> ""
		char buf[6]; memset(buf, 0x5A, sizeof(buf));
		LTStrCpy(buf, "abcdefgh", sizeof(buf));
		CHECK(strcmp(buf, "abcde") == 0);
		LTStrCpy(buf, (const char *)NULL, sizeof(buf));
		CHECK(buf[0] == 0);
	}
	{   // wide LTStrCpy (2-byte wchar_t)
		wchar_t w[4];
		LTStrCpy(w, L"abcdef", 4);
		CHECK(w[0] == L'a' && w[2] == L'c' && w[3] == 0);
#ifndef _FINAL
		// Release_BR only: a NULL source is copied as "" (Final_BR has no such check - wcsncpy(NULL))
		w[0] = L'x';
		LTStrCpy(w, (const wchar_t *)NULL, 4);
		CHECK(w[0] == 0);
#endif
	}
	{   // LTStrnCpy: at most destBytes-1 or srcLen characters, always terminated
		char buf[8]; memset(buf, 0x5A, sizeof(buf));
		LTStrnCpy(buf, "abcdefghij", sizeof(buf), 10);
		CHECK(strcmp(buf, "abcdefg") == 0);
		LTStrnCpy(buf, "abcdefghij", sizeof(buf), 3);
		CHECK(strcmp(buf, "abc") == 0);
	}
	{   // LTStrCat / LTStrnCat (narrow) and wide LTStrCat: truncated to the buffer, terminated
		struct { char buf[8]; char canary[8]; } g; memset(&g, 0xA5, sizeof(g));
		strcpy(g.buf, "abc");
		LTStrCat(g.buf, "defghij", sizeof(g.buf));
		CHECK(strcmp(g.buf, "abcdefg") == 0 && CanaryOk(g.canary));
		strcpy(g.buf, "ab");
		LTStrnCat(g.buf, "cdefgh", sizeof(g.buf), 2);
		CHECK(strcmp(g.buf, "abcd") == 0 && CanaryOk(g.canary));
		wchar_t w[6] = { L'a', L'b', 0 };
		LTStrCat(w, L"cdefgh", 6);
		CHECK(w[2] == L'c' && w[4] == L'e' && w[5] == 0);
	}
#ifdef _FINAL
	const char *pConfig = "Final_BR";
#else
	const char *pConfig = "Release_BR";
#endif
	if (g_fail) { printf("test_ltbasedefs (%s): %d FAILED\n", pConfig, g_fail); return 1; }
	printf("test_ltbasedefs (%s): OK (SAFE_STRCPY: char[8], char[64], char[4], char*, ptr+off, member; "
		"LTStrCpy, LTStrnCpy, LTStrCat, LTStrnCat)\n", pConfig);
	return 0;
}
