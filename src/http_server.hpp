#ifndef PHENEX_HTTP_SERVER_HPP
#define PHENEX_HTTP_SERVER_HPP

#include "config.hpp"
#include "model.hpp"

namespace phenex {

int run_http_server(const Config& config, Synthesizer& synthesizer);

}

#endif
