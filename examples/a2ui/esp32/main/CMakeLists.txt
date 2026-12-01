get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(sdk "${root}/sdk")
set(cjson "${root}/.deps/cjson")
set(expat "${root}/.deps/expat/expat")
idf_component_register(
  SRCS "${expat}/lib/xmlparse.c" "${expat}/lib/xmlrole.c" "${expat}/lib/xmltok.c"
       "${expat}/lib/xcs.c" "${expat}/lib/random_getentropy.c" main.c "${sdk}/a2ui/session.c" "${sdk}/a2ui/layout.c" "${sdk}/a2ui/data.c"
       "${sdk}/source/native.c" "${sdk}/source/native_model.c" "${sdk}/source/native_view.c"
       "${sdk}/source/native_xml.c" "${sdk}/src/model.c" "${sdk}/src/vm.c"
       "${sdk}/src/graphics.c" "${sdk}/src/ui.c" "${cjson}/cJSON.c"
  INCLUDE_DIRS "${sdk}/include"
  PRIV_INCLUDE_DIRS "${expat}/lib" "${cjson}" "${sdk}/src"
  REQUIRES lvgl esp_timer)
if(NOT CMAKE_SCRIPT_MODE_FILE)
  set(BYTEORDER 1234)
  set(HAVE_GETENTROPY 1)
  set(XML_CONTEXT_BYTES 1024)
  set(XML_GE 1)
  set(PACKAGE_NAME "expat")
  configure_file("${expat}/expat_config.h.cmake" "${CMAKE_CURRENT_BINARY_DIR}/expat_config.h")
  target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE CJSON_NESTING_LIMIT=16 XML_STATIC)
endif()
