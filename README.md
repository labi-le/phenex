# phenex

HIP-resident Qwen3-TTS 1.7B CustomVoice server built on the vendored
`ServeurpersoCom/qwentts.cpp` engine and GGML HIP backend.

## Build

The development shell provides CMake, Ninja, GCC, clang-format, clang-tidy, and
GNU Make. ROCm is not bundled in the shell; point `ROCM_PATH` at the ROCm
prefix (on this host the Nix store `*-rocm-merged` path is detected by the
Makefile when the variable is unset).

```sh
nix-shell --run "make build"
```

`make build` configures and builds the `release-hip` preset (`GGML_HIP=ON`,
`AMDGPU_TARGETS=gfx1030`, HIP compiler `$ROCM_PATH/llvm/bin/clang++`).
`src/` is compiled with `-Wall -Wextra -Wpedantic -Werror`.

## Run

The server reads `TTS_API_KEY` (required), `PHENEX_MODEL_DIR` or
`TTS_MODEL_DIR` (default `/var/lib/tts/model`), `TTS_HOST` (default
`0.0.0.0`), and `TTS_PORT` (default `8099`). The model directory must contain
the talker and tokenizer GGUF files.

```sh
export TTS_API_KEY=...
export TTS_MODEL_DIR=/var/lib/tts/model
export LD_LIBRARY_PATH="$ROCM_PATH/lib:$PWD/build/release-hip"
./build/release-hip/phenex
```

Startup loads the GGUF weights, runs one short warmup synthesis, then listens.

## Endpoints

- `GET /health` returns `{"status":"ok"}`.
- `GET /v1/models` returns the single `tts` model entry.
- `POST /v1/audio/speech` requires `Authorization: Bearer $TTS_API_KEY` and
  accepts `input`, `voice` (default `vivian`), `language` (default `auto`),
  `instructions`, `temperature` (`0..2`; `0` is greedy), `top_p` (`(0, 1]`),
  `seed`, `max_new_tokens`, and `response_format` (`wav` or `pcm`).

## Targets

| Target | Action |
|---|---|
| `make build` | Configure and build `release-hip` |
| `make format` | Format `src/` with clang-format |
| `make format-check` | Fail when `src/` needs formatting |
| `make lint` | Run clang-tidy on `src/` |
| `make test` | Run CTest in the build directory |
| `make check` | Build, format-check, lint, and test |
| `make clean` | Remove `build/` |

## Layout

- `src/`: server entrypoint, environment config, model wrapper, HTTP protocol
  validation, HTTP routing, audio encoding
- `third_party/qwentts.cpp/`: vendored engine, GGML source, cpp-httplib, and
  yyjson
- `CMakeLists.txt`, `CMakePresets.json`: build definitions (`release-hip`,
  `debug-asan`)
- `.clang-format`, `.clang-tidy`: formatting and static analysis configuration
- `docs/`: shared development workflow, language guidelines, and reusable LLM TTS
  prompt (`docs/tts-prompt.md`)
