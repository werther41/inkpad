// Internal memory is scarce and external memory is not, so everything C++ allocates goes to external memory first.
// What the hardware needs in internal memory is asked for by name (heap_caps_malloc) and isn't affected.
#include <cstdlib>
#include <new>
#include "esp_heap_caps.h"

void* operator new(size_t n, const std::nothrow_t&) noexcept {
    return heap_caps_malloc_prefer(n ? n : 1, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT);
}
void* operator new(size_t n) {
    if (void* p = operator new(n, std::nothrow)) return p;
    abort();
}
void* operator new[](size_t n) { return operator new(n); }
void* operator new[](size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { heap_caps_free(p); }
void operator delete(void* p, size_t) noexcept { heap_caps_free(p); }
void operator delete[](void* p) noexcept { heap_caps_free(p); }
void operator delete[](void* p, size_t) noexcept { heap_caps_free(p); }
