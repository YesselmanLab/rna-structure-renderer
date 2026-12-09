/**
 * @file test_main.cpp
 * @brief Entry point shared by every core test binary.
 */

#include <iostream>
#include <string>

#include "check.hpp"

/**
 * Runs the linked test file's checks and reports the outcome.
 *
 * @param argc Argument count; one optional argument is accepted.
 * @param argv The fixture directory, which the build passes in.
 * @return 0 when every check passed, 1 otherwise.
 */
int main(int argc, char** argv) {
    const std::string fixture_dir = argc > 1 ? argv[1] : ".";
    run_tests(fixture_dir);
    if (rna_render::testing::failure_count == 0) {
        std::cout << "all checks passed\n";
        return 0;
    }
    std::cerr << rna_render::testing::failure_count << " check(s) failed\n";
    return 1;
}
