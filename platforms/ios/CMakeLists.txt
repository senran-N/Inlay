cmake_minimum_required(VERSION 3.24)
project(InlayMobileIOS LANGUAGES C CXX OBJCXX)

if (NOT APPLE OR NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(WARNING "platforms/ios/CMakeLists.txt is designed for Apple iOS builds (-DCMAKE_SYSTEM_NAME=iOS).")
endif ()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_EXTENSIONS OFF)

# Match Ninja/Clang warning flags under the Xcode generator (which defaults GCC_WARN_64_TO_32_BIT_CONVERSION=YES).
set(CMAKE_XCODE_ATTRIBUTE_GCC_WARN_64_TO_32_BIT_CONVERSION "NO")

# Force static dependencies for iOS App Store distribution.
set(ETCH_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ETCH_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ETCH_INSTALL OFF CACHE BOOL "" FORCE)
set(ETCH_COMPILE_SHADERS OFF CACHE BOOL "" FORCE)

set(INLAY_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(INLAY_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(INLAY_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(INLAY_INSTALL OFF CACHE BOOL "" FORCE)
set(INLAY_ENABLE_SCRIPT ON CACHE BOOL "" FORCE)
set(INLAY_ENABLE_PORTAL_IOS ON CACHE BOOL "" FORCE)
set(INLAY_ENABLE_PORTAL_MACOS OFF CACHE BOOL "" FORCE)

# Locate SDL3 and HarfBuzz (either via CMAKE_PREFIX_PATH / XCFramework or vendored source trees).
if (DEFINED INLAY_SDL3_SRC_DIR AND EXISTS "${INLAY_SDL3_SRC_DIR}/CMakeLists.txt")
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${INLAY_SDL3_SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/sdl3" EXCLUDE_FROM_ALL)
elseif (NOT TARGET SDL3::SDL3)
    if (CMAKE_CROSSCOMPILING AND CMAKE_PREFIX_PATH)
        find_package(SDL3 CONFIG QUIET PATHS ${CMAKE_PREFIX_PATH} NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    endif ()
    if (NOT TARGET SDL3::SDL3)
        find_package(SDL3 CONFIG REQUIRED)
    endif ()
endif ()

if (DEFINED INLAY_HARFBUZZ_SRC_DIR AND EXISTS "${INLAY_HARFBUZZ_SRC_DIR}/CMakeLists.txt")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_FREETYPE OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_GLIB OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_ICU OFF CACHE BOOL "" FORCE)
    set(HB_HAVE_GRAPHITE2 OFF CACHE BOOL "" FORCE)
    set(HB_BUILD_SUBSET OFF CACHE BOOL "" FORCE)
    set(HB_BUILD_UTILS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${INLAY_HARFBUZZ_SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/harfbuzz" EXCLUDE_FROM_ALL)
endif ()

# Bring in Inlay (which automatically discovers sibling ../Etch or find_package(Etch)).
get_filename_component(INLAY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_subdirectory("${INLAY_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/inlay")

get_directory_property(_inlay_app_version DIRECTORY "${INLAY_ROOT}" DEFINITION inlay_VERSION)

set(INLAY_IOS_BUNDLE_ID "org.inlay.mobile" CACHE STRING "Apple bundle identifier")
set(INLAY_IOS_APP_BUNDLE_FILE "" CACHE FILEPATH "Optional prebuilt .inlaybundle packaged into app Resources/app.inlaybundle")

set(_app_resources
    "${CMAKE_CURRENT_LIST_DIR}/LaunchScreen.storyboard"
)
if (INLAY_IOS_APP_BUNDLE_FILE)
    if (NOT EXISTS "${INLAY_IOS_APP_BUNDLE_FILE}" OR IS_DIRECTORY "${INLAY_IOS_APP_BUNDLE_FILE}")
        message(FATAL_ERROR "INLAY_IOS_APP_BUNDLE_FILE must name an existing bundle: ${INLAY_IOS_APP_BUNDLE_FILE}")
    endif ()
    get_filename_component(_ios_bundle_src "${INLAY_IOS_APP_BUNDLE_FILE}" REALPATH)
    set(_staged_ios_bundle "${CMAKE_CURRENT_BINARY_DIR}/staged_resources/app.inlaybundle")
    get_filename_component(_ios_bundle_dst "${_staged_ios_bundle}" ABSOLUTE)
    if (_ios_bundle_src STREQUAL _ios_bundle_dst)
        list(APPEND _app_resources "${_ios_bundle_src}")
    else ()
        add_custom_command(
            OUTPUT "${_staged_ios_bundle}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/staged_resources"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_ios_bundle_src}" "${_staged_ios_bundle}"
            DEPENDS "${_ios_bundle_src}"
            COMMENT "Staging iOS bundle as app.inlaybundle"
            VERBATIM
        )
        list(APPEND _app_resources "${_staged_ios_bundle}")
    endif ()
endif ()

add_executable(InlayMobile MACOSX_BUNDLE
    "${CMAKE_CURRENT_LIST_DIR}/../shared/mobile_host.cpp"
    ${_app_resources}
)

target_compile_options(InlayMobile PRIVATE
    -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti
)

target_link_libraries(InlayMobile PRIVATE
    Inlay::inlay
    Etch::etch
    SDL3::SDL3
    "-framework UIKit"
    "-framework WebKit"
    "-framework Metal"
    "-framework QuartzCore"
    "-framework CoreText"
    "-framework CoreGraphics"
    "-framework CoreFoundation"
    "-framework Foundation"
    "-framework AudioToolbox"
    "-framework AVFoundation"
    "-framework CoreHaptics"
    "-framework CoreMotion"
    "-framework GameController"
)

inlay_link_mobile_extra(InlayMobile)

set_target_properties(InlayMobile PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "${INLAY_IOS_BUNDLE_ID}"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${INLAY_IOS_BUNDLE_ID}"
    MACOSX_BUNDLE_BUNDLE_NAME "InlayMobile"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${_inlay_app_version}"
    MACOSX_BUNDLE_BUNDLE_VERSION "1"
    RESOURCE "${_app_resources}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "15.0"
    XCODE_ATTRIBUTE_ENABLE_BITCODE "NO"
)
