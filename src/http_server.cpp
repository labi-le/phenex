#include "http_server.hpp"

#include "auth.hpp"
#include "httplib.h"
#include "log.hpp"
#include "protocol.hpp"

#include <chrono>
#include <csignal>
#include <cstddef>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace phenex {
namespace {

struct ActiveServer {
    httplib::Server* pointer = nullptr;
};

httplib::Server*& active_server() {
    static ActiveServer active;
    return active.pointer;
}

void handle_signal(int signal_number) {
    (void)signal_number;
    httplib::Server* server = active_server();
    if (server != nullptr) {
        server->stop();
    }
}

void send_json(httplib::Response& response, int status, std::string payload) {
    response.status = status;
    response.set_content(std::move(payload), "application/json");
}

void send_error(httplib::Response& response,
                int status,
                std::string_view message,
                std::string_view type = "invalid_request_error",
                std::optional<std::string_view> code = std::nullopt) {
    send_json(response, status, json_error(message, type, code));
}

bool is_authorized(const httplib::Request& request, const Config& config) {
    return authorization_matches(request.get_header_value("Authorization"), config.api_key);
}

void handle_speech(const httplib::Request& request,
                   httplib::Response& response,
                   const Config& config,
                   Synthesizer& synthesizer) {
    if (!is_authorized(request, config)) {
        send_error(response, 401, "Invalid API key", "invalid_request_error", "invalid_api_key");
        return;
    }
    if (request.body.empty() || request.body.size() > 1048576U) {
        send_error(response, 400, "request body must be between 1 byte and 1 MiB");
        return;
    }

    auto parsed = parse_speech_request(request.body, synthesizer);
    if (!parsed.value.has_value()) {
        send_error(response, 400, parsed.error);
        return;
    }
    const SpeechRequest& speech_request = parsed.value.value();

    const auto started = std::chrono::steady_clock::now();
    auto synthesized = synthesizer.synthesize(speech_request);
    if (!synthesized.value.has_value()) {
        send_error(response, 500, synthesized.error, "server_error");
        return;
    }
    const auto elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    SpeechAudio audio = std::move(synthesized.value.value());

    log_line("phenex: synthesized voice=" + speech_request.voice + " format="
             + speech_request.response_format + " bytes=" + std::to_string(audio.data.size())
             + " in " + std::to_string(elapsed) + "s");

    response.status = 200;
    if (audio.is_pcm) {
        response.set_header("X-Audio-Sample-Rate", std::to_string(audio.sample_rate));
        response.set_header("X-Audio-Channels", "1");
        response.set_header("X-Audio-Format", "s16le");
    }
    const std::string content_type = audio.content_type;
    response.set_content(std::move(audio.data), content_type);
}

}  // namespace

int run_http_server(const Config& config, Synthesizer& synthesizer) {
    httplib::Server server;
    active_server() = &server;

    server.set_read_timeout(60);
    server.set_write_timeout(120);
    server.set_payload_max_length(std::size_t{32} * 1024U * 1024U);

    server.Get("/health", [](const httplib::Request& request, httplib::Response& response) {
        (void)request;
        send_json(response, 200, health_json());
    });
    server.Get("/v1/models", [](const httplib::Request& request, httplib::Response& response) {
        (void)request;
        send_json(response, 200, models_json());
    });
    server.Get("/models", [](const httplib::Request& request, httplib::Response& response) {
        (void)request;
        send_json(response, 200, models_json());
    });
    server.Post(
        "/v1/audio/speech",
        [&config, &synthesizer](const httplib::Request& request, httplib::Response& response) {
            handle_speech(request, response, config, synthesizer);
        });

    server.set_error_handler([](const httplib::Request& request, httplib::Response& response) {
        (void)request;
        if (!response.body.empty()) {
            return;
        }
        if (response.status == 404) {
            send_error(response, 404, "not found");
        } else {
            send_error(response, response.status, "request failed");
        }
    });
    server.set_exception_handler([](const httplib::Request& request,
                                    httplib::Response& response,
                                    const std::exception_ptr& error) {
        (void)request;
        (void)error;
        send_error(response, 500, "internal server error", "server_error");
    });

    (void)std::signal(SIGINT, handle_signal);
    (void)std::signal(SIGTERM, handle_signal);

    log_line("phenex: listening on " + config.host + ":" + std::to_string(config.port));
    if (!server.listen(config.host, config.port)) {
        log_line("phenex: cannot bind " + config.host + ":" + std::to_string(config.port));
        active_server() = nullptr;
        return 1;
    }
    active_server() = nullptr;
    return 0;
}

}  // namespace phenex
