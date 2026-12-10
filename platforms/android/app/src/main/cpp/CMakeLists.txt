cmake_minimum_required(VERSION 3.24)
project(InlayMobileAndroid LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(INLAY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../../.." ABSOLUTE)
get_filename_component(ETCH_ROOT "${INLAY_ROOT}/../Etch" ABSOLUTE)

set(ETCH_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ETCH_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ETCH_INSTALL OFF CACHE BOOL "" FORCE)
set(ETCH_COMPILE_SHADERS OFF CACHE BOOL "" FORCE)
set(ETCH_UNITY_BUILD ON CACHE BOOL "" FORCE)

set(INLAY_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(INLAY_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(INLAY_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(INLAY_INSTALL OFF CACHE BOOL "" FORCE)
set(INLAY_ENABLE_SCRIPT ON CACHE BOOL "" FORCE)
set(INLAY_ENABLE_PORTAL_ANDROID ON CACHE BOOL "" FORCE)

# Prefer prebuilt per-ABI dependencies when provided (fast Gradle builds),
# otherwise build SDL3 / HarfBuzz from source trees if supplied.
if (DEFINED INLAY_ANDROID_DEPS_ROOT AND EXISTS "${INLAY_ANDROID_DEPS_ROOT}/android-${ANDROID_ABI}")
    set(_abi_prefix "${INLAY_ANDROID_DEPS_ROOT}/android-${ANDROID_ABI}")
    list(PREPEND CMAKE_PREFIX_PATH "${_abi_prefix}")
    set(SDL3_DIR "${_abi_prefix}/lib/cmake/SDL3" CACHE PATH "" FORCE)
    find_package(SDL3 CONFIG REQUIRED)
    set(harfbuzz_DIR "${_abi_prefix}/lib/cmake/harfbuzz" CACHE PATH "" FORCE)
    set(_prebuilt_sdl3_so "${_abi_prefix}/lib/libSDL3.so")
elseif (DEFINED INLAY_SDL3_SRC_DIR AND EXISTS "${INLAY_SDL3_SRC_DIR}/CMakeLists.txt")
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${INLAY_SDL3_SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/sdl3" EXCLUDE_FROM_ALL)
endif ()

if (NOT DEFINED _abi_prefix AND DEFINED INLAY_HARFBUZZ_SRC_DIR AND EXISTS "${INLAY_HARFBUZZ_SRC_DIR}/CMakeLists.txt")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_FREETYPE OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_GLIB OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_ICU OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_GRAPHITE2 OFF CACHE BOOL "" FORCE)
    set(HB_BUILD_SUBSET OFF CACHE BOOL "" FORCE)
    set(HB_BUILD_UTILS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${INLAY_HARFBUZZ_SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/harfbuzz" EXCLUDE_FROM_ALL)
endif ()

add_subdirectory("${INLAY_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/inlay")

add_library(inlay_mobile_app SHARED
    "${INLAY_ROOT}/platforms/shared/mobile_host.cpp"
)

target_compile_options(inlay_mobile_app PRIVATE
    -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti
)

target_link_libraries(inlay_mobile_app PRIVATE
    Inlay::inlay
    Etch::etch
    SDL3::SDL3
    log
    android
)

inlay_link_mobile_extra(inlay_mobile_app)

# Ensure JNI entry points from static Etch and Inlay libraries are retained and exported in libinlay_mobile_app.so.
set(_inlay_jni_exports
    Java_org_etch_EtchBridge_nativeSetKeyboardInsets
    Java_org_etch_EtchBridge_nativeNotifyLowMemory
    Java_org_etch_EtchBridge_nativeA11yBind
    Java_org_etch_EtchBridge_nativeA11yNodeCount
    Java_org_etch_EtchBridge_nativeA11yHitTest
    Java_org_etch_EtchBridge_nativeA11yNodeIds
    Java_org_etch_EtchBridge_nativeA11yNodeMeta
    Java_org_etch_EtchBridge_nativeA11yNodeText
    Java_org_etch_EtchBridge_nativeA11yPerformAction
    Java_org_inlay_InlayPortalHost_nativeOnNavCheck
    Java_org_inlay_InlayPortalHost_nativeOnWebMessage
    Java_org_inlay_InlayPortalHost_nativeOnTitleChanged
    Java_org_inlay_InlayPortalHost_nativeOnLoadingChanged
    Java_org_inlay_InlayPortalHost_nativeOnSourceChanged
)
foreach(_sym IN LISTS _inlay_jni_exports)
    target_link_options(inlay_mobile_app PRIVATE
        "-Wl,-u,${_sym}"
        "-Wl,--export-dynamic-symbol=${_sym}"
    )
endforeach()

if (DEFINED _prebuilt_sdl3_so AND EXISTS "${_prebuilt_sdl3_so}")
    add_custom_command(TARGET inlay_mobile_app POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_prebuilt_sdl3_so}"
                "$<TARGET_FILE_DIR:inlay_mobile_app>/libSDL3.so"
        COMMENT "Staging libSDL3.so alongside libinlay_mobile_app.so"
    )
endif ()
