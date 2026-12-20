#!/bin/sh
# mk/game_check.sh GAME_OUT CA_CONFIG WSTREAM_MODE   (make game-check, part of make test)
# Symbol checks on the built game modules (PLAN_1TO1.md 2.2 items 6, 7 and the Final acceptance):
#   parsexml  CShell defines UiLib's ::LoadScreenXml::LoadFile(TiXmlDocument*, CUIControl*) and no
#             Parsexml:: symbol (the Parsexml stand-in library is gone)
#   wstream   no libc++ wide iostream symbols (basic_*stream / *streambuf / *stringbuf / *filebuf /
#             basic_ios over char_traits<wchar_t>): libc++.dylib is built with a 4-byte wchar_t, the
#             game with -fshort-wchar. WSTREAM_MODE=warn reports, =error fails (after WP-GAMEFIX B14)
#   wchar     no libc++/libSystem import whose ABI depends on sizeof(wchar_t) (always an error)
#   b17       no OnCommand/SendCommand parameter narrowed from a pointer (staged sources)
#   sizeof    -Wsizeof-pointer-memaccess/-Wsizeof-array-argument are errors in the global flags
#             (build/flags.stamp, every tree) and no game compile log carries either warning
#   final     CA_CONFIG=final: no Release-only data file names in CShell (Test_CartList)
set -e
out="$1"; cfg="$2"; mode="${3:-warn}"
fail=0

cs="$out/CShell.dylib"
n_load=$(nm -gU "$cs" | grep -c ' __ZN13LoadScreenXml8LoadFileEP13TiXmlDocumentP10CUIControl$' || true)
n_px=$(nm "$cs" | grep -c '8Parsexml' || true)     # namespace Parsexml (mangled)
if [ "$n_load" = "1" ] && [ "$n_px" = "0" ]; then
    echo "CHECK parsexml     OK   CShell defines ::LoadScreenXml::LoadFile(TiXmlDocument*, CUIControl*), 0 Parsexml:: symbols"
else
    echo "CHECK parsexml     FAIL ::LoadScreenXml::LoadFile defined $n_load time(s), $n_px Parsexml symbol(s)"
    fail=1
fi

wtotal=0; wdetail=""
for m in ClientFx Object CShell; do
    f="$out/$m.dylib"
    syms=$(nm -m "$f" | grep -E 'IwNS_11char_traitsIwEE' | grep -E 'basic_(i|o|io)?stream|basic_(i|o)?(string|f)stream|basic_streambuf|basic_stringbuf|basic_filebuf|basic_ios' || true)
    n=0; nimp=0
    if [ -n "$syms" ]; then
        n=$(printf '%s\n' "$syms" | wc -l | tr -d ' ')
        nimp=$(printf '%s\n' "$syms" | grep -c 'from libc++' || true)
    fi
    wtotal=$((wtotal + n))
    wdetail="$wdetail $m $n ($nimp from libc++);"
done
if [ "$wtotal" = "0" ]; then
    echo "CHECK wstream      OK   no libc++ wide iostream symbols in ClientFx/Object/CShell"
elif [ "$mode" = "error" ]; then
    echo "CHECK wstream      FAIL wide iostream symbols:$wdetail"
    fail=1
else
    echo "CHECK wstream      WARN wide iostream symbols (4-byte wchar_t in libc++; WP-GAMEFIX B14):$wdetail"
fi

# wchar   (WP-GAMEFIX sweep, dimension 5) no other libc++ import with a wchar_t template argument
#         (locale facets ctype/codecvt/num_put<wchar_t>, regex_traits<wchar_t>, to_wstring, stoi on a
#         wstring, ...: all compiled into libc++.dylib with a 4-byte wchar_t) and no wide-string
#         function imported from libSystem (compat/wcrt16 defines the 16-bit ones in our images).
#         Always an error: the game modules build clean.
ctotal=0; cdetail=""
for m in ClientFx Object CShell; do
    f="$out/$m.dylib"
    imp=$(nm -m "$f" | grep -E '\(undefined\).*\(from libc\+\+\)' | awk '{print $3}' | grep -E 'Iw(E|NS_|S_)|to_wstring' || true)
    sys=$(nm -m "$f" | grep -E '\(undefined\).*\(from libSystem\)' | awk '{print $3}' |
          grep -E '^_(wcs|wmem|mbstowcs|wcstombs|mbtowc|wctomb|mbrtowc|wcrtomb|mbsn?rtowcs|wcsn?rtombs|fgetws|fputws|v?[sf]?w(printf|scanf))' || true)
    n=$(printf '%s\n%s\n' "$imp" "$sys" | grep -c . || true)
    ctotal=$((ctotal + n))
    [ "$n" = "0" ] || cdetail="$cdetail $m:$(printf '%s %s' "$imp" "$sys" | tr '\n' ' ')"
