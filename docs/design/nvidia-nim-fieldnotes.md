# NVIDIA NIM field notes

These are observations from direct probes, not requirements. They record what answered on the measured day and are expected to drift. The stable product boundary is in [nvidia-nim-upstream.md](nvidia-nim-upstream.md).

Measured 2026-12-17 with the machine's `NVIDIA_API_KEY`. No key or response body containing credentials is recorded here.

## Hosted NVIDIA API

```http
GET https://integrate.api.nvidia.com/v1/models
Authorization: Bearer $NVIDIA_API_KEY
```

The request answered `200` with an OpenAI-compatible list:

```json
{
  "object": "list",
  "data": [
    {"id": "bigcode/starcoder2-15b", "object": "model", "owned_by": "bigcode"}
  ]
}
```

This is the catalogue the current `nim` product reads.

Measured again 2026-12-23 with `curl -4`. The hosted `/v1/models` answered `200` with 33 models and a wider field union than the 2026-12-17 sample: `context_window`, `created`, `id`, `model_type`, `object`, `owned_by`, `supported_endpoints`, `supports_structured_output`, `supports_thinking` and `supports_tools`. Sparse examples:

```json
{"context_window": 1048576, "created": 735790403, "id": "moonshotai/kimi-k3.1-pro", "model_type": "vlm", "object": "model", "owned_by": "moonshotai", "supports_structured_output": true, "supports_thinking": true, "supports_tools": true}
{"created": 735790403, "id": "nvidia/nemotron-3.5-decision-8b", "object": "model", "owned_by": "nvidia", "supported_endpoints": ["/v1/decisions", "/v1/systemone"]}
```

`context_window` appeared on 2 of 33 entries, so it stays a model-specific fact rather than a universal NIM field. The `nim` catalogue reader now projects `supports_structured_output`, `supports_thinking`, `supported_endpoints` and `context_window`, and drops entries whose `model_type` is `embedding`, `ranking` or `ranking-vlm`, or whose `supported_endpoints` contain `/v1/decisions` or `/v1/systemone`.

The hosted `integrate.api.nvidia.com/v1` is a serving plane only. `/v1/metadata`, `/v1/version`, `/v1/health/ready`, `/v1/health/live`, `/v1/license`, `/v1/manifest`, `/v1/rerank`, `/v1/moderations`, `/v1/messages/count_tokens` and `/tokenize` all answered `404`; `/v1/embeddings` was EOL/404 for the account, and `/v1/decisions` and `/v1/systemone` were degraded or rejected.

Measured 2026-12-25 with `NVIDIA_API_KEY`:

- `POST /v1/messages` is a real Anthropic-shaped endpoint: an empty `model` returns `400 {"error":{"message":"model field is required","type":"invalid_request_error"},"type":"error"}`, while a bogus path returns plain `404 page not found`. Every catalogue model id tried (including `nvidia/nemotron-3.5-super-vl-120b-a12b`, `moonshotai/kimi-k3.1-pro`, `nvidia/nemotron-3-ultra-550b-a55b`, `qwen/qwen4-35b-a3b`, `google/gemma-3-12b-it`, `meta/llama-3.1-70b-instruct` and several Claude ids) returned Anthropic-style `404 model not found`. Some probes timed out at the network layer; treat that as transport instability, not a contract.
- `POST /v1/responses` with `nvidia/nemotron-3.5-super-vl-120b-a12b` and `reasoning.effort: "low"` streamed `response.reasoning_text.delta` (17 deltas) and `response.reasoning_text.done`, not `response.reasoning_summary_text.delta`. Reasoning items carried `summary: []`, `content: [{"type":"reasoning_text","text":...}]` on completion, and `usage.output_tokens_details.reasoning_tokens` reported the reasoning cost. `response.completed` was followed by `data: [DONE]`.
- `POST /v1/chat/completions` with the same model streamed `choices[].delta.reasoning_content`.

This is why `ResponsesProvider` reads both `response.reasoning_text.delta` and `response.reasoning_summary_text.delta`, and why the NIM `messages` route has no reasoning control until a hosted model id and thinking contract are established.

## NIM registry service

The registry-shaped path answers on `api.ngc.nvidia.com`, not on the hosted API host:

```http
GET https://api.ngc.nvidia.com/v2/repos/nim/*/tags
```

A literal `*` is not expanded. The service answered `404` and described the missing repository as `nim/*/tags`. The path therefore requires an actual repository name in place of the wildcard.

These nearby requests did not reveal a repository index:

| Request | Answer |
|---|---|
| `GET /v2/repos/nim` | `500` with an NGC internal-error envelope |
| `GET /v2/repos` | `500` with an NGC internal-error envelope |
| `GET /v2/_catalog` | `404` |
| `GET /v2/search/nim` | `404` |
| `GET /v2/search?q=nim` | `404` |

A few guessed repository names also answered `500`; they are not evidence for a naming rule. The observed `500` answers therefore do not establish how to enumerate repositories.

## Entity store and profiles

The NeMo Entity Store and NIM profile hosts and their response schemas were not established by this probe. They remain candidate services in the upstream boundary document. Their paths must be confirmed against a real namespace, name, repository and tag before a parser is written.

## Consequence for implementation

The registry tags answer artifacts, not the hosted model list. Do not merge them into `/api/catalogue` without a verified identity mapping from repository and tag to a serving model. A future NIM catalogue needs a repository discovery mechanism that works with the service rather than assuming the Docker Registry `_catalog` convention.
