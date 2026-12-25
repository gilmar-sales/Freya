add_freya_example(OceanShowcase SOURCES Main.cpp OceanPanel.cpp IBL none)

# The ocean shaders are compiled at run time from the copied GLSL. Recopy them
# when one changes.
file(GLOB_RECURSE _ocean_shaders CONFIGURE_DEPENDS Resources/Shaders/*)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${_ocean_shaders})
