# [Blur2PC][Vulkan] The Vulkan renderer and its tests. BLUR_VULKAN links it into
# the game, which still starts on D3D11 unless BLUR_RENDERER=vulkan is set.
option(BLUR_VULKAN "Build the Vulkan renderer into the game" ON)
# The SDK supplies headers only; volk loads the driver at run time.
set(BLUR_VULKAN_SDK "$ENV{VULKAN_SDK}" CACHE PATH "Vulkan SDK (headers, DXC, SPIR-V tools)")
if(NOT EXISTS ${BLUR_VULKAN_SDK}/Include/vulkan/vulkan.h)
    message(STATUS "Vulkan SDK not found (BLUR_VULKAN_SDK); Vulkan targets are skipped")
    return()
endif()
get_filename_component(_blur_um "${BLUR_FXC_EXE}" DIRECTORY)                 # .../10/bin/<version>/x86
get_filename_component(_blur_um "${_blur_um}" DIRECTORY)
get_filename_component(_blur_sdk "${_blur_um}" NAME)
get_filename_component(_blur_um "${_blur_um}/../../Include/${_blur_sdk}/um" ABSOLUTE)
set(_layer_gen ${CMAKE_BINARY_DIR}/vulkan_layer)
add_custom_command(OUTPUT ${_layer_gen}/D3D11Stubs.h
    COMMAND ${Python3_EXECUTABLE} ${BLUR_TOP}/tools/vulkan_layer/gen_stubs.py --header ${_blur_um}/d3d11.h --out ${_layer_gen}/D3D11Stubs.h
    DEPENDS ${BLUR_TOP}/tools/vulkan_layer/gen_stubs.py VERBATIM)
# Compute shaders of the native passes, embedded as arrays named after the file.
function(blur_vulkan_shaders _out)
    set(_headers)
    file(GLOB _included CONFIGURE_DEPENDS ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/*.glsl)
    foreach(_shader ${ARGN})
        get_filename_component(_name ${_shader} NAME_WE)
        add_custom_command(OUTPUT ${_layer_gen}/${_name}.h
            COMMAND ${BLUR_VULKAN_SDK}/Bin/glslangValidator.exe --quiet --target-env vulkan1.3 -I${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan --vn ${_name} -o ${_layer_gen}/${_name}.h ${_shader}
            DEPENDS ${_shader} ${_included} VERBATIM)
        list(APPEND _headers ${_layer_gen}/${_name}.h)
    endforeach()
    set(${_out} ${_headers} PARENT_SCOPE)
endfunction()
blur_vulkan_shaders(_ray_shaders ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/triangle_list.comp
    ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/ray_view.comp
    ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/ray_reflect.comp
    ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/ray_reflect_ms.comp
    ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/ray_compose_vert.vert
    ${BLUR_TOP}/code/mercury/library/graphics/display/shaders/vulkan/ray_compose_frag.frag)
add_library(blur_vulkan STATIC
    ${_layer_gen}/D3D11Stubs.h ${_ray_shaders}
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanRayScene.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanRayWorld.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanResources.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanDraw.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanPipelines.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanSwapChain.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanCore.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanRecorder.cpp
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanFormats.cpp)
target_include_directories(blur_vulkan PUBLIC ${_layer_gen}
    ${BLUR_TOP}/code/mercury/library/graphics/display/include
    ${BLUR_TOP}/code/vendor/volk ${BLUR_TOP}/code/vendor/vma ${BLUR_VULKAN_SDK}/Include)
target_compile_definitions(blur_vulkan PUBLIC VK_USE_PLATFORM_WIN32_KHR NOMINMAX)
target_compile_features(blur_vulkan PRIVATE cxx_std_17)
target_link_libraries(blur_vulkan PUBLIC dxgi dxguid synchronization) # WaitOnAddress
set_target_properties(blur_vulkan PROPERTIES FOLDER "vulkan")

add_executable(vulkan_probe ${BLUR_TOP}/tools/vulkan_probe/main.cpp)
target_compile_features(vulkan_probe PRIVATE cxx_std_17)
target_link_libraries(vulkan_probe PRIVATE blur_vulkan)
set_target_properties(vulkan_probe PROPERTIES FOLDER "vulkan")

# Same resource calls on D3D11 and on the layer, compared byte for byte.
add_executable(vulkan_resource_reference ${BLUR_TOP}/tools/vulkan_layer/resource_reference.cpp)
target_compile_features(vulkan_resource_reference PRIVATE cxx_std_17)
target_link_libraries(vulkan_resource_reference PRIVATE blur_vulkan d3d11 dxguid)
set_target_properties(vulkan_resource_reference PROPERTIES FOLDER "vulkan")

# Ray queries against the acceleration structures, compared with the same rays on the CPU.
blur_vulkan_shaders(_trace_shader ${BLUR_TOP}/tools/vulkan_ray/trace.comp)
add_executable(vulkan_ray_reference ${BLUR_TOP}/tools/vulkan_ray/ray_reference.cpp ${_trace_shader})
target_compile_features(vulkan_ray_reference PRIVATE cxx_std_17)
target_link_libraries(vulkan_ray_reference PRIVATE blur_vulkan)
set_target_properties(vulkan_ray_reference PROPERTIES FOLDER "vulkan")

add_executable(vulkan_dump_dxbc ${BLUR_TOP}/tools/vulkan_shadercompile/dump_dxbc.cpp)
target_compile_features(vulkan_dump_dxbc PRIVATE cxx_std_17)
target_include_directories(vulkan_dump_dxbc PRIVATE ${BLUR_TOP}/code/mercury/library/graphics/display/include)
target_link_libraries(vulkan_dump_dxbc PRIVATE blur_fx11 d3d11 d3dcompiler dxguid)
set_target_properties(vulkan_dump_dxbc PROPERTIES FOLDER "vulkan")

# Same scenes on D3D11 and on the layer, compared pixel by pixel.
add_executable(vulkan_draw_reference ${BLUR_TOP}/tools/vulkan_layer/draw_reference.cpp)
target_compile_features(vulkan_draw_reference PRIVATE cxx_std_17)
target_link_libraries(vulkan_draw_reference PRIVATE blur_vulkan blur_fx11 d3d11 d3dcompiler dxguid)
set_target_properties(vulkan_draw_reference PROPERTIES FOLDER "vulkan")

if(BLUR_VULKAN AND TARGET display_dx11_context_backend)
    target_compile_definitions(display_dx11_context_backend PRIVATE BLUR_VULKAN=1)
    target_link_libraries(Amax PRIVATE blur_vulkan)
endif()
