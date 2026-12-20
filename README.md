# pu-cli

> "朴散则为器"——《老子》

A minimalist CLI orchestrator for LLMs with single-session auto-persistence and dynamic endpoint switching.

The command reference is [docs/commands.md](docs/commands.md); internals and layering live in [docs/layout.md](docs/layout.md). The [document index](#docs) lists the rest.

## Quick start

Runtime dependencies: Boost >= 1.83 (Beast, Asio, JSON, ProgramOptions), spdlog, and OpenSSL. Catch2 is needed only for tests. A C++23 compiler and CMake >= 3.30 are required. On Windows, point CMake at your vcpkg toolchain.

```bash
# Debian/Ubuntu
sudo apt-get install -y libboost-dev libboost-system-dev \
  libboost-program-options-dev libboost-json-dev libspdlog-dev libssl-dev catch2

cmake -B build -DBUILD_TESTS=ON
cmake --build build -j$(nproc)
ctest --test-dir build --parallel --output-on-failure
```

See `.github/workflows/ci.yml` for the exact package lists on other platforms.

Write `.pu/agents.json` in the workspace, check it, then ask:

```bash
mkdir -p .pu
cat > .pu/agents.json <<'JSON'
{
  "name": "local-assistant",
  "model_binding": { "product": "ollama", "protocol": "ollama-native", "address": "http://localhost:11434", "model": "qwen3.5:2b" }
}
JSON
./build/pu check
./build/pu ask --show-usage "why is the sky blue?"
```

Hosted products use the same shape with a key in the environment; see [docs/configuration.md](docs/configuration.md).

## Docs

| Document | What it holds |
|---|---|
| [docs/commands.md](docs/commands.md) | Every command, flag, and the tools installed beside `pu` |
| [docs/configuration.md](docs/configuration.md) | `agents.json`, environment variables, logging |
| [docs/runtime.md](docs/runtime.md) | One `Runtime`: lifecycle, request path, MCP, cancellation |
| [docs/providers.md](docs/providers.md) | What each product puts on the protocol |
| [docs/paging.md](docs/paging.md) | Paged tool output and attachment storage |
| [docs/web/api.md](docs/web/api.md) | `pu serve`: WebSocket protocol and REST endpoints |
| [docs/web/ui.md](docs/web/ui.md) | The browser modules and how the page is served |
| [docs/security.md](docs/security.md) | Trust boundary, sandbox, and approval patterns |
| [docs/errors.md](docs/errors.md) | Exit statuses and the exception hierarchy |
| [docs/limitations.md](docs/limitations.md) | What this build does not do |
| [docs/layout.md](docs/layout.md) | Directory tree, CMake targets, dependency direction |
| [docs/design/reasoning-effort.md](docs/design/reasoning-effort.md) | The canonical reasoning effort contract and its ownership |
| [docs/design/reasoning-effort-fieldnotes.md](docs/design/reasoning-effort-fieldnotes.md) | Native reasoning vocabularies observed on each product |
| [docs/design/sampling-refusal.md](docs/design/sampling-refusal.md) | What each model refuses of the sampling keys, measured |
| [docs/design/multi-agent.md](docs/design/multi-agent.md) | Direction for multiple agents, capability security and OIDC |
| [docs/design/model-capabilities.md](docs/design/model-capabilities.md) | Owners of model capabilities, route keys and catalogue metadata |
| [docs/design/nvidia-nim-upstream.md](docs/design/nvidia-nim-upstream.md) | The hosted NVIDIA route and the candidate NIM deployment service boundaries |
| [docs/design/nvidia-nim-fieldnotes.md](docs/design/nvidia-nim-fieldnotes.md) | Probed NVIDIA and NIM endpoint observations expected to drift |
| [docs/design/responses-remote-state.md](docs/design/responses-remote-state.md) | The Responses API remote-state contract and its replay rule |
| [docs/design/workbuddy-upstream.md](docs/design/workbuddy-upstream.md) | WorkBuddy upstream contract and migration target |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Commit format, code style, testing, where a fact lives |

## License

GPL-3.0 — see [LICENSE](LICENSE)
