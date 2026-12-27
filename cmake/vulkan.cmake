# [Blur2PC][Vulkan] Vulkan core and its probe. The game does not link it yet.
# The SDK supplies headers only; volk loads the driver at run time.
set(BLUR_VULKAN_SDK "$ENV{VULKAN_SDK}" CACHE PATH "Vulkan SDK (headers, DXC, SPIR-V tools)")
if(NOT EXISTS ${BLUR_VULKAN_SDK}/Include/vulkan/vulkan.h)
    message(STATUS "Vulkan SDK not found (BLUR_VULKAN_SDK); Vulkan targets are skipped")
    return()
endif()
add_library(blur_vulkan STATIC
    ${BLUR_TOP}/code/mercury/library/graphics/display/source/device/vulkan/VulkanCore.cpp)
target_include_directories(blur_vulkan PUBLIC
    ${BLUR_TOP}/code/mercury/library/graphics/display/include
    ${BLUR_TOP}/code/vendor/volk ${BLUR_TOP}/code/vendor/vma ${BLUR_VULKAN_SDK}/Include)
target_compile_definitions(blur_vulkan PUBLIC VK_USE_PLATFORM_WIN32_KHR)
target_compile_features(blur_vulkan PRIVATE cxx_std_17)
set_target_properties(blur_vulkan PROPERTIES FOLDER "vulkan")

add_executable(vulkan_probe ${BLUR_TOP}/tools/vulkan_probe/main.cpp)
target_compile_features(vulkan_probe PRIVATE cxx_std_17)
target_link_libraries(vulkan_probe PRIVATE blur_vulkan)
set_target_properties(vulkan_probe PROPERTIES FOLDER "vulkan")
