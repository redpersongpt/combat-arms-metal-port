/*
 * game/compat/game_pre.h - force-included FIRST into every game module translation unit
 * (before ltcompat.h; mk/game.mk). Includes every standard header the game modules (and the
 * compat layer) use, so that
 *   - game_compat.h can define _MSC_VER afterwards without libc++ / the SDK ever seeing it;
 *   - C++17's std::byte is declared under another name: the game declares its own global
 *     `byte` (CryptoPP's config.h, `typedef unsigned char byte`) and several game headers have
 *     `using namespace std;` at file scope, which makes every use of `byte` ambiguous. Hiding
 *     std::byte (nothing in the game uses it) is the generic fix. Standard headers included
 *     later are guarded already; ones not listed here must not be used by game code.
 */
#ifndef LTGAME_GAME_PRE_H
#define LTGAME_GAME_PRE_H

#ifdef __cplusplus
#define byte ltcompat_std_byte
/* C library */
#include <cassert>
#include <cctype>
#include <cerrno>
#include <cfloat>
#include <climits>
#include <clocale>
#include <cmath>
#include <csetjmp>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
/* C++ library */
#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <complex>
#include <deque>
#include <exception>
#include <fstream>
#include <functional>
#include <iomanip>
#include <ios>
#include <iosfwd>
#include <iostream>
#include <istream>
#include <iterator>
#include <limits>
#include <list>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <ostream>
#include <queue>
#include <random>
#include <set>
#include <sstream>
#include <stack>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <strstream>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <valarray>
#include <vector>
/* POSIX / SDK headers the compat layer and the game pull in */
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <any>
#include <bit>
#include <charconv>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#undef byte
#endif

#endif /* LTGAME_GAME_PRE_H */
