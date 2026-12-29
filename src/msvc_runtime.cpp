/* The few Microsoft C runtime symbols NVIDIA's NGX library expects, so the
 * helper can be built with MinGW. */
#include <windows.h>
#include <limits.h>
#include <stdlib.h>
extern "C" {
int _fltused = 0x9875;
UINT_PTR __security_cookie = 0x00002B992DDFA232ull;
void __security_check_cookie(UINT_PTR) {}
static void nop() {}
void (*__guard_check_icall_fptr)() = nop;
EXCEPTION_DISPOSITION __CxxFrameHandler3(void *, void *, void *, void *);
EXCEPTION_DISPOSITION __GSHandlerCheck(void *, void *, void *, void *) { return ExceptionContinueSearch; }
EXCEPTION_DISPOSITION __GSHandlerCheck_EH(void *a, void *b, void *c, void *d) { return __CxxFrameHandler3(a, b, c, d); }

/* thread-safe initialisation of function-local statics */
__attribute__((section(".tls$"), used)) int _Init_thread_epoch = INT_MIN;
static volatile LONG lock_, epoch_ = INT_MIN;
void _Init_thread_header(int *guard)
{
    for (;;) {
        while (InterlockedExchange(&lock_, 1)) Sleep(0);
        if (*guard == 0) { *guard = -1; InterlockedExchange(&lock_, 0); return; }
        if (*guard != -1) { InterlockedExchange(&lock_, 0); return; }
        InterlockedExchange(&lock_, 0); Sleep(0);
    }
}
void _Init_thread_footer(int *guard) { *guard = InterlockedIncrement(&epoch_); }
void _Init_thread_abort(int *guard) { *guard = 0; }

/* renamed to MSVC's operator new / delete by build.sh */
void *ms_new(size_t n) { void *p = malloc(n ? n : 1); if (!p) abort(); return p; }
void ms_delete(void *p) { free(p); }

static void bad_alloc() { abort(); }
static void bad_length(const char *) { abort(); }
extern void (*imp_bad_alloc)() __asm__("\"__imp_?_Xbad_alloc@std@@YAXXZ\"");
extern void (*imp_bad_length)(const char *) __asm__("\"__imp_?_Xlength_error@std@@YAXPEBD@Z\"");
void (*imp_bad_alloc)() = bad_alloc;
void (*imp_bad_length)(const char *) = bad_length;
}
