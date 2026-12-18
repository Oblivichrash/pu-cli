add_library(pu_config STATIC
    agent_reader.cpp
    agent_setup.cpp
    agents.cpp
    agent_summary.cpp
)
# The registry assembles the product set, so everything above config speaks the
# model vocabulary through it rather than through pu_llm alone.
target_link_libraries(pu_config PUBLIC pu_product_registry)
