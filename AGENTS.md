# Agent instructions

Repository overview, setup, and Make targets are in [README.md](README.md).

## Running commands

Run every project command through `nix-shell --run "..."`. The toolchain
(CMake, Ninja, GCC, clang-format, clang-tidy, GNU Make) is pinned in
`shell.nix`; invoking tools directly may use a different version or fail.

The compile gate is `cmake --build --preset release-hip` (or `make build`). A
tree that does not compile is not ready to hand off. `src/` builds with
`-Wall -Wextra -Wpedantic -Werror`.

```bash
nix-shell --run "make build"
nix-shell --run "make test"
nix-shell --run "make format-check"
nix-shell --run "make lint"
nix-shell --run "make check"
```

While iterating, run the smallest useful check: a targeted configure/build of
the touched target plus the relevant make target. Run the full `make check`
once before finishing.

## Workflow

Every change to production code, to a contract (HTTP endpoint, env var,
configuration key, wire format), or to a document agents act on (`AGENTS.md`,
the guides in `docs/`) goes through:

> implement, review (performance and architecture as SEPARATE passes), fix, repeat

- Write a numbered agreement before the first edit. State every agreed point
  and what is explicitly out of scope. A point is resolved when it is
  implemented or struck by a recorded ruling.
- The loop ends only when a full round returns zero open findings and every
  numbered point is resolved. Passing tests alone do not satisfy this.
- A finding may be refuted with evidence. Verify it against the code before
  implementing it. If a refutation is disputed, the owner of the numbered list
  decides and records the ruling.
- Green tests are not review evidence. Review tries to break the change, and
  mutation is expected: revert the fix, confirm the new test fails, restore.
- Mutation happens in a `git archive` export under `/tmp`, never in the shared
  worktree. Concurrent agents are normal, and a deliberately wrong tree in the
  shared checkout misleads them. For untracked files, compare against a
  pre-mutation copy because `git diff` has nothing to show.
- Scale the review to risk. A docs-only or config-only change takes one pass,
  the architecture one. The termination conditions never relax.
- Allocations are blocking findings for hot-path changes. An `allocs/op` or
  `B/op` increase must be justified by the change and accepted by the reviewer.
- Comments and documentation are first-class review targets. A review that
  approves code but ignores stale comments or docs its change falsified is not
  finished.
- A guide is a surface to fix, not a source to cite. Code is the ground truth.
  Update the guide your change falsified in the same change.
- Behavior changes need targeted tests. When the change affects the built
  artifact, run that artifact (binary, command, or entrypoint) and confirm the
  new behavior end to end. Tests assert behavior; never weaken, skip, or delete
  a test just to get the change green.
- When parallel agents share the worktree, defer full builds (`make build`,
  `make check`) until your change is ready. Incremental compiles and targeted
  tests are enough mid-flight and avoid racing on the build directory.

Read [docs/guides/workflow.md](docs/guides/workflow.md) before your first edit.
It explains why each rule exists and the failure modes it prevents.

## Code conventions

- Source code carries no comments. Make names and structure explain the code.
- Code, configuration, and commit messages are in English.
- The HTTP contract in `src/protocol.cpp` and `src/http_server.cpp` mirrors the
  legacy TTS service: bearer auth on synthesis only, OpenAI error envelopes,
  and WAV/PCM output at 24 kHz mono s16le.

Project-specific policy belongs in Project invariants below. Shared guides are
language-general and describe defaults; do not put repository names, paths, or
limits there.

## Guides, read on demand

`AGENTS.md` carries only what applies to every task. Each guide states its
trigger at the top. Load a guide when its trigger fires.

| Guide | Read it when |
|---|---|
| [docs/guides/workflow.md](docs/guides/workflow.md) | before your first edit to production code, a contract, or a document agents act on |
| [docs/guidelines/README.md](docs/guidelines/README.md) | before adding or changing engineering guidelines, or choosing which language pack applies |
| [docs/guidelines/go/README.md](docs/guidelines/go/README.md) | writing, reviewing, or optimizing Go code; load `docs/guidelines/go/optimization/` for hot paths, benchmarks, GC, or allocation work |
| [docs/guidelines/rust/README.md](docs/guidelines/rust/README.md) | writing, reviewing, or optimizing Rust code |
| [docs/guidelines/cpp/README.md](docs/guidelines/cpp/README.md) | writing, reviewing, or optimizing C++ code, or changing the C++ lint, format, sanitizer, or CMake preset configuration |

## Project invariants

- `TTS_API_KEY` is required; `/v1/audio/speech` rejects missing or wrong bearer
  tokens with `401` before parsing the body.
- Synthesis is serialized through one engine handle and one mutex; startup
  completes one warmup synthesis before listening.
- `temperature` and `top_p` steer talker sampling; the code predictor keeps its
  defaults except `temperature: 0`, which switches both stacks to greedy.
- WAV responses are classic RIFF mono PCM16 at 24 kHz; PCM responses are s16le
  with `X-Audio-Sample-Rate`, `X-Audio-Channels`, and `X-Audio-Format` headers.
