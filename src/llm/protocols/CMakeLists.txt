# Protocol directories own their provider and specification sources. They remain
# part of pu_llm_base so protocol code can use the LLM base without a target cycle.
add_subdirectory(chat_completions)
add_subdirectory(messages)
add_subdirectory(ollama_native)
add_subdirectory(responses)

target_sources(pu_llm_base PRIVATE protocol_spec.cpp)
