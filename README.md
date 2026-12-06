# pu-cli

> "朴散则为器"——《老子》

A minimalist CLI orchestrator for LLMs with single-session auto-persistence and dynamic
endpoint switching.

The command reference is [docs/commands.md](docs/commands.md); internals and layering live in
[docs/layout.md](docs/layout.md). The [document index](#docs) lists the rest.

## Quick start

Runtime dependencies: Boost >= 1.83 (Beast, Asio, JSON, ProgramOptions), spdlog, and OpenSSL.
Catch2 is needed only for tests. A C++23 compiler and CMake >= 3.30 are required. On Windows,
point CMake at your vcpkg toolchain.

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
  "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "address": "http://localhost:11434", "model": "qwen3.5:2b" }
}
JSON
./build/pu check
./build/pu ask --show-usage "why is the sky blue?"
```

Hosted vendors use the same shape with a key in the environment; see
[docs/configuration.md](docs/configuration.md).

## Docs

| Document | What it holds |
|---|---|
| [docs/commands.md](docs/commands.md) | Every command, flag, and the tools installed beside `pu` |
| [docs/configuration.md](docs/configuration.md) | `agents.json`, environment variables, logging |
| [docs/runtime.md](docs/runtime.md) | One `Runtime`: lifecycle, request path, MCP, cancellation |
| [docs/providers.md](docs/providers.md) | What each vendor puts on the protocol |
| [docs/protocol-contract.md](docs/protocol-contract.md) | The endpoint, vendor, address and protocol contract |
| [docs/paging.md](docs/paging.md) | Paged tool output and attachment storage |
| [docs/web/api.md](docs/web/api.md) | `pu serve`: WebSocket protocol and REST endpoints |
| [docs/web/ui.md](docs/web/ui.md) | The browser modules and how the page is served |
| [docs/security.md](docs/security.md) | Trust boundary, sandbox, and approval patterns |
| [docs/errors.md](docs/errors.md) | Exit statuses and the exception hierarchy |
| [docs/limitations.md](docs/limitations.md) | What this build does not do |
| [docs/upgrading.md](docs/upgrading.md) | Keys that moved, and what older sessions do |
| [docs/releases.md](docs/releases.md) | How a release is cut |
| [docs/layout.md](docs/layout.md) | Directory tree, CMake targets, dependency direction |
| [docs/design/tencent-cloud-api.md](docs/design/tencent-cloud-api.md) | A frozen protocol-format record |
| [docs/design/reasoning-effort.md](docs/design/reasoning-effort.md) | What each vendor accepts as a thinking level, measured |
| [docs/design/sampling-refusal.md](docs/design/sampling-refusal.md) | What each model refuses of the sampling keys, measured |
| [CHANGELOG.md](CHANGELOG.md) | Release notes and migration between versions |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Commit format, code style, testing, where a fact lives |

## License

GPL-3.0 — see [LICENSE](LICENSE)
