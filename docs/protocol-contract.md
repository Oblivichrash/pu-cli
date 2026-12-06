# Protocol contract

An endpoint always names one concrete protocol. There is no absence state and no empty-string default.

## Configuration

```json
{
  "name": "default",
  "endpoint": {
    "vendor": "tencent",
    "protocol": "chat-completions",
    "model": "hy4flash-free",
    "address": ""
  }
}
```

`vendor`, `protocol`, and `model` are required. An empty `address` means the vendor supplies its own address. A missing or empty `protocol` is invalid.

## HTTP API

`GET /api/endpoint` always returns a concrete `protocol`.

`POST /api/endpoint` requires `vendor`, `protocol`, and `model`:

```json
{"vendor":"nvidia","protocol":"responses","model":"nvidia/llama-3.3-nemotron-super-49b-v1","address":""}
```

The server never inherits or infers the protocol for a write. A configuration wizard chooses a default from the vendor table, but the client sends the chosen value.

`GET /api/catalogue` requires both `vendor` and `protocol`:

```text
/api/catalogue?vendor=nvidia&protocol=responses
```

The response echoes the protocol it answered. Catalogue caches are keyed by vendor and protocol.

`GET /api/vendors` returns `default_protocols` beside `vendors` and `routes`. The UI reads that map instead of treating route order as an implicit contract.

## Invariants

- `model::Endpoint::protocol` is a concrete enum value.
- Configuration writers always write `protocol`.
- Runtime continuation fingerprints include a concrete protocol name.
- Web drafts carry a concrete protocol even when the protocol field is hidden.
