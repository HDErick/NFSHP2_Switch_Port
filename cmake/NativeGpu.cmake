# External SDKs only. Vulkan headers provide legacy CPU packet POD types;
# no Vulkan loader, Mesa graphics driver, pipeline or descriptor is linked.
target_compile_definitions(NFSHP2Core PUBLIC HP2_ENABLE_DEKO3D=1)
target_include_directories(NFSHP2Core SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan/include")
find_program(HP2_NATIVE_PYTHON NAMES python3 python REQUIRED)
set(hp2_native_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/native-shaders")
set(hp2_native_shader_header "${hp2_native_shader_dir}/native_dk_shaders.inc")
set(hp2_native_shader_arguments)
if(NINTENDO_SWITCH2)
    set(HP2_DRAKO3D_INCLUDE "" CACHE PATH "External patched Drako3D include directory")
    set(HP2_DRAKO3D_LIBRARY "" CACHE FILEPATH "External Drako3D static library")
    set(HP2_UAM2RT_SDK "" CACHE PATH "External uam2rt SDK prefix")
    if(NOT EXISTS "${HP2_DRAKO3D_INCLUDE}/drako3d.h" OR NOT EXISTS "${HP2_DRAKO3D_LIBRARY}" OR
        NOT EXISTS "${HP2_UAM2RT_SDK}/lib/libuam2rt.a")
        message(FATAL_ERROR "Set HP2_DRAKO3D_INCLUDE, HP2_DRAKO3D_LIBRARY and HP2_UAM2RT_SDK to external SDK paths")
    endif()
    target_include_directories(NFSHP2Core PRIVATE "${HP2_DRAKO3D_INCLUDE}" "${HP2_UAM2RT_SDK}/include")
    target_link_libraries(NFSHP2Core PUBLIC "${HP2_DRAKO3D_LIBRARY}" "${HP2_UAM2RT_SDK}/lib/libuam2rt.a" zstd z)
else()
    find_path(HP2_DEKO3D_INCLUDE deko3d.h REQUIRED)
    find_library(HP2_DEKO3D_LIBRARY deko3d REQUIRED)
    find_program(HP2_UAM NAMES uam REQUIRED)
    target_include_directories(NFSHP2Core PRIVATE "${HP2_DEKO3D_INCLUDE}")
    target_link_libraries(NFSHP2Core PUBLIC "${HP2_DEKO3D_LIBRARY}")
    list(APPEND hp2_native_shader_arguments --uam "${HP2_UAM}")
endif()
add_custom_command(OUTPUT "${hp2_native_shader_header}"
    COMMAND "${HP2_NATIVE_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/nx/prepare_native_shaders.py"
        --source "${CMAKE_CURRENT_SOURCE_DIR}/src/ecstasy/ecstasy_shaders.inc"
        --output "${hp2_native_shader_dir}" ${hp2_native_shader_arguments}
    DEPENDS tools/nx/prepare_native_shaders.py src/ecstasy/ecstasy_shaders.inc
    VERBATIM)
target_sources(NFSHP2Core PRIVATE "${hp2_native_shader_header}")
target_include_directories(NFSHP2Core PRIVATE "${hp2_native_shader_dir}")
