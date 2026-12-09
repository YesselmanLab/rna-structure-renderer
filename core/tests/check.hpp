#pragma once

/**
 * @file check.hpp
 * @brief Minimal assertion helpers for the ctest suite.
 *
 * The core has no dependencies, so its tests have none either: this header
 * is the whole test framework. Each test file defines `run_tests()` and
 * links test_main.cpp, which reports failures and sets the exit status.
 */

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace rna_render::testing {

/** Number of failed checks in the running test binary. */
inline int failure_count = 0;

/** Records a failure with its source location and message. */
inline void fail(const char* file, int line, const std::string& message) {
    ++failure_count;
    std::cerr << file << ":" << line << ": " << message << "\n";
}

/** Reads a whole fixture file; exits when it is missing. */
[[nodiscard]] inline auto read_fixture(const std::string& path) -> std::string {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::cerr << "cannot open fixture: " << path << "\n";
        std::exit(2);
    }
    return {std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()};
}

/** Reports whether calling @p action throws std::invalid_argument. */
template <class Action>
[[nodiscard]] auto rejects(Action action) -> bool {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

}  // namespace rna_render::testing

/** Checks that @p condition holds, reporting @p message when it does not. */
#define CHECK(condition, message)                            \
    do {                                                     \
        if (!(condition)) {                                  \
            rna_render::testing::fail(__FILE__, __LINE__,    \
                                      std::string(message)); \
        }                                                    \
    } while (false)

/** Checks that @p left and @p right compare equal, printing both if not. */
#define CHECK_EQUAL(left, right, message)                             \
    do {                                                              \
        if (!((left) == (right))) {                                   \
            std::cerr << "  " << (left) << " != " << (right) << "\n"; \
            rna_render::testing::fail(__FILE__, __LINE__,             \
                                      std::string(message));          \
        }                                                             \
    } while (false)

/** Defined by each test file; the shared test_main.cpp calls it. */
void run_tests(const std::string& fixture_dir);