done
if [ "$ctotal" = "0" ]; then
    echo "CHECK wchar        OK   no wchar_t-sized libc++/libSystem imports in ClientFx/Object/CShell"
else
    echo "CHECK wchar        FAIL imports built for a 4-byte wchar_t:$cdetail"
    fail=1
fi

# b17     (WP-GAMEFIX) no OnCommand/SendCommand parameter (any argument after the command id) narrowed
#         from a pointer through intptr_t: (uint32|DWORD|int)(intptr_t)x -> the handlers cast the
#         parameter back to a pointer (PLAN_1TO1.md B17); such arguments are passed as (uintptr_t)x.
stage="$(dirname "$out")/src-utf8"
if [ -d "$stage/GAME" ]; then
    b17=$(grep -rnE --include='*.cpp' --include='*.h' \
          '(OnCommand|SendCommand)[[:space:]]*\([^;]*,[[:space:]]*\((uint32|DWORD|UINT|int|unsigned int)\)[[:space:]]*\(intptr_t\)' \
          "$stage/GAME" "$stage/LIBS" 2>/dev/null || true)
    if [ -z "$b17" ]; then
        echo "CHECK b17          OK   no OnCommand/SendCommand parameter narrowed through intptr_t"
    else
        echo "CHECK b17          FAIL OnCommand/SendCommand parameters narrowed to 32 bits:"
        printf '%s\n' "$b17" | head -10
        fail=1
    fi
fi

# sizeof  (WP-GAMEFIX acceptance, PLAN_1TO1.md 2.2 item 5) the global flags of this build
#         (build/flags.stamp: engine, libraries, game and tests alike) turn both warnings into
#         errors (SIZEOF_WERROR=1, the default), and the game compile logs
#         (build/obj/game/<module>/<path>.log, one per object) carry neither warning
stamp="$(dirname "$out")/flags.stamp"
nwe=$(tr ' ' '\n' < "$stamp" 2>/dev/null | grep -cE '^-Werror=sizeof-(pointer-memaccess|array-argument)$' || true)
if [ "$nwe" = "2" ]; then
    echo "CHECK sizeof-werr  OK   -Werror=sizeof-pointer-memaccess -Werror=sizeof-array-argument in the global flags"
else
    echo "CHECK sizeof-werr  FAIL the global flags ($stamp) lack -Werror=sizeof-pointer-memaccess/-Werror=sizeof-array-argument (SIZEOF_WERROR=0?)"
    fail=1
fi
logs="$(dirname "$out")/obj/game"
if [ -d "$logs" ]; then
    nsz=$(find "$logs" -name '*.log' -exec grep -lE 'Wsizeof-(pointer-memaccess|array-argument)' {} + 2>/dev/null | wc -l | tr -d ' ')
    if [ "$nsz" = "0" ]; then
        echo "CHECK sizeof       OK   no sizeof(pointer) memaccess / array-argument warning in the game compile logs"
    else
        echo "CHECK sizeof       FAIL $nsz game objects warn about sizeof(pointer)/array parameters:"
        find "$logs" -name '*.log' -exec grep -hE 'warning:.*Wsizeof-(pointer-memaccess|array-argument)' {} + | sort -u | head -10
        fail=1
    fi
fi

if [ "$cfg" = "final" ]; then
    n_test=$(strings "$cs" | grep -c 'Test_CartList' || true)
    if [ "$n_test" = "0" ]; then
        echo "CHECK final        OK   CA_CONFIG=final: no Test_CartList in CShell (Final file names)"
    else
        echo "CHECK final        FAIL CA_CONFIG=final but CShell contains Test_CartList $n_test time(s)"
        fail=1
    fi
fi
[ "$fail" = "0" ] && echo "GAME CHECK PASSED" || { echo "GAME CHECK FAILED"; exit 1; }
