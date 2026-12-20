#ifndef CAE_LOBBY_APP_HPP
#define CAE_LOBBY_APP_HPP

namespace cae {

class c_app {
public:
	c_app();
	~c_app();

	auto run() -> std::int32_t;
private:
	auto listen() -> void;
};

}

#endif // !CAE_LOBBY_APP_HPP