set(RNA_RENDER_FIXTURES ${CMAKE_CURRENT_SOURCE_DIR}/data)

# Each test file defines run_tests(); test_main.cpp supplies main().
function(rna_render_test name)
  add_executable(${name} ${name}.cpp test_main.cpp)
  target_link_libraries(${name} PRIVATE rna_render_core)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME ${name} COMMAND ${name} ${RNA_RENDER_FIXTURES})
endfunction()

rna_render_test(structure_test)
rna_render_test(selection_test)
rna_render_test(settings_test)
rna_render_test(renderer_test)
rna_render_test(viewer_test)
rna_render_test(stress_test)
