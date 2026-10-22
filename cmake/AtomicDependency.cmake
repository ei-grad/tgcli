include_guard(GLOBAL)

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)

function(tgcli_link_atomic_runtime target)
    cmake_push_check_state(RESET)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    # A static-library try_compile would not detect missing runtime symbols.
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    set(atomic_probe [[
        #include <atomic>
        #include <cstdint>
        enum class Terminal : std::uint32_t { Open };
        int main() {
            std::atomic<std::int32_t> signed_value{0};
            std::atomic<std::uint32_t> value{0};
            std::atomic<std::uint64_t> wide_value{0};
            std::atomic<void*> pointer{nullptr};
            std::atomic<Terminal> terminal{Terminal::Open};
            return !(signed_value.is_lock_free() && value.is_lock_free() &&
                     wide_value.is_lock_free() && pointer.is_lock_free() &&
                     terminal.is_lock_free());
        }
    ]])
    check_cxx_source_compiles("${atomic_probe}" TGCLI_ATOMICS_LINK_WITHOUT_LIBRARY)
    if(NOT TGCLI_ATOMICS_LINK_WITHOUT_LIBRARY)
        set(CMAKE_REQUIRED_LIBRARIES atomic)
        check_cxx_source_compiles("${atomic_probe}" TGCLI_ATOMICS_LINK_WITH_LIBRARY)
        if(NOT TGCLI_ATOMICS_LINK_WITH_LIBRARY)
            message(FATAL_ERROR
                "C++20 atomic runtime cannot link, including with libatomic")
        endif()
        target_link_libraries(${target} INTERFACE atomic)
    endif()
    cmake_pop_check_state()
endfunction()
