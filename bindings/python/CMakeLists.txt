find_package(pybind11 CONFIG REQUIRED)

pybind11_add_module(_core module.cpp)
target_link_libraries(_core PRIVATE rna_render_core)

if(SKBUILD)
  # scikit-build-core installs the extension into the wheel's package.
  install(TARGETS _core LIBRARY DESTINATION rna_structure_renderer)
else()
  # A plain CMake build drops the extension into the source package, so
  # PYTHONPATH=python runs the tests without installing anything.
  set_target_properties(_core PROPERTIES LIBRARY_OUTPUT_DIRECTORY
    ${PROJECT_SOURCE_DIR}/python/rna_structure_renderer)
endif()
