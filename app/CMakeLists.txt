# App layer: patch files, settings, resource loading, file helpers.
add_library(og_app STATIC
  card_font.cpp
  develop_presets.cpp
  disk_writer.cpp
  file_util.cpp
  first_run.cpp
  image_decode.cpp
  image_encode.cpp
  image_write.cpp
  jpeg_decode.cpp
  lyrics_en.cpp
  paint_image.cpp
  material.cpp
  material_path.cpp
  patch_card.cpp
  patch_json.cpp
  patch_manage.cpp
  paths.cpp
  recovery.cpp
  reset.cpp
  patch_meta.cpp
  pitch.cpp
  recorder.cpp
  resource_loader.cpp
  sample_edit.cpp
  tapeset.cpp
  table_maker.cpp
  settings.cpp
  thumbnail.cpp
  wav.cpp
  web_security.cpp
)
target_include_directories(og_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(og_app SYSTEM PUBLIC ${PROJECT_SOURCE_DIR}/third_party)
if(NOT OG_NO_BUILD_PATHS)
  target_compile_definitions(og_app PRIVATE OG_DATA_DIR="${OG_DATA_DIR}" OG_FACTORY_DIR="${OG_FACTORY_DIR}" OG_WEB_DIR="${OG_WEB_DIR}")
endif()
target_link_libraries(og_app PUBLIC og_engine og_options og_qrcodegen)
target_link_libraries(og_app PRIVATE og_zxing)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  if(OG_ALSA_ROOT)
    file(GLOB _og_jpeg "${OG_ALSA_ROOT}/usr/lib/*/libjpeg.so.62")
    if(_og_jpeg AND EXISTS "${OG_ALSA_ROOT}/usr/include/jpeglib.h")
      list(GET _og_jpeg 0 _og_jpeg)
      set(_og_jpeg_incs "${OG_ALSA_ROOT}/usr/include")
      file(GLOB _og_jpeg_arch_inc "${OG_ALSA_ROOT}/usr/include/*-linux-gnu")
      if(_og_jpeg_arch_inc)
        list(APPEND _og_jpeg_incs ${_og_jpeg_arch_inc})
      endif()
      add_library(og_jpeg SHARED IMPORTED)
      set_target_properties(og_jpeg PROPERTIES
        IMPORTED_LOCATION "${_og_jpeg}"
        INTERFACE_INCLUDE_DIRECTORIES "${_og_jpeg_incs}")
      target_link_libraries(og_app PRIVATE og_jpeg)
      target_compile_definitions(og_app PRIVATE OG_HAVE_LIBJPEG=1)
      message(STATUS "og_app: libjpeg scaled decode (${_og_jpeg})")
    endif()
  else()
    find_package(JPEG QUIET)
    if(JPEG_FOUND)
      target_link_libraries(og_app PRIVATE JPEG::JPEG)
      target_compile_definitions(og_app PRIVATE OG_HAVE_LIBJPEG=1)
      message(STATUS "og_app: libjpeg scaled decode (${JPEG_LIBRARIES})")
    endif()
  endif()
endif()
if(WIN32)
  target_link_libraries(og_app PUBLIC bcrypt)
endif()
# Third-party code: no project warnings for these files.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set_source_files_properties(image_decode.cpp image_encode.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()
