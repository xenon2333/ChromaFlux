if(NOT MINGW OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Media build requires MinGW-w64 x64 UCRT")
endif()
function(check_imports target)
  set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/CheckImports.cmake")
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-DOBJDUMP=${CMAKE_OBJDUMP}" "-DEXE=$<TARGET_FILE:${target}>"
      -P "${CMAKE_CURRENT_LIST_DIR}/CheckImports.cmake" VERBATIM)
endfunction()

target_link_options(ChromaFlux PRIVATE -s -Wl,--gc-sections)
set_target_properties(ChromaFlux PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/dist")
check_imports(ChromaFlux)
set(UCRT_PREFIX "$ENV{MINGW_PREFIX}" CACHE PATH "MSYS2 UCRT64 installation")
set(MPV_PREBUILT_DLL "" CACHE FILEPATH "Prebuilt compact libmpv for the bundle")
if(MPV_PREBUILT_DLL)
  message(STATUS "Using prebuilt ${MPV_PREBUILT_DLL}")
  set(bundle_dll "${CMAKE_BINARY_DIR}/dist/libmpv.dll")
  add_custom_command(OUTPUT "${bundle_dll}"
    COMMAND "${CMAKE_COMMAND}" "-DOBJDUMP=${CMAKE_OBJDUMP}" "-DEXE=${MPV_PREBUILT_DLL}"
      -P "${CMAKE_CURRENT_LIST_DIR}/CheckImports.cmake"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/dist"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${MPV_PREBUILT_DLL}" "${bundle_dll}"
    DEPENDS "${MPV_PREBUILT_DLL}" "${CMAKE_CURRENT_LIST_DIR}/CheckImports.cmake" VERBATIM)
  add_custom_target(compact_mpv DEPENDS "${bundle_dll}")
  add_dependencies(ChromaFlux compact_mpv)
  return()
endif()

set(MEDIA_PREFIX "${PROJECT_SOURCE_DIR}/build/static/prefix" CACHE PATH "Static media installation")
add_library(compact_mpv SHARED src/mpv.def)
set_target_properties(compact_mpv PROPERTIES LINKER_LANGUAGE CXX PREFIX "" OUTPUT_NAME libmpv
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/dist")
target_link_options(compact_mpv PRIVATE -static -s -Wl,--gc-sections)
check_imports(compact_mpv)
add_dependencies(ChromaFlux compact_mpv)
set(archives)
foreach(name mpv avfilter avformat avcodec swresample swscale avutil placebo)
  list(APPEND archives "${MEDIA_PREFIX}/lib/lib${name}.a")
endforeach()
# Use explicit archives to prevent the linker from silently choosing DLL import libraries.
foreach(name dav1d z ass iconv fribidi unibreak fontconfig freetype bz2 png16 harfbuzz glib-2.0 intl pcre2-8
    graphite2 brotlidec brotlicommon expat shaderc_combined glslang SPIRV SPIRV-Tools-opt SPIRV-Tools
    spirv-cross-c spirv-cross-core spirv-cross-cpp spirv-cross-glsl spirv-cross-hlsl spirv-cross-msl spirv-cross-reflect)
  list(APPEND archives "${UCRT_PREFIX}/lib/lib${name}.a")
endforeach()
foreach(file IN LISTS archives)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "Missing static archive ${file}")
  endif()
endforeach()
target_link_libraries(compact_mpv PRIVATE -Wl,--start-group ${archives} -Wl,--end-group
    avrt dwmapi gdi32 imm32 ntdll ole32 pathcch shcore user32 uuid uxtheme version shlwapi
    winmm usp10 rpcrt4 dwrite ws2_32 bcrypt advapi32 shell32 atomic)
