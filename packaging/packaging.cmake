# Packages for players (docs/packaging.md): `cmake --install` lays out the program with the
# libraries it loads, and `cpack` archives that as a Windows zip or a macOS disk image.
# No package holds game data; the player supplies their own copy (src/launcher.cpp).
#
# The windowed program is src/entry.cpp built with MECH2_GUI_ENTRY: started bare it is
# `mech2 run`. On Windows it is mech2w.exe beside the console mech2.exe, on macOS the
# bundle Mech2.app, whose executable is also the command-line tool.

set(MECH2_BUNDLE_ID "io.github.kephael.mech2" CACHE STRING "macOS bundle identifier")
set(MECH2_PACKAGE_DOCS "${CMAKE_CURRENT_LIST_DIR}/README.txt")

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" mech2_arch)
if(mech2_arch STREQUAL "amd64")
    set(mech2_arch x86_64)
elseif(mech2_arch STREQUAL "aarch64")
    set(mech2_arch arm64)
endif()

if(WIN32)
    # Both programs carry the manifest: UTF-8 as the code page (so argv, the environment and
    # std::filesystem agree on paths) and per-monitor DPI awareness (so a 3840x2160 window is
    # that many pixels).
    enable_language(RC)
    set(MECH2_MANIFEST "${CMAKE_CURRENT_LIST_DIR}/windows/mech2.manifest")
    configure_file("${CMAKE_CURRENT_LIST_DIR}/windows/mech2.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/mech2.rc" @ONLY)
    target_sources(mech2 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mech2.rc")
    set(mech2_programs mech2)
    if(TARGET PkgConfig::SDL2 AND MECH2_VIEWER)
        add_executable(mech2w WIN32 src/entry.cpp "${CMAKE_CURRENT_BINARY_DIR}/mech2.rc")
        target_compile_definitions(mech2w PRIVATE MECH2_GUI_ENTRY=1)
        target_link_libraries(mech2w PRIVATE mech2_app)
        list(APPEND mech2_programs mech2w)
    endif()
    foreach(program IN LISTS mech2_programs)
        if(MSVC)
            # The resource is the manifest; main() is the entry point of both subsystems.
            target_link_options(${program} PRIVATE /MANIFEST:NO /ENTRY:mainCRTStartup)
        endif()
    endforeach()

    # The DLLs the programs load, from the toolchain's folders (never Windows' own).
    set(mech2_dll_dirs)
    foreach(dir IN LISTS SDL2_LIBRARY_DIRS FLUIDSYNTH_LIBRARY_DIRS)
        list(APPEND mech2_dll_dirs "${dir}/../bin")
    endforeach()
    foreach(root IN LISTS CMAKE_FIND_ROOT_PATH CMAKE_PREFIX_PATH)
        list(APPEND mech2_dll_dirs "${root}/bin")
    endforeach()
    get_filename_component(mech2_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    list(APPEND mech2_dll_dirs "${mech2_compiler_dir}")
    list(REMOVE_DUPLICATES mech2_dll_dirs)
    set(MECH2_DLL_DIRS "${mech2_dll_dirs}" CACHE STRING "Folders searched for the DLLs to ship beside the programs")
    # Cross-built from Linux there is no pacman to say which MSYS2 package a DLL came from:
    # fetch_msys2.py's list says it instead, and llvm-mingw's own licence files cover the
    # runtime DLLs that come from the compiler.
    set(mech2_dll_owners "")
    if(MSYS2_ROOT AND EXISTS "${MSYS2_ROOT}/dll-owners.txt")
        set(mech2_dll_owners "${MSYS2_ROOT}/dll-owners.txt")
    endif()

    install(TARGETS ${mech2_programs} RUNTIME DESTINATION .)
    install(FILES "${MECH2_PACKAGE_DOCS}" DESTINATION .)
    set(mech2_program_files)
    foreach(program IN LISTS mech2_programs)
        list(APPEND mech2_program_files "$<TARGET_FILE_NAME:${program}>")
    endforeach()
    install(CODE "set(MECH2_PROGRAMS \"${mech2_program_files}\")
set(MECH2_DLL_DIRS \"${MECH2_DLL_DIRS}\")
set(MECH2_DLL_OWNERS \"${mech2_dll_owners}\")
set(MECH2_LLVM_MINGW_ROOT \"${LLVM_MINGW_ROOT}\")
set(MECH2_OBJDUMP \"${CMAKE_OBJDUMP}\")")
    install(SCRIPT "${CMAKE_CURRENT_LIST_DIR}/windows/bundle_dlls.cmake")

    set(CPACK_GENERATOR ZIP)
    set(mech2_os windows)
elseif(APPLE)
    # The bundled libraries are the build machine's, so the app needs at least its macOS
    # unless a deployment target says otherwise.
    set(MECH2_MACOS_MINIMUM "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    if(NOT MECH2_MACOS_MINIMUM)
        execute_process(COMMAND sw_vers -productVersion OUTPUT_VARIABLE mech2_macos OUTPUT_STRIP_TRAILING_WHITESPACE)
        string(REGEX REPLACE "^([0-9]+).*" "\\1.0" MECH2_MACOS_MINIMUM "${mech2_macos}")
    endif()
    if(TARGET PkgConfig::SDL2 AND MECH2_VIEWER)
        add_executable(mech2_bundle MACOSX_BUNDLE src/entry.cpp)
        target_compile_definitions(mech2_bundle PRIVATE MECH2_GUI_ENTRY=1)
        target_link_libraries(mech2_bundle PRIVATE mech2_app)
        set_target_properties(mech2_bundle PROPERTIES
            OUTPUT_NAME Mech2
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/macos/Info.plist.in"
            MACOSX_BUNDLE_BUNDLE_NAME Mech2
            MACOSX_BUNDLE_GUI_IDENTIFIER "${MECH2_BUNDLE_ID}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
        install(TARGETS mech2_bundle BUNDLE DESTINATION .)
        install(FILES "${MECH2_PACKAGE_DOCS}" DESTINATION .)
        # The Vulkan loader finds a bundle's driver in Contents/Resources/vulkan/icd.d.
        find_library(MECH2_MOLTENVK MoltenVK)
        # Homebrew's sdl2 is sdl2-compat, which opens libSDL3.dylib when it loads (looking
        # next to itself first) and, failing, shows an alert and aborts: SDL3 has to be in
        # the bundle, though nothing links to it.
        find_library(MECH2_SDL3 SDL3)
        find_program(MECH2_DYLIBBUNDLER dylibbundler)
        find_program(MECH2_BREW brew)
        install(CODE "set(MECH2_APP \"\${CMAKE_INSTALL_PREFIX}/Mech2.app\")
set(MECH2_MOLTENVK \"${MECH2_MOLTENVK}\")
set(MECH2_SDL3 \"${MECH2_SDL3}\")
set(MECH2_DYLIBBUNDLER \"${MECH2_DYLIBBUNDLER}\")
set(MECH2_BREW \"${MECH2_BREW}\")
set(MECH2_ICD_TEMPLATE \"${CMAKE_CURRENT_LIST_DIR}/macos/MoltenVK_icd.json\")")
        install(SCRIPT "${CMAKE_CURRENT_LIST_DIR}/macos/bundle_dylibs.cmake")
    else()
        install(TARGETS mech2 RUNTIME DESTINATION bin)
    endif()
    set(CPACK_GENERATOR DragNDrop)
    set(mech2_os macos)
else()
    include(GNUInstallDirs)
    install(TARGETS mech2 RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    set(CPACK_GENERATOR TGZ)
    set(mech2_os linux)
endif()

set(CPACK_PACKAGE_NAME mech2)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "MechWarrior 2 (ATI 3D Rage edition) engine reconstruction; needs the player's own game files")
set(CPACK_PACKAGE_FILE_NAME "mech2-${PROJECT_VERSION}-${mech2_os}-${mech2_arch}")
set(CPACK_DMG_VOLUME_NAME "Mech2 ${PROJECT_VERSION}")
set(CPACK_VERBATIM_VARIABLES ON)
include(CPack)
