# pu-cli

> "朴散则为器"——《老子》

A minimalist CLI orchestrator for LLMs with single-session auto-persistence and dynamic endpoint switching.

The command reference is [docs/commands.md](docs/commands.md); internals and layering live in [docs/layout.md](docs/layout.md). Which document owns which fact lives in [CONTRIBUTING.md](CONTRIBUTING.md#where-things-live).

## Quick start

Runtime dependencies: Boost >= 1.83 (Beast, Asio, JSON, ProgramOptions), spdlog, and OpenSSL. Catch2 is needed only for tests. A C++23 compiler and CMake >= 3.30 are required. On Windows, point CMake at your vcpkg toolchain.

```bash
# Debian/Ubuntu
sudo apt-get install -y libboost-dev libboost-system-dev libboost-program-options-dev libboost-json-dev libspdlog-dev libssl-dev catch2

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
  "name": "default",
  "model_binding": { "product": "ollama", "protocol": "ollama-native", "address": "http://localhost:11434", "model": "qwen2.5:0.5b" }
}
JSON
./build/pu check
./build/pu ask --show-usage "why is the sky blue?"
```

Hosted products use the same shape with a key in the environment; see [docs/configuration.md](docs/configuration.md).

## Docs — start here

| Document | What it holds |
|---|---|
| [CONTRIBUTING.md](CONTRIBUTING.md) | Commit format, code style, testing, and where every fact lives |
| [docs/commands.md](docs/commands.md) | Every command, flag, and the tools installed beside `pu` |
| [docs/configuration.md](docs/configuration.md) | `agents.json`, environment variables, logging |
| [docs/runtime.md](docs/runtime.md) | One `Runtime`: lifecycle, request path, MCP, cancellation |
| [docs/layout.md](docs/layout.md) | Directory tree, CMake targets, dependency direction |
| [docs/security.md](docs/security.md) | Trust boundary, sandbox, and approval patterns |

The remaining documents are listed in the [document ownership table](CONTRIBUTING.md#where-things-live) in `CONTRIBUTING.md`: paging, errors, limitations, providers, web API, web UI, and every `docs/design/` file.

## License

GPL-3.0 — see [LICENSE](LICENSE)
