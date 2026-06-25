/**
 * yc76_compat.h - Platform compatibility layer
 *
 * Provides cross-platform types and macros for Linux and Windows builds.
 */

#ifndef YC76_COMPAT_H
#define YC76_COMPAT_H

#ifdef _WIN32
    /* Windows */
    #include <windows.h>
    #include <winsock2.h>
    #include <stdint.h>

    #define YC76_EXPORT __declspec(dllexport)
    #define YC76_IMPORT __declspec(dllimport)
    #define YC76_CALL __cdecl

    typedef HANDLE yc76_thread_t;
    typedef CRITICAL_SECTION yc76_mutex_t;

    #define yc76_sleep_ms(ms) Sleep((DWORD)(ms))
    #define yc76_thread_create(fn, arg) CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)fn, arg, 0, NULL)
    #define yc76_thread_join(h) WaitForSingleObject(h, INFINITE)
    #define yc76_thread_close(h) CloseHandle(h)
    #define yc76_mutex_init(m) InitializeCriticalSection(m)
    #define yc76_mutex_lock(m) EnterCriticalSection(m)
    #define yc76_mutex_unlock(m) LeaveCriticalSection(m)
    #define yc76_mutex_destroy(m) DeleteCriticalSection(m)

#else
    /* Linux / POSIX */
    #include <stdint.h>
    #include <unistd.h>
    #include <pthread.h>

    #define YC76_EXPORT __attribute__((visibility("default")))
    #define YC76_IMPORT
    #define YC76_CALL

    typedef pthread_t yc76_thread_t;
    typedef pthread_mutex_t yc76_mutex_t;

    #define yc76_sleep_ms(ms) usleep((useconds_t)(ms) * 1000)
    #define yc76_thread_create(fn, arg) ({ \
        pthread_t t; pthread_create(&t, NULL, fn, arg); t; })
    #define yc76_thread_join(t) pthread_join(t, NULL)
    #define yc76_thread_close(t) ((void)0)
    #define yc76_mutex_init(m) pthread_mutex_init(m, NULL)
    #define yc76_mutex_lock(m) pthread_mutex_lock(m)
    #define yc76_mutex_unlock(m) pthread_mutex_unlock(m)
    #define yc76_mutex_destroy(m) pthread_mutex_destroy(m)

#endif

#endif /* YC76_COMPAT_H */
