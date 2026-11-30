set(LVP_QUICKJS_DIR "${PROJECT_SOURCE_DIR}/.deps/quickjs" CACHE PATH "QuickJS-NG v0.10.1 checkout")
add_subdirectory("${LVP_QUICKJS_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quickjs" EXCLUDE_FROM_ALL)
find_program(LVP_NODE node REQUIRED)
file(GLOB compiler_inputs CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/packages/compiler/src/*.ts")
add_custom_command(OUTPUT source_engine.inc
  COMMAND "${LVP_NODE}" scripts/embed-source.mjs "${CMAKE_CURRENT_BINARY_DIR}/source_engine.inc"
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
  DEPENDS ${compiler_inputs} engine.js "${PROJECT_SOURCE_DIR}/scripts/embed-source.mjs"
  VERBATIM)
add_library(lvglplus_source STATIC source.c "${CMAKE_CURRENT_BINARY_DIR}/source_engine.inc")
add_library(LVGLPlus::source ALIAS lvglplus_source)
target_include_directories(lvglplus_source PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(lvglplus_source PUBLIC lvglplus_package PRIVATE qjs)
