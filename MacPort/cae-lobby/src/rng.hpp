#ifndef CAE_LOBBY_RNG_HPP
#define CAE_LOBBY_RNG_HPP

namespace cae {

namespace detail {

static inline std::random_device dev = {};
static inline std::mt19937 gen( dev() );

}

template<typename T> class rng {
public:
	static inline auto get( const T min, const T max = std::numeric_limits<T>::max() ) -> T
	{
		auto dist = std::uniform_int_distribution<T>{ min, max };

		return dist( detail::gen );
	}
};

using random_int32  = rng<std::int32_t>;
using random_uint32 = rng<std::uint32_t>;

}

#endif // !CAE_LOBBY_RNG_HPP
