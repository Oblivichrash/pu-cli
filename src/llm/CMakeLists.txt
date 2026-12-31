add_library(pu_llm STATIC
    field_capture.cpp
    model_check.cpp
    model_factory.cpp
    projection.cpp
    speech.cpp
    streaming_provider.cpp
    tool_argument_parser.cpp
    transcribe.cpp
    upstream_failure.cpp
    protocols/chat_completions/provider.cpp
    protocols/chat_completions/spec.cpp
    protocols/messages/provider.cpp
    protocols/messages/spec.cpp
    protocols/ollama_native/provider.cpp
    protocols/ollama_native/spec.cpp
    protocols/responses/provider.cpp
    protocols/responses/spec.cpp
    protocols/protocol_spec.cpp
)
target_include_directories(pu_llm PRIVATE ${PROJECT_SOURCE_DIR}/src)
# The protocol specs and the request style they carry speak the product
# vocabulary (`Protocol`, `ModelBinding`, `RouteAdapter`), so the product
# registry is a real dependency, not a transitive accident.
target_link_libraries(pu_llm PUBLIC pu_core pu_product_registry)
