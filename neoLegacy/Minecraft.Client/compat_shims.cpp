#ifdef _MSC_VER
#pragma comment(lib, "legacy_stdio_definitions.lib")
#endif

namespace std {
    char const* _Winerror_map(int) { return nullptr; }
}
