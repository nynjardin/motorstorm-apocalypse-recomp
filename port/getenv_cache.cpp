/* MotorStorm port -- process-wide cache of the environment (PORT_GETENV_CACHE, on by default).
 *
 * The toolkit and the port read their switches with getenv(), and many of those reads sit on paths taken at every
 * draw, every syscall or every SPU stop (`if (getenv("BLENDDBG"))` in the middle of d3d12_draw_arrays was 6 % of
 * the FIFO thread at 15 000 draws a frame, 2026-12-08). The UCRT getenv takes the environment lock and compares the
 * name against every variable, so all the threads also queue behind one another.
 *
 * Same idea as upstream ps3recomp's test boot (runtime/ppu/tests/boot_main.cpp): the import slots of getenv and
 * _putenv_s are defined here (an object of the link wins over the import library), so every call of the exe, C or
 * C++, toolkit or port, lands in this file. A name is looked up in the OS once; its answer (NULL included) is kept
 * for the life of the process and read without a lock. A value returned once stays valid for ever (never freed).
 *
 * Unlike upstream, writes are followed: the port sets defaults at its start (portable.cpp, main.cpp:
 * `if (!getenv(X)) _putenv_s(X, ...)`), so _putenv_s goes through here too, changes the process environment
 * (SetEnvironmentVariable) and replaces the kept answer. The CRT's own copy of the environment is not updated:
 * nothing in the exe reads it any more.
 *
 * PORT_GETENV_CACHE=0: every call asks the OS (as slow as before, for a doubt). GETENV_STATS=1: every million reads, the
 * five most read names and the RVA of their last caller, to find a switch polled on a hot path. */
#ifdef _WIN32
#include <windows.h>
#include <intrin.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
struct EnvSlot { const char* volatile key; const char* volatile val; };
const unsigned kMask = 4095;
EnvSlot  s_env[kMask + 1];
SRWLOCK  s_env_lock = SRWLOCK_INIT;

unsigned env_hash(const char* s)
{
    unsigned h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s)) * 16777619u;
    return h;
}

/* A private copy of the OS value, NULL = not set. An empty value reads as "" (the UCRT answers the same). */
const char* env_lookup_os(const char* name)
{
    SetLastError(0);
    DWORD n = GetEnvironmentVariableA(name, NULL, 0);
    if (!n) {
        if (GetLastError() == ERROR_ENVVAR_NOT_FOUND) return NULL;
        char* e = (char*)malloc(1);
        if (e) *e = 0;
        return e;
    }
    char* v = (char*)malloc(n);
    if (!v) return NULL;
    DWORD got = GetEnvironmentVariableA(name, v, n);
    if (got >= n) { free(v); return NULL; }
    return v;
}

int cache_on()
{
    static int on = -1;
    if (on < 0) {
        char b[8];
        DWORD n = GetEnvironmentVariableA("PORT_GETENV_CACHE", b, sizeof b);
        on = !(n >= 1 && n < sizeof b && b[0] == '0');
    }
    return on;
}

void stats_note(unsigned i, void* ra)
{
    static int st = -1;
    if (st < 0) { char b[8]; st = GetEnvironmentVariableA("GETENV_STATS", b, sizeof b) ? 1 : 0; }
    if (!st) return;
    static unsigned cnt[kMask + 1]; static void* last_ra[kMask + 1]; static unsigned long long tot;
    cnt[i]++; last_ra[i] = ra;
    if ((++tot & ((1u << 20) - 1)) == 0) {
        const uintptr_t exe = (uintptr_t)GetModuleHandleA(NULL);
        for (int r = 0; r < 5; r++) {
            unsigned b = 0;
            for (unsigned j = 1; j <= kMask; j++) if (cnt[j] > cnt[b]) b = j;
            if (!cnt[b]) break;
            fprintf(stderr, "[getenv-stats] %-28s %u calls  caller rva=0x%llX%c",
                    s_env[b].key, cnt[b], (unsigned long long)((uintptr_t)last_ra[b] - exe), 10);
            cnt[b] = 0;
        }
        memset(cnt, 0, sizeof cnt);
    }
}

char* __cdecl cached_getenv(const char* name)
{
    if (!name || !*name) return NULL;
    if (!cache_on()) return (char*)env_lookup_os(name);      /* leaks a copy per call: a diagnostic mode */
    const unsigned h = env_hash(name);
    for (unsigned i = h & kMask, n = 0; n <= kMask; n++, i = (i + 1) & kMask) {
        const char* k = s_env[i].key;
        if (!k) break;
        if (!_stricmp(k, name)) {
            stats_note(i, _ReturnAddress());
            return (char*)s_env[i].val;
        }
    }
    AcquireSRWLockExclusive(&s_env_lock);
    const char* val = NULL; int found = 0;
    unsigned i = h & kMask, n = 0;
    for (; n <= kMask; n++, i = (i + 1) & kMask) {
        if (!s_env[i].key) break;
        if (!_stricmp(s_env[i].key, name)) { val = s_env[i].val; found = 1; break; }
    }
    if (!found) {
        val = env_lookup_os(name);
        if (n <= kMask) {
            s_env[i].val = val;
            MemoryBarrier();
            s_env[i].key = _strdup(name);        /* the key is published last */
        }
    }
    ReleaseSRWLockExclusive(&s_env_lock);
    return (char*)val;
}

/* _putenv_s: an empty value removes the variable (as the UCRT does). */
errno_t __cdecl cached_putenv_s(const char* name, const char* value)
{
    if (!name || !*name || !value || strchr(name, '=')) return EINVAL;
    const bool remove = !*value;
    if (!SetEnvironmentVariableA(name, remove ? NULL : value) && !(remove && GetLastError() == ERROR_ENVVAR_NOT_FOUND))
        return EINVAL;
    const char* copy = remove ? NULL : _strdup(value);
    const unsigned h = env_hash(name);
    AcquireSRWLockExclusive(&s_env_lock);
    unsigned i = h & kMask, n = 0;
    for (; n <= kMask; n++, i = (i + 1) & kMask) {
        if (!s_env[i].key) break;
        if (!_stricmp(s_env[i].key, name)) { s_env[i].val = copy; n = kMask + 2; break; }   /* the old copy stays valid */
    }
    if (n <= kMask) {
        s_env[i].val = copy;
        MemoryBarrier();
        s_env[i].key = _strdup(name);
    }
    ReleaseSRWLockExclusive(&s_env_lock);
    return 0;
}
}   // namespace

extern "C" char* (__cdecl* __imp_getenv)(const char*) = cached_getenv;
extern "C" errno_t (__cdecl* __imp__putenv_s)(const char*, const char*) = cached_putenv_s;
#endif
