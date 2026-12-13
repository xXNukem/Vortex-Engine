#pragma once

#include <stdexcept>

namespace vortex_test {
inline void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Let every other exception propagate to the test entry point.
template<class Error = std::invalid_argument, class Action>
bool throws(Action&& action) {
    try {
        action();
    } catch (const Error&) {
        return true;
    }
    return false;
}

template<class Error = std::invalid_argument, class Action>
void reject(Action action, const char* message = "invalid input accepted") {
    check(throws<Error>(action), message);
}
} // namespace vortex_test
