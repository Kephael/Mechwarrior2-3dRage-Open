# Install step (packaging/packaging.cmake): make Mech2.app self-contained. dylibbundler
# copies the libraries the executable loads into Contents/Frameworks and points the
# executable at them; SDL3 goes in beside sdl2-compat, which opens it at load time;
# MoltenVK goes in as the Vulkan loader's driver, named by an ICD file
# in Contents/Resources/vulkan/icd.d; the result is signed ad hoc, which Apple Silicon
# needs to run anything. The Homebrew formulas' licence files go to Contents/Resources/licenses.
set(app "$ENV{DESTDIR}${MECH2_APP}")
if(NOT MECH2_DYLIBBUNDLER)
    message(FATAL_ERROR "bundle_dylibs: dylibbundler not found (brew install dylibbundler)")
endif()
set(frameworks "${app}/Contents/Frameworks")
file(MAKE_DIRECTORY "${frameworks}")
set(extra)
if(MECH2_MOLTENVK)
    file(INSTALL "${MECH2_MOLTENVK}" DESTINATION "${frameworks}" FOLLOW_SYMLINK_CHAIN)
    get_filename_component(moltenvk_name "${MECH2_MOLTENVK}" NAME)
    list(APPEND extra -x "${frameworks}/${moltenvk_name}")
    file(INSTALL "${MECH2_ICD_TEMPLATE}" DESTINATION "${app}/Contents/Resources/vulkan/icd.d")
else()
    message(WARNING "bundle_dylibs: MoltenVK not found; the app will draw in software")
endif()
# sdl2-compat dlopens "libSDL3.dylib", first at @loader_path, which is Frameworks here.
if(MECH2_SDL3)
    get_filename_component(sdl3 "${MECH2_SDL3}" REALPATH)
    file(COPY_FILE "${sdl3}" "${frameworks}/libSDL3.dylib")
    file(CHMOD "${frameworks}/libSDL3.dylib" PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
    list(APPEND extra -x "${frameworks}/libSDL3.dylib")
endif()
# Homebrew's libraries name each other through @rpath; tell dylibbundler where they are, and
# give it no terminal to ask on, so a library it cannot find fails the step instead of
# waiting for an answer.
set(search)
foreach(dir /opt/homebrew/lib /usr/local/lib)
    if(IS_DIRECTORY "${dir}")
        list(APPEND search --search-path "${dir}")
    endif()
endforeach()
execute_process(COMMAND "${MECH2_DYLIBBUNDLER}" --overwrite-files --bundle-deps
        -x "${app}/Contents/MacOS/Mech2" ${extra} ${search}
        --dest-dir "${frameworks}" --install-path "@executable_path/../Frameworks/"
    INPUT_FILE /dev/null TIMEOUT 600 RESULT_VARIABLE failed)
if(failed)
    message(FATAL_ERROR "bundle_dylibs: dylibbundler failed (${failed})")
endif()

# Every library in Frameworks names itself by its place in the bundle. dylibbundler sets that
# id for the libraries it copies, but MoltenVK goes in as an input (-x), so it would keep
# Homebrew's path as its id. Nothing links to MoltenVK (the Vulkan loader opens it by the ICD
# file's path), so the id changes no behaviour; it is set so that nothing in the bundle names
# a folder outside it.
file(GLOB bundled "${frameworks}/*.dylib")
foreach(library IN LISTS bundled)
    if(IS_SYMLINK "${library}")
        continue()
    endif()
    execute_process(COMMAND otool -D "${library}" OUTPUT_VARIABLE listing RESULT_VARIABLE failed)
    if(failed)
        message(FATAL_ERROR "bundle_dylibs: otool -D failed on ${library}")
    endif()
    # "<file>:" on the first line, then the id if the library has one.
    string(REPLACE "\n" ";" lines "${listing}")
    set(id "")
    list(LENGTH lines count)
    if(count GREATER 1)
        list(GET lines 1 id)
        string(STRIP "${id}" id)
    endif()
    get_filename_component(name "${library}" NAME)
    if(id AND NOT id MATCHES "^@")
        message(STATUS "bundle_dylibs: ${name} was ${id}")
        execute_process(COMMAND install_name_tool -id "@executable_path/../Frameworks/${name}" "${library}"
            RESULT_VARIABLE failed)
        if(failed)
            message(FATAL_ERROR "bundle_dylibs: install_name_tool could not rename ${library}")
        endif()
    endif()
endforeach()

if(MECH2_BREW)
    execute_process(COMMAND "${MECH2_BREW}" deps --union sdl2 fluid-synth vulkan-loader molten-vk
        OUTPUT_VARIABLE formulas OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REGEX REPLACE "[\r\n]+" ";" formulas "${formulas}")
    list(APPEND formulas sdl2 fluid-synth vulkan-loader molten-vk)
    list(REMOVE_DUPLICATES formulas)
    foreach(formula IN LISTS formulas)
        execute_process(COMMAND "${MECH2_BREW}" --prefix "${formula}" OUTPUT_VARIABLE keg OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT keg OR NOT IS_DIRECTORY "${keg}")
            continue()
        endif()
        file(GLOB texts "${keg}/LICENSE*" "${keg}/COPYING*" "${keg}/COPYRIGHT*" "${keg}/NOTICE*")
        if(texts)
            file(INSTALL ${texts} DESTINATION "${app}/Contents/Resources/licenses/${formula}" FOLLOW_SYMLINK_CHAIN)
        endif()
    endforeach()
else()
    message(WARNING "bundle_dylibs: brew not found, so the bundled libraries' licence texts were not copied")
endif()

execute_process(COMMAND codesign --force --deep --sign - "${app}" RESULT_VARIABLE failed)
if(failed)
    message(FATAL_ERROR "bundle_dylibs: codesign failed (${failed})")
endif()
