# NVIDIA API and NIM service boundaries

This separates the NVIDIA service that `pu` currently addresses from the NIM deployment services that may expose model and artifact metadata. It records the current implementation and the candidate NIM endpoints. The registry host and the failure of literal wildcard discovery have been probed in [nvidia-nim-fieldnotes.md](nvidia-nim-fieldnotes.md); the entity and profile schemas remain unverified, and no field below has a consumer in the code.

## Current NVIDIA API route

The `nim` product addresses the hosted NVIDIA service at `https://integrate.api.nvidia.com/v1`. It has three routes:

- `chat-completions`: `POST /v1/chat/completions` (default)
- `responses`: `POST /v1/responses`
- `messages`: `POST /v1/messages`, using Anthropic's `x-api-key` and `anthropic-version` framing with no reasoning control

All three routes keep the NIM catalogue at `/v1/models` with Bearer auth. The `/v1/messages` endpoint exists on the host and validates Anthropic-shaped requests, but every catalogue model id probed with `NVIDIA_API_KEY` returned `404 model not found`; the route is registered as a protocol surface, not a verified working model binding. The `chat-completions` and `responses` routes map the canonical reasoning vocabulary to its measured native words `none, minimal, low, medium, high, xhigh, max`; `ultra` is refused by this product. The measured observations are in [reasoning-effort-fieldnotes.md](reasoning-effort-fieldnotes.md), and the general capability ownership rules are in [model-capabilities.md](model-capabilities.md).

The current product therefore describes the hosted serving plane only. It does not list NIM registry images, NeMo entity records, or deployment profiles.

## Candidate NIM deployment plane

The following endpoints are candidates for a separate NIM deployment catalogue:

```text
GET /v2/repos/nim/*/tags
GET /v1/models/{namespace}/{name}
GET /nim/v1/{repository}/{tag}/profiles
```

Their intended meanings are:

| Endpoint | Possible answer | Possible use in `pu` |
|---|---|---|
| Registry tags | NIM repositories, image tags, digests and manifests | Discover deployable artifact versions |
| NeMo entity store | Model spec, artifact and base-model relations | Show model lineage and deployment metadata |
| NIM profiles | Tag-level hardware requirements and capability declarations | Select a deployment profile or project serving capabilities |

These meanings are not yet verified for the NVIDIA endpoints. Before any parser is written, the following must be established by a probe:

- The host and authentication for each endpoint
- Whether `NVIDIA_API_KEY` is accepted or an NGC-specific credential is required
- The exact response schema and pagination rules
- Whether a registry tag, entity name, profile and hosted model id identify the same thing
- Which fields describe deployment selection rather than serving capability

## Ownership

The registry and entity services describe artifacts and model entities. The serving catalogue describes models that answer chat requests. They are different owners and must not be merged into one list by guessing that their names correspond.

A future NIM product, if added, should own:

- Its default address and authentication
- Its catalogue URL and response shape
- The mapping from repository, tag and profile to a serving model
- Any request fields required by that deployment

The common model layer should own only fields that have a consumer. In particular, hardware requirements should stay in `ModelEntry::raw` unless `pu` gains a consumer that selects or describes a deployment. Serving capabilities should enter `Capabilities` only when the profile explicitly declares them and the build acts on them.

The hosted `nim` product should not silently acquire NGC registry addresses, credentials or model-id rules. If the two service planes need separate support, they should be separate products with separate routes.

## Migration order

1. Finish probing repository discovery, the entity store and the profile schema, and record the observed answers in `nvidia-nim-fieldnotes.md`.
2. Decide whether the deployment plane is a separate product or a mode of the existing `nim` product. Separate products are the default when address, authentication and catalogue identity differ.
3. Give the new route a catalogue projection and a consumer for each field it keeps.
4. Add request or deployment behaviour only after the catalogue identity is stable.

Until then, the hosted `nim` routes remain the implemented behaviour.
