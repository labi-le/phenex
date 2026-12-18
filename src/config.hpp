#ifndef PHENEX_CONFIG_HPP
#define PHENEX_CONFIG_HPP

#include "result.hpp"

#include <string>

namespace phenex {

struct Config {
    std::string api_key;
    std::string model_dir;
    std::string host;
    int port = 8099;
};

[[nodiscard]] Result<Config> load_config();

}  // namespace phenex

#endif
