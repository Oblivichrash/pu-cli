add_library(pu_llm STATIC
    catalogue_cache.cpp
    content.cpp
    error.cpp
    field_capture.cpp
    model_check.cpp
    model_factory.cpp
    model_listing.cpp
    projection.cpp
    speech.cpp
    streaming_provider.cpp
    transcribe.cpp
    model/model_binding.cpp
    model/product.cpp
    model/profile.cpp
    model/reasoning.cpp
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
target_link_libraries(pu_llm PUBLIC pu_core)
