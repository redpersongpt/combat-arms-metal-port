/* compat shim for <tchar.h>. The client projects are MultiByte, so TCHAR == char unless
 * _UNICODE is defined. Add mappings as code needs them. */
#pragma once
#include "../ltcompat.h"

#if defined(_UNICODE) || defined(UNICODE)
#  define _T(x)      L##x
#  define _TEXT(x)   L##x
#  define _tcslen    wcslen
#  define _tcscpy    wcscpy
#  define _tcscpy_s  wcscpy_s
#  define _tcsncpy   wcsncpy
#  define _tcsncpy_s wcsncpy_s
#  define _tcscat    wcscat
#  define _tcscat_s  wcscat_s
#  define _tcscmp    wcscmp
#  define _tcsicmp   _wcsicmp
#  define _tcsnicmp  _wcsnicmp
#  define _tcsncmp   wcsncmp
#  define _tcschr    wcschr
#  define _tcsrchr   wcsrchr
#  define _tcsstr    wcsstr
#  define _tcsdup    _wcsdup
#  define _tcslwr    _wcslwr
#  define _tcsupr    _wcsupr
#  define _tcstol    wcstol
#  define _tcstoul   wcstoul
#  define _tcstod    wcstod
#  define _ttoi      _wtoi
#  define _tstoi     _wtoi
#  define _ttof      _wtof
#  define _itot      _itow
#  define _stprintf  swprintf
#  define _stprintf_s swprintf_s
#  define _sntprintf _snwprintf
#  define _vstprintf vswprintf
#else
#  define _T(x)      x
#  define _TEXT(x)   x
#  define _tcslen    strlen
#  define _tcscpy    strcpy
#  define _tcscpy_s  strcpy_s
#  define _tcsncpy   strncpy
#  define _tcsncpy_s strncpy_s
#  define _tcscat    strcat
#  define _tcscat_s  strcat_s
#  define _tcscmp    strcmp
#  define _tcsicmp   _stricmp
#  define _tcsnicmp  _strnicmp
#  define _tcsncmp   strncmp
#  define _tcschr    strchr
#  define _tcsrchr   strrchr
#  define _tcsstr    strstr
#  define _tcsdup    _strdup
#  define _tcslwr    _strlwr
#  define _tcsupr    _strupr
#  define _tcstol    strtol
#  define _tcstoul   strtoul
#  define _tcstod    strtod
#  define _ttoi      atoi
#  define _tstoi     atoi
#  define _ttof      atof
#  define _itot      _itoa
#  define _stprintf  sprintf
#  define _stprintf_s sprintf_s
#  define _sntprintf _snprintf
#  define _vstprintf vsprintf
#  define _tfopen    fopen
#  define _tcsinc(p)    ((p) + 1)
#  define _tcsdec(s, p) ((p) > (s) ? (p) - 1 : NULL)
#  define _tcsnextc(p)  ((unsigned)(unsigned char)*(p))
#  define _tcsncat   strncat
#  define _tcsspn    strspn
#  define _tcscspn   strcspn
#  define _tcstok    strtok
#  define _tcsclen   strlen
#  define _tprintf   printf
#  define _ftprintf  fprintf
#endif
#ifndef TEXT
#  define TEXT(x) _T(x)
#endif
