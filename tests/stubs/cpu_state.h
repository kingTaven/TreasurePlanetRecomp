/* Test stand-in for the framework's cpu_state.h: only the fields the plugins use. */
#ifndef TP_TEST_CPU_STATE_H
#define TP_TEST_CPU_STATE_H
#include <stdint.h>
typedef struct CPUState { uint32_t gpr[32]; uint32_t pc, hi, lo; uint32_t gte_ctrl[32]; } CPUState;
#endif
