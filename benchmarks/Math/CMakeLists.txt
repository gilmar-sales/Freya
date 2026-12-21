# Header-only fra math vs glm. Deliberately does not link Freya.
add_executable(MathBench main.cpp)
target_compile_features(MathBench PRIVATE cxx_std_26)
target_include_directories(MathBench PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(MathBench PRIVATE benchmark::benchmark glm)
