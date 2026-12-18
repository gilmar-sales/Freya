add_executable(UiBench main.cpp)
target_compile_features(UiBench PRIVATE cxx_std_26)
target_link_libraries(UiBench PRIVATE Freya::Freya benchmark::benchmark)
freya_copy_runtime_dlls(UiBench)
