/*
 * MyOS Kernel Panic and Assertion Interface
 */

#ifndef MYOS_PANIC_H
#define MYOS_PANIC_H

__attribute__((noreturn)) void kpanic(const char *file, int line,
                                      const char *fmt, ...);

#define PANIC(...) kpanic(__FILE__, __LINE__, __VA_ARGS__)

#define KASSERT(cond)                                              \
    do {                                                           \
        if (!(cond)) {                                             \
            kpanic(__FILE__, __LINE__, "KASSERT failed: %s", #cond); \
        }                                                          \
    } while (0)

#endif /* MYOS_PANIC_H */
