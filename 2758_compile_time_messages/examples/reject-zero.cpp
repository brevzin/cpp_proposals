#ifdef __clang__
#include <debugging>
using std::consteval_error_str;
#else
#include <string_view>

// GCC 16 provides the builtin but not the library interface.
[[noreturn]] consteval void consteval_error_str(std::string_view tag, std::string_view msg) noexcept {
    __builtin_constexpr_diag(2, tag, msg);
    __builtin_unreachable();
}
#endif

constexpr int foo(int a) {
    if consteval {
        if (a == 0) {
            consteval_error_str("reject_zero", "can't call with a == 0");
        }
    }
    return a;
}

int a = foo(2); // OK
int b = foo(0); // error, not dynamic initialization

// ce: g162 -std=c++26
// ce: clang_barry -std=c++29 -freflection
