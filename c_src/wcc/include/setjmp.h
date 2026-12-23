/* setjmp.h for wasm32, with the exceptions of WebAssembly (scripts/xcc.sh). */
#ifndef __WCC_SETJMP_H
#define __WCC_SETJMP_H
typedef unsigned long jmp_buf[4]; /* the function, the value, the label, the stack pointer */
typedef jmp_buf sigjmp_buf;
#define setjmp(env) __builtin_setjmp(env)
#define _setjmp(env) __builtin_setjmp(env)
#define longjmp(env, value) __builtin_longjmp(env, value)
#define _longjmp(env, value) __builtin_longjmp(env, value)
#define sigsetjmp(env, save) __builtin_setjmp(env)
#define siglongjmp(env, value) __builtin_longjmp(env, value)
#endif
