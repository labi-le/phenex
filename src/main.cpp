#include "config.hpp"
#include "http_server.hpp"
#include "log.hpp"
#include "model.hpp"

#include <chrono>
#include <exception>
#include <format>
#include <memory>
#include <string>
#include <utility>

int main() {
    try {
        auto config_result = phenex::load_config();
        if (!config_result.value.has_value()) {
            phenex::log_line(std::format("phenex: {}", config_result.error));
            return 1;
        }
        const phenex::Config& config = config_result.value.value();

        auto paths_result = phenex::locate_model(config.model_dir);
        if (!paths_result.value.has_value()) {
            phenex::log_line(std::format("phenex: {}", paths_result.error));
            return 1;
        }
        phenex::ModelPaths paths = paths_result.value.value();
        paths.ref_audio = config.ref_audio;
        paths.ref_text = config.ref_text;
        paths.voice_aliases = config.voice_aliases;

        std::unique_ptr<phenex::Synthesizer> synthesizer;
        auto create_status = phenex::Synthesizer::create(paths, synthesizer);
        if (create_status.has_value()) {
            phenex::log_line(std::format("phenex: {}", create_status.value()));
            return 1;
        }

        phenex::log_line(std::format("phenex: loaded {}", config.model_dir));

        const auto warmup_start = std::chrono::steady_clock::now();
        auto warmup_status = synthesizer->warmup();
        if (warmup_status.has_value()) {
            phenex::log_line(std::format("phenex: warmup failed: {}", warmup_status.value()));
            return 1;
        }
        const auto warmup_elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - warmup_start).count();
        phenex::log_line(std::format("phenex: warmed up in {:.2f}s", warmup_elapsed));

        return phenex::run_http_server(config, *synthesizer);
    } catch (const std::exception& error) {
        phenex::log_line(std::format("phenex: fatal: {}", error.what()));
        return 1;
    }
}
