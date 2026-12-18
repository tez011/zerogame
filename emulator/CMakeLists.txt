cmake_minimum_required(VERSION 3.31)

# ---- Coroutines ----
include(CheckCXXSourceCompiles)
check_cxx_source_compiles("
    #include <coroutine>
    #if !defined(__cpp_impl_coroutine) || __cpp_impl_coroutine < 201902L
    #error \"Coroutines not supported\"
    #endif
    struct Task {
        struct promise_type {
            Task get_return_object() { return {}; }
            std::suspend_never initial_suspend() noexcept { return {}; }
            std::suspend_never final_suspend() noexcept { return {}; }
            void return_void() {}
            void unhandled_exception() {}
        };
    };
    Task test_coro() { co_return; }
    int main() { test_coro(); }
" HAS_CXX20_COROUTINES)

if(NOT HAS_CXX20_COROUTINES)
    message(FATAL_ERROR "Compiler lacks coroutine support.")
endif()

add_executable(emulator
    "main.cpp"
    "penguin.cpp"
    "scanout.cpp")
target_link_libraries(emulator
    hwy::hwy)
