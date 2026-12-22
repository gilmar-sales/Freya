add_freya_example(LodShowcase SOURCES Main.cpp)
# Reads model vertices itself (LoadModel) and compares simplifier modes
# (BuildLods), see Main.cpp.
target_link_libraries(LodShowcase PRIVATE assimp meshoptimizer)
