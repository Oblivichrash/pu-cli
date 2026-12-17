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

This is the catalogue the current `nvidia` product reads.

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
