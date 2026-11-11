# Install step (packaging/packaging.cmake): make Mech2.app self-contained. dylibbundler
# copies the libraries the executable loads into Contents/Frameworks and points the
# executable at them; MoltenVK goes in as the Vulkan loader's driver, named by an ICD file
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
