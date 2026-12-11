# SPDX-License-Identifier: GPL-3.0-or-later
#
# Build webosbrew/SDL-webOS from a pinned tag with the same NDK as the app, and expose it as the
# INTERFACE target `wnk_sdl2`. ADR-003 in docs/research/ARCHITECTURE-DECISIONS.md explains why the kit
# bundles SDL instead of linking the TV's own (2.0.10 on webOS 6, 2.0.14 on 7-11).
#
# Configure flags are those of SDL-webOS's own webOS CI (.github/workflows/webos.yml) and of
# moonlight-tv's commons-c ExternalSDL2BackportForWebOS.cmake, with one deliberate choice:
# SDL_WEBOS_BROKEN_ABI=OFF, so SDL_Event has the standard upstream layout and host and TV code share
# one struct definition (the TV's system SDL inserts an extra `inputSource` field).
#
# The result is staged into the package as lib/libSDL2-2.0.so.0 and found through RPATH $ORIGIN/lib.
#
# Kit patches on top of the tag (cmake/patches/, each marked in the code as a kit addition, as SDL's
# zlib licence asks of altered versions):
#   sdl-webos-relaunch-message.patch  keeps the relaunch lifecycle message, which SDL-webOS dropped,
#                                     for SDL_webOSTakeRelaunchMessage (app shell: Delegate::on_relaunch)
#   sdl-webos-key-mask.patch          adds the keys asked for with the KEYS_BACK/EXIT/HOME hints to the
#                                     window's key mask: inside a surface group the compositor delivers
#                                     only keys in the mask (luna-surfacemanager WebOSSurfaceItem::
#                                     processKeyEvent), so Back never reached a group owner
#   sdl-webos-exported-no-foreign.patch  makes SDL_webOSCreateExportedWindow fail when the compositor
#                                     has no wl_webos_foreign, as on webOS 1, instead of dereferencing NULL

include(ExternalProject)

set(WNK_SDL_WEBOS_TAG "release-2.30.12-webos.6" CACHE STRING "webosbrew/SDL-webOS git tag")
set(WNK_SDL_WEBOS_REPO "https://github.com/webosbrew/SDL-webOS.git" CACHE STRING "SDL-webOS repository")

set(_wnk_sdl_prefix "${CMAKE_BINARY_DIR}/third_party/sdl-webos")
set(_wnk_sdl_patch "${CMAKE_CURRENT_LIST_DIR}/patches/sdl-webos-relaunch-message.patch")
set(_wnk_sdl_patch2 "${CMAKE_CURRENT_LIST_DIR}/patches/sdl-webos-key-mask.patch")
set(_wnk_sdl_patch3 "${CMAKE_CURRENT_LIST_DIR}/patches/sdl-webos-exported-no-foreign.patch")
# The hashes are part of the command so an edited patch rebuilds SDL; applying twice is a no-op.
file(SHA256 "${_wnk_sdl_patch}" _wnk_sdl_patch_sha)
file(SHA256 "${_wnk_sdl_patch2}" _wnk_sdl_patch2_sha)
file(SHA256 "${_wnk_sdl_patch3}" _wnk_sdl_patch3_sha)
set(WNK_SDL_WEBOS_LIBRARY "${_wnk_sdl_prefix}/lib/libSDL2-2.0.so.0" CACHE INTERNAL "")

ExternalProject_Add(wnk_sdl_webos_ext
        GIT_REPOSITORY "${WNK_SDL_WEBOS_REPO}"
        GIT_TAG "${WNK_SDL_WEBOS_TAG}"
        GIT_SHALLOW ON
        GIT_PROGRESS OFF
        UPDATE_DISCONNECTED ON
        PATCH_COMMAND "${CMAKE_COMMAND}" -E env "WNK_PATCH_SHA256=${_wnk_sdl_patch_sha}-${_wnk_sdl_patch2_sha}-${_wnk_sdl_patch3_sha}"
            sh -c "git apply --reverse --check '${_wnk_sdl_patch}' 2>/dev/null || git apply '${_wnk_sdl_patch}'"
        COMMAND sh -c "git apply --reverse --check '${_wnk_sdl_patch2}' 2>/dev/null || git apply '${_wnk_sdl_patch2}'"
        COMMAND sh -c "git apply --reverse --check '${_wnk_sdl_patch3}' 2>/dev/null || git apply '${_wnk_sdl_patch3}'"
        PREFIX "${CMAKE_BINARY_DIR}/third_party/sdl-webos-build"
        INSTALL_DIR "${_wnk_sdl_prefix}"
        CMAKE_ARGS
            "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${CMAKE_TOOLCHAIN_FILE}"
            "-DCMAKE_BUILD_TYPE:STRING=Release"
            "-DCMAKE_INSTALL_PREFIX:PATH=<INSTALL_DIR>"
            -DWEBOS=ON
            -DSDL_WEBOS_BROKEN_ABI=OFF
            -DSDL_OFFSCREEN=OFF -DSDL_DISKAUDIO=OFF -DSDL_DUMMYAUDIO=OFF -DSDL_DUMMYVIDEO=OFF
            -DSDL_KMSDRM=OFF -DSDL_STATIC=OFF -DSDL_TEST=OFF
            "-DSDL_VENDOR_INFO:STRING=webOS Backport (webos-native-app-kit)"
            # SDL's asserts embed __FILE__: map the build tree away so packages are reproducible.
            "-DCMAKE_C_FLAGS:STRING=-ffile-prefix-map=${CMAKE_BINARY_DIR}/third_party/sdl-webos-build=sdl-webos"
        BUILD_BYPRODUCTS "${WNK_SDL_WEBOS_LIBRARY}"
)

# The include directory must exist at configure time for INTERFACE_INCLUDE_DIRECTORIES.
file(MAKE_DIRECTORY "${_wnk_sdl_prefix}/include/SDL2")

add_library(wnk_sdl2_shared SHARED IMPORTED GLOBAL)
set_target_properties(wnk_sdl2_shared PROPERTIES
        IMPORTED_LOCATION "${WNK_SDL_WEBOS_LIBRARY}"
        IMPORTED_SONAME "libSDL2-2.0.so.0"
        INTERFACE_INCLUDE_DIRECTORIES "${_wnk_sdl_prefix}/include/SDL2")
add_dependencies(wnk_sdl2_shared wnk_sdl_webos_ext)

add_library(wnk_sdl2 INTERFACE)
target_link_libraries(wnk_sdl2 INTERFACE wnk_sdl2_shared)
target_compile_definitions(wnk_sdl2 INTERFACE WNK_SDL_WEBOS=1)

unset(_wnk_sdl_prefix)
unset(_wnk_sdl_patch)
unset(_wnk_sdl_patch_sha)
