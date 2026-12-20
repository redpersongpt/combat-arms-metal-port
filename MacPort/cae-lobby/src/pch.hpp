#ifndef CAE_LOBBY_PCH_HPP
#define CAE_LOBBY_PCH_HPP

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <clocale>
#include <functional>
#include <iostream>
#include <fstream>
#include <limits>
#include <memory>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>
#include <locale>

// POSIX sockets + Win32 type shims (replaces windows.h / winsock2.h)
#include "platform.hpp"

#ifndef NDEBUG
# define CAE_MODE "DEBUG"
# define CAE_DEBUG_MODE

# define CAE_LOG_TRACE
# define CAE_LOG_DEBUG
#else
# define CAE_MODE "RELEASE"
# define CAE_RELEASE_MODE

# define CAE_LOG_TRACE
# define CAE_LOG_DEBUG
#endif

static constexpr std::string_view CAE_TITLE = ( "(" CAE_MODE ") " "CAE_Lobby - Build: " __DATE__ );

#include "log.hpp"
#include "rng.hpp"
#include "utf16.hpp"
#include "config.hpp"

#include "resource.h"

#endif // !CAE_LOBBY_PCH_HPP
