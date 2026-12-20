/*
 * wstring16.cpp - re-instantiate std::basic_string<wchar_t> with 16-bit wchar_t.
 *
 * libc++ declares `extern template class basic_string<wchar_t>` (members such as append,
 * __grow_by, assign, find...) and ships those instantiations in libc++.dylib - compiled with a
 * 4-byte wchar_t. Calling them from -fshort-wchar code corrupts memory. This explicit
 * instantiation definition puts 2-byte versions into our static library; the static linker
 * binds our images to them. The Makefile hides these symbols from the dynamic export table
 * (-Wl,-unexported_symbol) so dyld never coalesces them with the dylib's copies.
 *
 * tests/test_wcrt16.cpp checks that no basic_string<wchar_t> symbol is imported from libc++.
 */
#include <string>

template class std::basic_string<wchar_t>;
